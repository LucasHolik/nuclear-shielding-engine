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

#include "edit_model.hpp"

#include <cstddef>
#include <cstdint>

namespace nse::app
{

// Each draws a labelled text box over `field` and returns true when the model
// was WRITTEN - that is, the text read, and the value it read differs from what
// the field already held. A refused text writes nothing and leaves the message
// under the box.
bool u64_box(NumberBoxes &boxes, const char *label, std::uint64_t &field);
bool unsigned_box(NumberBoxes &boxes, const char *label, unsigned &field);
bool size_box(NumberBoxes &boxes, const char *label, std::size_t &field);
bool double_box(NumberBoxes &boxes, const char *label, double &field);

} // namespace nse::app
