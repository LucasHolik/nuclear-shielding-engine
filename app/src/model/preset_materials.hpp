#pragma once

// PresetMaterials: the app's startup nuclear-data load, wrapped so a
// missing/corrupt photon.bin is non-fatal. Owns one DataLibrary and a
// small set of bound preset Materials (the Phase 2 lifetime rule: the
// library outlives every Material bound to it, so both live here together).
//
// This is the narrow interface the Attenuation panel consumes: a list of
// named, bound Materials — never DataLibrary or CrossSectionTable
// internals (Interface Segregation). If loading fails, materials() is empty
// and error() explains why; the panel shows the string instead of crashing,
// which keeps the headless --frames smoke run green with or without data.

#include "nse/data/data_library.hpp"
#include "nse/data/material.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace nse::app {

class PresetMaterials {
public:
    struct Entry {
        std::string name;
        nse::data::Material material;
    };

    // Resolve data_dir/processed/photon.bin, open it, and build the preset
    // Materials. Never throws: on any failure the object is left empty with
    // error() set.
    explicit PresetMaterials(const std::filesystem::path& data_dir);

    bool ok() const { return error_.empty(); }
    const std::string& error() const { return error_; }
    const std::vector<Entry>& materials() const { return entries_; }

private:
    // Heap-owned so the Materials' non-owning views stay valid across the
    // move that returns this object into main's stack frame.
    std::unique_ptr<nse::data::DataLibrary> library_;
    std::vector<Entry> entries_;
    std::string error_;
};

}  // namespace nse::app
