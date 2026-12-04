#pragma once

// RunController (Phase 9 G5-D4, G5-D5): the Run button with the button taken
// off.
//
// It owns everything a run needs and nothing a window does: the compiled
// RunSetup, the AsyncRun that drives it, the SnapshotPublisher that reads it,
// and the state machine a panel draws. No ImGui, no widgets, no frame - which
// is what makes the whole of this file testable with no display, and is the
// point of G5-D1's GUI-free core.
//
// THE FRAME LOOP CALLS THREE THINGS AND NONE OF THEM THROWS (G5-D4, which
// discharges G1-O4). `poll()` at frame start, `start()` from the Run button,
// `request_stop()` from Stop. Every engine call the app makes inside its loop
// is made from in here - compile(), AsyncRun::start(), wait() - and every one
// of them is fenced: a failure becomes a named state and a message a panel can
// draw. main()'s try/catch stays as a BACKSTOP; a fix that ends up relying on
// it is a fix in the wrong place.
//
// ONE SETUP, ONE RUN, AND A SECOND PRESS COMPILES AGAIN (G5-D5). A TallySet
// accumulates and is never cleared, so a second run over the same setup
// replays the identical histories: the means hold still and the relative error
// falls by 1/sqrt(passes) on no new information, while a recording run appends
// the same tracks a second time. `tally_set.hpp`, `run_setup.hpp` and two
// entries in docs/edge_cases.txt have all three named a GUI Run button as the
// consumer that would meet that; this is the object that answers it. A setup is
// SPENT the moment a run can have folded into it, and Run over a spent setup
// compiles a fresh one - which is what the `compiling` state is for. THE OLD
// SETUP IS RELEASED BEFORE THE NEW ONE IS BUILT, so the peak is one compiled
// run and not two, and a compile that then fails leaves the app exactly where a
// missing library already leaves it: no setup, a message, and the window still
// up.
//
// THE POINTER NEVER MOVES UNDER A LIVE RUN. `AsyncRun` holds `RunSetup &` and
// the worker writes through it, and every bound Material in that setup is a
// VIEW into the DataSet (the Phase 2 lifetime rule, spelled out at the top of
// storage_cask.hpp). So the DataSet is held here as a shared handle - an
// invariant of the type rather than the order two locals were declared in - and
// the setup is replaced only from the idle side. The member ORDER below is
// load-bearing for the same reason: the AsyncRun is declared last, so it is
// destroyed first and its destructor cancels and joins before the publisher and
// the setup it writes through go away.
//
// STOP DOES NOT WAIT, WHICH IS WHY `cancelling` IS A STATE. A cancel is polled
// before each chunk claim (G2-D8), so a run ends on a chunk boundary - on the
// committed cask that is tens of seconds at the default chunk. A Stop that
// called wait() in the frame it was pressed in would freeze the window for
// exactly that long and be indistinguishable from the hang the smoke run exists
// to catch. So Stop raises the flag and nothing else; `poll()` collects the run
// once `AsyncRun::running()` goes false, which is what that class's own
// contract asks for.
//
// SINCE G5d IT HOLDS NO SCENARIO OF ITS OWN (G5d-D1). The edit model owns THE
// scenario and `start()` takes a copy of it, which is the shape start() already
// had for `histories` and `seed` (G5d-D2 retires those two from
// `RunParameters`, where they were a second spelling of two scenario fields).
// What that buys is the whole of G5-D5's dangerous case: an edit lands in the
// model and cannot reach a compiled RunSetup, so there is no state in which a
// live worker holds a setup something else replaced.
//
// AND SINCE G6c `poll()` ALSO REFRESHES A FINISHED RUN'S PICTURE (G6c-C-D2).
// Every display request - the plane, the display budget, the selected voxel,
// the track budget - used to be answered only on an observer CALLBACK, and a
// finished run makes no further callbacks: a control moved after a run ended
// changed the label and the export and left the picture where it was. This is
// the object that answers it, because it is the one that holds everything such
// a read needs (the compiled setup, the invariants, the retained progress and
// the recorder) and the one that knows the worker is joined. That last part is
// the whole safety argument and it is not a new one: `export_results` has read
// the same master tallies from the UI thread since G5c-D6, under the same
// single precondition - not `busy()`. This applies that established rule to a
// COPY instead of a file, adds no engine surface, and reads: it starts nothing,
// re-runs nothing, folds nothing, and the run's own numbers do not move.
//
// AND APPLY IS A REQUEST, NOT A BLOCKING SEQUENCE, for Stop's reason exactly.
// G5-D5 spells Apply-while-running as confirm -> cancel -> wait -> replace ->
// restart; every step of that order is kept here and only the WAITING is spread
// over frames, because a wait() inside the frame it was pressed in freezes the
// window for a chunk. `request_apply()` cancels and remembers the scenario;
// `poll()` collects the finished run and starts the new one in the frame the
// old one ends in. Nothing is replaced under a live worker at any point in that
// - which is the property the sequence was written for.

