#pragma once

// Simulation (driver; the engine/GUI boundary) — owns the geometry,
// processes, source, config and RNG seed, and runs N histories (plan
// section 2). For each history it seeds a deterministic per-history RNG
// substream, emits the source particle(s), drives the TransportLoop over the
// shared stack, commits ONE score per tally, and (in Debug, roulette off)
// asserts the strict per-history energy balance. It reduces to results with
// error bars + FOM + a largest-score diagnostic.
//
// SINCE G2b IT DOES THAT IN CHUNKS (G2-D3, G2-D4). Histories are cut into
// blocks of `RunOptions::chunk`; each block is transported into a PRIVATE
// clone of the wired tallies and folded into the caller's in ascending chunk
// index. The visible half is that the blocks may run on several threads; the
// invisible half is that the one summation order is now written down in code,
// because from here on every later stage (mesh voxels, track partials, a GUI
// progress read) hangs off it.
//
// This is the narrow run/read/report interface the GUI consumes — it exposes
// no engine internals, only RunResult and the caller-owned tallies.

#include "nse/geometry/navigator.hpp"
#include "nse/physics/electron_process_manager.hpp"
#include "nse/physics/neutron_process_manager.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/run_options.hpp"
#include "nse/sim/scenario.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/transport_loop.hpp"

#include <cstddef>
#include <cstdint>

namespace nse::sim
{

struct RunResult
{
  // What the run actually completed. Below `histories_requested` only when a
  // cancel landed between two claims (G2-D8).
  std::uint64_t histories = 0;
  // WALL CLOCK, not summed CPU (G2-D11) - which is what makes FOM = 1/(R^2 T)
  // mean what it is supposed to mean (compare variance-reduction settings at
  // fixed cost to the user) and which is why a FOM is NOT comparable across
  // thread counts: R is unchanged by construction, so an 8-thread FOM is ~8x
  // a 1-thread FOM for the identical sample. Hold `threads` fixed when
  // comparing. That is why it is printed beside the FOM.
  double seconds = 0.0;
  // Ensemble energy audit (per-history means): in analog / implicit-capture
  // mode these balance exactly; with roulette they balance within
  // statistics (V4).
  double mean_source_energy = 0.0;
  double mean_deposited_energy = 0.0;
  double mean_escaped_energy = 0.0;
  // Ensemble mean of the nuclear Q ledger (Phase 8 N2, D10): the weighted
  // energy neutron collisions released (+) or absorbed (-) per history.
  // Identically 0 for photon/electron runs. Lets Release-mode tests check
  // the grown identity source + vr_delta + q_released = deposited + escaped.
  double mean_q_released = 0.0;

  // THE PARAMETERS THAT SHAPED THE RESULT (G2-D10), carried so that a report
  // can be reproduced from its own contents. `chunk` is here because it
  // SELECTS THE SUMMATION ORDER (G2-D3) - two runs of the same scenario at
  // different chunk sizes differ in their last ulps and nothing else about
  // them says so. `threads` explains `seconds` and nothing else: it does not
  // enter the arithmetic (V-P9a).
  std::uint64_t histories_requested = 0;
  bool cancelled = false;  // stopped short: histories < histories_requested
  std::uint64_t chunk = 0; // histories per chunk, as run
  unsigned threads = 0;    // workers INCLUDING the calling thread, as run

  double energy_balance_residual() const
  {
    return mean_source_energy + mean_q_released - mean_deposited_energy -
           mean_escaped_energy;
  }
};

class Simulation
{
public:
  // `epm` (optional, Phase 7 E2) is the Class II electron hard-event set the
  // driver hands the ElectronLoop; nullptr keeps electrons on pure E1 CSDA.
  // When present it must be paired with Materials bound at the matching
  // thresholds (LoopConfig::electron_w_cut/k_cut). Photon coupling (Compton /
  // photoelectric / pair pushing real electrons) is selected independently
  // through the ProcessManager factory, so the two halves of the E2 coupling
  // are wired together by the caller.
  // `npm` (optional, Phase 8 N2) is the neutron process set the driver hands
  // the NeutronLoop; nullptr means neutron primaries are a hard error (no loop
  // for them). Independent of `epm` — a run may transport photons, electrons
  // and neutrons together, each through its own loop.
  //
  // REFUSES A WIRING WITH TWO SLOTS ON ONE TALLY (std::invalid_argument), here
  // rather than deeper in, because this is where a run is BUILT and nothing
  // has been transported yet. Such a run commits that object twice per history
  // and reports a mean half what it should be under a confident error bar, and
  // nothing downstream can tell - see require_distinct_tally_slots for the
  // whole argument. Checked in Release as well as Debug and for every caller,
  // compiled or hand-wired, because it is the hand-wired ones that can make
  // the mistake.
  // `instr` (Phase 9 G4) is the instrument wiring the driver hands the loops
  // the same way it hands them `tallies` - defaulted to all-null, so every
  // pre-G4 call site compiles unchanged. It is NOT checked for aliasing the
  // way the tally slots are, and will not need to be while it holds one slot:
  // the tally rule exists because one object in two slots is committed twice
  // per history, and with a single instrument there is nothing to alias.
  Simulation(const geometry::Navigator &nav, const physics::ProcessManager &pm,
             const transport::Source &source, transport::LoopConfig cfg,
             transport::Tallies tallies, std::uint64_t run_seed,
             const physics::ElectronProcessManager *epm = nullptr,
             const physics::NeutronProcessManager *npm = nullptr,
             transport::Instrumentation instr = {})
      : nav_(nav), pm_(pm), source_(source), cfg_(cfg), tallies_(tallies),
        run_seed_(run_seed), epm_(epm), npm_(npm), instr_(instr)
  {
    transport::require_distinct_tally_slots(tallies_, "Simulation");
  }

