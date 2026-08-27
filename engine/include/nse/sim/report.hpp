#pragma once

// Reporting a finished run (Phase 9 G1-D9): std-only, engine-side.
//
// The CLI prints these and the Results panel will export them (G5), so they
// live in the engine rather than in either consumer - one set of column
// headers, units and orderings, not two that drift. The CSV emitters in
// particular are a DATA INTERCHANGE FORMAT, not console decoration: their
// headers and column order are pinned by a golden-string test, and changing
// one is a deliberate change to a contract.
//
// Everything here is pure post-processing over a RunSetup's tallies and a
// RunResult. No transport, no physics, no files - the caller supplies the
// stream, so the same code serves stdout, a file and a GUI text box.
//
// Numbers go through streams imbued with std::locale::classic(), for the same
// reason the scenario writer does: a GUI process may have imbued a
// comma-decimal global locale, and a CSV whose decimal point moves between
// machines is not an interchange format. Every writer below imbues the stream
// it is GIVEN and puts the caller's locale back, so the guarantee covers the
// integer columns (history counts, cell and bin indices) as well as the
// doubles - it is a property of the function, not of each line inside it.

#include "nse/sim/run_setup.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/transport/particle.hpp"

#include <cstddef>
#include <iosfwd>
#include <string>

namespace nse::sim
{

// The ambient dose one species' spectrum folds to in one cell.
struct DoseResult
{
  bool available = false; // false when that tally is off or names no table
  std::string table;      // the dose-table name, when folded
  double value = 0.0;     // (flux unit) x (coefficient unit) per history
};

// Fold cell `cell`'s spectrum for `species` with the dose table its TallySpec
// names. validate() has already guaranteed the table covers every bin, so this
// cannot throw for a scenario that compiled — and it reports `available =
// false` rather than throwing on the three things it declines: an unknown
// table, a grid that is not bins+1 edges (both ruled out by validate(), so the
// guarantee does not rest on a rule three seams away staying as strict as it
// is today), and a `cell` at or past setup.cell_volumes().size(). The last is
// the caller's own index rather than a scenario problem — a stale selection in
// a panel, a loop bound off by one — so it is answered, not diagnosed: an
// out-of-range cell has no dose, and asking for one is not an error.
DoseResult fold_cell_dose(const RunSetup &setup,
                          transport::ParticleType species, std::size_t cell);

// --- human-readable report -------------------------------------------------

// Run identity, timing, and the ensemble energy audit with its residual.
void write_run_summary(std::ostream &out, const RunSetup &setup,
                       const RunResult &result);

// One row per cell: label, material, volume, deposited energy with its
// relative error, and each enabled species' integrated flux and folded dose.
void write_cell_table(std::ostream &out, const RunSetup &setup,
                      const RunResult &result);

// One species' per-cell spectrum: bin edges, flux, relative error. Does
// nothing when that tally is off.
void write_spectrum(std::ostream &out, const RunSetup &setup,
                    transport::ParticleType species);

// Summary + cell table + every enabled spectrum, in that order. What
// `nse_cli run` prints to stdout.
void write_report(std::ostream &out, const RunSetup &setup,
                  const RunResult &result);

// --- CSV (the interchange format) ------------------------------------------

// Header:
//   cell,label,bin,e_lo_MeV,e_hi_MeV,flux_per_cm2_per_history,rel_error
// One row per (cell, bin), cells outermost. Writes only the header when the
// tally is off.
void write_spectrum_csv(std::ostream &out, const RunSetup &setup,
                        transport::ParticleType species);

// Header:
//   cell,label,material,volume_cm3,deposited_MeV_per_history,rel_error
// One row per cell. Writes only the header when the deposition tally is off.
void write_deposition_csv(std::ostream &out, const RunSetup &setup);

// --- the mesh slice (G3-D11) -----------------------------------------------

// Which axis a mesh slice is taken PERPENDICULAR to: `z` means a horizontal
// plane at a fixed k, spanning (i, j).
enum class MeshAxis
{
  x,
  y,
  z,
};

// What one mesh voxel's `value` column MEANS, as a function of the setup
// alone - the mode plus the dose table the spec names. It goes on the summary
// CSV so a consumer never has to infer the unit from a column that changes
// type (G3-D11's "quantity line"):
//   "none"                      no mesh in this scenario
//   "flux_per_cm2_per_history"  track-length flux, un-weighted
//   "dose_per_history_<table>"  folded with that dose table
std::string mesh_quantity(const RunSetup &setup);

// Header:
//   i,j,axis,slice_index,x_cm,y_cm,z_cm,value,rel_error
//
// One row per voxel of ONE PLANE - a 3D array has no natural CSV, so the
// export is a slice. `i` and `j` are the two IN-PLANE indices, outer first
// (for axis z they are the grid's i and j; for axis y, i and k; for axis x,
// j and k), and the three centre coordinates name the voxel unambiguously
// whichever axis was cut. Rows in `i`-outermost order, the same ordering
// MeshGrid::index walks.
//
// `value` is the per-history quantity mesh_quantity() names: in mode A the
// tally's own number, and in mode B the spectrum folded with the dose table
// the SPEC names (a mode-B tally holds no response of its own, by
// construction) or energy-integrated when it names none. One meaning per row,
// said in the summary rather than in a column that changes type.
//
// ALWAYS WRITTEN UNDER --csv, header and no rows when the scenario has no
// mesh - exactly as write_spectrum_csv does for a switched-off species. A
// --csv directory whose file list depends on the scenario is a shape every
// consumer downstream has to special-case.
//
// An out-of-range `index` is ANSWERED, not diagnosed: it writes the header and
// no rows, the same call fold_cell_dose makes for a cell past the last one.
// The CLI refuses one BEFORE THE RUN, which is where a user can still act on
// it - not at parse, deliberately: the bound is the compiled mesh's own and
// does not exist until the scenario has been read.
void write_mesh_slice_csv(std::ostream &out, const RunSetup &setup,
                          MeshAxis axis, std::size_t index);

// Header:
//   quantity,value
// The RunResult fields plus the energy-balance residual, one per row - so a
// scripted run can diff its headline numbers without parsing prose. It grew
// four rows at G2b (histories_requested, cancelled, chunk, threads), which is
// a DELIBERATE CHANGE TO THIS CONTRACT (G2-D10) rather than a tidy-up: a
// summary that does not carry the chunk size cannot be reproduced from its own
// contents, because the chunk size selects the summation order.
void write_summary_csv(std::ostream &out, const RunSetup &setup,
                       const RunResult &result);

} // namespace nse::sim