#include "budget.hpp"
#include "results_export.hpp"
#include "run_snapshot.hpp"
#include "run_state.hpp"
#include "snapshot_publisher.hpp"

#include "nse/data/data_set.hpp"
#include "nse/sim/async_run.hpp"
#include "nse/sim/run_options.hpp"
#include "nse/sim/run_setup.hpp"
#include "nse/sim/scenario.hpp"
#include "nse/sim/simulation.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>

namespace nse::app
{

// `RunState` and `run_state_name` live in `run_state.hpp`, included above and
// re-exported here so every existing reader of this header is unaffected. They
// moved at G6e because two view models needed the enum and nothing else in this
// file; see that header for the reason.

// The two numbers the Run panel edits that are NOT the scenario's (G5d-D2).
// `threads` and `chunk` are `RunOptions`: they belong to no scenario, change
// nothing that is compiled and are written to no file. `histories` and `seed`
// used to sit here too, copied out of the scenario at construction with nothing
// re-reading them - which was right while nothing could edit a scenario, and is
// two numbers with one meaning the moment a panel can. They are the model's
// fields now, and the Run panel's two boxes write them there.
//
// The defaults are D-004's: `threads = 0` uses all available cores in the GUI
// (while `sim::RunOptions{}.threads == 1` and `nse_cli` stay unchanged), and
// `chunk` keeps the engine's compatibility constant (1024) so summation order
// matches `nse_cli`.
struct RunParameters
{
  unsigned threads = 0;
  std::uint64_t chunk = sim::RunOptions{}.chunk;
};

// Empty when this is a run that can be started; otherwise the reason, in the
// user's terms, for `start()` to fail with. Takes the SCENARIO as well since
// G5d-D2, because one of the two numbers it refuses lives there now.
//
// WHY THERE IS ANYTHING TO REFUSE. The Run panel's boxes are ImGui's U64 boxes,
// and ImGui parses one with `sscanf("%llu")` - which is `strtoull`'s reading of
// a leading minus, so a typed "-1" arrives as 18446744073709551615. That is the
// wrap `--autorun`'s own reader refuses in as many words (main.cpp: "never
// guess, hard-error instead"), and the two numbers it lands on are not equally
// harmless:
//   * `histories` that large is a run nothing ever finishes;
//   * `chunk` that large is ONE chunk (`chunk_count` in simulation.cpp), and a
//     cancel is polled before each chunk CLAIM (G2-D8) - so Stop becomes a
//     no-op and closing the window blocks in AsyncRun's join for the rest of
//     the run. A hang, from one keystroke.
//
// THE BOUND IS THE SIGN BIT, WHICH IS NOT A MAGIC NUMBER: it is exactly the set
// a signed box would have read as negative, and a run of 9.2e18 histories is
// not a number this takes away from anybody. REFUSED rather than clamped,
// because a value silently replaced is the accepted-and-ignored shape this
// project turns down everywhere else in its input handling.
//
// IT STAYS AFTER G5d-D3 MADE EVERY BOX A CHECKED TEXT BOX, and that is the
// point of it: this is the fence at `start()`, and a fence that holds only
// because every caller in front of it is well behaved is not a fence.
// `--autorun` reaches `histories` through no box at all, and its own reader
// refuses ERANGE rather than the sign bit.
//
// TWO THINGS ARE DELIBERATELY NOT REFUSED HERE. `seed` is an arbitrary bit
// pattern, so there is no such thing as a seed out of range and a wrapped one
// is simply a different run. And `chunk == 0` is the ENGINE's own refusal
// (G2-D6, raised inside the worker) - meeting it here would replace the
// engine's sentence with ours and take away the one door a run that throws
// mid-flight is injected through.
std::string refuse_parameters(const RunParameters &parameters,
                              const sim::Scenario &scenario);

// What a progress line says beyond the raw counters. Every field is derived
// here and none of it in a panel (G5-D2), including the two degenerate inputs
// a live run really does present: nothing merged yet, and a run whose clock has
// not moved.
struct RunRates
{
  // 0..1, clamped. A run of NO histories reads 1.0: it is complete the moment
  // it starts, and a bar sitting at zero would say the opposite.
  double fraction = 0.0;
  // False until something has merged AND the clock has moved - a rate over
  // zero histories or zero seconds is not a slow run, it is no measurement.
  bool rate_available = false;
  double histories_per_second = 0.0;
  // False when there is no rate, when the run is already done, and when a
  // cancel has landed: claiming has stopped, so the histories still outstanding
  // are never going to run and a time to their completion is a number nothing
  // produced.
  bool eta_available = false;
  double eta_seconds = 0.0;
};

// NOT A TIME BASE (G2-O7): this reads `progress.seconds`, which is the run's
// own wall clock, and never counts callbacks or treats two of them as an
// interval.
RunRates run_rates(const sim::RunProgress &progress);

// Live intra-chunk rate and ETA computed from `histories_simulated` and the
// live wall clock so UI progress updates smoothly before chunk 0 merges.
RunRates run_rates(const sim::LiveProgress &live, double elapsed_seconds,
                   bool cancelled);

// Unified UI readout of a run's live state, wall clock, intra-chunk vs merged
// progress counts, derived rates, and staleness against the working scenario.
struct LiveRunView
{
  RunState state = RunState::idle;
  bool apply_pending = false;
  double live_elapsed_seconds = 0.0;
  sim::LiveProgress counts;
  RunRates simulated_rates;
  RunRates merged_rates;
  bool stale = false;
};

// Seconds as a panel shows them: "0.4 s", "12 s", "3m 07s", "2h 05m". Here
// rather than in the panel for G5-D2's reason - it is divmod arithmetic, which
// is the half of "format" that can be wrong.
std::string format_duration(double seconds);

class RunController
{
public:
  // `data` is SHARED, not referenced: every bound Material in a compiled setup
  // views its libraries, so the data outliving the setup is an invariant of
  // this type. It may be a DataSet that failed to load - that is the app's
  // non-fatal contract (G1-D2), and it surfaces here as a compile that fails
  // with the reason, not as a constructor that throws.
  //
  // NO SCENARIO SINCE G5d (G5d-D1): the edit model owns it and `start()` takes
  // a copy.
  explicit RunController(std::shared_ptr<const data::DataSet> data);
  ~RunController();

