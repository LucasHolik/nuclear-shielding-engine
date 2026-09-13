#pragma once

// RunSnapshot (Phase 9 G5-D3): what one frame of the GUI is allowed to see of
// a run, as PLAIN DATA, plus the pure functions that fill it.
//
// WHY IT IS A COPY AND NOT A VIEW. The engine hands an observer its master
// tallies and its master recorder for the DURATION OF ONE CALL, inside the
// merge critical section (run_options.hpp says so at the callback, in those
// words). A GUI cannot draw from that: the frame is thousands of times longer
// than the window, and the objects are being written to the moment the call
// returns. So the observer takes a copy of what a panel needs, publishes it,
// and the UI thread owns that copy for its frame. This header is the copy;
// snapshot_publisher.hpp is the taking of it.
//
// EVERYTHING HERE IS PURE AND WINDOWLESS, which is the whole point of G5-D2: a
// panel may format, lay out and call, and may not derive. Every number a Run,
// Results, Heatmap or Tracks panel draws is a field below, produced by a
// function in this file with a case in tests/app/.
//
// THE FOUR INPUTS, AND WHY THE CALLBACK'S THREE ARE NOT ENOUGH. `RunProgress`,
// `transport::Tallies` and `transport::Instrumentation` carry the run's
// NUMBERS and none of the INVARIANTS a panel needs to LABEL them:
// `TrackLengthTally` keeps its energy edges private (it offers `bins()`,
// `region_flux()` and `volume()` and nothing else), so a spectrum's x-axis is
// not reachable from the tally at all - and a folded dose needs the
// `FluxTallySpec`'s edges and its table besides. Every one of them is on the
// COMPILED RUN, so `RunInvariants` below is built once from a `sim::RunSetup`
// and nothing is added to the engine for it. (An `edges()` accessor on the
// tally would have been an engine change, and this stage allows exactly one -
// A10's footprint function.)
//
// READ ONCE, NOT PER CALLBACK (G5-O3). The invariants cannot change during a
// run, and the observer runs inside the merge critical section, so what it
// does there is paid for by every worker waiting to fold. Labels, edges,
// volumes, dose tables and the mesh's geometry are taken when the publisher is
// constructed; only the numbers come from the callback.
//
// DECIMATION CARRIES ITS OWN TOTALS. A snapshot showing 200 of 4812 tracks
// carries both numbers, and so does a mesh slice that shows 1 plane of 64: a
// picture that quietly shows part of the answer is exactly what G4-D7 refused
// for the recorder ("never silently truncate the picture without saying so"),
// and the app inherits the rule rather than reinventing it.
//
// THE CADENCE IS NOT A TIME BASE (G2-O7). Nothing here counts callbacks or
// treats two of them as an interval; `progress.seconds` is the clock, and it
// is the run's own.

#include "run_scene.hpp"

