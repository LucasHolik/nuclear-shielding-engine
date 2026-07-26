#pragma once

// PresetMaterials: the app's startup nuclear-data load.
//
// Since Phase 9 G1 this is a THIN ADAPTER (G1-D2). The compositions live in the
// engine (nse::data::presets) and the files, the per-file non-fatal open and the
// binding live in nse::data::DataSet; this class owns one DataSet, binds the
// catalogue against it, and presents the narrow list the Attenuation panel
// consumes — a vector of named, bound Materials. It no longer knows any
// composition, any file name, or any binding order.
//
// The non-fatal contract is unchanged and still load-bearing: a missing or
// corrupt library leaves the corresponding accessor empty with an error string,
// the window still opens, and the panel shows the reason. That is what keeps the
// headless --frames smoke run green with or without data present.
//
// It survives this stage rather than retiring because the Attenuation panel
// still consumes exactly this shape; full retirement waits for the G5 panels,
// which read a Scenario instead.
//
// Lifetime: the DataSet is heap-owned and non-movable, and every bound Material
// views its libraries — so it lives here, with them.

#include "nse/data/data_set.hpp"
#include "nse/data/material.hpp"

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

  // Open `data_dir` and bind the preset catalogue against it. Never throws: on
  // any failure the affected part is left empty with its error set.
  explicit PresetMaterials(const std::filesystem::path &data_dir);

  // The loaded libraries, for anything that needs to compile a run against
  // them (the storage-cask preset does).
  const nse::data::DataSet &data() const { return *data_; }

  bool ok() const { return error_.empty(); }
  const std::string &error() const { return error_; }
  const std::vector<Entry> &materials() const { return entries_; }

  // The atomic-relaxation views for the full photon cascade, or nullptr when
  // relaxation.bin was absent/corrupt — the process factory takes exactly this
  // pointer, falling back to pure kerma on null.
  const nse::data::RelaxationData *relaxation() const
  {
    return data_->relaxation();
  }
  const std::string &relaxation_error() const
  {
    return data_->relaxation_error();
  }

  // The neutron data views, or nullptr when the neutron binaries were
  // absent/corrupt. When present, every preset Material is also neutron-bound.
  const nse::data::NeutronData *neutron() const { return data_->neutron(); }
  const nse::data::NeutronThermalData *neutron_thermal() const
  {
    return data_->neutron_thermal();
  }
  const std::string &neutron_error() const { return data_->neutron_error(); }

private:
  // Heap-owned and non-movable: the Materials below hold views into it.
  std::unique_ptr<nse::data::DataSet> data_;
  std::vector<Entry> entries_;
  std::string error_;
};

} // namespace nse::app