  RunController(const RunController &) = delete;
  RunController &operator=(const RunController &) = delete;

  // Update the DataSet handle when idle (for example when startup
  // AsyncDataLoader finishes). Ignored while busy().
  void set_data(std::shared_ptr<const data::DataSet> data);

  // --- the three the frame loop calls; none of them throws ------------------

  // Collect a run that has ended, and take the newest published snapshot.
  // Called at frame start, before anything draws.
  void poll();

  // Compile if needed and start a run over `scenario` - the edit model's, BY
  // VALUE, which is what makes an edit unable to reach a run already going
  // (G5d-D1). False when it did not start, with `message()` saying why and
  // `state()` either `failed` (the run could not be built) or unchanged (a run
  // is already in flight, which is a refusal rather than a failure).
  //
  // A SCENARIO THAT DIFFERS FROM THE COMPILED ONE IS RECOMPILED, on the same
  // footing as a SPENT setup: `RunSetup` carries the scenario it was built
  // from, so the question is asked of the compiled run rather than of a copy
  // kept beside it.
  bool start(sim::Scenario scenario);

  // Raise the cancel flag. Returns in the frame it is called in; the run ends
  // on the next chunk boundary and `poll()` collects it then.
  //
  // AND IT CANCELS AN OUTSTANDING APPLY, because after `request_apply()` has
  // raised the flag the restart is the only part of that press still to happen:
  // a Stop that left it standing would be a button whose press is followed by
  // the run starting again.
  void request_stop();

