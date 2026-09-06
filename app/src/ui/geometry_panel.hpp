#pragma once

// GeometryPanel: the read-only cell listing for the storage-cask preset —
// name, material, dimensions, importance, and what the engine made of it.
// Interactive editing is G5d; this panel only READS the model (the same
// one-way dependency the Attenuation panel has on PresetMaterials).
//
// SINCE G5b IT READS THE ENGINE COUNTS OFF THE CONTROLLER (G5-D5). The cask
// stopped compiling at A5 - there is ONE compiled run in the app and the
// controller owns it - so the cell, surface and material counts are there once
// a run has been started and the panel says there is none before that.

namespace nse::app
{

struct StorageCask;
class RunController;

class GeometryPanel
{
public:
  // Returns whether the BODY ran - ImGui skips a docked window that is not
  // the selected tab, and the coverage counter (G5-D8) counts bodies rather
  // than calls for exactly that reason.
  bool draw(const StorageCask &cask, const RunController &controller);
};

} // namespace nse::app
