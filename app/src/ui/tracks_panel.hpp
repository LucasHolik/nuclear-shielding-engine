#pragma once

// TracksPanel: track recorder setup, recorded particle-track status, display
// budget, visibility/fade presentation controls, and track inspection table.

#include "edit_model.hpp"
#include "track_view.hpp"
#include "ui/theme.hpp"

#include <cstddef>
#include <optional>

namespace nse::app
{

class RunController;

class TracksPanel
{
public:
  enum class SpeciesFilter
  {
    all,
    photon,
    electron,
    positron,
    neutron,
  };

  // Returns whether the docked window body ran this frame.
  bool draw(EditModel &model, RunController &controller,
            const UiFonts &fonts = {}, bool *p_open = nullptr,
            bool *run_requested = nullptr);

  bool has_input_errors(const EditModel &model);

  TrackDisplay &display() { return display_; }
  const TrackDisplay &display() const { return display_; }

private:
  NumberBoxes boxes_;
  TrackDisplay display_;
  SpeciesFilter species_filter_ = SpeciesFilter::all;
  std::optional<std::size_t> selected_track_row_;
};

} // namespace nse::app
