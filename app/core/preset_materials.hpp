#pragma once

// PresetMaterials: the app's startup nuclear-data load, and the list the
// Attenuation panel plots.
//
// Since Phase 9 G1 this is a THIN ADAPTER (G1-D2). The compositions live in the
// engine (nse::data::presets) and the files, the per-file non-fatal open and
// the binding live in nse::data::DataSet; this class owns one DataSet, binds
// the catalogue against it for PHOTONS, and presents the narrow list the
// Attenuation panel consumes - a vector of named, bound Materials. It knows no
// composition, no file name, and no binding order.
//
// The non-fatal contract is unchanged and still load-bearing: a missing or
// corrupt photon library leaves the list empty with an error string, the
// window still opens, and the panel shows the reason. That is what keeps the
// headless --frames smoke run green with or without data present.
//
// WHAT IT IS SINCE G5f, AND WHAT LEFT (G5f-D4). Three things remain, and each
// has one reader: the DataSet as a SHARED HANDLE (`data_handle()` - the
// controller and the edit model), the photon-bound preset list (`materials()`
// - the Attenuation panel), and `ok()` / `error()` for that list's non-fatal
// load (the same panel). Gone are the six forwarding accessors G1 kept "for
// the G5 panels" - `data()`, `relaxation()`, `relaxation_error()`,
// `neutron()`, `neutron_thermal()`, `neutron_error()` - and with them the
// constructor's SECOND STAGE, a neutron bind of every preset onto copies whose
// only outputs were entries nobody read for neutrons and a string nothing
// read at all. The question they were kept to answer - "which of the five
// libraries do I have, and if not, why not" - is answered by another route:
// `EditModel::refresh()` runs `validate()` over the DataSet every frame and
// the Run panel draws the `unavailable()` list, per frame, in the engine's own
// words (G5d-D4). A second answer here, phrased differently about the same
// file, would be the drift that split exists to avoid; consuming the accessors
// to keep them would be adding a reader to keep an accessor. What the app
// LOSES is early detection, at startup, of a neutron library that opens but
// cannot bind a preset; that failure is reported where G5-O5 says it must be -
// by `compile()` when Run is pressed, through the controller's message. What
// it gains is a constructor with one stage and one reason to fail.
//
// IT IS NOT RETIRED OUTRIGHT, and the reason is the two readers above: the
// Attenuation panel still consumes exactly this list, and the DataSet's shared
// ownership has to live somewhere that outlives the controller and the model.
// "A thin adapter the Attenuation panel reads" is a fair description of a class
// that has one reason to change.
//
// Lifetime: the DataSet is heap-owned and non-movable, and every bound Material
// views its libraries - so it lives here, with them. AND SINCE G5b IT IS HANDED
// OUT AS A SHARED HANDLE (G5-D5): the RunController compiles RunSetups against
// this data, and every bound Material in one of those is a view into these
// libraries (the Phase 2 lifetime rule). A `shared_ptr<const DataSet>` makes
// "the data outlives the run" a property of the types instead of the order two
// locals are declared in, which is the difference between a rule and an
// invariant.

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

  // Open `data_dir` and photon-bind the preset catalogue against it. Never
  // throws: on any failure the list is left empty with `error()` set.
  explicit PresetMaterials(const std::filesystem::path &data_dir);

  // The libraries as a SHARED HANDLE, for anything that needs to compile a run
  // or validate a scenario against them and outlive nothing in particular -
  // the RunController and the EditModel. Every bound Material in a compiled
  // RunSetup views this data, so a holder of the setup holds this too. Good
  // even when the load was not: a DataSet that opened nothing is still an
  // object, and it is what compile() fails against with a reason.
  std::shared_ptr<const nse::data::DataSet> data_handle() const
  {
    return data_;
  }

  // Did the photon-bound list load? The Attenuation panel draws `error()` when
  // it did not.
  bool ok() const { return error_.empty(); }
  const std::string &error() const { return error_; }
  // The catalogue, photon-bound, in catalogue order. Empty when `!ok()`.
  const std::vector<Entry> &materials() const { return entries_; }

private:
  // Heap-owned, non-movable and SHARED: the Materials below hold views into it,
  // and so does every RunSetup the controller compiles against it.
  std::shared_ptr<const nse::data::DataSet> data_;
  std::vector<Entry> entries_;
  std::string error_;
};

} // namespace nse::app
