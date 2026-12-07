#pragma once

// Reusable ImGui form widgets and validation banners over EditModel's strict
// NumberBox state.

#include "edit_model.hpp"

#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace nse::app
{

// Each draws a labelled text box over `field` and returns true when the model
// was WRITTEN - that is, the text read, and the value it read differs from what
// the field already held. A refused text writes nothing and leaves the message
// under the box. When `mono_font` is non-null, the input field uses it.
bool u64_box(const BoxScope &boxes, const char *label, std::uint64_t &field,
             ImFont *mono_font = nullptr, const char *error_name = nullptr);
bool unsigned_box(const BoxScope &boxes, const char *label, unsigned &field,
                  ImFont *mono_font = nullptr,
                  const char *error_name = nullptr);
bool size_box(const BoxScope &boxes, const char *label, std::size_t &field,
              ImFont *mono_font = nullptr, const char *error_name = nullptr);
bool double_box(const BoxScope &boxes, const char *label, double &field,
                ImFont *mono_font = nullptr, const char *error_name = nullptr);

// A text field (scenario name, shell label) backed by NumberBox so edits are
// staged cleanly and over-long file strings are shown safely without
// truncation.
bool string_box(const BoxScope &boxes, const char *label, std::string &field);

// Inline validation banner shown at the top of an authoring panel.
void draw_validation_banner(std::span<const std::string> problems);

// Prominent banner shown when displayed results no longer match working edits.
void draw_stale_banner(const char *message);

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