#include "nse/sim/report.hpp"
#include "nse/sim/run_options.hpp"
#include "nse/sim/run_setup.hpp"
#include "nse/tally/dose.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/track_recorder.hpp"
#include "nse/transport/transport_loop.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace nse::app
{

// --- what the UI asks for -------------------------------------------------

// The two things that travel from the UI to the publisher (G5-D3). They are
// REQUESTS, not commands: one that cannot be honoured is ANSWERED - an empty
// slice, a shorter track list - and never thrown, which is
// `fold_cell_dose`'s own precedent for a stale selection in a panel.
struct SnapshotRequest
{
  sim::MeshAxis mesh_axis = sim::MeshAxis::z;
  std::size_t mesh_index = 0;
  // How many TRACKS the picture may show. Zero is a legitimate answer (draw no
  // tracks), not a refusal.
  std::size_t max_tracks = 200;
};

// --- the invariants, read once from the compiled run ----------------------

// One species' flux tally, as a panel needs to LABEL it. Present with
// `enabled == false` when the scenario switched that species off, so a panel
// can say "off" rather than draw zeros that look like measurements.
struct SpeciesAxis
{
  transport::ParticleType species = transport::ParticleType::photon;
  bool enabled = false;
  std::size_t bins = 1;
  // bins + 1 ascending edges, or empty for a tally with no spectrum (which is
  // one total-flux bin - TrackLengthTally's documented mode).
  std::vector<double> edges_MeV;
  std::string dose_table; // empty: the spectrum is reported, not folded
  // Resolved once from `dose_table`. The committed tables have static
  // lifetime, so this pointer stays good for the run; null when no table is
  // named or the name is not in the catalogue (which validate() rules out).
  const tally::FluxToDoseTable *table = nullptr;
};

// Everything the snapshot needs that a run's NUMBERS do not carry.
struct RunInvariants
{
  RunScene scene;
  std::string scenario_name;
  // Per cell, in scenario order: the shell's label and its bound material's
  // name, and the volume compile() computed for it.
  std::vector<std::string> cell_labels;
  std::vector<std::string> cell_materials;
  std::vector<double> cell_volumes;

  SpeciesAxis photon;
  SpeciesAxis neutron;
  SpeciesAxis electron;
  bool deposition = false;

  // The mesh, when the scenario asked for one.
  bool has_mesh = false;
  std::size_t mesh_nx = 0, mesh_ny = 0, mesh_nz = 0;
  std::size_t mesh_bins = 1;
  bool mesh_energy_binned = false;    // mode B
  std::vector<double> mesh_edges_MeV; // mode B's fold grid
  const tally::FluxToDoseTable *mesh_table = nullptr;
  // What a voxel's `value` MEANS, in `sim::mesh_quantity`'s own words, so a
  // panel never has to infer a unit ("none", "flux_per_cm2_per_history",
  // "dose_per_history_<table>").
  std::string mesh_quantity = "none";

  // The recorder, when the scenario asked for tracks.
  bool has_tracks = false;
  transport::TrackCaps track_caps;
  // The callback index at which the recorder's track set is COMPLETE and
  // unchanging (G4-D15): chunks merge in ascending order and recording is
  // gated on the history index, so the set is frozen once chunk
  // `(min(max_histories, n_histories) - 1) / chunk` has merged. The publisher
  // copies the vertices on the first callback at or past this - not per call,
  // which is the cost G4-O4 warns about, and not at the end, which would leave
  // the picture blank for the whole run.
  std::uint64_t track_freeze_chunk = 0;

  const SpeciesAxis &axis(transport::ParticleType species) const;
};

// Read the invariants off a compiled run. `n_histories` is what the run will
// be asked for - the freeze formula's other half - and is the RunOptions'
// history count rather than the scenario's, because those differ the moment a
// user types a different number into the Run panel.
RunInvariants read_invariants(const sim::RunSetup &setup,
                              std::uint64_t n_histories, std::uint64_t chunk);

// --- the snapshot ----------------------------------------------------------

// One species' per-cell spectrum and its folded dose, as of this callback.
struct SpeciesSnapshot
{
  bool enabled = false;
  std::size_t cells = 0;
  std::size_t bins = 1;
  // Row-major, [cell * bins + bin]. Flux in 1/cm^2 per source particle, and
  // the tally's own relative error beside it - error bars ship with results,
  // always (the project's standing convention).
  std::vector<double> flux;
  std::vector<double> relative_error;
  // Per cell: the spectrum folded with the scenario's dose table, in the
  // table's own unit per history. `dose_available` is false when the tally is
  // off or names no table, which a panel must draw as "not folded" rather than
  // as a dose of zero.
  bool dose_available = false;
  std::vector<double> dose;
};

// The mesh, reduced to the ONE PLANE the UI asked for, with the number of
// planes it is one of.
struct MeshSliceSnapshot
{
  bool available = false; // false: no mesh, or the request is out of range
  sim::MeshAxis axis = sim::MeshAxis::z;
  std::size_t index = 0;
  std::size_t rows = 0; // the outer in-plane extent (i)
  std::size_t cols = 0; // the inner in-plane extent (j)
  // Row-major [row * cols + col], in `sim::write_mesh_slice_csv`'s own i-outer
  // order and carrying the same `value` that file's column does.
  std::vector<double> value;
  std::vector<double> relative_error;
  // THE TOTAL THIS IS A PART OF: how many planes the mesh has along `axis`.
  // One of 64 is a picture of one sixty-fourth, and the snapshot says so.
  std::size_t planes = 0;
};

// The tracks, decimated, with the totals they are a part of.
struct TracksSnapshot
{
  struct Track
  {
    std::uint64_t history = 0;
    transport::ParticleType species = transport::ParticleType::photon;
    transport::TrackEnd end = transport::TrackEnd::unknown;
    bool truncated = false;
    double start_weight = 1.0;
    // Into `vertices` below - this snapshot's own indices, not the
    // recorder's.
    std::size_t first_vertex = 0;
    std::size_t vertex_count = 0;
  };

  std::vector<Track> tracks;
  std::vector<transport::TrackVertex> vertices;

  // The totals, so a decimated picture says what it is a part of.
  std::size_t total_tracks = 0;   // the recorder's own track count
  std::size_t total_vertices = 0; // the recorder's own vertex count
  // The recorder's two drop counters: what the CAPS cost the picture, as
  // distinct from what the budget above cost it. Both are needed - the drop
  // counters cannot see which tracks went, and the budget cannot see a track
  // that was never recorded.
  std::size_t tracks_dropped = 0;
  std::size_t vertices_dropped = 0;

  // Has the frozen set been copied? False while the run is still recording,
  // which is what a panel draws as "tracks arriving" rather than as "no
  // tracks".
  bool complete = false;
};

// What one frame sees.
struct RunSnapshot
{
  std::uint64_t run_id = 0;
  sim::RunProgress progress;

  SpeciesSnapshot photon;
  SpeciesSnapshot neutron;
  SpeciesSnapshot electron;

  // Per cell, MeV per history, with its relative error. Empty when the
  // scenario switched the deposition tally off.
  bool deposition_available = false;
  std::vector<double> deposited_MeV;
  std::vector<double> deposited_relative_error;
  // The two diagnostics that are NOT DERIVABLE from the four arrays above
  // (Phase 9 G5c-D3), taken from the accumulator behind each cell:
  //   * the figure of merit, `1/(R^2 T)`, which needs the accumulator AND the
  //     run's own elapsed seconds. Re-spelling that here would be a second
  //     definition of `MomentAccumulator::figure_of_merit` - the drift
  //     G3c-D11 exists to prevent - so it is the accumulator's own function,
  //     called with `progress.seconds`;
  //   * the largest single-history score, which has no derivation at all and
  //     is printed and exported nowhere else in the project. It is the "no
  //     one history dominates this answer" diagnostic.
  // Both are the DEPOSITION tally's and not the spectra's, and the reason is
  // what the numbers are FOR rather than what is reachable:
  // `TrackLengthTally` exposes `region_results()` too, so a per-BIN FOM is
  // available - and it would double the two largest arrays in this struct to
  // label a spectrum bin with a diagnostic nobody reads per bin. The FOM the
  // engine's own report prints is the deposition tally's, and the headline
  // tally is the one the dominance question is asked of.
  std::vector<double> deposited_fom;
  std::vector<double> deposited_max_score;

  MeshSliceSnapshot mesh;

  // THE TRACKS ARE SHARED AND IMMUTABLE, not a member by value, and the
  // double buffer is why. The publisher copies the vertices ONCE - the whole
  // of G5-D3's copy-once rule - and every snapshot published afterwards points
  // at that one copy, which costs a reference count rather than a vector copy
  // per buffer. Null when the run records nothing and until the set is first
  // taken, which `has_tracks()` is the reading of.
  std::shared_ptr<const TracksSnapshot> tracks;

  bool has_tracks() const { return tracks != nullptr; }

  const SpeciesSnapshot &species(transport::ParticleType s) const;
};

// --- the pure functions that fill it ---------------------------------------

// Fill `into` from one callback's numbers. Reuses `into`'s capacity rather
// than reallocating, because this runs inside the merge critical section and
// what it costs is paid by every worker waiting to fold.
//
// It does NOT touch `into.tracks`: the track set is copied ONCE, by the
// publisher, at the callback the freeze formula names. That separation is the
// whole of G5-D3's copy-once rule and is why it is not folded in here.
//
// Never throws for a live run: an out-of-range slice request is answered with
// an unavailable slice, and a tally that cannot yet be read (a master mid-fold
// that has not settled) leaves the mesh unavailable rather than raising inside
// the merge lock - which would be a RUN failure (G2-D9).
void fill_snapshot(RunSnapshot &into, const RunInvariants &invariants,
                   const sim::RunProgress &progress,
                   const transport::Tallies &tallies,
                   const SnapshotRequest &request);

// Copy at most `max_tracks` of `recorder`'s tracks into `into`, and record the
// totals they are a part of.
//
// FIRST-N IN THE RECORDER'S OWN ORDER, WHICH IS ASCENDING HISTORY (G4-D6) -
// never every k-th, and never a sample. That order is a function of the caps
// alone, so the kept set is a PREFIX that does not reshuffle itself as the run
// grows: a track drawn at 10% of the run is in the same place at 100%. Every
// budget preserves the totals, including 0 and a budget larger than the set.
//
// A budget can cut a HISTORY in half - a history is several tracks and this
// counts tracks - and the totals are what say so. Pinned in
// docs/edge_cases.txt.
void decimate_tracks(TracksSnapshot &into,
                     const transport::TrackRecorder &recorder,
                     std::size_t max_tracks);

// The slice the request asks for, or an unavailable one when the mesh has no
// such plane. Split out of fill_snapshot so a panel's axis/index handling can
// be driven with no run at all.
void fill_mesh_slice(MeshSliceSnapshot &into, const RunInvariants &invariants,
                     const tally::MeshTally *mesh,
                     const SnapshotRequest &request);

// How many planes the mesh has along `axis` - the total a slice is one of.
std::size_t mesh_planes(const RunInvariants &invariants, sim::MeshAxis axis);

} // namespace nse::app