  // Run `n_histories` with the default options: chunk 1024, one thread, no
  // cancellation and no observer. Kept because most callers want exactly that
  // and should not have to say so - it DELEGATES (G2-D6's argument one level
  // up: a second entry point would be a second summation order).
  RunResult run(std::uint64_t n_histories) const;

  // Run `n_histories` as `ceil(n / opts.chunk)` chunks, each transported into
  // a private set of accumulators and folded into the caller's tallies in
  // ASCENDING CHUNK INDEX - on one thread or on sixty-four, with the same bits
  // out either way (V-P9a). What that costs and what it buys is in
  // run_options.hpp; what it refuses is here:
  //
  //   * `opts.chunk == 0` is std::invalid_argument (G2-D6);
  //   * `n_histories == 0` is a legal run: zero chunks, no partials, a
  //     RunResult with histories = 0, and one final observer callback;
  //   * A WIRING WITH TWO SLOTS ON ONE TALLY is refused at construction, not
  //     here - see the constructor.
  //
  // AN EXCEPTION IS A RUN-LEVEL FAILURE (G2-D9). The loops can still throw
  // mid-flight; a worker that throws stops the run, and run() rethrows the
  // exception belonging to the LOWEST CHUNK INDEX - so a run that throws
  // throws the SAME thing at 1 thread and at 8, which is the determinism
  // argument applied to failures. SUCH A RUN HAS NO RESULTS: run() throws and
  // the master tallies are left holding however many chunks had already
  // merged. Said out loud because "the exception propagated and the tallies
  // are half a run" is a trap for a GUI that catches and then draws.
  RunResult run(std::uint64_t n_histories, const RunOptions &opts) const;

private:
  const geometry::Navigator &nav_;
  const physics::ProcessManager &pm_;
  const transport::Source &source_;
  transport::LoopConfig cfg_;
  transport::Tallies tallies_;
  std::uint64_t run_seed_;
  const physics::ElectronProcessManager *epm_ = nullptr;
  const physics::NeutronProcessManager *npm_ = nullptr;
  // Held beside `tallies_`, and since G4c T6 used exactly as `tallies_` is:
  // every pool slot is cloned from it, each worker's loops write to their own
  // clone, and the drain folds each chunk's tracks into it under the merge
  // lock in ascending chunk index. That is the whole of what makes a recording
  // run thread-invariant - and, unlike a tally, chunk-invariant too (G4-D6).
  transport::Instrumentation instr_;
};

// --- the reduction's own arithmetic, as functions (G3c-D11) -----------------
//
// These three ARE what Simulation::run computes, called by it rather than
// mirrored: the chunk count, the worker count and how many copies of each
// tally a run allocates. They are here because a SECOND reader appeared - the
// CLI prints a meshed run's memory footprint before starting it, and a mesh is
// the first tally big enough for that number to matter.
//
// The alternative was to spell the pool multiple a third time. It is already
// written twice (here, and illustratively in mesh_tally.cpp's refusal, whose
// comment points at this function), and a third copy in the CLI is exactly how
// a printed figure comes to disagree with the allocation it describes - which
// is the defect G3-D6 exists to have corrected once already. It cannot be
// fixed by moving a constant into the tally layer instead: sim depends on
// tally, not the reverse.
//
// This is a MOVE and not a change: the reduction's structure, back-pressure
// and scheduling are untouched, and the existing reduction cases are its A/B.

// Chunks of `chunk` histories, the last one short. Written to avoid the
// overflow (n + chunk - 1) would hit for an n near the top of the range, where
// a run that asked for everything would come back one chunk.
std::uint64_t chunk_count(std::uint64_t histories, std::uint64_t chunk);

// How many workers a run will actually use. `threads == 0` means every core;
// either way it is capped at the chunk count, because a worker with no chunk
// to claim is a thread created to do nothing (G2-D6). Never 0: worker 0 is the
// calling thread.
unsigned reduction_workers(unsigned threads, std::uint64_t chunks);

// How many copies of each wired tally a run allocates: one per partial in the
// back-pressure pool, PLUS the master the chunks merge into. This is the
// number to multiply a tally's own footprint by, which is why the master is in
// it - a caller asking "what will this cost" is not asking about the pool
// alone.
std::uint64_t reduction_pool_slots(unsigned threads, std::uint64_t chunks);

// --- what a run will COST, from the SPEC side (Phase 9 G5d-D5, G5-D6) -------
//
// A THIRD READER APPEARED AND IT ASKS EARLIER THAN THE OTHER TWO. The CLI
// prints a meshed run's footprint before starting it and MeshTally's own
// refusal quotes one, and both have a COMPILED object to ask
// (`mesh->accumulators()`, `recorder->caps()`). A GUI has to answer "what will
// this cost" while the user is still typing - before there is anything compiled
// to ask, and over scenarios R25-R31 would reject - which is what these two
// functions are for and why they take a spec and a Scenario rather than a
// RunSetup. G3-O4 handed the ENFORCEMENT to the app; this is the arithmetic it
// enforces on, in the family that already owns the rest of it.
//
// PURE AND TOTAL, on validate()'s own contract and for validate()'s own reason:
// they never throw, whatever they are handed. What they cannot represent they
// SAY (`representable`, and an infinite byte count), because a caller that must
// answer every frame cannot have a branch that does not.

// How many accumulators one copy of a mesh holds, and the two products that
// have to fit in a std::size_t for the question to mean anything.
//
// `bins` IS TAKEN FROM THE MODE AND NEVER FROM WHETHER EDGES ARE PRESENT, which
// is the branch a paraphrase gets wrong: mode A holds ONE accumulator per voxel
// whatever its edge list carries, because a response is a WEIGHTING and not a
// dimension - and the committed cask is exactly that mesh (a response_weighted
// 8x8x8 carrying 14 edges: 512 accumulators, not 7168).
struct MeshFootprint
{
  std::size_t voxels = 0; // nx*ny*nz; meaningful when voxels_representable
  std::size_t bins = 1;   // always meaningful
  std::size_t accumulators = 0; // voxels*bins; meaningful when representable
  bool voxels_representable = true; // nx*ny*nz fits in a std::size_t
  bool representable = true;        // ... and so does voxels*bins
};

// THE SPEC-SIDE DEFINITION, AND THERE IS EXACTLY ONE (G5d-D5). It is the same
// arithmetic `MeshGrid` and `MeshTally::checked_size` use on the compiled side,
// and `scenario_validate.cpp`'s R27 second half - which used to spell it out,
// with a comment saying a paraphrase would be a second definition - now READS
// it. Its overflow guards are the two flags above, so a caller that must not
// throw does not have to multiply.
MeshFootprint mesh_footprint(const MeshTallySpec &spec);

// What a whole run allocates, in bytes, at these options.
//
// TWO BYTE FIGURES AND NOT ONE, because the CLI prints two LINES at two
// roundings - a mesh's through `tally::accumulator_mebibytes` (whole MiB, right
// at a mesh's hundreds) and a recorder's through the CLI's own `mebibytes` (one
// decimal, because 1600000 bytes is 1.5 MiB and "2 MiB" is the wrong answer at
// that size). A single `bytes_per_copy` would have left the CLI computing the
// halves itself, which is the transcription this exists to remove.
//
// IN DOUBLE THROUGHOUT, and that is not a style choice: `track_reserved_bytes`
// returns a std::size_t, so a `max_vertices` big enough WRAPS to a small number
// before anything can widen it - and R31 declines to bound that value on
// purpose ("a resource failure rather than a defect in the scenario"). A budget
// fed from the wrapped figure would wave through exactly the case it exists to
// refuse.
struct RunFootprint
{
  std::uint64_t mesh_accumulators = 0; // 0 when the scenario has no mesh
  double mesh_bytes_per_copy = 0.0;    // accumulators x kBytesPerAccumulator
  double track_bytes_per_copy = 0.0;   // track_reserved_bytes, in DOUBLE
  std::uint64_t copies = 0;            // reduction_pool_slots
  double total_bytes = 0.0;            // (mesh + track) x copies
};

// HOST-DEPENDENT AT `threads == 0`, and correctly so: `reduction_workers` asks
// `hardware_concurrency()`, so "every core" means this machine's. That is why a
// caller refusing on this number has to name the copies and the thread count
// and not only the bytes - the same scenario refused on one machine and run on
// another is a sentence a user has to be able to read.
//
// AN UNREPRESENTABLE MESH IS AN INFINITE FOOTPRINT rather than a state the
// caller branches on: +inf compares exactly as 82 GiB does, and a budget
// answers both with the same comparison.
RunFootprint run_footprint(const Scenario &scenario, const RunOptions &opts);

} // namespace nse::sim
