#pragma once

// GeometryPanel: the Phase 5 read-only cell listing for the storage-cask
// preset — name, material, dimensions, importance, and whether the engine
// geometry compiled. Interactive editing is Phase 9; this panel only READS
// the model (same one-way dependency the Attenuation panel has on
// PresetMaterials).

namespace nse::app
{

struct StorageCask;

class GeometryPanel
{
public:
  void draw(const StorageCask &cask);
};

} // namespace nse::app
