#pragma once

// AttenuationPanel: the live Beer-Lambert baseline view (Phase 3's visible
// deliverable). A dockable ImGui/ImPlot panel that recomputes and replots
// the closed-form transmission every frame as the user drags controls.
//
// It owns only UI state (selected material, energy, thickness, toggles) and
// depends on the narrow analytic interface: a PresetMaterials list plus the
// free functions in nse::physics. It never sees DataLibrary or ImPlot
// arrays from the engine — the engine owns the physics, the panel owns the
// pixels (Interface Segregation / Dependency Inversion). Split out of Ui so
// Ui does not grow a second reason to change (SRP).

namespace nse::app
{

class PresetMaterials;

class AttenuationPanel
{
public:
  // Draw the "Attenuation" window for this frame against `materials` (nullable
  // while background loading is in flight). If the data failed to load, shows
  // the error string instead of plots. Returns whether the BODY ran - the
  // coverage counter (G5-D8) counts bodies rather than calls, because ImGui
  // skips a docked window that is not the selected tab. The early returns
  // INSIDE the body are bodies: they drew the status or error sentence.
  bool draw(const PresetMaterials *materials, bool *p_open = nullptr);

private:
  int material_index_ = 0;
  float energy_MeV_ = 1.0f;
  float max_thickness_cm_ = 10.0f;
  bool log_x_ = false;
  bool log_y_ = true;
  bool show_without_coherent_ = true;
  bool show_with_coherent_ = false;
  int samples_ = 256;
};

} // namespace nse::app
