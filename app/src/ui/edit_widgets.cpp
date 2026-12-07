#include "ui/edit_widgets.hpp"

#include "ui/theme.hpp"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cstdarg>
#include <string>
#include <string_view>

namespace nse::app
{

namespace
{

std::string visible_label(const char *label)
{
  const std::string_view text(label);
  const std::size_t hash = text.find("##");
  return std::string(hash == std::string_view::npos ? text
                                                    : text.substr(0, hash));
}

NumberBox &prepare(const BoxScope &boxes, const char *label,
                   const std::string &canonical)
{
  NumberBox &box = boxes.box(label);
  if(!box.focused && box.message.empty())
    box.set(canonical);
  return box;
}

bool draw(NumberBox &box, const char *label, ImFont *mono_font)
{
  const bool has_error = !box.message.empty();
  if(has_error)
  {
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.36f, 0.14f, 0.14f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, theme_colors().error_red);
  }
  if(mono_font != nullptr)
    ImGui::PushFont(mono_font);
  const bool changed =
      ImGui::InputText(label, box.text.data(), box.text.size());
  box.focused = ImGui::IsItemActive();
  if(mono_font != nullptr)
    ImGui::PopFont();
  if(has_error)
    ImGui::PopStyleColor(2);
  return changed;
}

void draw_message(const NumberBox &box, const char *label,
                  const char *error_name)
{
  if(box.message.empty())
    return;
  const std::string name = (error_name != nullptr && *error_name != '\0')
                               ? std::string(error_name)
                               : visible_label(label);
  const ThemeColors &c = theme_colors();
  ImGui::PushStyleColor(ImGuiCol_Text, c.error_red);
  if(name.empty())
    ImGui::TextWrapped("Value %s", box.message.c_str());
  else
    ImGui::TextWrapped("%s %s", name.c_str(), box.message.c_str());
  ImGui::PopStyleColor();
}

} // namespace

bool u64_box(const BoxScope &boxes, const char *label, std::uint64_t &field,
             ImFont *mono_font, const char *error_name)
{
  NumberBox &box = prepare(boxes, label, number_text(field));
  bool written = false;
  if(draw(box, label, mono_font))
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
  draw_message(box, label, error_name);
  return written;
}

bool unsigned_box(const BoxScope &boxes, const char *label, unsigned &field,
                  ImFont *mono_font, const char *error_name)
{
  NumberBox &box = prepare(boxes, label, number_text(std::uint64_t{field}));
  bool written = false;
  if(draw(box, label, mono_font))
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
  draw_message(box, label, error_name);
  return written;
}

bool size_box(const BoxScope &boxes, const char *label, std::size_t &field,
              ImFont *mono_font, const char *error_name)
{
  NumberBox &box =
      prepare(boxes, label, number_text(static_cast<std::uint64_t>(field)));
  bool written = false;
  if(draw(box, label, mono_font))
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
  draw_message(box, label, error_name);
  return written;
}

bool string_box(const BoxScope &boxes, const char *label, std::string &field)
{
  NumberBox &box = prepare(boxes, label, field);
  if(field.size() >= box.text.size())
  {
    const std::string named = visible_label(label);
    const std::string prefix = named.empty() ? std::string() : named + ": ";
    text_wrapped_disabled("%s%zu characters, too long to edit here (edit it "
                          "in the scenario file)",
                          prefix.c_str(), field.size());
    return false;
  }
  bool written = false;
  if(draw(box, label, nullptr))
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

bool double_box(const BoxScope &boxes, const char *label, double &field,
                ImFont *mono_font, const char *error_name)
{
  NumberBox &box = prepare(boxes, label, number_text(field));
  bool written = false;
  if(draw(box, label, mono_font))
  {
    double value = field;
    const NumberRead read = read_double(box.view(), value);
    box.message = read.message;
    if(read.ok && value != field)
    {
      field = value;
      written = true;
    }
  }
  draw_message(box, label, error_name);
  return written;
}

void draw_validation_banner(std::span<const std::string> problems)
{
  if(problems.empty())
    return;
  const ThemeColors &c = theme_colors();
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.28f, 0.11f, 0.11f, 0.72f));
  ImGui::PushStyleColor(ImGuiCol_Border, c.error_red);
  ImGui::BeginChild("##validation_banner", ImVec2(-1.0f, 0.0f),
                    ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
  ImGui::TextColored(c.error_red, "%zu validation issue%s:", problems.size(),
                     problems.size() == 1 ? "" : "s");
  for(const std::string &problem : problems)
    ImGui::TextWrapped("- %s", problem.c_str());
  ImGui::EndChild();
  ImGui::PopStyleColor(2);
  ImGui::Spacing();
}

void draw_stale_banner(const char *message)
{
  if(message == nullptr || *message == '\0')
    return;
  const ThemeColors &c = theme_colors();
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.11f, 0.20f, 0.30f, 0.78f));
  ImGui::PushStyleColor(ImGuiCol_Border, c.stale_blue);
  ImGui::BeginChild("##stale_banner", ImVec2(-1.0f, 0.0f),
                    ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
  text_wrapped_colored(c.stale_blue, "%s", message);
  ImGui::EndChild();
  ImGui::PopStyleColor(2);
  ImGui::Spacing();
}

void text_wrapped_colored(const ImVec4 &color, const char *fmt, ...)
{
  va_list args;
  va_start(args, fmt);
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::TextWrappedV(fmt, args);
  ImGui::PopStyleColor();
  va_end(args);
}

void text_wrapped_disabled(const char *fmt, ...)
{
  va_list args;
  va_start(args, fmt);
  ImGui::PushStyleColor(ImGuiCol_Text, theme_colors().muted_text);
  ImGui::TextWrappedV(fmt, args);
  ImGui::PopStyleColor();
  va_end(args);
}

float ui_scale() { return std::max(1.0f, ImGui::GetFontSize() / 16.0f); }

void help_marker(const char *tooltip)
{
  ImGui::SameLine(0.0f, 5.0f * ui_scale());
  ImGui::TextDisabled("(?)");
  if(tooltip != nullptr && *tooltip != '\0')
    ImGui::SetItemTooltip("%s", tooltip);
}

bool begin_form_table(const char *id)
{
  constexpr ImGuiTableFlags kFlags =
      ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX;
  if(!ImGui::BeginTable(id, 2, kFlags))
    return false;
  ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, 0.48f);
  ImGui::TableSetupColumn("Control", ImGuiTableColumnFlags_WidthStretch, 0.52f);
  return true;
}

void form_label(const char *label, const char *tooltip)
{
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  ImGui::AlignTextToFramePadding();
  const bool has_tip = tooltip != nullptr && *tooltip != '\0';
  const float avail = ImGui::GetContentRegionAvail().x;
  if(has_tip)
  {
    const float scale = ui_scale();
    const float gap = 5.0f * scale;
    const float marker_w = ImGui::CalcTextSize("(?)").x + gap;
    const float wrap_w = avail - marker_w;
    if(wrap_w > 40.0f * scale)
    {
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap_w);
      ImGui::TextUnformatted(label);
      ImGui::PopTextWrapPos();
      help_marker(tooltip);
    }
    else
    {
      ImGui::TextWrapped("%s", label);
      ImGui::TextDisabled("(?)");
      ImGui::SetItemTooltip("%s", tooltip);
    }
  }
  else
  {
    ImGui::TextWrapped("%s", label);
  }
  ImGui::TableNextColumn();
  ImGui::SetNextItemWidth(-FLT_MIN);
}

} // namespace nse::app
