#pragma once

// RunSetup + compile() (Phase 9 D1 / G1-D5): the owning bundle a Scenario
// compiles to, and the ONE function that assembles a run.
//
//   std::unique_ptr<RunSetup> compile(const Scenario &, const data::DataSet &);
//
// compile() is where the variability of the phase is deliberately allowed to
// concentrate (see the containment rules on Scenario): a new source kind or
// tally kind is one branch in scenario_compile.cpp and nothing else grows.
// Everything it builds — bound Materials, the compiled geometry and its
// navigator, the process managers, the source, the TallySet, the LoopConfig,
// the per-cell volumes — is owned here for as long as the run needs it.
//
// NON-COPYABLE AND NON-MOVABLE, handed out by unique_ptr (O3). Several of the
// objects inside hold references to their siblings:
//   * WattSpectrumSource holds its inner Source by reference;
//   * CompiledCell holds a `const Material *`;
//   * a bound Material holds views into the DataSet's libraries.
// A move would silently dangle all three, so the type forbids it and a
// static_assert in the tests pins that it stays forbidden.
//
// The DataSet is NOT owned: it is the installation's data, shared by every
// run, and it must outlive every RunSetup compiled against it.

#include "nse/data/data_set.hpp"
#include "nse/data/material.hpp"
#include "nse/geometry/csg.hpp"
#include "nse/geometry/csg_navigator.hpp"
#include "nse/physics/electron_process_manager.hpp"
#include "nse/physics/neutron_process_manager.hpp"
#include "nse/physics/process_manager.hpp"
#include "nse/sim/scenario.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/sim/tally_set.hpp"
#include "nse/transport/source.hpp"
#include "nse/transport/track_recorder.hpp"
#include "nse/transport/transport_loop.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace nse::sim
{

class RunSetup
{
public:
  ~RunSetup();

  RunSetup(const RunSetup &) = delete;
  RunSetup &operator=(const RunSetup &) = delete;
  RunSetup(RunSetup &&) = delete;
  RunSetup &operator=(RunSetup &&) = delete;

  // The scenario this was compiled from, verbatim.
  const Scenario &scenario() const { return scenario_; }

  const geometry::CsgNavigator &navigator() const { return *navigator_; }
  const geometry::CompiledGeometry &geometry() const
  {
    return navigator_->geometry();
  }

  const physics::ProcessManager &photon_processes() const
  {
    return photon_processes_;
  }
  // Null when the run does not transport that species — exactly the pointers
  // Simulation takes.
  const physics::ElectronProcessManager *electron_processes() const
  {
    return electron_processes_ ? &*electron_processes_ : nullptr;
  }
  const physics::NeutronProcessManager *neutron_processes() const
  {
    return neutron_processes_ ? &*neutron_processes_ : nullptr;
  }

  // The source the run emits from: the Watt decorator when the spectrum asks
  // for one, else the bare inner source.
  const transport::Source &source() const
  {
    return watt_source_ ? static_cast<const transport::Source &>(*watt_source_)
                        : *inner_source_;
  }
  const transport::LoopConfig &config() const { return config_; }

  // Per-cell volumes in cm^3, computed analytically from the shell
  // parameters (see the edge_cases note on why this is not a general CSG
  // volume).
  const std::vector<double> &cell_volumes() const { return volumes_; }

  // The DISTINCT bound materials (compile() de-duplicates by composition), and
  // which one each cell uses. Cells and shells are 1:1 and in the same order.
  std::size_t material_count() const { return materials_.size(); }
  const data::Material &material(std::size_t index) const
  {
    return *materials_[index];
  }
  std::size_t cell_material_index(std::size_t cell) const
  {
    return cell_material_[cell];
  }
  const data::Material &cell_material(std::size_t cell) const
  {
    return *materials_[cell_material_[cell]];
  }

  TallySet &tallies() { return *tallies_; }
  const TallySet &tallies() const { return *tallies_; }

  // The track recorder, and it is OWNED HERE RATHER THAN BY THE TallySet
  // (G4-D11). tally_set.hpp says what a TallySet is for in one line - it OWNS
  // and it VIEWS, tallies - and a recorder is the thing this phase has twice
  // declared is not one: it scores nothing, has no variance and never settles.
  // RunSetup is the owning bundle for everything else a run needs, so it is
  // where the recorder belongs.
  //
  // THE PAYOFF IS THAT AsyncRun DOES NOT CHANGE AT ALL. It calls
  // make_simulation(setup).run(n, opts) and holds no tallies of its own, so a
  // recorder owned by the setup reaches a live run with zero edits to the
  // G2-D12 seam. Any other owner would have had to touch it.
  //
  // Null - `std::nullopt`, and an all-null Instrumentation - when the scenario
  // does not ask for tracks, which is the same "off is a null pointer" the
  // loops already pay for the four mesh slots.
  const transport::TrackRecorder *recorder() const
  {
    return recorder_ ? &*recorder_ : nullptr;
  }
  // The instrument wiring the loops take, beside tallies().view() and used the
  // same way. Non-const because the loops write through it.
  transport::Instrumentation instrumentation()
  {
    return transport::Instrumentation{recorder_ ? &*recorder_ : nullptr};
  }

private:
  RunSetup() = default;
  // compile() is the only constructor: RunSetup has no public one, so a
  // half-assembled run cannot exist.
  friend std::unique_ptr<RunSetup> compile(const Scenario &,
                                           const data::DataSet &);

  Scenario scenario_;
  // Heap-owned for address stability: CompiledCell holds `const Material *`.
  std::vector<std::unique_ptr<data::Material>> materials_;
  std::vector<std::size_t> cell_material_;
  std::unique_ptr<geometry::CsgNavigator> navigator_;
  std::vector<double> volumes_;
  physics::ProcessManager photon_processes_;
  std::optional<physics::ElectronProcessManager> electron_processes_;
  std::optional<physics::NeutronProcessManager> neutron_processes_;
  // The Watt decorator holds `inner_source_` BY REFERENCE, which is the
  // headline reason this class does not move.
  std::unique_ptr<transport::Source> inner_source_;
  std::unique_ptr<transport::WattSpectrumSource> watt_source_;
  transport::LoopConfig config_;
  std::unique_ptr<TallySet> tallies_;
  // By value rather than behind a unique_ptr, unlike the Materials above: the
  // reason those are heap-owned is that CompiledCell holds a `const Material *`
  // into them, and nothing points into this. The reserved arrays are the
  // recorder's own and move with it.
  std::optional<transport::TrackRecorder> recorder_;
};

// Assemble the run `scenario` describes against `data`.
//
// Calls validate() first and throws std::invalid_argument carrying the FIRST
// message; the GUI is expected to call validate() itself and never let this
// throw into a frame loop (O4). Also propagates whatever the bindings throw
// (data::FormatError for a library that cannot serve a material).
//
// One rule lives HERE rather than in validate(), because it is only knowable
// after a bind: a neutron source may not reach above the ceiling of the
// neutron data bound for any material in the run (the union grid is the
// intersection of the bound nuclides' evaluations). Left to the transport
// loop it is a mid-flight throw, and with a Watt spectrum a rare one - a
// short run passes, a long run dies. Callers must therefore wrap compile()
// even when validate() came back clean, which every caller already does.
//
// `data` must outlive the returned RunSetup.
std::unique_ptr<RunSetup> compile(const Scenario &scenario,
                                  const data::DataSet &data);

// The Simulation that runs `setup`. A one-liner, but it belongs beside
// compile() so that "what a run is" has exactly one answer in the codebase.
// Non-const because the loops need writable tally pointers; the returned
// Simulation holds references into `setup`, which must outlive it.
//
// ONE SETUP, ONE RUN. `setup`'s TallySet accumulates and is never cleared, and
// run(n) replays the same n histories every time (deterministic substreams), so
// a second run scores the identical sample into the same accumulators: the
// means hold still while the error bars shrink by 1/sqrt(passes). Compile
// again for a second run until G2 says otherwise — see tally_set.hpp and
// docs/edge_cases.txt.
//
// SINCE G4d THE RECORDER IS IN THAT SENTENCE TOO, and it is worth spelling out
// because it does not merely shrink an error bar: a second run APPENDS A SECOND
// COPY of the same tracks, truncated by the total cap wherever it lands. That
// is consistent with the tallies and it is not a defect - the master's tracks
// are all closed, so nothing at the merge door has anything to object to - and
// it is exactly what a GUI pressing Run twice would hit. `nse_cli` cannot: it
// compiles once and runs once.
Simulation make_simulation(RunSetup &setup);

} // namespace nse::sim
