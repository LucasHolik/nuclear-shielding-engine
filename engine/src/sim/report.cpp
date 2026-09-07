#include "nse/sim/report.hpp"

#include "nse/tally/dose.hpp"
#include "nse/tally/dose_tables.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/transport/track_recorder.hpp"
#include "sim/classic_locale.hpp"

#include <algorithm>
#include <iomanip>
#include <locale>
#include <numeric>
#include <ostream>
#include <span>
#include <sstream>
#include <vector>

namespace nse::sim
{

namespace
{

using detail::ImbueClassic;
using transport::ParticleType;

const char *species_name(ParticleType species)
{
  switch(species)
  {
  case ParticleType::photon:
    return "photon";
  case ParticleType::electron:
    return "electron";
  case ParticleType::positron:
    return "positron";
  case ParticleType::neutron:
    return "neutron";
  }
  return "unknown";
}

const FluxTallySpec &flux_spec(const RunSetup &setup, ParticleType species)
{
  const TallySpec &t = setup.scenario().tallies;
  switch(species)
  {
  case ParticleType::neutron:
    return t.neutron;
  case ParticleType::electron:
  case ParticleType::positron:
    return t.electron;
  case ParticleType::photon:
    break;
  }
  return t.photon;
}

// Every DOUBLE this module prints goes through here: full precision for the
// CSV interchange columns, and always the classic locale. The integers -
// history counts, seeds, cell and bin indices - go straight to the caller's
// stream, so each public writer opens with an ImbueClassic guard; between the
// two, nothing this module emits can pick up a comma decimal point or a
// thousands separator.
std::string number(double v, int precision)
{
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::setprecision(precision) << v;
  return out.str();
}
std::string full(double v) { return number(v, 17); }
std::string brief(double v) { return number(v, 6); }

// A CSV field, quoted when it carries any byte the format reserves: a comma,
// a quote, or a line break (RFC 4180's rule, not a subset of it).
//
// TWO of the columns are user text, not one: a shell's label, and a material's
// name - which comes from the file too whenever the shell declares an inline
// composition, and is only engine-controlled for a preset. Both go through
// here.
//
// The line-break half is unreachable today and is here so that it stays that
// way by construction rather than by a rule three seams away: R2 restricts
// labels and inline material names to PRINTABLE ASCII, which excludes CR and
// LF, and a RunSetup only exists downstream of validate(). Were that relaxed,
// a label with a newline would not throw - it would silently split one CSV row
// into two, and a consumer would read a broken file as a good one. The pairing
// is pinned from the other side by the refusal cases in test_report.cpp.
std::string csv_field(const std::string &text)
{
  if(text.find_first_of(",\"\n\r") == std::string::npos)
    return text;
  std::string quoted = "\"";
  for(char c : text)
  {
    if(c == '"')
      quoted += '"';
    quoted += c;
  }
  return quoted + '"';
}

const std::string &cell_label(const RunSetup &setup, std::size_t cell)
{
  return setup.scenario().shells[cell].label;
}

double integrated_flux(const tally::TrackLengthTally &t, std::size_t cell)
{
  double sum = 0.0;
  for(std::size_t b = 0; b < t.bins(); ++b)
    sum += t.region_flux(cell, b);
  return sum;
}

} // namespace

DoseResult fold_cell_dose(const RunSetup &setup, ParticleType species,
                          std::size_t cell)
{
  DoseResult out;
  const tally::TrackLengthTally *flux = setup.tallies().flux(species);
  const FluxTallySpec &spec = flux_spec(setup, species);
  if(flux == nullptr || spec.dose_table.empty())
    return out;
  const tally::FluxToDoseTable *table = tally::find_dose_table(spec.dose_table);
  if(table == nullptr)
    return out; // validate() rules this out; a report never throws

  // The third thing this declines rather than throws on, and the only one a
  // caller reaches: `cell` is a raw index the caller chooses, and every
  // accessor below indexes an unchecked vector with it. Past the last cell the
  // reads are out of bounds and the fold returns a plausible-looking dose
  // built from whatever is next in memory - worse than a crash, because a
  // number with no error bar looks like a result.
  if(cell >= flux->regions())
    return out;

  // Same belt and braces, for the other throw site in fold_flux_to_dose. It
  // wants bins+1 edges, and the two agree only because R17 refuses an ENABLED
  // tally with fewer than two edges: TrackLengthTally treats an empty edge
  // list as one total-flux bin (a documented mode of that class), so a tally
  // built without edges would arrive here with 1 bin and 0 edges and throw
  // invalid_argument out of a function this header promises cannot throw.
  // Unreachable today, and deliberately not left depending on a rule three
  // seams away staying exactly as strict as it is now. The pairing is pinned
  // from the other side by "a compiled flux tally has bins+1 edges" in
  // test_run_setup.cpp, which goes red if R17 is ever relaxed.
  if(spec.edges_MeV.size() != flux->bins() + 1)
    return out;

  std::vector<double> per_bin(flux->bins());
  for(std::size_t b = 0; b < flux->bins(); ++b)
    per_bin[b] = flux->region_flux(cell, b);
  out.available = true;
  out.table = spec.dose_table;
  out.value = tally::fold_flux_to_dose(spec.edges_MeV, per_bin, *table);
  return out;
}

void write_run_summary(std::ostream &out, const RunSetup &setup,
                       const RunResult &result)
{
  const ImbueClassic classic(out);
  const Scenario &s = setup.scenario();
  out << "scenario   : " << s.name << '\n'
      << "seed       : " << s.seed << '\n'
      << "histories  : " << result.histories;
  // A cancelled run says so where its history count is read, not three lines
  // down: the count IS the thing the cancellation changed.
  if(result.cancelled)
    out << " of " << result.histories_requested << " requested (cancelled)";
  out << '\n'
      // The reduction's own parameters (G2-D10). `chunk` is here because it
      // selects the summation order and a report that does not carry it cannot
      // be reproduced from its own contents; `threads` is here because it
      // explains the wall clock below and, through it, the FOM (G2-D11).
      << "reduction  : chunk " << result.chunk << ", threads " << result.threads
      << "  (FOM is wall-clock based - compare it only at equal thread "
         "counts)\n"
      << "wall clock : " << brief(result.seconds) << " s";
  // No histories means no per-history rate. Dividing by a substituted 1 avoids
  // the 0/0 but prints the whole wall clock as "ms/history", which is a number
  // the run did not measure; saying nothing is the honest answer.
  if(result.seconds > 0.0 && result.histories > 0)
  {
    const double ms_per_history =
        1e3 * result.seconds / static_cast<double>(result.histories);
    out << "  (" << brief(ms_per_history) << " ms/history)";
  }
  out << "\n\nenergy audit (ensemble means, MeV per history)\n"
      << "  source        : " << brief(result.mean_source_energy) << '\n'
      << "  q released    : " << brief(result.mean_q_released) << '\n'
      << "  deposited     : " << brief(result.mean_deposited_energy) << '\n'
      << "  escaped       : " << brief(result.mean_escaped_energy) << '\n'
      << "  residual      : " << brief(result.energy_balance_residual())
      << '\n';
}

void write_cell_table(std::ostream &out, const RunSetup &setup,
                      const RunResult &result)
{
  const ImbueClassic classic(out);
  const tally::EnergyDepositionTally *dep = setup.tallies().deposition();
  const ParticleType kSpecies[] = {ParticleType::photon, ParticleType::neutron,
                                   ParticleType::electron};

  out << "\nper-cell results\n";
  for(std::size_t cell = 0; cell < setup.cell_volumes().size(); ++cell)
  {
    out << "  [" << cell << "] " << cell_label(setup, cell) << "  ("
        << setup.cell_material(cell).name() << ", "
        << brief(setup.cell_volumes()[cell]) << " cm^3)\n";
    if(dep != nullptr)
      out << "      deposited : " << brief(dep->deposited(cell))
          << " MeV/history  (R = " << brief(dep->relative_error(cell))
          << ", FOM = "
          << brief(dep->results(cell).figure_of_merit(result.seconds)) << ")\n";
    for(ParticleType species : kSpecies)
    {
      const tally::TrackLengthTally *flux = setup.tallies().flux(species);
      if(flux == nullptr)
        continue;
      out << "      " << species_name(species)
          << " flux : " << brief(integrated_flux(*flux, cell))
          << " /cm^2/history\n";
      const DoseResult dose = fold_cell_dose(setup, species, cell);
      if(dose.available)
        out << "      " << species_name(species)
            << " dose : " << brief(dose.value) << " (" << dose.table
            << ") per history\n";
    }
  }
}

void write_spectrum(std::ostream &out, const RunSetup &setup,
                    ParticleType species)
{
  const ImbueClassic classic(out);
  const tally::TrackLengthTally *flux = setup.tallies().flux(species);
  if(flux == nullptr)
    return;
  const FluxTallySpec &spec = flux_spec(setup, species);

  out << '\n' << species_name(species) << " spectrum (flux /cm^2/history)\n";
  for(std::size_t cell = 0; cell < flux->regions(); ++cell)
  {
    out << "  [" << cell << "] " << cell_label(setup, cell) << '\n';
    for(std::size_t b = 0; b < flux->bins(); ++b)
      out << "      " << brief(spec.edges_MeV[b]) << " - "
          << brief(spec.edges_MeV[b + 1])
          << " MeV : " << brief(flux->region_flux(cell, b))
          << "  (R = " << brief(flux->region_relative_error(cell, b)) << ")\n";
  }
}

void write_report(std::ostream &out, const RunSetup &setup,
                  const RunResult &result)
{
  // Guarded like the rest even though it only delegates: "every public writer
  // opens with the guard" is a rule a later edit can follow, "this one does
  // not need it yet" is not.
  const ImbueClassic classic(out);
  write_run_summary(out, setup, result);
  write_cell_table(out, setup, result);
  write_spectrum(out, setup, ParticleType::photon);
  write_spectrum(out, setup, ParticleType::neutron);
  write_spectrum(out, setup, ParticleType::electron);
}

void write_spectrum_csv(std::ostream &out, const RunSetup &setup,
                        ParticleType species)
{
  const ImbueClassic classic(out);
  out << "cell,label,bin,e_lo_MeV,e_hi_MeV,flux_per_cm2_per_history,rel_error"
      << '\n';
  const tally::TrackLengthTally *flux = setup.tallies().flux(species);
  if(flux == nullptr)
    return;
  const FluxTallySpec &spec = flux_spec(setup, species);
  for(std::size_t cell = 0; cell < flux->regions(); ++cell)
    for(std::size_t b = 0; b < flux->bins(); ++b)
      out << cell << ',' << csv_field(cell_label(setup, cell)) << ',' << b
          << ',' << full(spec.edges_MeV[b]) << ','
          << full(spec.edges_MeV[b + 1]) << ','
          << full(flux->region_flux(cell, b)) << ','
          << full(flux->region_relative_error(cell, b)) << '\n';
}

void write_deposition_csv(std::ostream &out, const RunSetup &setup)
{
  const ImbueClassic classic(out);
  out << "cell,label,material,volume_cm3,deposited_MeV_per_history,rel_error"
      << '\n';
  const tally::EnergyDepositionTally *dep = setup.tallies().deposition();
  if(dep == nullptr)
    return;
  for(std::size_t cell = 0; cell < setup.cell_volumes().size(); ++cell)
    out << cell << ',' << csv_field(cell_label(setup, cell)) << ','
        << csv_field(setup.cell_material(cell).name()) << ','
        << full(setup.cell_volumes()[cell]) << ',' << full(dep->deposited(cell))
        << ',' << full(dep->relative_error(cell)) << '\n';
}

std::string mesh_quantity(const RunSetup &setup)
{
  if(setup.tallies().mesh() == nullptr)
    return "none";
  const MeshTallySpec &spec = setup.scenario().tallies.mesh;
  // A FUNCTION OF THE MODE AND THE TABLE, and of nothing else - which is what
  // lets this row sit on the summary CSV with no new plumbing. Note that both
  // modes give the SAME answer for the same table: that is V-P9c's identity,
  // visible in the file.
  if(spec.dose_table.empty())
    return "flux_per_cm2_per_history";
  return "dose_per_history_" + spec.dose_table;
}

void write_mesh_slice_csv(std::ostream &out, const RunSetup &setup,
                          MeshAxis axis, std::size_t index)
{
  const ImbueClassic classic(out);
  out << "i,j,axis,slice_index,x_cm,y_cm,z_cm,value,rel_error" << '\n';
  const tally::MeshTally *mesh = setup.tallies().mesh();
  if(mesh == nullptr)
    return;
  const tally::MeshGrid &g = mesh->grid();

  // The two IN-PLANE extents, and where `index` goes. Written as a mapping
  // rather than as three near-identical loops so that "i outermost" means one
  // thing whichever axis was cut.
  const char *axis_name = "z";
  std::size_t outer = 0, inner = 0;
  switch(axis)
  {
  case MeshAxis::x:
    axis_name = "x";
    outer = g.ny();
    inner = g.nz();
    if(index >= g.nx())
      return;
    break;
  case MeshAxis::y:
    axis_name = "y";
    outer = g.nx();
    inner = g.nz();
    if(index >= g.ny())
      return;
    break;
  case MeshAxis::z:
    outer = g.nx();
    inner = g.ny();
    if(index >= g.nz())
      return;
    break;
  }

  // Mode B folds with the table the SPEC names (G3c-D3): a mode-B tally's own
  // response is empty by construction. Same two-branch shape as fold_cell_dose
  // for the per-cell spectra, and this header promises the same thing that one
  // does - a report never throws - but it earns it differently, and the
  // difference is worth stating because fold_cell_dose carries a GUARD here
  // and this does not.
  //
  // fold_flux_to_dose has two throw sites: a midpoint outside the table's
  // coverage, and an edge list that is not bins+1. The first is R30's, in both
  // cases. The second is where they part. A TrackLengthTally treats an empty
  // edge list as one total-flux bin, so its bins and its spec's edges can
  // genuinely disagree, and only R17 - three seams away - stands in the way;
  // fold_cell_dose therefore checks rather than trusting it. A mode-B MeshTally
  // has no such mode: it is built as MeshTally(grid, spec.edges_MeV) in
  // tally_set.cpp, so bins() IS edges.size() - 1 in the same expression that
  // reads the spec, and the constructor refuses fewer than two edges outright.
  // There is no rule to depend on, so there is nothing to guard against, and an
  // unreachable-by-construction branch with a comment explaining that it is
  // unreachable would be worse than the invariant said once.
  const MeshTallySpec &spec = setup.scenario().tallies.mesh;
  const tally::FluxToDoseTable *table =
      spec.dose_table.empty() ? nullptr
                              : tally::find_dose_table(spec.dose_table);

  for(std::size_t a = 0; a < outer; ++a)
    for(std::size_t b = 0; b < inner; ++b)
    {
      const std::size_t i = axis == MeshAxis::x ? index : a;
      const std::size_t j = axis == MeshAxis::x   ? a
                            : axis == MeshAxis::y ? index
                                                  : b;
      const std::size_t k = axis == MeshAxis::z ? index : b;
      const std::size_t v = g.index(i, j, k);
      const core::Vec3 centre = g.voxel_centre(i, j, k);

      double value = 0.0;
      double rel_error = 0.0;
      if(mesh->mode() == tally::MeshMode::ResponseWeighted)
      {
        value = mesh->voxel_flux(v);
        rel_error = mesh->voxel_relative_error(v);
      }
      else
      {
        const std::vector<double> spectrum = mesh->voxel_spectrum(v);
        value = table != nullptr
                    ? tally::fold_flux_to_dose(spec.edges_MeV, spectrum, *table)
                    : std::accumulate(spectrum.begin(), spectrum.end(), 0.0);
        // A SPECTRUM HAS NO SINGLE ERROR BAR. The bins are correlated - the
        // same histories score into several of them - so combining their
        // relative errors would need the covariances the tally does not keep,
        // and any of the cheap combinations (the largest, the weighted mean)
        // would be a number with a plausible magnitude and no meaning. What is
        // written instead is the worst relative error among the bins that
        // actually CONTRIBUTED: not a bound on the folded value's own error -
        // it is not claimed to be one - but a real error bar of a real
        // quantity, and the one a reader should look at before trusting the
        // row. A mode-A row has no such question: one accumulator, one error
        // bar, which is a second reason the committed cask's mesh is mode A.
        for(std::size_t bin = 0; bin < mesh->bins(); ++bin)
          if(spectrum[bin] > 0.0)
            rel_error = std::max(rel_error, mesh->voxel_relative_error(v, bin));
      }

      out << a << ',' << b << ',' << axis_name << ',' << index << ','
          << full(centre.x) << ',' << full(centre.y) << ',' << full(centre.z)
          << ',' << full(value) << ',' << full(rel_error) << '\n';
    }
}

void write_tracks_csv(std::ostream &out, const RunSetup &setup)
{
  const ImbueClassic classic(out);
  out << "track,history,species,end_reason,truncated,start_weight,vertex,"
         "x_cm,y_cm,z_cm,energy_MeV"
      << '\n';
  const transport::TrackRecorder *recorder = setup.recorder();
  if(recorder == nullptr)
    return;
  const std::vector<transport::Track> &tracks = recorder->tracks();
  const std::vector<transport::TrackVertex> &vertices = recorder->vertices();
  for(std::size_t t = 0; t < tracks.size(); ++t)
  {
    const transport::Track &track = tracks[t];
    // The track's own six fields, rendered once and repeated down its rows -
    // the per-track block the header groups first.
    const std::string per_track =
        std::to_string(t) + ',' + std::to_string(track.history) + ',' +
        species_name(track.species) + ',' +
        transport::track_end_name(track.end) + ',' +
        (track.truncated ? "1" : "0") + ',' + full(track.start_weight) + ',';
    for(std::size_t v = 0; v < track.vertex_count; ++v)
    {
      const transport::TrackVertex &vertex = vertices[track.first_vertex + v];
      out << per_track << v << ',' << full(vertex.position.x) << ','
          << full(vertex.position.y) << ',' << full(vertex.position.z) << ','
          << full(vertex.energy) << '\n';
    }
  }
}

void write_summary_csv(std::ostream &out, const RunSetup &setup,
                       const RunResult &result)
{
  const ImbueClassic classic(out);
  out << "quantity,value\n"
      << "histories," << result.histories
      << '\n'
      // THE PARAMETERS THAT SHAPED THE RUN (G2-D10), so a summary can be
      // reproduced from its own contents: `chunk` selects the summation order,
      // and `histories_requested` + `cancelled` are what say whether this is
      // the whole run that was asked for. `threads` explains `seconds` (and
      // therefore the FOM) and nothing else.
      << "histories_requested," << result.histories_requested << '\n'
      << "cancelled," << (result.cancelled ? 1 : 0) << '\n'
      << "chunk," << result.chunk << '\n'
      << "threads," << result.threads << '\n'
      << "seconds," << full(result.seconds) << '\n'
      << "mean_source_energy_MeV," << full(result.mean_source_energy) << '\n'
      << "mean_q_released_MeV," << full(result.mean_q_released) << '\n'
      << "mean_deposited_energy_MeV," << full(result.mean_deposited_energy)
      << '\n'
      << "mean_escaped_energy_MeV," << full(result.mean_escaped_energy) << '\n'
      << "energy_balance_residual_MeV,"
      << full(result.energy_balance_residual())
      << '\n'
      // WHAT mesh_slice.csv's `value` COLUMN MEANS (G3-D11's quantity line).
      // It belongs here rather than in a column of the slice because it is a
      // property of the SETUP, not of a row - the axis and the index are
      // already columns of every slice row - and because a column whose unit
      // changes with the mode is exactly what this row exists to avoid.
      // Always written, "none" when the scenario has no mesh, for the same
      // reason the slice file itself always is.
      << "mesh_quantity," << csv_field(mesh_quantity(setup)) << '\n';
  // WHETHER tracks.csv IS A WHOLE PICTURE (G4-D13). Three rows, not four: a
  // `tracks_enabled` row was considered and is not wanted, because 0/0/0 with
  // no rows in tracks.csv is a complete picture of nothing whether recording
  // was off or on with nothing in scope, and nothing downstream would do
  // anything different with the two. `mesh_quantity` above exists for the
  // opposite reason - a mesh's UNIT is not inferable from its own file - and a
  // recorder has no unit.
  //
  // The names are the accessors' own, so there is one spelling of each; the
  // rows go here, after the fixed block and before the variable-length dose
  // rows below, which is where a reader of a fixed-shape prefix expects them.
  const transport::TrackRecorder *recorder = setup.recorder();
  const std::size_t kNone = 0;
  out << "tracks_recorded,"
      << (recorder != nullptr ? recorder->tracks_recorded() : kNone) << '\n'
      << "tracks_dropped,"
      << (recorder != nullptr ? recorder->tracks_dropped() : kNone) << '\n'
      << "vertices_dropped,"
      << (recorder != nullptr ? recorder->vertices_dropped() : kNone) << '\n';
  // Folded doses, one row per (cell, species) that has one - the numbers a
  // shielding run exists to produce, in the same file as the audit.
  const ParticleType kSpecies[] = {ParticleType::photon, ParticleType::neutron,
                                   ParticleType::electron};
  for(std::size_t cell = 0; cell < setup.cell_volumes().size(); ++cell)
    for(ParticleType species : kSpecies)
    {
      const DoseResult dose = fold_cell_dose(setup, species, cell);
      if(dose.available)
        out << "dose_" << species_name(species) << "_cell" << cell << ','
            << full(dose.value) << '\n';
    }
}

std::span<const CsvFile> csv_files()
{
  // THE ORDER IS `--csv`'s OWN, unchanged: the two files that are written for
  // every scenario whatever it asked for (mesh_slice, tracks) sit last, where
  // they have been since G3c and G4e respectively. Nothing downstream depends
  // on the order - each file is opened by name - but a set with an order is a
  // set two readers list identically, which is what makes a byte comparison of
  // two export directories a comparison of contents rather than of orderings.
  static constexpr CsvFile kFiles[] = {
      CsvFile::summary,
      CsvFile::deposition,
      CsvFile::photon_spectrum,
      CsvFile::neutron_spectrum,
      CsvFile::electron_spectrum,
      CsvFile::mesh_slice,
      CsvFile::tracks,
  };
  return kFiles;
}

const char *csv_file_name(CsvFile file)
{
  // NO `default:` LABEL, here or in write_csv below - see the header. An
  // enumerator added without a name here is a build failure under the
  // `NSE_WERROR=ON` every job configures, which is the whole point of moving
  // this out of a string-keyed table.
  switch(file)
  {
  case CsvFile::summary:
    return "summary.csv";
  case CsvFile::deposition:
    return "deposition.csv";
  case CsvFile::photon_spectrum:
    return "photon_spectrum.csv";
  case CsvFile::neutron_spectrum:
    return "neutron_spectrum.csv";
  case CsvFile::electron_spectrum:
    return "electron_spectrum.csv";
  case CsvFile::mesh_slice:
    return "mesh_slice.csv";
  case CsvFile::tracks:
    return "tracks.csv";
  }
  // Unreachable for every value of the enum, and present because a function
  // with a declared return type has to return: a switch that covers the enum
  // leaves the compiler wanting one more statement here.
  return "";
}

void write_csv(std::ostream &out, CsvFile file, const RunSetup &setup,
               const RunResult &result, MeshAxis axis, std::size_t index)
{
  switch(file)
  {
  case CsvFile::summary:
    write_summary_csv(out, setup, result);
    return;
  case CsvFile::deposition:
    write_deposition_csv(out, setup);
    return;
  case CsvFile::photon_spectrum:
    write_spectrum_csv(out, setup, ParticleType::photon);
    return;
  case CsvFile::neutron_spectrum:
    write_spectrum_csv(out, setup, ParticleType::neutron);
    return;
  case CsvFile::electron_spectrum:
    write_spectrum_csv(out, setup, ParticleType::electron);
    return;
  case CsvFile::mesh_slice:
    write_mesh_slice_csv(out, setup, axis, index);
    return;
  case CsvFile::tracks:
    write_tracks_csv(out, setup);
    return;
  }
}

} // namespace nse::sim