  // Apply while running (G5-D5, G5d-D1): cancel the run in flight and start
  // `scenario` as soon as it has been collected - which `poll()` does, in the
  // frame the old run ends in. The CONFIRM is the panel's; everything after it
  // is here.
  //
  // WITH NO RUN IN FLIGHT IT IS SIMPLY A START, because that is what Apply
  // means when there is nothing to stop.
  void request_apply(sim::Scenario scenario);

  // Is a cancelled run being waited out on an Apply's behalf? A panel draws
  // this as "restarting" rather than as "stopping".
  bool apply_pending() const { return pending_.has_value(); }

  // --- the scenario replaced with no run asked for (G5e-D8) -----------------

  // Throw the last run away: the result, the frame, the publisher, the compiled
  // setup and the PLANE the user picked of it. The file model calls it on every
  // New and every Open.
  //
  // WHY A RESULT DOES NOT OUTLIVE ITS SCENARIO. The controller holds
  // `result_`, `frame_`, `invariants()` and a compiled `setup_` until the next
  // `start()`, so after an Open the Results panel would draw one file's
  // numbers under another file's name - and `Export CSV`, which greys on
  // `can_export()` and which a finished run passes, would WRITE them into a
  // directory the user believes holds the scenario they are looking at.
  //
  // WITH A RUN IN FLIGHT IT IS A REQUEST, and that is the SECOND kind this
  // object carries: `pending_` means "start this when the current run ends",
  // and this means "collect the current run and start nothing" - G5-D5's
  // sequence (cancel, wait, replace) with the restart taken off, because
  // opening a file is not asking for a run. The waiting is spread over frames
  // for Stop's reason exactly: the worker writes through the setup, so nothing
  // can be dropped until it has been collected, and a `wait()` in the frame a
  // menu item was clicked in freezes the window for a chunk.
  //
  // THE REJECTED ALTERNATIVE was to grey New and Open on `busy()` - the
  // export's own refusal, no new state at all - and the door it leaves is Stop
  // plus a wait of up to a chunk before the file surface comes back, which on
  // the committed cask is tens of seconds of a disabled button with no
  // explanation attached to it.
  void discard_run();

  // Is a cancelled run being waited out on a discard's behalf? True from the
  // press until `poll()` collects the run.
  bool discard_pending() const { return discard_pending_; }

  // --- the memory police (G5-D6, G5d-D6; discharges G3-O4) ------------------

  // The ceiling a run is refused above. Held here because `start()` is the
  // fence - the panel greys the button on the same function, so the affordance
  // and the refusal cannot come apart, which is `can_export()`'s argument one
  // seam over. Set from the environment by main(); the default is 4 GiB, and a
  // case can set whatever it needs.
  const MemoryBudget &budget() const { return budget_; }
  void set_budget(MemoryBudget budget) { budget_ = std::move(budget); }

  // Empty when `scenario` would fit at the current parameters; otherwise the
  // refusal `start()` would fail with, naming the figure, the copies and the
  // thread count.
  std::string refuse_footprint(const sim::Scenario &scenario) const;

  // --- what a panel reads ---------------------------------------------------

