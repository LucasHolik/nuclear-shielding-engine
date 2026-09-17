#include "run_snapshot.hpp"

#include "nse/tally/dose_tables.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/mesh_grid.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/tally/moment_accumulator.hpp"
#include "nse/tally/track_length_tally.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <span>

namespace nse::app
{

namespace
{

using transport::ParticleType;

// The species-to-slot mapping, mirroring TallySet::flux (tally_set.cpp): a
// scenario tallies per species, electrons and positrons collapse onto one
// slot, and the species-blind `flux` slot is deliberately never wired.
//
// READ OFF THE CALLBACK'S OWN STRUCT rather than off the RunSetup the
// invariants came from. They are the same objects - the observer is handed the
// run's master wiring - but the contract at run_options.hpp is stated about
// THIS parameter, valid for this call and no longer, and a snapshot that
// reached around it would be relying on an identity nothing asserts.
const tally::TrackLengthTally *flux_slot(const transport::Tallies &tallies,
                                         ParticleType species)
{
  switch(species)
  {
  case ParticleType::photon:
    return tallies.flux_photon;
  case ParticleType::neutron:
    return tallies.flux_neutron;
  case ParticleType::electron:
  case ParticleType::positron:
    return tallies.flux_electron;
  }
  return nullptr;
}

// A SCENARIO HAS EXACTLY ONE MESH (G3-D9) and the engine carries four slots for
// it, `species` deciding which. The first non-null one is therefore the
// scenario's mesh, whichever slot it landed in - the same collapse
// TallySet::mesh() makes on the other side of the seam.
const tally::MeshTally *mesh_slot(const transport::Tallies &tallies)
{
  if(tallies.mesh != nullptr)
    return tallies.mesh;
  if(tallies.mesh_photon != nullptr)
    return tallies.mesh_photon;
  if(tallies.mesh_neutron != nullptr)
    return tallies.mesh_neutron;
  return tallies.mesh_electron;
}

SpeciesAxis read_axis(const sim::RunSetup &setup, ParticleType species,
                      const sim::FluxTallySpec &spec)
{
  SpeciesAxis axis;
  axis.species = species;
  const tally::TrackLengthTally *flux = setup.tallies().flux(species);
  if(flux == nullptr)
    return axis;
  axis.enabled = true;
  axis.bins = flux->bins();
  axis.edges_MeV = spec.edges_MeV;
  axis.dose_table = spec.dose_table;
  // fold_cell_dose's own two guards, applied once here rather than per cell
  // per callback: an unknown table (validate() R30 rules it out) and an edge
  // list that is not bins+1 (R17 rules that out, and a TrackLengthTally built
  // with no edges is a legitimate one-bin tally, so the pairing is checked
  // rather than assumed). Either leaves `table` null and the dose "not
  // folded", which is a state a panel draws rather than a number it invents.
  if(!axis.dose_table.empty() && axis.edges_MeV.size() == axis.bins + 1)
    axis.table = tally::find_dose_table(axis.dose_table);
  return axis;
}

// Resize without reallocating when the capacity is already there, and zero
// what is reused: this runs inside the merge critical section.
void reset(std::vector<double> &v, std::size_t n) { v.assign(n, 0.0); }

void fill_species(SpeciesSnapshot &into, const SpeciesAxis &axis,
                  const tally::TrackLengthTally *flux)
{
  into.enabled = axis.enabled && flux != nullptr;
  if(!into.enabled)
  {
    into.cells = 0;
    into.bins = axis.bins;
    into.flux.clear();
    into.relative_error.clear();
    into.dose.clear();
    into.dose_available = false;
    return;
  }
  into.cells = flux->regions();
  into.bins = flux->bins();
  reset(into.flux, into.cells * into.bins);
  reset(into.relative_error, into.cells * into.bins);
  for(std::size_t cell = 0; cell < into.cells; ++cell)
    for(std::size_t bin = 0; bin < into.bins; ++bin)
    {
      const std::size_t at = cell * into.bins + bin;
      into.flux[at] = flux->region_flux(cell, bin);
      into.relative_error[at] = flux->region_relative_error(cell, bin);
    }

  // fold_cell_dose's SECOND guard, restated against the tally actually being
  // folded. read_axis has already made this test - against the RunSetup's
  // tally, which is where the edges come from - and this is the same test one
  // seam later, against the callback's. The two tallies are one object for
  // every run an observer can be handed, and the difference only matters if
  // they ever were not: `fold_flux_to_dose` throws on an edge list that is not
  // bins+1, and a throw here is raised inside the merge critical section, where
  // a throwing observer is a RUN failure (G2-D9). The edges cannot be taken
  // from the tally the way the mesh's are - TrackLengthTally keeps them
  // private, which is the whole reason RunInvariants exists - so the pairing is
  // checked where it is used instead. Pinned from the other side, exactly as
  // fold_cell_dose's is: "the invariants come off the compiled run" asserts
  // edges == bins + 1.
  into.dose_available =
      axis.table != nullptr && axis.edges_MeV.size() == into.bins + 1;
  if(!into.dose_available)
  {
    into.dose.clear();
    return;
  }
  reset(into.dose, into.cells);
  // THE SAME FOLD THE ENGINE'S REPORT MAKES, over the same edges and the same
  // per-bin values: `tally::fold_flux_to_dose` is the one definition, and
  // fold_cell_dose calls it with exactly these arguments. That is what makes
  // A7's identity case a comparison rather than a fresh derivation.
  for(std::size_t cell = 0; cell < into.cells; ++cell)
  {
    const double *row = &into.flux[cell * into.bins];
    into.dose[cell] = tally::fold_flux_to_dose(
        axis.edges_MeV, std::span<const double>(row, into.bins), *axis.table);
  }
}

// (row, col) IN THE PLANE -> the grid's (i, j, k), which is
// `sim::write_mesh_slice_csv`'s own mapping INHERITED rather than re-derived
// (C-R6): x cuts (ny, nz), y cuts (nx, nz), z cuts (nx, ny), row outermost. It
// is one function because the sampler, the value walk and the selected voxel
// all need it and three near-identical spellings is how a picture and a CSV
// come to disagree about which cell of the plane is which.
struct GridIjk
{
  std::size_t i = 0, j = 0, k = 0;
};

GridIjk plane_to_grid(sim::MeshAxis axis, std::size_t index, std::size_t row,
                      std::size_t col)
{
  switch(axis)
  {
  case sim::MeshAxis::x:
    return {index, row, col};
  case sim::MeshAxis::y:
    return {row, index, col};
  case sim::MeshAxis::z:
    break;
  }
  return {row, col, index};
}

struct VoxelValue
{
  double value = 0.0;
  double relative_error = 0.0;
};

// ONE VOXEL'S TWO NUMBERS, BY THE WRITER'S OWN TWO RULES, mode for mode: mode
// A's own accumulator, and mode B's spectrum folded with the table the SPEC
// names or energy-integrated when it names none, with the worst relative error
// among the bins that CONTRIBUTED beside it. Nothing here is new arithmetic -
// that is what keeps the identity against `write_mesh_slice_csv` a COMPARISON
// rather than a re-derivation (C-D5).
//
// THE ONE THING THAT DID CHANGE IS WHO OWNS THE SPECTRUM. The engine's
// `voxel_spectrum` returns a `std::vector` and this read it once per voxel,
// which is one heap allocation per voxel inside the merge critical section. The
// bins are read into the caller's scratch instead - the same reads in the same
// order, because that is all `voxel_spectrum` does - so a capped picture costs
// no allocations at all.
//
// THE MODE AND THE EDGES ARE THE TALLY'S OWN, and the invariants' mirrors of
// them are deliberately not consulted: both agree for every run this can be
// handed, both are THROW SITES if they ever did not, and a throw here is raised
// inside the merge critical section where a throwing observer is a RUN failure
// (G2-D9).
VoxelValue read_voxel(const tally::MeshTally &mesh,
                      const RunInvariants &invariants, std::size_t voxel,
                      MeshFillWorkspace &work)
{
  ++work.voxel_reads;
  VoxelValue out;
  if(mesh.mode() != tally::MeshMode::EnergyBinned)
  {
    out.value = mesh.voxel_flux(voxel);
    out.relative_error = mesh.voxel_relative_error(voxel);
    return out;
  }

  const std::size_t bins = mesh.bins();
  if(work.spectrum.size() != bins)
    work.spectrum.assign(bins, 0.0);
  for(std::size_t bin = 0; bin < bins; ++bin)
    work.spectrum[bin] = mesh.voxel_flux(voxel, bin);
  work.bin_reads += bins;

  const std::span<const double> spectrum(work.spectrum.data(), bins);
  out.value = invariants.mesh_table != nullptr
                  ? tally::fold_flux_to_dose(mesh.energy_edges(), spectrum,
                                             *invariants.mesh_table)
                  : std::accumulate(spectrum.begin(), spectrum.end(), 0.0);
  double worst = 0.0;
  for(std::size_t bin = 0; bin < bins; ++bin)
    if(work.spectrum[bin] > 0.0)
    {
      worst = std::max(worst, mesh.voxel_relative_error(voxel, bin));
      ++work.bin_reads;
    }
  out.relative_error = worst;
  return out;
}

// Clear a selected voxel back to "nothing selected" while KEEPING the vectors'
// capacity - the `reset` rule above, applied to the payload that is refilled
// every callback.
void clear_selected(MeshVoxelSnapshot &into)
{
  into.available = false;
  into.row = into.col = 0;
  into.i = into.j = into.k = 0;
  into.x_cm = into.y_cm = into.z_cm = 0.0;
  into.value = 0.0;
  into.relative_error = 0.0;
  into.spectrum_available = false;
  into.spectrum.clear();
  into.spectrum_relative_error.clear();
  into.spectrum_note.clear();
  into.worst_contributing_relative_error = 0.0;
}

// THE SELECTED VOXEL, EXACTLY AND INDEPENDENTLY OF THE PICTURE (C-D4). Read
// after the picture and never through it: `row` and `col` are the ORIGINAL
// in-plane indices, so a voxel the sampler skipped is copied here all the same,
// which is what keeps a later picking seam honest.
void fill_selected_voxel(MeshVoxelSnapshot &into, const tally::MeshTally &mesh,
                         const RunInvariants &invariants,
                         const MeshSliceSnapshot &slice,
                         const MeshVoxelSelection &selection,
                         MeshFillWorkspace &work)
{
  if(!selection.selected || selection.row >= slice.rows ||
     selection.col >= slice.cols)
    return; // an unselected payload, which is the answer to both questions

  const GridIjk at =
      plane_to_grid(slice.axis, slice.index, selection.row, selection.col);
  const std::size_t voxel = mesh.grid().index(at.i, at.j, at.k);
  const VoxelValue read = read_voxel(mesh, invariants, voxel, work);

  into.available = true;
  into.row = selection.row;
  into.col = selection.col;
  into.i = at.i;
  into.j = at.j;
  into.k = at.k;
  // THE CSV's OWN CALL for its x_cm/y_cm/z_cm columns, so a panel naming a
  // voxel and a file naming it cannot drift (C-D4).
  const core::Vec3 centre = mesh.grid().voxel_centre(at.i, at.j, at.k);
  into.x_cm = centre.x;
  into.y_cm = centre.y;
  into.z_cm = centre.z;
  into.value = read.value;
  into.relative_error = read.relative_error;

  if(mesh.mode() != tally::MeshMode::EnergyBinned)
  {
    // THE ENGINE'S REFUSAL, ANSWERED RATHER THAN PROVOKED: `voxel_spectrum`
    // throws for a mode-A tally by design, and it is never called on one. What
    // a panel gets instead is the same sentence's content as DATA.
    into.spectrum_note =
        "this is a response-weighted (mode A) mesh: one number per voxel and "
        "no spectrum. A scenario built with energy edges (mode B) carries one.";
    return;
  }

  // `read_voxel` has just left this voxel's spectrum in the scratch, bin for
  // bin - the same reads the fold above was made of, so the spectrum a panel
  // draws and the value beside it are one reading of the tally and not two.
  const std::size_t bins = mesh.bins();
  into.spectrum_available = true;
  into.spectrum.assign(work.spectrum.begin(), work.spectrum.end());
  into.spectrum_relative_error.assign(bins, 0.0);
  for(std::size_t bin = 0; bin < bins; ++bin)
    into.spectrum_relative_error[bin] = mesh.voxel_relative_error(voxel, bin);
  work.bin_reads += bins;
  into.worst_contributing_relative_error = read.relative_error;
}

} // namespace

std::size_t sampled_index(std::size_t total, std::size_t shown, std::size_t at)
{
  // ONE SPREAD RULE, and its two degenerate inputs answered rather than divided
  // by. With one position to show there is no "first and last" to be had, so it
  // is the first - which is also what keeps the rule monotone in `shown`.
  if(total == 0 || shown == 0)
    return 0;
  if(shown == 1)
    return 0;
  if(shown >= total)
    return at < total ? at : total - 1;
  // STRICTLY INCREASING BY CONSTRUCTION: consecutive positions differ by
  // (total - 1) / (shown - 1) >= 1 in exact arithmetic, and the floor of a
  // sequence rising by at least one is strictly increasing. First is 0 and last
  // is total - 1, so the plane's two extremes are always represented.
  return at * (total - 1) / (shown - 1);
}

MeshDisplayExtent choose_mesh_display(std::size_t rows, std::size_t cols,
                                      std::size_t budget)
{
  MeshDisplayExtent out;
  if(rows == 0 || cols == 0)
    return out;
  if(budget == 0)
    return out; // an empty picture, which is a legitimate request (C-D3)

  // THE WHOLE PLANE WHEN IT FITS, and the product is computed in a way that
  // cannot wrap on the way to finding out: a mesh's voxel count is bounded by
  // its accumulator cap, but `rows * cols` is arithmetic on values a caller
  // supplies and the one number a reader cannot check by hand is exactly the
  // one that would then be nonsense.
  if(budget == kNoDisplayCap || rows <= budget / cols)
    return {rows, cols};

  // AS SQUARE AS THE PLANE ALLOWS, with neither extent allowed to fall to zero
  // while the other has room. `side` is floor(sqrt(budget)) and is at least 1,
  // because budget >= 1 here. Seeded from the floating-point root and then
  // CORRECTED with integer arithmetic, because a double's root can land either
  // side of the true one for a large budget and this is an exact quantity.
  std::size_t side =
      static_cast<std::size_t>(std::sqrt(static_cast<double>(budget)));
  if(side == 0)
    side = 1;
  while(side > 1 && side > budget / side)
    --side;
  while((side + 1) <= budget / (side + 1))
    ++side;

  if(rows <= side)
    out = {rows, std::min(cols, budget / rows)};
  else if(cols <= side)
    out = {std::min(rows, budget / cols), cols};
  else
    out = {side, std::min(cols, budget / side)};
  return out;
}

const SpeciesAxis &RunInvariants::axis(ParticleType species) const
{
  switch(species)
  {
  case ParticleType::neutron:
    return neutron;
  case ParticleType::electron:
  case ParticleType::positron:
    return electron;
  case ParticleType::photon:
    break;
  }
  return photon;
}

const SpeciesSnapshot &RunSnapshot::species(ParticleType s) const
{
  switch(s)
  {
  case ParticleType::neutron:
    return neutron;
  case ParticleType::electron:
  case ParticleType::positron:
    return electron;
  case ParticleType::photon:
    break;
  }
  return photon;
}

RunInvariants read_invariants(const sim::RunSetup &setup,
                              std::uint64_t n_histories, std::uint64_t chunk)
{
  const sim::Scenario &scenario = setup.scenario();
  RunInvariants inv;
  inv.scene = read_run_scene(setup, 0);
  inv.scenario_name = scenario.name;

  const std::size_t cells = setup.cell_volumes().size();
  inv.cell_labels.reserve(cells);
  inv.cell_materials.reserve(cells);
  inv.cell_volumes = setup.cell_volumes();
  for(std::size_t c = 0; c < cells; ++c)
  {
    inv.cell_labels.push_back(
        c < scenario.shells.size() ? scenario.shells[c].label : std::string());
    inv.cell_materials.push_back(setup.cell_material(c).name());
  }

  inv.photon = read_axis(setup, ParticleType::photon, scenario.tallies.photon);
  inv.neutron =
      read_axis(setup, ParticleType::neutron, scenario.tallies.neutron);
  inv.electron =
      read_axis(setup, ParticleType::electron, scenario.tallies.electron);
  inv.deposition = setup.tallies().deposition() != nullptr;

  if(const tally::MeshTally *mesh = setup.tallies().mesh(); mesh != nullptr)
  {
    const sim::MeshTallySpec &spec = scenario.tallies.mesh;
    inv.has_mesh = true;
    inv.mesh_nx = mesh->grid().nx();
    inv.mesh_ny = mesh->grid().ny();
    inv.mesh_nz = mesh->grid().nz();
    inv.mesh_bins = mesh->bins();
    inv.mesh_energy_binned = mesh->mode() == tally::MeshMode::EnergyBinned;
    inv.mesh_edges_MeV = spec.edges_MeV;
    if(!spec.dose_table.empty())
      inv.mesh_table = tally::find_dose_table(spec.dose_table);
    inv.mesh_quantity = sim::mesh_quantity(setup);
  }

  // The track picture's intensity range (G6d-D3), off the scenario and not off
  // any payload. Read whether or not this run records - a panel that says
  // "recording off" still says what the range WOULD be, and a case can drive
  // the rule with no recorder at all.
  inv.source_top_MeV = scenario.source.spectrum == sim::SpectrumKind::watt
                           ? scenario.source.watt_e_max_MeV
                           : scenario.source.energy_MeV;
  inv.energy_cutoff_MeV = scenario.physics.energy_cutoff_MeV;

  if(const transport::TrackRecorder *recorder = setup.recorder();
     recorder != nullptr)
  {
    inv.has_tracks = true;
    inv.track_caps = recorder->caps();
    // G4-D15's formula: recording is gated on the history index and chunks
    // merge in ascending order, so the set is complete once chunk
    // (min(max_histories, n_histories) - 1) / chunk has merged. The `min` is
    // not pedantry - a run shorter than its own history gate records to its
    // LAST chunk, and there the property arrives with the final callback.
    // Both degenerate inputs are answered rather than left to underflow: a run
    // of no histories records nothing (frozen from the start), and a chunk of
    // zero is a run the engine refuses outright.
    const std::uint64_t gate =
        std::min<std::uint64_t>(inv.track_caps.max_histories, n_histories);
    inv.track_freeze_chunk = (gate == 0 || chunk == 0) ? 0 : (gate - 1) / chunk;
  }
  return inv;
}

void fill_snapshot(RunSnapshot &into, const RunInvariants &invariants,
                   const sim::RunProgress &progress,
                   const transport::Tallies &tallies,
                   const SnapshotRequest &request, MeshFillWorkspace &work)
{
  into.run_id = invariants.scene.id;
  into.progress = progress;

  fill_species(into.photon, invariants.photon,
               flux_slot(tallies, ParticleType::photon));
  fill_species(into.neutron, invariants.neutron,
               flux_slot(tallies, ParticleType::neutron));
  fill_species(into.electron, invariants.electron,
               flux_slot(tallies, ParticleType::electron));

  const tally::EnergyDepositionTally *deposition = tallies.deposition;
  into.deposition_available = deposition != nullptr;
  if(deposition == nullptr)
  {
    into.deposited_MeV.clear();
    into.deposited_relative_error.clear();
    into.deposited_fom.clear();
    into.deposited_max_score.clear();
  }
  else
  {
    // THE TALLY'S OWN REGION COUNT, not the invariants' cell count. They agree
    // for every scenario compile() builds - a TallySet takes the same volume
    // column - and the read is inside the merge critical section, where being
    // wrong is an out-of-range throw and a throw is a RUN failure (G2-D9). An
    // index taken from the object being indexed cannot be the one that is
    // wrong.
    const std::size_t cells = deposition->regions();
    reset(into.deposited_MeV, cells);
    reset(into.deposited_relative_error, cells);
    reset(into.deposited_fom, cells);
    reset(into.deposited_max_score, cells);
    for(std::size_t c = 0; c < cells; ++c)
    {
      // THE ENGINE'S OWN FUNCTIONS, called rather than re-spelled (G5c-D3).
      // `figure_of_merit` is `1/(R^2 T)` and lives on the accumulator; the
      // elapsed seconds it takes are the RUN's own, which is what
      // `progress.seconds` is - and on the final callback that is
      // `RunResult::seconds` to the bit, because the driver hands the observer
      // its own figure rather than letting it read the clock again. So the
      // FOM in the last snapshot IS the FOM `write_cell_table` prints for the
      // finished run, which is what makes A7's identity a comparison.
      const tally::MomentAccumulator &scores = deposition->results(c);
      into.deposited_MeV[c] = deposition->deposited(c);
      into.deposited_relative_error[c] = deposition->relative_error(c);
      into.deposited_fom[c] = scores.figure_of_merit(progress.seconds);
      into.deposited_max_score[c] = scores.max_score();
    }
  }

  fill_mesh_slice(into.mesh, invariants, mesh_slot(tallies), request, work);
}

std::size_t mesh_planes(const RunInvariants &invariants, sim::MeshAxis axis)
{
  if(!invariants.has_mesh)
    return 0;
  switch(axis)
  {
  case sim::MeshAxis::x:
    return invariants.mesh_nx;
  case sim::MeshAxis::y:
    return invariants.mesh_ny;
  case sim::MeshAxis::z:
    break;
  }
  return invariants.mesh_nz;
}

void fill_mesh_slice(MeshSliceSnapshot &into, const RunInvariants &invariants,
                     const tally::MeshTally *mesh,
                     const SnapshotRequest &request, MeshFillWorkspace &work)
{
  work.voxel_reads = 0;
  work.bin_reads = 0;
  into.available = false;
  into.axis = request.mesh_axis;
  into.index = request.mesh_index;
  into.rows = 0;
  into.cols = 0;
  into.shown_rows = 0;
  into.shown_cols = 0;
  into.sampled = false;
  into.value.clear();
  into.relative_error.clear();
  into.row_index.clear();
  into.col_index.clear();
  clear_selected(into.selected);
  into.planes = mesh_planes(invariants, request.mesh_axis);

  if(mesh == nullptr)
    return;
  // A MASTER MID-FOLD IS NOT ALWAYS READABLE, and this must not be found out
  // by throwing. Every MeshTally reader refuses an unsettled accumulator
  // (sparse_history_accumulator.hpp), and an exception raised here would be
  // raised inside the merge critical section, where a throwing observer is a
  // RUN failure (G2-D9). A merge settles the master, so this is true on every
  // ordinary callback; where it is not, the answer is a slice that is not
  // available yet, which is exactly what the out-of-range request below gets.
  if(!mesh->settled())
    return;

  const tally::MeshGrid &grid = mesh->grid();
  // The in-plane extents and where the index goes, as ONE mapping rather than
  // three near-identical loops - `sim::write_mesh_slice_csv`'s own shape, so
  // that "row outermost" means the same thing in the panel and in the CSV.
  //
  // THE BOUND IS THE GRID'S OWN, taken from the tally being read rather than
  // from the invariants beside it. The two agree for every run this can be
  // handed, and the difference only matters if they ever did not: the walk
  // below indexes the grid, and an out-of-range index there is a throw inside
  // the merge critical section, where a throwing observer is a RUN failure
  // (G2-D9). `planes` above is the invariants' answer because a panel needs it
  // even when there is no tally to ask.
  std::size_t planes = 0;
  switch(request.mesh_axis)
  {
  case sim::MeshAxis::x:
    planes = grid.nx();
    into.rows = grid.ny();
    into.cols = grid.nz();
    break;
  case sim::MeshAxis::y:
    planes = grid.ny();
    into.rows = grid.nx();
    into.cols = grid.nz();
    break;
  case sim::MeshAxis::z:
    planes = grid.nz();
    into.rows = grid.nx();
    into.cols = grid.ny();
    break;
  }
  if(request.mesh_index >= planes)
  {
    into.rows = 0;
    into.cols = 0;
    return;
  }

  // THE INDICES FIRST, AND NOTHING READ UNTIL THEY EXIST (C-D3). This is what
  // bounds the work: the sampler decides which voxels are in the picture, and
  // only those are ever asked of the tally. Copying the plane and shrinking it
  // afterwards would leave G6-R7's unbounded walk exactly where it was.
  const MeshDisplayExtent shown =
      choose_mesh_display(into.rows, into.cols, request.max_display_voxels);
  into.shown_rows = shown.rows;
  into.shown_cols = shown.cols;
  into.sampled = shown.rows != into.rows || shown.cols != into.cols;

  into.row_index.assign(shown.rows, 0);
  for(std::size_t a = 0; a < shown.rows; ++a)
    into.row_index[a] = sampled_index(into.rows, shown.rows, a);
  into.col_index.assign(shown.cols, 0);
  for(std::size_t b = 0; b < shown.cols; ++b)
    into.col_index[b] = sampled_index(into.cols, shown.cols, b);

  reset(into.value, shown.rows * shown.cols);
  reset(into.relative_error, shown.rows * shown.cols);
  for(std::size_t a = 0; a < shown.rows; ++a)
    for(std::size_t b = 0; b < shown.cols; ++b)
    {
      // EACH SHOWN ENTRY IS AN ACTUAL VOXEL'S VALUE AND R - no averaging of
      // moments, no invented error bar, and no claim that a sampled plane
      // preserves an integral (C-D3). What a sampled picture is a part of is
      // carried beside it rather than smoothed away.
      const GridIjk at = plane_to_grid(request.mesh_axis, request.mesh_index,
                                       into.row_index[a], into.col_index[b]);
      const VoxelValue read =
          read_voxel(*mesh, invariants, grid.index(at.i, at.j, at.k), work);
      into.value[a * shown.cols + b] = read.value;
      into.relative_error[a * shown.cols + b] = read.relative_error;
    }

  // AND THE ONE VOXEL THE REQUEST NAMED, EXACTLY, whether or not the sampler
  // showed it (C-D4).
  fill_selected_voxel(into.selected, *mesh, invariants, into, request.voxel,
                      work);
  into.available = true;
}

void decimate_tracks(TracksSnapshot &into,
                     const transport::TrackRecorder &recorder,
                     std::size_t max_tracks)
{
  const std::vector<transport::Track> &tracks = recorder.tracks();
  const std::vector<transport::TrackVertex> &vertices = recorder.vertices();

  // THE TOTALS FIRST, and unconditionally: they are what makes a decimated
  // picture honest, so they are recorded before anything can return early.
  into.total_tracks = tracks.size();
  into.total_vertices = vertices.size();
  into.tracks_dropped = recorder.tracks_dropped();
  into.vertices_dropped = recorder.vertices_dropped();

  const std::size_t keep = std::min(max_tracks, tracks.size());
  into.tracks.clear();
  into.vertices.clear();
  into.tracks.reserve(keep);
  // BOTH OUTPUTS ARE RESERVED, not just the small one. This runs inside the
  // merge critical section, so growing the vertex array by doubling would put
  // several reallocations and copies of the whole picture in the window every
  // worker waiting to fold is paying for - which is the cost G5-O3 is about,
  // and the same reason `reset` above assigns into existing capacity. One pass
  // over at most `keep` tracks buys the exact figure.
  std::size_t vertices_kept = 0;
  for(std::size_t t = 0; t < keep; ++t)
    vertices_kept += tracks[t].vertex_count;
  into.vertices.reserve(vertices_kept);

  // A PREFIX OF THE RECORDER'S OWN ORDER, which is ascending history (G4-D6) -
  // never every k-th and never a sample. That order is a function of the caps
  // alone, so a track drawn at 10% of the run is in the same place at 100% and
  // the picture does not reshuffle itself as the run grows.
  for(std::size_t t = 0; t < keep; ++t)
  {
    const transport::Track &track = tracks[t];
    TracksSnapshot::Track kept;
    kept.history = track.history;
    kept.species = track.species;
    kept.end = track.end;
    kept.truncated = track.truncated;
    kept.start_weight = track.start_weight;
    kept.first_vertex = into.vertices.size();
    kept.vertex_count = track.vertex_count;
    into.tracks.push_back(kept);
    into.vertices.insert(
        into.vertices.end(),
        vertices.begin() + static_cast<std::ptrdiff_t>(track.first_vertex),
        vertices.begin() + static_cast<std::ptrdiff_t>(track.first_vertex +
                                                       track.vertex_count));
  }
}

} // namespace nse::app
