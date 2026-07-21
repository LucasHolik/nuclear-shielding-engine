#pragma once

// PresetMaterials: the app's startup nuclear-data load, wrapped so a
// missing/corrupt photon.bin is non-fatal. Owns the DataLibraries and a
// small set of bound preset Materials (the Phase 2 lifetime rule: the
// libraries outlive everything bound to them, so all live here together).
// Since Phase 6 it also opens relaxation.bin — equally non-fatal — and
// exposes the RelaxationData needed to build the cascade-enabled photon
// process set (make_photon_processes(relaxation())).
//
// This is the narrow interface the Attenuation panel consumes: a list of
// named, bound Materials — never DataLibrary or CrossSectionTable
// internals (Interface Segregation). If loading fails, materials() is empty
// and error() explains why; the panel shows the string instead of crashing,
// which keeps the headless --frames smoke run green with or without data.
//
// Since Phase 8 N1 it also opens neutron.bin / neutron_thermal.bin —
// equally non-fatal — and gives every preset its neutron binding (the
// nuclide expansion + Sigma_t union grid; Water/Concrete declare the
// H-in-H2O thermal law, Borated resin H-in-CH2). Photon behaviour is
// untouched when the neutron files are absent.

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"
#include "nse/data/neutron_data.hpp"
#include "nse/data/relaxation_data.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace nse::app
{

class PresetMaterials
{
public:
  struct Entry
  {
    std::string name;
    nse::data::Material material;
  };

  // Resolve data_dir/processed/photon.bin, open it, and build the preset
  // Materials. Never throws: on any failure the object is left empty with
  // error() set.
  explicit PresetMaterials(const std::filesystem::path &data_dir);

  bool ok() const { return error_.empty(); }
  const std::string &error() const { return error_; }
  const std::vector<Entry> &materials() const { return entries_; }

  // The atomic-relaxation views for the full photon cascade (Phase 6), or
  // nullptr when relaxation.bin was absent/corrupt — the process factory
  // takes exactly this pointer, falling back to pure kerma on null.
  const nse::data::RelaxationData *relaxation() const
  {
    return relaxation_.get();
  }
  const std::string &relaxation_error() const { return relaxation_error_; }

  // The neutron data views (Phase 8 N1), or nullptr when the neutron
  // binaries were absent/corrupt. When present, every preset Material is
  // also neutron-bound.
  const nse::data::NeutronData *neutron() const { return neutron_.get(); }
  const nse::data::NeutronThermalData *neutron_thermal() const
  {
    return neutron_thermal_.get();
  }
  const std::string &neutron_error() const { return neutron_error_; }

private:
  // Heap-owned so the Materials' non-owning views stay valid across the
  // move that returns this object into main's stack frame.
  std::unique_ptr<nse::data::DataLibrary> library_;
  std::unique_ptr<nse::data::DataLibrary> relaxation_library_;
  std::unique_ptr<nse::data::RelaxationData> relaxation_;
  std::unique_ptr<nse::data::DataLibrary> neutron_library_;
  std::unique_ptr<nse::data::DataLibrary> neutron_thermal_library_;
  std::unique_ptr<nse::data::NeutronData> neutron_;
  std::unique_ptr<nse::data::NeutronThermalData> neutron_thermal_;
  std::vector<Entry> entries_;
  std::string error_;
  std::string relaxation_error_;
  std::string neutron_error_;
};

} // namespace nse::app