  RunState state() const { return state_; }
  // A run is in flight or being built. A panel greys Run on this and enables
  // Stop on it.
  bool busy() const;
  // Why the last thing failed, or the empty string. Cleared by a start().
  const std::string &message() const { return message_; }

  // Editable while idle; ignored while busy (start() reads them once).
  RunParameters &parameters() { return parameters_; }
  const RunParameters &parameters() const { return parameters_; }

  // The reduction options a run would be given, as `start()` builds them: the
  // two parameters above, and nothing else. A panel and the memory police ask
  // the same question through it rather than assembling one each.
  sim::RunOptions options() const;

  // The last progress the run published, or a zeroed one carrying the history
  // count a start() asked for.
  const sim::RunProgress &progress() const { return progress_; }
  RunRates rates() const { return run_rates(progress_); }

  // True when a run is compiled/active or finished and `working` differs from
  // that run's scenario. False when idle or after a failed/discarded compile.
  bool results_stale(const sim::Scenario &working) const;

  // Live snapshot of run state, ticking elapsed clock, intra-chunk vs merged
  // counts, and both simulated/merged rates. The overload taking `working`
  // populates `stale` via results_stale(working).
  LiveRunView live_view() const;
  LiveRunView live_view(const sim::Scenario &working) const;

  // The frame the UI owns right now, or null before the first callback of the
  // first run. It is the UI thread's for as long as it holds it (G5-D3's
  // exchange), so a panel may keep the pointer for the frame and no longer.
  const RunSnapshot *frame() const { return frame_.get(); }

  // WHAT THE FRAME'S NUMBERS MEAN (Phase 9 G5c-D4): the labels, the energy
  // edges, the dose-table names, the cell volumes and the mesh's geometry.
  // Null before the first Run, and after a compile that failed.
  //
  // IT IS SAFE AS A PAIR WITH frame() BY CONSTRUCTION RATHER THAN BY CARE.
  // Both come off the run in flight and both are reset TOGETHER: start()
  // clears the frame and drops the publisher before it compiles anything, and
  // a compile that throws drops the publisher again on the way out. So there
  // is no state in which a panel holds one run's numbers and another run's
  // labels - and because "by construction" is what the previous two parts each
  // said about something a review then found a hole in, a case asserts the
  // pairing directly rather than reading this paragraph.
  //
  // A PANEL READS IT, WHICH setup() ABOVE IS NOT FOR. This is the narrow
  // read side of the interface: names, edges and volumes as plain data, with
  // no engine type behind them.
  const RunInvariants *invariants() const;

  // Hidden immediately on New/Open, even while the old worker winds down.
  const RunScene *run_scene() const;
  bool working_preview() const { return working_preview_; }
  void show_working_preview(bool show) { working_preview_ = show; }
  SceneSelection scene_selection(const SceneGeometry &preview) const
  {
    return select_scene(run_scene(), preview, working_preview_);
  }

  // The compiled run, or null before the first Run and after a compile that
  // failed. This is the app's ONE compiled run (G5-D5).
  //
  // Tests compare the copied scene and result values with the engine through
  // this handle. Panels use run_scene(), invariants() and frame() instead.
  const sim::RunSetup *setup() const { return setup_.get(); }

  // The finished run's own numbers - the energy audit among them, which no
  // observer is ever handed (it is the driver's, not a tally's). Empty until a
  // run completes, and cleared by the next start().
  const std::optional<sim::RunResult> &result() const { return result_; }

  // --- the export, which is an IDLE-SIDE operation (G5c-D6) -----------------

