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

// NO CAP, SPELLED AS A VALUE (Phase 9 C-D3). The display budget below needs a
// way to say "all of it", and 0 cannot be it: 0 is a legitimate request for an
// EMPTY picture (a panel that is drawing no heatmap asks for no voxels), and a
// sentinel that meant both would be the accepted-and-ignored shape this project
// turns down everywhere else in its input handling. So the no-cap value is
// explicit, it is the DEFAULT, and every caller that had no budget before this
// part keeps the full-resolution behaviour it had.
inline constexpr std::size_t kNoDisplayCap = static_cast<std::size_t>(-1);

// THE INITIAL GUI CEILING, AND IT IS A PLANNING CHOICE RATHER THAN A
// PERFORMANCE RESULT (Phase 9 G6-D4, C-D6). It is not a scenario-format
// constant and no engine reader knows about it: it is what a heatmap panel asks
// for, spelled ONCE here so that the panel that sets it and the hidden
// measurement that measures it cannot be talking about two different numbers.
//
// MEASURED AT G6c, on that container, at one thread and chunk 8 over the
// photon-only cask: publishing the flat 1000x2000x1 mode-A mesh - 2,000,000
// voxels in the requested plane, the largest picture the default accumulator
// cap permits - costs a mean 37.7 ms per callback and 32.0 MB of CPU staging;
// the same run at this ceiling costs a mean 3.53 ms and 1.05 MB. A mode-B mesh
// costs its BIN COUNT per voxel on top (about eight times mode A's per-voxel
// cost over the committed 14 bins), so a mode-B panel should ask for fewer.
// docs/edge_cases.txt carries the rest, and any later change to this number
// carries the measurement that moved it.
inline constexpr std::size_t kDisplayVoxelCeiling = 65'536;

// THE ONE VOXEL A PICTURE CAN BE ASKED ABOUT, addressed by its IN-PLANE indices
// in the requested plane - `row` outermost, `col` innermost, which is
// `sim::write_mesh_slice_csv`'s own `i,j` pair (C-R6). Deliberately NOT a flat
// index into the drawn picture: the picture may be SAMPLED, and a selection
// that meant "the 40th thing you drew" would change meaning the moment the
// budget moved.
struct MeshVoxelSelection
{
  bool selected = false;
  std::size_t row = 0;
  std::size_t col = 0;

  friend bool operator==(const MeshVoxelSelection &,
                         const MeshVoxelSelection &) = default;
};

// What travels from the UI to the publisher (G5-D3), AS ONE VALUE (C-D1).
// They are REQUESTS, not commands: one that cannot be honoured is ANSWERED - an
// empty slice, a shorter track list, an unselected voxel - and never thrown,
// which is `fold_cell_dose`'s own precedent for a stale selection in a panel.
//
// ONE VALUE, AND THAT IS THE WHOLE OF C-D1. Until G6c the publisher held the
// axis, the index and the track budget as three independent relaxed atomics,
// and docs/edge_cases.txt recorded that the first two could be read HALF
// CHANGED for one callback - which answered with a valid slice of the wrong
// plane, a thing a panel already handles. A VOXEL read half changed against a
// plane is not that: it is a voxel belonging to neither, which is precisely the
// combination G6-D3 says the UI must never be able to see. So the request
// travels as a struct copy under one small lock, and the fields that only make
// sense together cannot come apart.
struct SnapshotRequest
{
  sim::MeshAxis mesh_axis = sim::MeshAxis::z;
  std::size_t mesh_index = 0;
  // How many TRACKS the picture may show. Zero is a legitimate answer (draw no
  // tracks), not a refusal.
  std::size_t max_tracks = 200;
  // How many VOXELS of the requested plane the picture may show. The default is
  // the full-resolution behaviour every caller had before G6c; a GUI sets a
  // finite cap. See `choose_mesh_display` for what a cap buys and what it
  // costs.
  std::size_t max_display_voxels = kNoDisplayCap;
  // The one voxel copied EXACTLY, whatever the sampler showed (C-D4).
  MeshVoxelSelection voxel;

  friend bool operator==(const SnapshotRequest &,
                         const SnapshotRequest &) = default;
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
  // WHAT THE MAP IS OF (Phase 9 G6e-D9, E-R7). `MeshTallySpec::species` selects
  // which wiring slot the one owned MeshTally is plugged into, and nothing
  // downstream of the compile could see it: a legend saying "photon flux" needs
  // it, and it is one plain field read where G6d read its two.
  sim::MeshSpecies mesh_species = sim::MeshSpecies::any;
  bool mesh_energy_binned = false;    // mode B
  std::vector<double> mesh_edges_MeV; // mode B's fold grid
  const tally::FluxToDoseTable *mesh_table = nullptr;
  // THE TABLE'S NAME, which the pointer beside it does not carry:
  // `FluxToDoseTable` exposes its grid and its coefficient and no name at all
  // (E-R8). A legend that named the fold would otherwise have to parse
  // `mesh_quantity`, which is a MACHINE string - the thing the Results panel is
  // careful not to do one file over. Empty when the mesh names no table.
  std::string mesh_dose_table;
  // What a voxel's `value` MEANS, in `sim::mesh_quantity`'s own words, so a
  // panel never has to infer a unit ("none", "flux_per_cm2_per_history",
  // "dose_per_history_<table>").
  std::string mesh_quantity = "none";

