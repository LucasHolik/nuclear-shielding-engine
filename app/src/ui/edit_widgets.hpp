#pragma once

// The numeric box, as a widget (Phase 9 G5d-D3).
//
// THE PARSE IS THE CORE'S AND THE DRAWING IS HERE. `edit_model.hpp` holds the
// reader every one of these goes through and the box's state - the characters
// the user typed and the refusal, if they do not read - because the rule "a
// refused keystroke leaves the model alone and says so" is a rule about the
// model, and a panel holding the buffer is the place that rule gets forgotten.
// What is left in this file is ImGui: draw the text box, draw the message
// under it, and write the field when the text reads.
//
// NO INPUT FILTER, DELIBERATELY. `ImGuiInputTextFlags_CharsDecimal` would drop
// the minus sign as it was typed, which is a keystroke silently substituted -
// the same defect as the U64 box that read "-1" as 18446744073709551615 and the
// threads box that clamped it to "every core", one layer up. Everything is
// accepted into the box and refused by the reader, which is the only place that
// can say WHY.
//
// THE TEXT IS RE-SEEDED FROM THE MODEL WHEN THE BOX IS NEITHER FOCUSED NOR
// REFUSING, which is what keeps a box showing a value some other control moved
// (a revert, an Open, a preset) while leaving a half-typed or refused entry
// exactly as the user left it.
//
// AND A BOX THAT IS REFUSING DOES NOT OUTLIVE THE SCENARIO IT WAS TYPED
// AGAINST (G5e-D3). Every box below is reached through a `BoxScope`, which a
// panel builds from the edit model at the top of its `draw()`: building it
// checks the model's generation and drops every box when a Revert, a New or an
// Open has moved it. That is why these take a scope rather than a
// `NumberBoxes` - the rule reaches a panel whether or not its author knew
// about it, and a panel that tried to skip it would not compile.

#include "edit_model.hpp"

#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace nse::app
{

// Each draws a labelled text box over `field` and returns true when the model
// was WRITTEN - that is, the text read, and the value it read differs from what
// the field already held. A refused text writes nothing and leaves the message
// under the box.
bool u64_box(const BoxScope &boxes, const char *label, std::uint64_t &field);
bool unsigned_box(const BoxScope &boxes, const char *label, unsigned &field);
bool size_box(const BoxScope &boxes, const char *label, std::size_t &field);
bool double_box(const BoxScope &boxes, const char *label, double &field);

// A TEXT field - a scenario's name, a shell's label - through the same buffer,
// because the STATE is the same thing (the characters the user typed) even
// though there is nothing to parse. What a name may hold is validate()'s
// business (R1 and R3 want non-empty printable ASCII with no edge spaces), so a
// refused name is a message in the model's problem list rather than a box that
// will not take the keystroke.
//
// AND A VALUE LONGER THAN THE BUFFER IS SHOWN RATHER THAN OFFERED, which is the
// one thing this shares with nothing above it: a number never reaches the
// buffer's length and a name read from a file can, and a box that drew it
// truncated would delete the rest of it on the first keystroke.
bool string_box(const BoxScope &boxes, const char *label, std::string &field);

// --- one combo per enum, and the table is the mapping ----------------------
//
// VALUE AND NAME SIDE BY SIDE, walked in order. The alternative - an array of
// names indexed by the enum's own integer value - is the arrangement where
// adding an enumerator in the middle silently re-labels everything after it,
// which is the widget-to-field defect G5-O2 names as the thing to look hardest
// at in this part.
template <class E> struct Choice
{
  E value;
  const char *name;
};

// The name a value carries, or a placeholder for one no table knows - which is
// R24's case (an enum holding something the format cannot spell). A combo that
// showed an empty label for it would hide the very thing validate() is
// complaining about.
template <class E, std::size_t N>
const char *choice_name(const Choice<E> (&table)[N], E value)
{
  for(const Choice<E> &choice : table)
    if(choice.value == value)
      return choice.name;
  return "(not a value this build knows)";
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