  // Write the finished run's results as the same CSV files `nse_cli run --csv`
  // writes, into `directory`. The slice is the UI's current request (G5c-D7),
  // which is the plane the user is looking at.
  //
  // IT REFUSES WHILE A RUN IS IN FLIGHT, and that is not a policy about tidy
  // state. The engine's writers read the MASTER tallies with no lock, and a
  // worker folds into those same objects under the merge lock, which a
  // UI-thread writer does not hold - so this refusal is the only thing between
  // a button press and a torn read of a tally mid-fold. It refuses with a
  // MESSAGE rather than an exception, exactly as a second `start()` does, and
  // the Export button is greyed on the same `busy()` query.
  //
  // IT ALSO REFUSES WHEN THERE IS NOTHING TO EXPORT: before the first run, and
  // after a run that threw. A run that threw leaves the master tallies holding
  // however many chunks had merged and no RunResult at all (the controller
  // clears it), so exporting then would write a FRAGMENT into files whose
  // whole purpose is to be a finished run's numbers.
  CsvExport export_results(const std::filesystem::path &directory);

  // Would an export be taken? A NAMED QUERY rather than a predicate a panel
  // assembles, and that is the point: the Export button greys on this and
  // `export_results` refuses on the same function, so the affordance and the
  // refusal cannot come apart. (A panel re-spelling half the refusal's
  // condition is the two-lists defect this stage spent a commit removing one
  // seam over.)
  bool can_export() const;

  // --- what the UI asks the next callback for -------------------------------
  //
  // Held here rather than only on the publisher, because the publisher lives
  // for one run and a control does not: a slice chosen before Run is honoured
  // by the run that follows it.
  //
  // AND THE DEFAULT IS RESOLVED WHERE THE PLANE COUNT IS KNOWN, WHICH IS NOT
  // THE STRUCT (G5d-D8). `SnapshotRequest::mesh_index = 0` is a request made
  // before there is a mesh to index; the middle plane is a function of a grid
  // nothing has yet, so `start()` fills it in from the invariants it has just
  // read off the compiled run - and only when the user has not chosen.
  // AN EXPLICIT CHOICE, and that is what it records as well as what it sets
  // (G5d-D8): until a user picks a plane, `start()` resolves the DEFAULT to the
  // middle one - the plane `nse_cli --csv` writes with no `--mesh-slice` - so
  // two exports of one run at each side's default differ in `seconds` and in
  // nothing else. After a choice, a recompile never overrides it.
  //
  // AND IT SPENDS THE SELECTED VOXEL WHEN THE AXIS MOVES, exactly as
  // `request_mesh_axis` does (found reviewing G6c). The rule belongs to the
  // AXIS, not to the call that carried it: a voxel is an index into a plane,
  // and `row`/`col` index different grid axes on each one. Moving the PLANE
  // along an axis keeps it, which is what lets a crosshair hold still while a
  // user steps through the stack. Both doors call `set_mesh_axis` below rather
  // than spelling the rule twice.
  void request_mesh_slice(sim::MeshAxis axis, std::size_t index);
  // Turn the mesh a different way up WITHOUT claiming a plane (found in the
  // second review pass). Picking an AXIS is not picking a plane: the panel's
  // two controls used to go through `request_mesh_slice` alike, so choosing x
  // recorded a choice the user had not made and froze the slice at whatever
  // index the z default had left behind - plane 0 before any run, and an index
  // past the end of a mesh that is not a cube.
  //
  // AND THE DEFAULT IS RE-RESOLVED HERE AS WELL AS AT `start()` (found in the
  // third review pass). Resolving it only at the next start() left the same
  // wrong index standing for the whole of a run and after it: a finished
  // 4x8x16 run sits at the z default of 8, and choosing x makes that a plane x
  // does not have. No further callback arrives once a run has ended, so nothing
  // corrects it - the label says x:8 and the EXPORT writes x:8, which
  // `write_mesh_slice_csv` answers with a header and no rows. So an axis change
  // resolves the middle plane OF THIS AXIS whenever a compiled run has told us
  // how many there are, and still records no choice.
  void request_mesh_axis(sim::MeshAxis axis);
  void request_track_budget(std::size_t max_tracks);

