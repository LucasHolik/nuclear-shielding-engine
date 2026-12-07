#pragma once

// GeometryPanel: editable nested cylinder shells, inline geometry validation,
// working-preview toggle, and a collapsed compiled CSG inspector.

#include "edit_model.hpp"
#include "run_scene.hpp"
#include "ui/theme.hpp"

namespace nse::app
{

class RunController;

class GeometryPanel
{
public:
  // Returns whether the docked window body ran this frame.
  bool draw(EditModel &model, const SceneGeometry &preview,
            RunController &controller, const UiFonts &fonts = {},
            bool *p_open = nullptr, bool *run_requested = nullptr,
            bool can_run = true, const char *run_label = "Run");

  bool has_input_errors(const EditModel &model);

private:
  NumberBoxes boxes_;
};

} // namespace nse::app
