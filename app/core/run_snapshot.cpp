#include "run_snapshot.hpp"

#include "nse/tally/dose_tables.hpp"
#include "nse/tally/energy_deposition_tally.hpp"
#include "nse/tally/mesh_grid.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/tally/moment_accumulator.hpp"
#include "nse/tally/track_length_tally.hpp"

#include <algorithm>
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

} // namespace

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
                   const SnapshotRequest &request)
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

  fill_mesh_slice(into.mesh, invariants, mesh_slot(tallies), request);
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
                     const SnapshotRequest &request)
{
  into.available = false;
  into.axis = request.mesh_axis;
  into.index = request.mesh_index;
  into.rows = 0;
  into.cols = 0;
  into.value.clear();
  into.relative_error.clear();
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

  reset(into.value, into.rows * into.cols);
  reset(into.relative_error, into.rows * into.cols);
  for(std::size_t a = 0; a < into.rows; ++a)
    for(std::size_t b = 0; b < into.cols; ++b)
    {
      const std::size_t i =
          request.mesh_axis == sim::MeshAxis::x ? request.mesh_index : a;
      const std::size_t j = request.mesh_axis == sim::MeshAxis::x ? a
                            : request.mesh_axis == sim::MeshAxis::y
                                ? request.mesh_index
                                : b;
      const std::size_t k =
          request.mesh_axis == sim::MeshAxis::z ? request.mesh_index : b;
      const std::size_t voxel = grid.index(i, j, k);
      const std::size_t at = a * into.cols + b;

      // THE SAME `value` THE MESH SLICE CSV WRITES, mode for mode: mode A's own
      // number, and mode B's spectrum folded with the table the SPEC names or
      // energy-integrated when it names none. The error bar for a folded
      // spectrum is the worst among the bins that contributed - not a bound on
      // the folded value's own error, and not claimed to be one, but a real
      // error bar of a real quantity (sim::write_mesh_slice_csv says the rest).
      // Pinned against that writer at A7, which is where the identity case
      // lives.
      //
      // THE MODE AND THE EDGES ARE THE TALLY'S OWN, for the reason the bound
      // above is: both have a mirror in the invariants beside them, both agree
      // for every run this can be handed, and both are THROW SITES if they ever
      // did not - `voxel_spectrum` refuses a mode-A tally by design, and
      // `fold_flux_to_dose` refuses an edge list that is not bins+1. A throw
      // here is raised inside the merge critical section, where a throwing
      // observer is a RUN failure (G2-D9). A mode-B tally is built as
      // MeshTally(grid, spec.edges_MeV), so its own edges ARE the spec's and
      // its constructor has already checked them against its bin count; asking
      // it rather than the copy removes the question instead of guarding it.
      // `mesh_energy_binned` and `mesh_edges_MeV` stay on the invariants
      // because a panel needs the mode and the fold grid to LABEL an axis, with
      // no tally to ask.
      if(mesh->mode() != tally::MeshMode::EnergyBinned)
      {
        into.value[at] = mesh->voxel_flux(voxel);
        into.relative_error[at] = mesh->voxel_relative_error(voxel);
      }
      else
      {
        const std::vector<double> spectrum = mesh->voxel_spectrum(voxel);
        into.value[at] =
            invariants.mesh_table != nullptr
                ? tally::fold_flux_to_dose(mesh->energy_edges(), spectrum,
                                           *invariants.mesh_table)
                : std::accumulate(spectrum.begin(), spectrum.end(), 0.0);
        double worst = 0.0;
        for(std::size_t bin = 0; bin < mesh->bins(); ++bin)
          if(spectrum[bin] > 0.0)
            worst = std::max(worst, mesh->voxel_relative_error(voxel, bin));
        into.relative_error[at] = worst;
      }
    }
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