  // --- the two G6c added, and why they are NAMED calls (C-D1) ---------------
  //
  // How many voxels of the requested plane the picture may show. The default is
  // the full-resolution behaviour every caller had before G6c; a GUI sets a
  // finite cap. It is a DISPLAY number: it reaches the snapshot and nothing
  // else, and in particular it never reaches `export_results`, which writes the
  // engine's own full-resolution CSV (C-D5).
  void request_display_budget(std::size_t max_display_voxels);
  // The one voxel copied exactly, by its ORIGINAL in-plane indices in the
  // requested plane - not by a position in the picture, which moves when the
  // budget does.
  //
  // TWO CALLS AND NOT A SETTABLE FIELD, for the reason the axis and the plane
  // are two calls: a panel cannot assemble a combination out of fields the UI
  // never asked for together, and "selected at (r, c)" and "nothing selected"
  // are two statements rather than one struct a caller half fills in.
  void select_mesh_voxel(std::size_t row, std::size_t col);
  void clear_mesh_voxel();

  const SnapshotRequest &request() const { return request_; }

  // Is a view refresh owed? True from a request made over a run that cannot
  // answer it yet until `poll()` services one. FOR CASES AND FOR A PANEL that
  // wants to say "updating" - it is never a reason to draw nothing.
  bool refresh_pending() const { return refresh_pending_; }

  // How many times a finished run's picture has been re-filled. FOR CASES, not
  // for panels: "at most one refresh per frame, however many controls moved" is
  // a claim about cost, so it is COUNTED rather than argued from the shape of
  // `poll()` - the same reason `SnapshotPublisher::track_copies()` exists.
  std::uint64_t refreshes() const { return refreshes_; }

private:
  // Finalise a finished background compilation inside poll(). Never throws.
  void finish_compile();

  // Build LiveRunView, optionally populating `stale` against `working`.
  LiveRunView build_live_view(const sim::Scenario *working) const;

  // Collect a finished worker: wait(), and turn its result or its exception
  // into a state and a message. Never throws.
  void collect();

  // Drop the last run's result, picture and compiled setup - and the plane the
  // user picked of it, which is an index into a mesh the replacing scenario
  // does not have. Called only when nothing is in flight - by `discard_run()`
  // when there is no run, and by `poll()` in the frame a cancelled one is
  // collected in.
  void drop_run();

  // The default plane, for the axis currently requested, from a compiled run's
  // plane counts - and nothing at all when the user has chosen a plane or the
  // scenario has no mesh. ONE DEFINITION, called from the two places that hold
  // a `RunInvariants`: `start()`, where the count first exists, and
  // `request_mesh_axis`, where the axis it is a count OF changes.
  void resolve_default_mesh_index(const RunInvariants &invariants);

  // "AN AXIS CHANGE SPENDS THE SELECTED VOXEL", AS ONE DEFINITION. Two public
  // calls carry an axis - `request_mesh_axis` and `request_mesh_slice` - and
  // the rule is the same at both, so it is written once here rather than
  // twice there: a rule spelled at each door is a rule free to hold at one of
  // them, which is the drift G3c-D11 exists to prevent and is exactly how this
  // one arrived (`request_mesh_slice` shipped without it).
  //
  // AND IT IS A CHANGE THAT SPENDS IT, NOT A CALL. Re-asserting the axis the
  // request already carries states nothing new, and a caller that pushes its
  // current axis alongside a pick - which the G6e picking seam is exactly the
  // caller to do - would otherwise throw away the voxel it had just been given.
  void set_mesh_axis(sim::MeshAxis axis);

  // Hand the whole standing request to the publisher and note that a view
  // refresh is owed. ONE FUNCTION, called by every request call: the request
  // travels as one value (C-D1), and a caller that pushed one field would be
  // the half-changed read this part removed.
  void publish_request();

  // Is this a run a finished-result read is LEGAL over (C-D2, on G5c-D6's
  // established rule)? Not busy, so the worker is joined; a compiled setup and
  // a publisher, so there are tallies and invariants to read; a RunResult, so
  // the run completed rather than threw.
  bool can_refresh() const;