  // THE TWO ENDS OF THE TRACK PICTURE'S INTENSITY RANGE (Phase 9 G6d-D3), read
  // once off the scenario the compiled run carries. The top is the largest
  // energy this scenario's source can emit (`energy_MeV`, or `watt_e_max_MeV`
  // under a Watt spectrum) and the bottom is its transport cutoff
  // (`energy_cutoff_MeV`).
  //
  // PER-RUN AND CONSTANT, WHICH IS THE WHOLE POINT. A range derived from the
  // payload would repaint every track the moment the display budget moved, and
  // a track that changes colour because a slider did is a picture that cannot
  // be read. They are plain doubles taken here for the same reason every other
  // label in this struct is: the observer runs inside the merge critical
  // section, and what a panel needs to LABEL a number is not a number.
  double source_top_MeV = 0.0;
  double energy_cutoff_MeV = 0.0;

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

// ONE ORIGINAL VOXEL, COPIED EXACTLY (Phase 9 C-D4). Independent of the
// sampled picture above it: a voxel the sampler did not show is still copied
// here, which is what keeps picking honest when the plane is bigger than the
// budget.
struct MeshVoxelSnapshot
{
  // False when nothing was selected, when the plane has no such voxel, or when
  // there is no readable mesh. A state a panel draws, never a throw.
  bool available = false;
  // What was asked for, echoed back so a panel can say which voxel it is
  // showing without keeping its own copy of the request.
  std::size_t row = 0;
  std::size_t col = 0;
  // Where it is in the GRID, and where it is in the WORLD - the same
  // `voxel_centre` call `sim::write_mesh_slice_csv` makes for its own
  // x_cm/y_cm/z_cm columns, so the two cannot drift.
  std::size_t i = 0, j = 0, k = 0;
  double x_cm = 0.0, y_cm = 0.0, z_cm = 0.0;
  // The same two numbers the picture carries for this voxel, by the same two
  // rules (the fold in mode B, the voxel's own accumulator in mode A).
  double value = 0.0;
  double relative_error = 0.0;

  // MODE B ONLY. `spectrum` is one flux per bin over the mesh's own energy
  // edges, with its own error bar per bin beside it; in mode A both are empty
  // and `spectrum_note` says why IN AS MANY WORDS rather than leaving a panel
  // to infer a refusal from an empty vector. The engine's `voxel_spectrum`
  // throws for a mode-A tally by design, and this is that refusal ANSWERED
  // rather than provoked: it is never called there.
  bool spectrum_available = false;
  std::vector<double> spectrum;
  std::vector<double> spectrum_relative_error;
  std::string spectrum_note;
  // THE DIAGNOSTIC, AND IT IS LABELLED AS ONE. The worst relative error among
  // the bins that CONTRIBUTED is what `write_mesh_slice_csv` writes beside a
  // folded value: not a bound on the folded value's own error - a spectrum's
  // bins are correlated and the tally keeps no covariances - but a real error
  // bar of a real quantity. It is `relative_error` above in mode B; it is named
  // again here so nothing downstream has to remember which of the two it is
  // holding.
  double worst_contributing_relative_error = 0.0;
};

// The mesh, reduced to the ONE PLANE the UI asked for, with the number of
// planes it is one of - and, since G6c, to at most the number of VOXELS the UI
// budgeted for, with the counts that say what it is a part of.
struct MeshSliceSnapshot
{
  bool available = false; // false: no mesh, or the request is out of range
  sim::MeshAxis axis = sim::MeshAxis::z;
  std::size_t index = 0;
  std::size_t rows = 0; // the FULL outer in-plane extent (i)
  std::size_t cols = 0; // the FULL inner in-plane extent (j)
  // What was actually copied. Equal to `rows` and `cols` at the default no-cap
  // budget, which is every caller that predates G6c.
  std::size_t shown_rows = 0;
  std::size_t shown_cols = 0;
  // Row-major [shown_row * shown_cols + shown_col], in
  // `sim::write_mesh_slice_csv`'s own i-outer order and carrying the same
  // `value` that file's column does. Each entry is an ACTUAL voxel's value and
  // R - nothing here is an average of moments or an invented error bar.
  std::vector<double> value;
  std::vector<double> relative_error;
  // THE ORIGINAL IN-PLANE INDICES of what was shown, one per shown row and one
  // per shown column, strictly increasing. Without them nothing downstream can
  // name the voxel the CSV names (C-R6), and a sampled picture would be a
  // picture of nowhere in particular.
  std::vector<std::size_t> row_index;
  std::vector<std::size_t> col_index;
  // Is this a PART of the plane rather than the plane? The rule G4-D7 set for
  // the recorder, inherited rather than reinvented: a picture that quietly
  // shows part of the answer says so. When it is true, the extrema of `value`
  // are the extrema OF THE SHOWN VOXELS and nothing downstream may present them
  // as the plane's - a narrow feature between two sampled rows is not in here
  // at all.
  bool sampled = false;
  // THE TOTAL THIS IS A PART OF: how many planes the mesh has along `axis`.
  // One of 64 is a picture of one sixty-fourth, and the snapshot says so.
  std::size_t planes = 0;

