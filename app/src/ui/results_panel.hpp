#pragma once

// ResultsPanel: formats and renders `ResultsView` (Overview, Cell Tallies,
// Spectra sub-tabs), stale-results/in-flight notices, and header export
// trigger.

#include "ui/theme.hpp"

namespace nse::app
{

class EditModel;
class RunController;

class ResultsPanel
{
public:
  // Returns whether the docked window body ran this frame. Sets
  // `*export_requested = true` when the user clicks `Export CSV...`.
  bool draw(const EditModel &model, const RunController &controller,
            const UiFonts &fonts = {}, bool *export_requested = nullptr,
            bool *p_open = nullptr, bool *run_requested = nullptr,
            bool can_run = true, const char *run_label = "Re-run",
            bool *focus_tallies_requested = nullptr);

private:
  int species_ = 0;   // indexes kSpecies in the .cpp
  bool log_y_ = true; // flux spectra span decades
  bool log_x_ = true; // energy axes span decades
  bool switch_to_cell_tallies_ = false;
};

} // namespace nse::app