  // Re-fill the frame the UI owns from the MASTER tallies, for the request as
  // it now stands (C-D2). It READS: it starts nothing, re-runs nothing, folds
  // nothing and touches no engine state, and the run's own numbers do not move
  // - the retained `progress_` goes back in, so every field the request did not
  // name comes back bit-identical to the final callback's.
  void refresh_frame();

  std::shared_ptr<const data::DataSet> data_;
  RunParameters parameters_;
  MemoryBudget budget_;
  SnapshotRequest request_;
  std::uint64_t next_run_id_ = 0;
  bool working_preview_ = false;

  // Has the user picked a PLANE? Until they have, `start()` resolves the middle
  // one; after they have, nothing overrides it. Set by `request_mesh_slice` and
  // deliberately NOT by `request_mesh_axis`, which is the difference between
  // choosing a plane and turning the mesh a different way up.
  //
  // AND SPENT BY `drop_run()`, which is the one thing that DOES override it and
  // the reason it is not simply "never": that function runs when the SCENARIO
  // has been replaced, and a plane chosen of one file's mesh is an index into
  // another file's. See it for the rest.
  bool mesh_index_chosen_ = false;

  // IS A VIEW REFRESH OWED (C-D2)? Set by any request call and cleared when
  // `poll()` takes one - and by `start()` and `drop_run()`, so a selection made
  // against one run can never be serviced against another. During a live run it
  // simply STANDS: the publisher is answering requests callback by callback, so
  // nothing is owed until there are no more callbacks, and a run whose
  // selection moved gets exactly one refresh when it ends. That is also the
  // answer to "the run completed between the request and the callback".
  bool refresh_pending_ = false;
  // How many refreshes have been taken, for the cases that assert "one per
  // poll". Never reset by a run: it counts what this object DID, not what it
  // holds.
  std::uint64_t refreshes_ = 0;
  // The fill's scratch and its read counters, owned here for the same reason
  // the publisher owns one: a refresh must not allocate per voxel either.
  MeshFillWorkspace refresh_work_;

  // The scenario an Apply is waiting for the current run to end to start
  // (G5-D5's sequence, with the wait spread over frames). Empty when no Apply
  // is outstanding.
  std::optional<sim::Scenario> pending_;

  // Is a DISCARD waiting for the current run to end (G5e-D8)? The other kind
  // of pending request, and the difference between the two is the whole of
  // G5e-D8: this one collects the run and starts nothing.
  bool discard_pending_ = false;

  RunState state_ = RunState::idle;
  std::string message_;
  sim::RunProgress progress_;
  std::optional<sim::RunResult> result_;
  std::unique_ptr<RunSnapshot> frame_;

  // Has a run folded into `setup_`, or could it have? Set before the worker is
  // started rather than after it ends, because the safe direction is to
  // recompile a setup that MIGHT have been run rather than to re-run one that
  // was.
  bool spent_ = false;
  // Is there a worker whose result nobody has collected? AsyncRun refuses both
  // wait() with nothing to wait for and start() over an uncollected run, so the
  // caller has to know which of the two it is holding.
  bool in_flight_ = false;

  // Background compilation state (UI thread joins via compile_thread_).
  bool compiling_ = false;
  bool compile_cancel_ = false;
  bool has_compiled_scenario_ = false;
  sim::Scenario compiled_scenario_;
  std::chrono::steady_clock::time_point run_started_at_{};
  std::atomic<bool> compile_done_{false};
  std::unique_ptr<sim::RunSetup> compile_result_;
  std::exception_ptr compile_error_;

  // DECLARATION ORDER IS DESTRUCTION ORDER, REVERSED, AND THAT IS THE POINT.
  // `compile_thread_` reads `data_` and writes `compile_result_` and
  // `compile_error_`; `async_` writes through `setup_` and calls into
  // `publisher_`. Both workers are declared last (and explicitly
  // aborted/joined in ~RunController()) so neither can outlive the objects
  // they touch.
  std::unique_ptr<sim::RunSetup> setup_;
  std::unique_ptr<SnapshotPublisher> publisher_;
  sim::AsyncRun async_;
  std::thread compile_thread_;
};

} // namespace nse::app