  // The one voxel the request named, copied exactly and independently of the
  // sampling above.
  MeshVoxelSnapshot selected;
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

// --- what a fill costs, and what it borrows to do it -----------------------

// THE CALLER OWNS THE SCRATCH, AND THE COUNTERS (Phase 9 C-D3, C-D5). A mode-B
// voxel needs a spectrum to fold, and the engine's own `voxel_spectrum` RETURNS
// a `std::vector` - one heap allocation per voxel, which at a 65,536-voxel
// picture is 65,536 allocations inside the merge critical section, where what
// happens is paid for by every worker waiting to fold (G5-O3). So the scratch
// is borrowed from the caller and reused bin by bin, and the fill allocates
// nothing per voxel.
//
// AND THE COST IS REPORTED IN READS, NOT SECONDS. "The work is bounded" is a
// claim, so the fill counts what it actually did - voxels whose value it
// computed, and individual per-bin reads it made of the tally - and the cases
// assert those counts. A case asserting elapsed seconds would be a case that
// goes red on a slower box, which is the Phase 6 precedent this project keeps.
struct MeshFillWorkspace
{
  // Reused across voxels and across calls; sized to the mesh's bin count on
  // first use.
  std::vector<double> spectrum;
  // What the LAST fill cost. Reset at the top of every fill.
  std::size_t voxel_reads = 0;
  std::size_t bin_reads = 0;
};

// --- the display budget ----------------------------------------------------

// How much of a `rows` x `cols` plane a budget of `budget` voxels buys.
struct MeshDisplayExtent
{
  std::size_t rows = 0;
  std::size_t cols = 0;
};

// THE RULE, WRITTEN ONCE (C-D3). `kNoDisplayCap`, or a budget the whole plane
// fits in, gives the whole plane. Otherwise:
//   * neither extent is allowed to fall to zero while the other has room, so a
//     1 x 4,000,000 plane comes back as ONE ROW of sampled columns rather than
//     as nothing. Non-square, one-cell-wide and extremely oblong planes are
//     cases here, not afterthoughts;
//   * the shape is as square as the plane allows: with both extents longer than
//     floor(sqrt(budget)) the picture is floor(sqrt(budget)) rows by as many
//     columns as the budget then affords, and when one extent is already
//     shorter than that it is kept whole and the other takes what is left;
//   * the product never exceeds the budget, and a budget of 0 is an EMPTY
//     picture rather than a refusal.
MeshDisplayExtent choose_mesh_display(std::size_t rows, std::size_t cols,
                                      std::size_t budget);

// Which ORIGINAL index the `at`-th of `shown` sampled positions is, out of
// `total`. One documented spread rule, strictly increasing, never duplicating,
// with the first and last voxels representative: `at * (total - 1) / (shown -
// 1)`, which puts 0 first and `total - 1` last. A single sampled position is
// the FIRST voxel - with one to show, "first and last" cannot both be had, and
// choosing the first keeps the rule monotone in `shown`.
std::size_t sampled_index(std::size_t total, std::size_t shown, std::size_t at);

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
                   const SnapshotRequest &request, MeshFillWorkspace &work);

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
//
// THE INDICES ARE CHOSEN BEFORE ANY VALUE IS READ (C-D3). Copying the plane and
// shrinking it afterwards would leave the unbounded walk G6-R7 is about exactly
// where it was; what bounds the work is that the sampler decides which voxels
// exist in the picture first, and only those are ever read.
void fill_mesh_slice(MeshSliceSnapshot &into, const RunInvariants &invariants,
                     const tally::MeshTally *mesh,
                     const SnapshotRequest &request, MeshFillWorkspace &work);

// How many planes the mesh has along `axis` - the total a slice is one of.
std::size_t mesh_planes(const RunInvariants &invariants, sim::MeshAxis axis);

} // namespace nse::app
