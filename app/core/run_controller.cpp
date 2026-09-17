#include "run_controller.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <utility>

namespace nse::app
{

const char *run_state_name(RunState state)
{
  switch(state)
  {
  case RunState::idle:
    return "idle";
  case RunState::compiling:
    return "compiling";
  case RunState::running:
    return "running";
  case RunState::cancelling:
    return "stopping";
  case RunState::finished:
    return "finished";
  case RunState::failed:
    return "failed";
  }
  return "unknown";
}

std::string refuse_parameters(const RunParameters &parameters,
                              const sim::Scenario &scenario)
{
  // The sign bit, and the header says why it is the bound: a value with it set
  // is exactly what a signed box would have read as negative, which is what an
  // ImGui U64 box hands back for a typed "-1".
  constexpr std::uint64_t kSignBit = std::uint64_t{1} << 63;

  if((scenario.histories & kSignBit) != 0)
    return "histories is 9.2e18 or more, which is not a run - a box that reads "
           "'-1' as 18446744073709551615 is the wrap this refuses rather than "
           "starts.";
  if((parameters.chunk & kSignBit) != 0)
    return "chunk is 9.2e18 or more, which is one chunk for the whole run - "
           "and a cancel is polled before each chunk claim, so Stop would "
           "never land. Refused rather than started.";
  return {};
}

RunRates run_rates(const sim::RunProgress &progress)
{
  RunRates rates;

  rates.fraction =
      progress.histories_requested == 0
          ? 1.0
          : std::min(1.0,
                     static_cast<double>(progress.histories_done) /
                         static_cast<double>(progress.histories_requested));

  // BOTH DEGENERATE INPUTS ANSWERED RATHER THAN DIVIDED BY. Nothing merged yet
  // is the first callback of every run; a clock that has not moved is a run
  // short enough to finish inside the timer's resolution, which the suite's own
  // eight-history runs are.
  if(progress.seconds > 0.0 && progress.histories_done > 0)
  {
    rates.rate_available = true;
    rates.histories_per_second =
        static_cast<double>(progress.histories_done) / progress.seconds;
  }

  if(rates.rate_available && !progress.cancelled &&
     progress.histories_done < progress.histories_requested)
  {
    rates.eta_available = true;
    rates.eta_seconds = static_cast<double>(progress.histories_requested -
                                            progress.histories_done) /
                        rates.histories_per_second;
  }
  return rates;
}

std::string format_duration(double seconds)
{
  // A number a panel cannot draw is not a duration. NaN and the infinities
  // cannot arrive from `RunProgress::seconds` (a steady clock difference) but
  // CAN from an ETA, whose divisor is a measured rate - so they are answered
  // here rather than printed as "nan s".
  if(!std::isfinite(seconds) || seconds < 0.0)
    return "-";

  char text[32] = {};
  if(seconds < 10.0)
    std::snprintf(text, sizeof(text), "%.1f s", seconds);
  else if(seconds < 60.0)
    std::snprintf(text, sizeof(text), "%.0f s", seconds);
  else if(seconds < 3600.0)
  {
    const long total = static_cast<long>(seconds);
    std::snprintf(text, sizeof(text), "%ldm %02lds", total / 60, total % 60);
  }
  else
  {
    // Hours do not roll over into days: a run measured in days is a number a
    // user reads once, and "51h 20m" is clearer than "2d 03h".
    const long total = static_cast<long>(std::min(seconds, 1.0e9));
    std::snprintf(text, sizeof(text), "%ldh %02ldm", total / 3600,
                  (total % 3600) / 60);
  }
  return text;
}

RunController::RunController(std::shared_ptr<const data::DataSet> data)
    : data_(std::move(data))
{}

RunController::~RunController() = default;

std::string RunController::refuse_footprint(const sim::Scenario &scenario) const
{
  return refuse_over_budget(scenario, options(), budget_);
}

sim::RunOptions RunController::options() const
{
  sim::RunOptions options;
  options.chunk = parameters_.chunk;
  options.threads = parameters_.threads;
  return options;
}

bool RunController::busy() const
{
  return state_ == RunState::compiling || state_ == RunState::running ||
         state_ == RunState::cancelling;
}

void RunController::poll()
{
  // COLLECT FIRST, THEN TAKE. The final callback is published BEFORE
  // `running()` goes false (async_run.cpp says so at the store), so collecting
  // first means the run's last picture is taken in the same frame the run ends
  // in rather than in the one after it.
  if(in_flight_ && !async_.running())
    collect();

  if(publisher_ != nullptr && publisher_->take(frame_))
    progress_ = frame_->progress;

  // AN OUTSTANDING DISCARD IS TAKEN FIRST, and for the same reason an Apply is
  // taken at all here (G5e-D8): `busy()` is false only once `collect()` has
  // run, so the worker is joined and nothing holds the setup by the time it is
  // dropped. Before the Apply below because a discard that arrived first is
  // the older request, and dropping a spent setup a `start()` would recompile
  // anyway costs nothing.
  if(discard_pending_ && !busy())
  {
    discard_pending_ = false;
    drop_run();
  }

  // AN OUTSTANDING APPLY IS TAKEN THE MOMENT THE OLD RUN IS COLLECTED, and not
  // one step earlier: `busy()` is false only once `collect()` has run, so the
  // worker is joined, its result is folded and nothing holds the old setup by
  // the time the new one is compiled. That is G5-D5's order with the wait
  // spread over frames rather than taken inside one.
  //
  // TAKEN OUT OF `pending_` BEFORE start(), so a start that fails leaves no
  // Apply outstanding to be retried silently on the next poll - the failure is
  // a message, exactly as a Run's is.
  if(pending_.has_value() && !busy())
  {
    sim::Scenario scenario = std::move(*pending_);
    pending_.reset();
    start(std::move(scenario));
  }

  // AND AT MOST ONE VIEW REFRESH, LAST (C-D2, C-R3). Last because the two
  // requests above can make it moot - a discard drops the run a refresh would
  // read, and an Apply starts a new one whose first callback will answer
  // everything - and because `busy()` is the gate: it is false only once
  // `collect()` has run, so the worker is joined and this is the same
  // precondition `export_results` reads the master tallies under (G5c-D6).
  //
  // ONE PER poll(), HOWEVER MANY CONTROLS MOVED. A hand moving an axis, a plane
  // and a voxel in one frame is one picture to build, not three.
  if(refresh_pending_ && can_refresh())
  {
    refresh_pending_ = false;
    refresh_frame();
    ++refreshes_;
  }
}

bool RunController::can_refresh() const
{
  // A FAILED RUN REFRESHES NOTHING and stays labelled failed: its master
  // tallies hold however many chunks had merged and it has no result, which is
  // the FRAGMENT `export_results` already refuses to write. The same fragment
  // is not a picture either.
  return !busy() && state_ == RunState::finished && setup_ != nullptr &&
         publisher_ != nullptr && result_.has_value();
}

void RunController::refresh_frame()
{
  // THE UI THREAD READING THE MASTER TALLIES, WHICH IS LEGAL BECAUSE THE WORKER
  // IS JOINED (C-D2, on G5c-D6). `can_refresh()` is the fence; this is what it
  // fences. No engine surface is added for it - these are the same pure copy
  // functions the publisher calls with the same arguments, and the only
  // difference is which thread is calling.
  if(frame_ == nullptr)
    frame_ = std::make_unique<RunSnapshot>();

  // THE RETAINED PROGRESS, so the run's own numbers do not move: the rates, the
  // FOM (which is computed from `progress.seconds`) and every label stay the
  // finished run's, and every field the request did not name comes back
  // bit-identical to the final callback's.
  fill_snapshot(*frame_, publisher_->invariants(), progress_,
                setup_->tallies().view(), request_, refresh_work_);

  // THE TRACK BUDGET REFRESHES THE SAME WAY, off the run's own recorder,
  // because a budget control has to work on a finished run too. A run that
  // recorded nothing leaves the frame's track payload exactly as it was: null.
  //
  // AND `complete` IS CARRIED, NEVER RESTATED (found reviewing G6d). The flag
  // answers "did the RECORDER reach its freeze" - a property of the recorder,
  // not of the copy taken from it - and re-decimating that same recorder at a
  // different budget cannot change the answer. Stamping it true here relabelled
  // a CANCELLED run's track picture the moment any control moved: G6d's Tracks
  // panel reads exactly this flag to tell "the run ended before the recorded
  // set was complete" from "the recorded set is complete", so a plane, a voxel
  // or the budget slider itself turned one sentence into the other. With no
  // standing copy there is nothing to carry, and the only way a recording run
  // reaches here without one is a cancel that landed before the publisher's
  // first copy - so the RETAINED progress answers that half, the same copy of
  // the run's own numbers the fill above is given.
  //
  // AND THE COPY-ONCE RULE HOLDS ON THIS SIDE TOO (found reviewing G6c). A
  // refresh is asked for by whatever control moved - a plane, a display budget,
  // a voxel - and re-taking the vertices for a MESH control would be the
  // per-call cost G4-O4 warns about, arriving on the UI thread instead of the
  // worker's. The standing copy already answers the request when it was taken
  // of the final set and holds exactly the prefix this budget asks for; that is
  // a COMPARISON rather than a remembered number, because `decimate_tracks`
  // keeps `min(max_tracks, total)` of the recorder's own order and records the
  // total it kept them out of.
  if(const transport::TrackRecorder *recorder = setup_->recorder();
     recorder != nullptr)
  {
    const TracksSnapshot *standing = frame_->tracks.get();
    // THE STANDING COPY IS ALWAYS OF THE FINAL RECORDER HERE, whatever its
    // `complete` says: `can_refresh()` has joined the worker, and the last
    // callback a run makes - the cancelled one included - is the one this
    // frame holds. So what the comparison asks is whether it holds the prefix
    // this budget wants, and nothing else.
    const bool answered =
        standing != nullptr &&
        standing->tracks.size() ==
            std::min(request_.max_tracks, standing->total_tracks);
    if(!answered)
    {
      const bool complete =
          standing != nullptr ? standing->complete : !progress_.cancelled;
      auto copied = std::make_shared<TracksSnapshot>();
      decimate_tracks(*copied, *recorder, request_.max_tracks);
      copied->complete = complete;
      frame_->tracks = std::move(copied);
    }
  }
}

void RunController::collect()
{
  in_flight_ = false;
  try
  {
    result_ = async_.wait();
    state_ = RunState::finished;
  }
  catch(const std::exception &ex)
  {
    // A RUN THAT THREW HAS NO RESULT, and the master tallies hold however many
    // chunks had merged (G2-D9, said out loud in simulation.hpp for exactly
    // this reader). So the result is cleared rather than left holding the
    // previous run's, and the setup stays SPENT - a Run after this compiles a
    // fresh one rather than adding a second pass to half a run.
    result_.reset();
    message_ = ex.what();
    state_ = RunState::failed;
  }
  catch(...)
  {
    result_.reset();
    message_ = "the run failed with an exception that is not a std::exception";
    state_ = RunState::failed;
  }
}

bool RunController::start(sim::Scenario scenario)
{
  // A run that has ENDED but not been collected is not a run in flight, and
  // AsyncRun refuses a start over one (std::logic_error). Polling first is how
  // the frame loop already reaches this state; doing it here as well is what
  // keeps a caller that pressed Run twice in one frame out of that refusal.
  poll();
  if(busy())
  {
    message_ = "a run is already in flight - stop it before starting another";
    return false;
  }

  // BEFORE THE ENGINE IS ASKED, because these two are refusals about the BOX
  // rather than about the scenario, and the engine would take both without
  // complaint (see refuse_parameters). It lands in the same state and the same
  // message a compile failure does, so a panel draws it the way it draws every
  // other reason a run did not start.
  //
  // AND BEFORE THE LAST RUN'S NUMBERS ARE CLEARED, which is the difference
  // between this refusal and a compile that failed: a compile failure is a run
  // that was ATTEMPTED, so the previous run's result and picture are stale and
  // go; a refusal is a press that never became a run, and the last run's
  // numbers are still the truth. Clearing first also republished the refused
  // number as the run's own - `histories_requested` came off the very box being
  // turned down, so the progress line read `0 / 18446744073709551615
  // histories`, which is a denominator nothing ever asked for.
  if(std::string refusal = refuse_parameters(parameters_, scenario);
     !refusal.empty())
  {
    message_ = std::move(refusal);
    state_ = RunState::failed;
    return false;
  }

  // AND THE MEMORY POLICE, WHICH IS ALSO A REFUSAL ABOUT THE PRESS RATHER THAN
  // A FAILURE OF THE RUN (G5-D6, G5d-D6). It sits with `refuse_parameters`
  // above and BEFORE the last run's numbers are cleared for the same reason:
  // this press never became a run, so what is on screen is still the truth. It
  // is here rather than only on the button because a fence that holds only
  // while every caller in front of it is well behaved is not a fence -
  // `--autorun` reaches start() through no button at all.
  if(std::string refusal = refuse_footprint(scenario); !refusal.empty())
  {
    message_ = std::move(refusal);
    state_ = RunState::failed;
    return false;
  }

  working_preview_ = false;
  state_ = RunState::compiling;
  message_.clear();
  result_.reset();
  // The previous run's picture is not this run's, and a panel that kept drawing
  // it would be showing a measurement of something else.
  frame_.reset();
  publisher_.reset();
  progress_ = sim::RunProgress{};
  progress_.histories_requested = scenario.histories;
  // A REFRESH OWED BY THE LAST RUN IS NOT OWED BY THIS ONE: the frame it would
  // have re-filled is gone, and the run starting will answer the standing
  // request on its own first callback.
  refresh_pending_ = false;

  try
  {
    // RECOMPILED WHEN THE SCENARIO MOVED, as well as when the setup is spent.
    // The question is asked of the COMPILED RUN - `RunSetup` carries the
    // scenario it was built from, verbatim - rather than of a copy kept beside
    // it, so there is no second record of "what is compiled" to fall out of
    // step. `Scenario::operator==` is the file's own equality (G1-D4).
    if(setup_ == nullptr || spent_ || !(setup_->scenario() == scenario))
    {
      // RELEASED BEFORE THE NEW ONE IS COMPILED (G5-D5), so the peak is one
      // compiled run and not two: a scenario near the budget ceiling would
      // otherwise be refused for a doubling nothing needs.
      setup_.reset();
      spent_ = false;
      setup_ = sim::compile(scenario, *data_);
    }

    // BETWEEN compile() AND start(), AND THE ORDER IS FORCED RATHER THAN
    // CHOSEN: read_invariants needs the history count and the chunk, which are
    // not known until Run is pressed, and it reads them off a compiled run.
    // That is G5-O3's "read once, not per callback" arriving where it has to.
    RunInvariants invariants =
        read_invariants(*setup_, scenario.histories, parameters_.chunk);
    invariants.scene.id = ++next_run_id_;
    // THE DEFAULT PLANE IS THE CLI'S MIDDLE ONE (G5d-D8), resolved HERE because
    // this is the FIRST moment the plane count exists - it is a function of a
    // compiled grid, and `SnapshotRequest`'s zero is a request made before
    // there was one. An explicit choice is never overridden by a recompile.
    resolve_default_mesh_index(invariants);
    publisher_ = std::make_unique<SnapshotPublisher>(std::move(invariants));
    // THE WHOLE STANDING REQUEST, in one call: a control moved before Run is
    // honoured by the run that follows it, and the fields that only make sense
    // together reach the publisher together (C-D1).
    publisher_->set_request(request_);

    sim::RunOptions options = this->options();
    options.observer = publisher_.get();
    // The cancel flag is NOT set here and must not be: AsyncRun owns its own
    // and refuses a caller-supplied one (std::invalid_argument), so there is
    // one way to stop a run and this is the object that uses it.

    // SPENT BEFORE THE WORKER EXISTS, not after it ends. A start that throws
    // may still have folded nothing, but the safe direction is to recompile a
    // setup that might have been run rather than to re-run one that was.
    spent_ = true;
    async_.start(*setup_, scenario.histories, std::move(options));
    in_flight_ = true;
    state_ = RunState::running;
    return true;
  }
  catch(const std::exception &ex)
  {
    // EVERY ENGINE FAILURE THE APP CAN MEET INSIDE THE FRAME LOOP LANDS HERE
    // (G5-D4): a scenario that compiles no longer (a bind the loaded libraries
    // cannot serve - G5-O5's "it validated and then failed to compile"), a data
    // directory with nothing in it, and a start over a run that is already
    // going. The publisher goes with it, so nothing points at a run that never
    // began.
    publisher_.reset();
    message_ = ex.what();
    state_ = RunState::failed;
    return false;
  }
  catch(...)
  {
    // THE SAME BACKSTOP collect() CARRIES, and for the same reason: this
    // file's headline is that the frame loop calls three things and NONE of
    // them throws (G5-D4), and a fence with one hole in it is a fence that
    // holds until the day something throws through the hole.
    publisher_.reset();
    message_ = "the run could not be started: an exception that is not a "
               "std::exception";
    state_ = RunState::failed;
    return false;
  }
}

const RunInvariants *RunController::invariants() const
{
  // THE PUBLISHER IS THE PAIRING (G5c-D4). The frame comes out of it and the
  // invariants were handed to it when it was built, so a publisher that exists
  // is a run whose numbers and whose labels are the same run's; one that does
  // not is a state in which there is no frame either.
  return publisher_ == nullptr ? nullptr : &publisher_->invariants();
}

const RunScene *RunController::run_scene() const
{
  const auto *inv = invariants();
  return inv == nullptr || discard_pending_ ? nullptr : &inv->scene;
}

bool RunController::can_export() const
{
  return !busy() && setup_ != nullptr && result_.has_value();
}

CsvExport RunController::export_results(const std::filesystem::path &directory)
{
  CsvExport out;
  out.directory = directory;

  // REFUSED, NOT QUEUED, and the refusal is the whole safety property
  // (G5c-D6): the writers read the master tallies with no lock and a worker is
  // folding into them under one. A message rather than an exception, which is
  // the shape a second `start()` already has. The two arms below are
  // `can_export()` taken apart so that each can say WHICH of them turned the
  // press down; the button greys on the whole of it.
  if(busy())
  {
    out.message = "a run is in flight - stop it and let it finish before "
                  "exporting, or the export would read tallies a worker is "
                  "still folding into.";
    return out;
  }
  if(setup_ == nullptr || !result_.has_value())
  {
    // A RUN THAT THREW LANDS HERE TOO, and deliberately: its master tallies
    // hold however many chunks had merged and it has no result, so what an
    // export would write is a FRAGMENT in files whose whole purpose is a
    // finished run's numbers (G5c-D1).
    out.message = "there is no finished run to export - press Run first.";
    return out;
  }
  return export_results_csv(directory, *setup_, *result_, request_);
}

void RunController::request_stop()
{
  // AND STOP MEANS STOP, WHICH INCLUDES AN APPLY THAT HAS NOT STARTED YET. Once
  // `request_apply` has cancelled the run, the only thing left of it is
  // `pending_` - so a Stop pressed while the app says "Restarting" would
  // otherwise raise a cancel flag that is already up and then watch the edited
  // run start anyway, which is the "a control that quietly does nothing" shape
  // this project turns down everywhere else. Cleared unconditionally, before
  // the state test: an Apply outstanding over a run that has already ended is
  // still an Apply this press is cancelling.
  pending_.reset();
  if(state_ != RunState::running && state_ != RunState::cancelling)
    return;
  async_.request_cancel();
  state_ = RunState::cancelling;
}

void RunController::request_apply(sim::Scenario scenario)
{
  // NOTHING TO STOP IS SIMPLY A START. `compiling` is a transient inside
  // start() that nothing on this thread can observe, so `busy()` here is a run
  // that is actually going.
  if(!busy())
  {
    start(std::move(scenario));
    return;
  }
  // THE SCENARIO IS TAKEN NOW AND THE RUN IS STARTED LATER, which is what makes
  // this Apply rather than "restart with whatever the model says when the run
  // happens to end": a user who edits again while the old run winds down has
  // made a further edit, not changed the one they applied.
  //
  // THE CANCEL GOES FIRST, because `request_stop()` is also how a Stop cancels
  // an outstanding Apply - so recording the scenario after it is what keeps
  // this press from cancelling itself.
  request_stop();
  pending_ = std::move(scenario);
}

void RunController::discard_run()
{
  working_preview_ = false;
  if(busy())
  {
    // CANCEL NOW, DROP LATER (G5e-D8). The worker writes through the setup, so
    // nothing can go until it has been collected - which `poll()` does, in the
    // frame the run ends in.
    //
    // `request_stop()` CLEARS AN OUTSTANDING APPLY, which is exactly right
    // here: a New or an Open discards the run, and restarting the applied
    // scenario afterwards would be the very thing being discarded starting up
    // again.
    request_stop();
    discard_pending_ = true;
    return;
  }
  drop_run();
}

void RunController::drop_run()
{
  result_.reset();
  frame_.reset();
  publisher_.reset();
  setup_.reset();
  spent_ = false;
  progress_ = sim::RunProgress{};
  // THE MESSAGE GOES TOO, because every message this object carries is about
  // the last run or the press that failed to become one - and both belonged to
  // the scenario that has just been replaced.
  message_.clear();
  state_ = RunState::idle;
  // AND SO DOES THE PLANE THE USER PICKED. "An explicit choice is never
  // overridden" (G5d-D8) is a rule about ONE scenario being recompiled, and
  // this function exists precisely because the scenario has been REPLACED: a
  // plane is an index into a mesh, and the new file's mesh is a different one.
  // Carried across, plane 12 of a mesh with 4 planes is a slice the Results
  // panel draws nothing of and one `write_mesh_slice_csv` answers with a header
  // and no rows - which is the same silence G5d's third review pass closed for
  // an axis change, reached from the other side. Spending the choice here is
  // what puts the next `start()` back on the middle plane.
  //
  // THE AXIS STAYS, and that is the same distinction `request_mesh_axis` makes:
  // an axis is a way up rather than a plane, it is legal for every mesh, and
  // the middle plane resolved at the next start() is the middle plane OF IT.
  request_.mesh_index = 0;
  mesh_index_chosen_ = false;
  // AND THE VOXEL WITH IT, for the same reason and one level down: a voxel is
  // an index into a PLANE of a mesh, and the replacing scenario's mesh is a
  // different one. The DISPLAY BUDGET stays - it is a property of the window
  // the user is looking through rather than of the scenario they are looking
  // at, and a cap re-typed on every Open would be a control that forgets.
  request_.voxel = MeshVoxelSelection{};
  refresh_pending_ = false;
}

void RunController::set_mesh_axis(sim::MeshAxis axis)
{
  // THE RULE, AND IT IS ABOUT THE AXIS RATHER THAN ABOUT WHICH CALL CARRIED IT
  // (found reviewing G6c, and made one definition in the pass after): `row` and
  // `col` index (y, z) on x and (x, y) on z, so a selection that survived an
  // axis change is a voxel belonging to neither plane - the one combination
  // C-D1 exists to make unreachable.
  //
  // A CHANGE SPENDS IT; A RESTATEMENT DOES NOT. `request_mesh_axis` used to
  // spend the voxel on every call, which is a different rule from the one both
  // headers state and from the one `request_mesh_slice` applies - and it costs
  // a caller that names the axis it already has, alongside a pick, the pick.
  //
  // THE PLANE MOVING ALONG ONE AXIS DOES NOT SPEND IT EITHER, and that is the
  // whole distinction: every plane of one stack indexes the same two grid axes,
  // so a crosshair holds still while the user steps through them. It is
  // `drop_run`'s rule one level down - an index is only an index OF something,
  // and what this one is an index of is the AXIS rather than the plane.
  if(axis == request_.mesh_axis)
    return;
  request_.voxel = MeshVoxelSelection{};
  request_.mesh_axis = axis;
}

void RunController::request_mesh_slice(sim::MeshAxis axis, std::size_t index)
{
  // THE AXIS FIRST, through the one definition: this call carries an axis as
  // well as a plane, so the rule has to reach it or it holds only while every
  // caller in front of it happens to pass the axis it already had.
  set_mesh_axis(axis);
  request_.mesh_index = index;
  mesh_index_chosen_ = true;
  publish_request();
}

void RunController::request_mesh_axis(sim::MeshAxis axis)
{
  // NO `mesh_index_chosen_` HERE, and that is the whole of it: an axis is not a
  // plane. What the user has CHOSEN is carried across unchanged; what they have
  // not chosen is re-resolved for the axis they are now looking at.
  //
  // AND THE SELECTED VOXEL GOES WITH THE PLANE IT WAS PICKED IN, through the
  // ONE definition `request_mesh_slice` also calls: turning the mesh a
  // different way up changes what `row` and `col` MEAN - on x they index
  // (y, z) and on z they index (x, y) - so a selection carried across is a
  // voxel the user never pointed at, in a plane they were not looking at.
  // Spent for the same reason `drop_run` spends the plane: an index is only an
  // index OF something. Restating the axis the request already carries spends
  // nothing, which is the half `set_mesh_axis` exists to get right.
  set_mesh_axis(axis);

  // AND IT IS RESOLVED THE MOMENT THE AXIS MOVES, not only at the next start().
  // The plane count exists from the first compiled run onwards, so a default
  // left standing after one is an index that means something else on the new
  // axis: on a 4x8x16 mesh the z default is 8, and 8 is past the end of x. The
  // run that has ended publishes no further callback, so nothing would have
  // corrected it - the label, and the EXPORT that follows the request, would
  // have carried a plane the mesh does not have, and `write_mesh_slice_csv`
  // answers one of those with a header and no rows.
  if(const RunInvariants *compiled = invariants(); compiled != nullptr)
    resolve_default_mesh_index(*compiled);

  publish_request();
}

void RunController::resolve_default_mesh_index(const RunInvariants &invariants)
{
  // ONE DEFINITION OF "THE DEFAULT PLANE", read by start() and by an axis
  // change alike: the two places that know a plane count are the two places
  // this can be answered, and a second spelling of `planes / 2` in either of
  // them is the drift G3c-D11 exists to prevent.
  //
  // A CHOICE IS NEVER OVERRIDDEN (G5d-D8), which is what the flag is for, and a
  // scenario with no mesh has no plane to resolve.
  if(mesh_index_chosen_ || !invariants.has_mesh)
    return;
  request_.mesh_index = mesh_planes(invariants, request_.mesh_axis) / 2;
}

void RunController::request_track_budget(std::size_t max_tracks)
{
  request_.max_tracks = max_tracks;
  publish_request();
}

void RunController::request_display_budget(std::size_t max_display_voxels)
{
  request_.max_display_voxels = max_display_voxels;
  publish_request();
}

void RunController::select_mesh_voxel(std::size_t row, std::size_t col)
{
  // NOT RANGE-CHECKED HERE, and deliberately: the plane it is an index into
  // belongs to a mesh this object may not have compiled yet, and a selection
  // made before a Run is one the run that follows answers. A voxel the plane
  // does not contain comes back as an UNSELECTED payload (C-D2), which is the
  // same shape an out-of-range plane already has.
  request_.voxel = MeshVoxelSelection{true, row, col};
  publish_request();
}

void RunController::clear_mesh_voxel()
{
  request_.voxel = MeshVoxelSelection{};
  publish_request();
}

void RunController::publish_request()
{
  // THE WHOLE REQUEST, AS ONE VALUE (C-D1). A caller that pushed one field
  // would put the publisher back where the three atomics left it: able to read
  // a combination the UI never asked for.
  if(publisher_ != nullptr)
    publisher_->set_request(request_);
  // AND THE REFRESH IS OWED FROM THE PRESS, not from the moment it becomes
  // serviceable. A request made while a run is live is answered by the
  // publisher AND leaves the flag standing, which is what gets a run whose
  // selection moved exactly one refresh when it ends.
  refresh_pending_ = true;
}

} // namespace nse::app
