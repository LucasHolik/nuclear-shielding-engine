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

#include "run_snapshot.hpp"
#include "snapshot_publisher.hpp"

#include "nse/data/data_set.hpp"
#include "nse/sim/async_run.hpp"
#include "nse/sim/run_options.hpp"
#include "nse/sim/run_setup.hpp"
#include "nse/sim/scenario.hpp"
#include "nse/sim/simulation.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace nse::app
{

// Where a run is. The three that are not obvious:
//   * `compiling` is a transient the state machine passes through inside
//     start() - it is what answers "what does a second Run mean" (G5-D5), and
//     a panel sees it only if it looks from another thread, which nothing does;
//   * `cancelling` is Stop pressed and the run not yet over - a real interval,
//     bounded by the chunk in flight, and the reason a panel says "stopping"
//     rather than "stopped";
//   * `failed` is any of G5-D4's failures, with `message()` saying which.
enum class RunState
{
  idle,
  compiling,
  running,
  cancelling,
  finished,
  failed
};

// The state's name, for a panel to draw and for the headless exit line to
// print (A6). Here rather than in a panel because a panel may format and may
// not derive (G5-D2), and because the smoke run has no panels at all.
const char *run_state_name(RunState state);

// The four numbers the Run panel edits, and TWO OF THEM ARE NOT RunOptions.
// `histories` and `seed` are Scenario fields and reach a run only through
// compile(); `threads` and `chunk` are RunOptions and change nothing that is
// compiled. So the seed box costs a recompile and the thread box does not,
// which is a fact about the engine rather than a choice this class makes.
//
// THE DEFAULTS ARE THE ENGINE'S, READ RATHER THAN TRANSCRIBED. `chunk` selects
// the summation order and 1024 is a compatibility constant (run_options.hpp),
// so an app defaulting elsewhere would disagree with `nse_cli` at exactly the
// settings G5c's byte-identity case compares - and a literal here would be a
// second copy of the number that says so.
struct RunParameters
{
  std::uint64_t histories = 0;
  std::uint64_t seed = 0;
  unsigned threads = sim::RunOptions{}.threads;
  std::uint64_t chunk = sim::RunOptions{}.chunk;
};

// The run parameters a scenario opens with: its own history count and seed,
// and the engine's reduction defaults.
RunParameters run_parameters(const sim::Scenario &scenario);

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
  RunController(std::shared_ptr<const data::DataSet> data,
                sim::Scenario scenario);
  ~RunController();

  RunController(const RunController &) = delete;
  RunController &operator=(const RunController &) = delete;

  // --- the three the frame loop calls; none of them throws ------------------

  // Collect a run that has ended, and take the newest published snapshot.
  // Called at frame start, before anything draws.
  void poll();

  // Compile if needed and start a run. False when it did not start, with
  // `message()` saying why and `state()` either `failed` (the run could not be
  // built) or unchanged (a run is already in flight, which is a refusal rather
  // than a failure).
  bool start();

  // Raise the cancel flag. Returns in the frame it is called in; the run ends
  // on the next chunk boundary and `poll()` collects it then.
  void request_stop();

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

  const sim::Scenario &scenario() const { return scenario_; }

  // The last progress the run published, or a zeroed one carrying the history
  // count a start() asked for.
  const sim::RunProgress &progress() const { return progress_; }
  RunRates rates() const { return run_rates(progress_); }

  // The frame the UI owns right now, or null before the first callback of the
  // first run. It is the UI thread's for as long as it holds it (G5-D3's
  // exchange), so a panel may keep the pointer for the frame and no longer.
  const RunSnapshot *frame() const { return frame_.get(); }

  // The compiled run, or null before the first Run and after a compile that
  // failed. This is the app's ONE compiled run (G5-D5): the Geometry panel
  // reads its cell, surface and material counts off it, and says there is none
  // when there is not.
  const sim::RunSetup *setup() const { return setup_.get(); }

  // The finished run's own numbers - the energy audit among them, which no
  // observer is ever handed (it is the driver's, not a tally's). Empty until a
  // run completes, and cleared by the next start().
  const std::optional<sim::RunResult> &result() const { return result_; }

  // --- what the UI asks the next callback for -------------------------------
  //
  // Held here rather than only on the publisher, because the publisher lives
  // for one run and a control does not: a slice chosen before Run is honoured
  // by the run that follows it.
  void request_mesh_slice(sim::MeshAxis axis, std::size_t index);
  void request_track_budget(std::size_t max_tracks);
  const SnapshotRequest &request() const { return request_; }

private:
  // Collect a finished worker: wait(), and turn its result or its exception
  // into a state and a message. Never throws.
  void collect();

  std::shared_ptr<const data::DataSet> data_;
  sim::Scenario scenario_;
  RunParameters parameters_;
  SnapshotRequest request_;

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

  // DECLARATION ORDER IS DESTRUCTION ORDER, REVERSED, AND THAT IS THE POINT.
  // The worker writes through the setup and calls into the publisher, so the
  // AsyncRun must be destroyed - cancelled and joined - before either of them
  // goes away. Declaring it last is what makes that a property of the class
  // rather than a rule in a comment somewhere else.
  std::unique_ptr<sim::RunSetup> setup_;
  std::unique_ptr<SnapshotPublisher> publisher_;
  sim::AsyncRun async_;
};

} // namespace nse::app
