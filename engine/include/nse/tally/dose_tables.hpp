#pragma once

// The committed flux-to-dose conversion tables, name-addressed (Phase 9
// G1-D8).
//
// Until Phase 9 these coefficients lived in TEST fixtures, which was fine
// while only tests folded a dose. The CLI prints dose and the Results panel
// will, and a scenario names its table as TEXT (`dose_table = icrp74_neutron`,
// docs/scenario_format.md section 4.2) — so the tables have to be engine-side
// and addressable by name. The two test fixtures are one-line forwarders, so
// these are the only coefficients any RUN reads.
//
// tests/references/flux_to_dose_ambient.json and
// flux_to_dose_neutron_ambient.json remain the reference of record, with their
// provenance notes. KEEP THE TWO IN SYNC: if a coefficient changes there, it
// changes here in the same commit — and that is ENFORCED, not merely asked
// for. tests/engine/tally/test_dose.cpp carries a second, deliberate
// transcription of both JSONs and pins all 172 tabulated numbers against these
// tables point by point, so a number that moves on one side only fails there.
// Before that pin existed, transposing a digit in a coefficient passed the
// entire suite.
//
// SRP: this is a catalogue of committed constants. Interpolation is
// FluxToDoseTable's job and folding is fold_flux_to_dose's; neither is here.

#include "nse/tally/dose.hpp"

#include <span>
#include <string_view>

namespace nse::tally
{

// ICRU Report 95 Table A.5.1a — kerma-approximation ambient dose per photon
// fluence, pSv cm^2, over 0.01-50 MeV. Name: "icru95_photon".
const FluxToDoseTable &ambient_dose_photon();

// ICRP Publication 74 Table A.42 — H*(10) ambient dose equivalent per neutron
// fluence, pSv cm^2, over 1e-9-201 MeV (transcribed from PNNL-19273).
// Name: "icrp74_neutron".
const FluxToDoseTable &ambient_dose_neutron();

// Exact-name lookup; nullptr when the name is not in the catalogue. An empty
// name is not a table (a scenario spells "no folding" as an empty value).
const FluxToDoseTable *find_dose_table(std::string_view name);

// Every table name, in catalogue order — for validate()'s error messages and
// the GUI's picker, so neither hard-codes the list.
std::span<const std::string_view> dose_table_names();

} // namespace nse::tally
