#include "ui/edit_widgets.hpp"

#include <imgui.h>

#include <string>
#include <string_view>

namespace nse::app
{

namespace
{

// The label ImGui draws, without the "##id" tail a panel uses to keep two boxes
// with the same visible name apart. Only the message line needs it: the widget
// itself is handed the label whole.
std::string visible_label(const char *label)
{
  const std::string_view text(label);
  const std::size_t hash = text.find("##");
  return std::string(hash == std::string_view::npos ? text
                                                    : text.substr(0, hash));
}

// Seed the box from the model unless the user is IN it or it is refusing
// something. Those two exceptions are the whole of "a refused keystroke leaves
// the field alone": the characters stay as typed until they read.
NumberBox &prepare(const BoxScope &boxes, const char *label,
                   const std::string &canonical)
{
  NumberBox &box = boxes.box(label);
  if(!box.focused && box.message.empty())
    box.set(canonical);
  return box;
}

bool draw(NumberBox &box, const char *label)
{
  const bool changed =
      ImGui::InputText(label, box.text.data(), box.text.size());
  // WHAT THE SEEDING RULE READS NEXT FRAME. `IsItemActive` is the public
  // question ImGui answers about the widget just drawn; the internal
  // `GetActiveID` would be the same answer through a header this file has no
  // business reaching for.
  box.focused = ImGui::IsItemActive();
  return changed;
}

void draw_message(const NumberBox &box, const char *label)
{
  if(box.message.empty())
    return;
  // The label the user is looking at, then the reader's sentence. The reader
  // names no field on purpose (edit_model.hpp), so this is where the two halves
  // are put together.
  ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.45f, 1.0f), "%s %s",
                     visible_label(label).c_str(), box.message.c_str());
}

} // namespace

bool u64_box(const BoxScope &boxes, const char *label, std::uint64_t &field)
{
  NumberBox &box = prepare(boxes, label, number_text(field));
  bool written = false;
  if(draw(box, label))
  {
    std::uint64_t value = field;
    const NumberRead read = read_u64(box.view(), value);
    box.message = read.message;
    if(read.ok && value != field)
    {
      field = value;
      written = true;
    }
  }
  draw_message(box, label);
  return written;
}

bool unsigned_box(const BoxScope &boxes, const char *label, unsigned &field)
{
  NumberBox &box = prepare(boxes, label, number_text(std::uint64_t{field}));
  bool written = false;
  if(draw(box, label))
  {
    unsigned value = field;
    const NumberRead read = read_unsigned(box.view(), value);
    box.message = read.message;
    if(read.ok && value != field)
    {
      field = value;
      written = true;
    }
  }
  draw_message(box, label);
  return written;
}

bool size_box(const BoxScope &boxes, const char *label, std::size_t &field)
{
  NumberBox &box =
      prepare(boxes, label, number_text(static_cast<std::uint64_t>(field)));
  bool written = false;
  if(draw(box, label))
  {
    std::size_t value = field;
    const NumberRead read = read_size(box.view(), value);
    box.message = read.message;
    if(read.ok && value != field)
    {
      field = value;
      written = true;
    }
  }
  draw_message(box, label);
  return written;
}

bool string_box(const BoxScope &boxes, const char *label, std::string &field)
{
  NumberBox &box = prepare(boxes, label, field);
  // A VALUE THE BUFFER CANNOT HOLD IS SHOWN, NOT OFFERED - the material combo's
  // own rule one file over, and for the same reason. `NumberBox::set` truncates
  // at the buffer, which is true of nothing this app FORMATS (a 17-digit double
  // and its exponent fit twice over) and is not true of text: a name or a label
  // that arrived from a file longer than the box holds would be drawn
  // truncated, and the first keystroke in it would write that truncation back
  // and delete the rest. Editing one is not something this box can do; saying
  // so is.
  if(field.size() >= box.text.size())
  {
    // The label is empty for the boxes a table draws with an id alone
    // ("##label2"), so it is a PREFIX rather than a format argument.
    const std::string named = visible_label(label);
    const std::string prefix = named.empty() ? std::string() : named + ": ";
    ImGui::TextDisabled("%s%zu characters, too long to edit here (edit it in "
                        "the file)",
                        prefix.c_str(), field.size());
    return false;
  }
  bool written = false;
  if(draw(box, label))
  {
    const std::string_view typed = box.view();
    if(typed != field)
    {
      field = std::string(typed);
      written = true;
    }
  }
  return written;
}

bool double_box(const BoxScope &boxes, const char *label, double &field)
{
  NumberBox &box = prepare(boxes, label, number_text(field));
  bool written = false;
  if(draw(box, label))
  {
    double value = field;
    const NumberRead read = read_double(box.view(), value);
    box.message = read.message;
    // `!=` rather than a tolerance: this is the value the user typed, and a box
    // that re-read the same text must not report a change (which would mark the
    // model dirty on a click-through).
    if(read.ok && value != field)
    {
      field = value;
      written = true;
    }
  }
  draw_message(box, label);
  return written;
}

} // namespace nse::app
