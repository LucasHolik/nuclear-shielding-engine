#pragma once

// Reusable ImGui form widgets and validation banners over EditModel's strict
// NumberBox state.

#include "edit_model.hpp"

#include "nse/transport/particle.hpp"

#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nse::app
{

// Each draws a labelled text box over `field` and returns true when the model
// was WRITTEN - that is, the text read, and the value it read differs from what
// the field already held. While focused, invalid intermediate keystrokes
// highlight the border and show the error in a tooltip (avoiding layout-jumping
// wrapped text); on blur or Enter the wrapped error text renders underneath,
// and Esc reverts the active box cleanly to the model's value.
bool u64_box(const BoxScope &boxes, const char *label, std::uint64_t &field,
             ImFont *mono_font = nullptr, const char *error_name = nullptr);
bool u64_box(NumberBox &box, const char *label, std::uint64_t &field,
             ImFont *mono_font = nullptr, const char *error_name = nullptr,
             const char *tooltip = nullptr, bool inline_error_only = false,
             float width = 0.0f, std::uint64_t min_value = 0);
bool unsigned_box(const BoxScope &boxes, const char *label, unsigned &field,
                  ImFont *mono_font = nullptr,
                  const char *error_name = nullptr);
bool unsigned_box(NumberBox &box, const char *label, unsigned &field,
                  ImFont *mono_font = nullptr, const char *error_name = nullptr,
                  const char *tooltip = nullptr, bool inline_error_only = false,
                  float width = 0.0f);
bool size_box(const BoxScope &boxes, const char *label, std::size_t &field,
              ImFont *mono_font = nullptr, const char *error_name = nullptr);
bool double_box(const BoxScope &boxes, const char *label, double &field,
                ImFont *mono_font = nullptr, const char *error_name = nullptr);
bool double_box(NumberBox &box, const char *label, double &field,
                ImFont *mono_font = nullptr, const char *error_name = nullptr,
                const char *tooltip = nullptr, bool inline_error_only = false,
                float width = 0.0f, bool require_positive = false);

// Compact single-line numeric inputs for toolbars (error shown via tooltip
// only, never wrapped underneath).
bool compact_u64_box(const BoxScope &boxes, const char *label, float width,
                     std::uint64_t &field, ImFont *mono_font = nullptr,
                     const char *error_name = nullptr,
                     const char *tooltip = nullptr);
bool compact_unsigned_box(const BoxScope &boxes, const char *label, float width,
                          unsigned &field, ImFont *mono_font = nullptr,
                          const char *error_name = nullptr,
                          const char *tooltip = nullptr);

// A dynamic-length text field (scenario name, shell label) backed by StringBox
// so arbitrary lengths edit cleanly and trailing whitespace trims on commit.
bool string_box(const BoxScope &boxes, const char *label, std::string &field);

// Inline validation banner shown at the top of an authoring panel.
void draw_validation_banner(std::span<const std::string> problems);

// Prominent banner shown when displayed results no longer match working edits.
// Optional inline action button sets `*action_requested = true` when clicked.
void draw_stale_banner(const char *message, bool *action_requested = nullptr,
                       const char *action_label = nullptr,
                       bool action_enabled = true);

// Capitalise the first ASCII letter of a status or diagnostic label.
std::string capitalise_label(std::string_view text);

// Amber notice shown when Working Preview suppresses result overlays. Returns
// true when the user clicks "Show compiled run".
bool draw_working_preview_notice(const char *id);

// State for the inline energy-bin generator inside `edges_editor`.
struct EdgeGeneratorState
{
  double min_MeV = 0.01;
  double max_MeV = 20.0;
  std::size_t bins = 16;
  bool log_spaced = true;
  std::string error;
};

// Shared collapsible energy-edges editor with bin-count header, per-edge
// editing/removal (preserving unrelated NumberBoxes), guarded Add edge, and
// inline bin generator.
void edges_editor(const BoxScope &boxes, const char *id, const char *tree_title,
                  std::vector<double> &edges, EdgeGeneratorState &gen,
                  ImFont *mono_font = nullptr);

// Shared flux-to-dose table combo with energy-coverage readout and amber
// mismatch warning when `expected_species` does not match the chosen table.
void dose_table_picker(const char *label, std::string &field,
                       std::optional<transport::ParticleType> expected_species);

// Wrapped coloured / muted text helpers (ImGui::TextColored and
// ImGui::TextDisabled do not wrap and clip horizontally in narrow panels).
void text_wrapped_colored(const ImVec4 &color, const char *fmt, ...)
    IM_FMTARGS(2);
void text_wrapped_disabled(const char *fmt, ...) IM_FMTARGS(1);

// Compact "(?)" badge with hover tooltip. Never call after ImGui::TextWrapped.
void help_marker(const char *tooltip);

// Logical UI scale derived from the active body font size relative to the
// 16 px baseline (clamped to >= 1.0). Call under the default body font.
float ui_scale();

// Two-column aligned property table for authoring panels.
bool begin_form_table(const char *id);

// Advances to a new form row, draws `label` (with optional `(?)` tooltip), and
// selects the right-hand control column with full column width.
void form_label(const char *label, const char *tooltip = nullptr);

template <class E> struct Choice
{
  E value;
  const char *name;
};

template <class E, std::size_t N>
const char *choice_name(const Choice<E> (&table)[N], E value)
{
  for(const Choice<E> &choice : table)
    if(choice.value == value)
      return choice.name;
  return "(unrecognised value)";
}

// Draw a combo over `table` and write `field` when the selection moves.
// Returns whether the model was written.
template <class E, std::size_t N>
bool enum_combo(const char *label, const Choice<E> (&table)[N], E &field)
{
  bool written = false;
  if(!ImGui::BeginCombo(label, choice_name(table, field)))
    return written;
  for(const Choice<E> &choice : table)
  {
    const bool selected = choice.value == field;
    if(ImGui::Selectable(choice.name, selected) && !selected)
    {
      field = choice.value;
      written = true;
    }
    if(selected)
      ImGui::SetItemDefaultFocus();
  }
  ImGui::EndCombo();
  return written;
}

} // namespace nse::app
