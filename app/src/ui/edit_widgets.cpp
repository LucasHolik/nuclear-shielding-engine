#include "ui/edit_widgets.hpp"

#include "ui/theme.hpp"

#include "nse/tally/dose_tables.hpp"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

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

std::string format_error_message(const char *label, const char *error_name,
                                 const std::string &message)
{
  const std::string name = (error_name != nullptr && *error_name != '\0')
                               ? std::string(error_name)
                               : visible_label(label);
  if(name.empty())
    return "Value " + message;
  return name + " " + message;
}

void draw_message(const NumberBox &box, const char *label,
                  const char *error_name)
{
  if(box.message.empty())
    return;
  const std::string text =
      format_error_message(label, error_name, box.message);
  const ThemeColors &c = theme_colors();
  ImGui::PushStyleColor(ImGuiCol_Text, c.error_red);
  ImGui::TextWrapped("%s", text.c_str());
  ImGui::PopStyleColor();
}

template <class T, class FormatFn, class ReadFn>
bool number_box_impl(NumberBox &box, const char *label, T &field,
                     ImFont *mono_font, const char *error_name,
                     const char *tooltip, bool inline_error_only, float width,
                     FormatFn &&format_fn, ReadFn &&read_fn)
{
  const std::string canonical = format_fn(field);
  if(!box.focused && box.message.empty())
    box.set(canonical);

  const bool was_focused = box.focused;
  const bool has_error = !box.message.empty();
  if(has_error)
  {
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.36f, 0.14f, 0.14f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, theme_colors().error_red);
  }
  if(mono_font != nullptr)
    ImGui::PushFont(mono_font);
  if(width > 0.0f)
    ImGui::SetNextItemWidth(width);
  const bool changed =
      ImGui::InputText(label, box.text.data(), box.text.size());
  const bool active_now = ImGui::IsItemActive();
  const bool esc_pressed =
      (was_focused || active_now || ImGui::IsItemDeactivated()) &&
      ImGui::IsKeyPressed(ImGuiKey_Escape, false);
  if(mono_font != nullptr)
    ImGui::PopFont();
  if(has_error)
    ImGui::PopStyleColor(2);

  bool written = false;
  if(esc_pressed)
  {
    box.set(canonical);
    box.message.clear();
    box.focused = false;
  }
  else
  {
    box.focused = active_now;
    if(changed)
    {
      T value = field;
      const NumberRead read = read_fn(box.view(), value);
      box.message = read.message;
      if(read.ok && value != field)
      {
        field = value;
        written = true;
      }
    }
  }

  if(!box.message.empty())
  {
    if(box.focused || inline_error_only)
    {
      const std::string text =
          format_error_message(label, error_name, box.message);
      ImGui::SetItemTooltip("%s", text.c_str());
    }
    if(!box.focused && !inline_error_only)
      draw_message(box, label, error_name);
  }
  else if(tooltip != nullptr && *tooltip != '\0')
  {
    ImGui::SetItemTooltip("%s", tooltip);
  }
  return written;
}

int resize_string_callback(ImGuiInputTextCallbackData *data)
{
  if(data->EventFlag == ImGuiInputTextFlags_CallbackResize)
  {
    auto *str = static_cast<std::string *>(data->UserData);
    IM_ASSERT(data->Buf == str->c_str());
    str->resize(static_cast<std::size_t>(data->BufTextLen));
    data->Buf = str->data();
  }
  return 0;
}

std::string trim_ascii_whitespace(std::string_view text)
{
  const auto is_space = [](char ch) {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
  };
  while(!text.empty() && is_space(text.front()))
    text.remove_prefix(1);
  while(!text.empty() && is_space(text.back()))
    text.remove_suffix(1);
  return std::string(text);
}

} // namespace

bool u64_box(NumberBox &box, const char *label, std::uint64_t &field,
             ImFont *mono_font, const char *error_name, const char *tooltip,
             bool inline_error_only, float width, std::uint64_t min_value)
{
  return number_box_impl(
      box, label, field, mono_font, error_name, tooltip, inline_error_only,
      width, [](std::uint64_t v) { return number_text(v); },
      [min_value](std::string_view text, std::uint64_t &out) -> NumberRead {
        NumberRead read = read_u64(text, out);
        if(read.ok && out < min_value)
        {
          read.ok = false;
          read.message = "must be at least " + std::to_string(min_value) + ".";
        }
        return read;
      });
}

bool u64_box(const BoxScope &boxes, const char *label, std::uint64_t &field,
             ImFont *mono_font, const char *error_name)
{
  return u64_box(boxes.box(label), label, field, mono_font, error_name);
}

bool unsigned_box(NumberBox &box, const char *label, unsigned &field,
                  ImFont *mono_font, const char *error_name,
                  const char *tooltip, bool inline_error_only, float width)
{
  return number_box_impl(
      box, label, field, mono_font, error_name, tooltip, inline_error_only,
      width, [](unsigned v) { return number_text(std::uint64_t{v}); },
      [](std::string_view text, unsigned &out) {
        return read_unsigned(text, out);
      });
}

bool unsigned_box(const BoxScope &boxes, const char *label, unsigned &field,
                  ImFont *mono_font, const char *error_name)
{
  return unsigned_box(boxes.box(label), label, field, mono_font, error_name);
}

bool size_box(const BoxScope &boxes, const char *label, std::size_t &field,
              ImFont *mono_font, const char *error_name)
{
  return number_box_impl(
      boxes.box(label), label, field, mono_font, error_name, nullptr, false,
      0.0f,
      [](std::size_t v) { return number_text(static_cast<std::uint64_t>(v)); },
      [](std::string_view text, std::size_t &out) {
        return read_size(text, out);
      });
}

bool string_box(const BoxScope &boxes, const char *label, std::string &field)
{
  StringBox &box = boxes.string_box(label);
  if(!box.focused)
    box.text = field;
  if(box.text.capacity() < 64)
    box.text.reserve(64);

  const bool was_focused = box.focused;
  const bool changed = ImGui::InputText(
      label, box.text.data(), box.text.capacity() + 1,
      ImGuiInputTextFlags_CallbackResize, resize_string_callback, &box.text);
  const bool active_now = ImGui::IsItemActive();
  const bool esc_pressed =
      (was_focused || active_now || ImGui::IsItemDeactivated()) &&
      ImGui::IsKeyPressed(ImGuiKey_Escape, false);
  if(esc_pressed)
  {
    box.focused = false;
    std::string reverted = trim_ascii_whitespace(box.text);
    box.text = reverted;
    if(reverted != field)
    {
      field = std::move(reverted);
      return true;
    }
    return false;
  }

  box.focused = active_now;
  bool written = false;
  if(changed && box.text != field)
  {
    field = box.text;
    written = true;
  }
  const bool deactivated =
      ImGui::IsItemDeactivatedAfterEdit() || (was_focused && !box.focused);
  if(deactivated)
  {
    std::string trimmed = trim_ascii_whitespace(box.text);
    box.text = trimmed;
    if(trimmed != field)
    {
      field = std::move(trimmed);
      written = true;
    }
  }
  return written;
}

bool double_box(NumberBox &box, const char *label, double &field,
                ImFont *mono_font, const char *error_name, const char *tooltip,
                bool inline_error_only, float width, bool require_positive)
{
  return number_box_impl(
      box, label, field, mono_font, error_name, tooltip, inline_error_only,
      width, [](double v) { return number_text(v); },
      [require_positive](std::string_view text, double &out) -> NumberRead {
        NumberRead read = read_double(text, out);
        if(read.ok && require_positive && !(out > 0.0))
        {
          read.ok = false;
          read.message = "must be greater than 0.";
        }
        return read;
      });
}

bool double_box(const BoxScope &boxes, const char *label, double &field,
                ImFont *mono_font, const char *error_name)
{
  return double_box(boxes.box(label), label, field, mono_font, error_name);
}

bool compact_u64_box(const BoxScope &boxes, const char *label, float width,
                     std::uint64_t &field, ImFont *mono_font,
                     const char *error_name, const char *tooltip)
{
  return u64_box(boxes.box(label), label, field, mono_font, error_name, tooltip,
                 true, width);
}

bool compact_unsigned_box(const BoxScope &boxes, const char *label, float width,
                          unsigned &field, ImFont *mono_font,
                          const char *error_name, const char *tooltip)
{
  return unsigned_box(boxes.box(label), label, field, mono_font, error_name,
                      tooltip, true, width);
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

void draw_stale_banner(const char *message, bool *action_requested,
                       const char *action_label, bool action_enabled)
{
  if(message == nullptr || *message == '\0')
    return;
  const ThemeColors &c = theme_colors();
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.11f, 0.20f, 0.30f, 0.78f));
  ImGui::PushStyleColor(ImGuiCol_Border, c.stale_blue);
  ImGui::BeginChild("##stale_banner", ImVec2(-1.0f, 0.0f),
                    ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
  text_wrapped_colored(c.stale_blue, "%s", message);
  if(action_requested != nullptr && action_label != nullptr &&
     *action_label != '\0')
  {
    ImGui::BeginDisabled(!action_enabled);
    if(ImGui::SmallButton(action_label))
      *action_requested = true;
    ImGui::EndDisabled();
  }
  ImGui::EndChild();
  ImGui::PopStyleColor(2);
  ImGui::Spacing();
}

std::string capitalise_label(std::string_view text)
{
  std::string out(text);
  if(!out.empty())
  {
    const unsigned char ch = static_cast<unsigned char>(out.front());
    out.front() = static_cast<char>(std::toupper(ch));
  }
  return out;
}

bool draw_working_preview_notice(const char *id)
{
  const ThemeColors &c = theme_colors();
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.30f, 0.22f, 0.08f, 0.72f));
  ImGui::PushStyleColor(ImGuiCol_Border, c.warning_amber);
  ImGui::BeginChild(id, ImVec2(-1.0f, 0.0f),
                    ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
  text_wrapped_colored(c.warning_amber,
                       "Hidden while Working Preview is active.");
  const bool clicked = ImGui::SmallButton("Show compiled run");
  ImGui::EndChild();
  ImGui::PopStyleColor(2);
  ImGui::Spacing();
  return clicked;
}

void edges_editor(const BoxScope &boxes, const char *id, const char *tree_title,
                  std::vector<double> &edges, EdgeGeneratorState &gen,
                  ImFont *mono_font)
{
  const std::size_t bins = edges.size() >= 2 ? edges.size() - 1 : 0;
  const std::string tree_label = std::string(tree_title) + " (" +
                                 std::to_string(bins) +
                                 (bins == 1 ? " bin" : " bins") +
                                 ")###edges_tree";
  ImGui::PushID(id);
  if(ImGui::TreeNode(tree_label.c_str()))
  {
    const std::string edge_prefix = "##edge_" + std::string(id) + "_";
    std::size_t remove_index = edges.size();
    if(!edges.empty() &&
       ImGui::BeginTable("##edges_table", 2, ImGuiTableFlags_SizingStretchProp))
    {
      ImGui::TableSetupColumn("Edge", ImGuiTableColumnFlags_WidthStretch, 1.0f);
      ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 0.0f);
      for(std::size_t i = 0; i < edges.size(); ++i)
      {
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-FLT_MIN);
        const std::string key = edge_prefix + std::to_string(i);
        double_box(boxes, key.c_str(), edges[i], mono_font, "Energy edge");
        ImGui::TableNextColumn();
        if(ImGui::SmallButton("Remove"))
          remove_index = i;
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
    if(ImGui::SmallButton("Add edge"))
    {
      const double next = (edges.empty() || !std::isfinite(edges.back()) ||
                           edges.back() <= 0.0)
                              ? 1.0
                              : edges.back() * 2.0;
      edges.push_back(next);
    }
    if(remove_index < edges.size())
    {
      edges.erase(edges.begin() + static_cast<std::ptrdiff_t>(remove_index));
      boxes.erase_prefix(edge_prefix);
    }

    ImGui::Spacing();
    ImGui::TextDisabled("Generate bins");
    bool gen_edited = false;
    const std::string min_key = "##gen_min_" + std::string(id);
    const std::string max_key = "##gen_max_" + std::string(id);
    const std::string n_key = "##gen_n_" + std::string(id);
    if(begin_form_table("##gen_bins_table"))
    {
      form_label("Min MeV");
      gen_edited |= double_box(boxes, min_key.c_str(), gen.min_MeV, mono_font,
                               "Min MeV");
      form_label("Max MeV");
      gen_edited |= double_box(boxes, max_key.c_str(), gen.max_MeV, mono_font,
                               "Max MeV");
      form_label("N bins");
      gen_edited |=
          size_box(boxes, n_key.c_str(), gen.bins, mono_font, "N bins");
      ImGui::EndTable();
    }
    if(ImGui::RadioButton("Log", gen.log_spaced))
    {
      gen.log_spaced = true;
      gen_edited = true;
    }
    ImGui::SameLine();
    if(ImGui::RadioButton("Linear", !gen.log_spaced))
    {
      gen.log_spaced = false;
      gen_edited = true;
    }
    ImGui::SameLine();
    if(ImGui::SmallButton("Apply##gen_apply"))
    {
      const bool parse_err = !boxes.box(min_key).message.empty() ||
                             !boxes.box(max_key).message.empty() ||
                             !boxes.box(n_key).message.empty();
      if(parse_err)
      {
        gen.error = "Fix invalid generator inputs before applying.";
      }
      else
      {
        std::vector<double> generated = generate_energy_edges(
            gen.min_MeV, gen.max_MeV, gen.bins, gen.log_spaced);
        if(generated.empty())
        {
          gen.error = "Invalid bounds or bin count (require 0 < Min < Max, "
                      "1-4096 bins).";
        }
        else
        {
          edges = std::move(generated);
          boxes.erase_prefix(edge_prefix);
          gen.error.clear();
        }
      }
    }
    else if(gen_edited)
    {
      gen.error.clear();
    }
    if(!gen.error.empty())
    {
      text_wrapped_colored(theme_colors().warning_amber, "%s",
                           gen.error.c_str());
    }
    ImGui::TreePop();
  }
  ImGui::PopID();
}

void dose_table_picker(const char *label, std::string &field,
                       std::optional<transport::ParticleType> expected_species)
{
  const char *const shown =
      field.empty() ? "(none - not folded)" : field.c_str();
  if(ImGui::BeginCombo(label, shown))
  {
    if(ImGui::Selectable("(none - not folded)", field.empty()))
      field.clear();
    for(const std::string_view name : tally::dose_table_names())
    {
      const std::string text(name);
      const bool selected = text == field;
      if(ImGui::Selectable(text.c_str(), selected))
        field = text;
      if(selected)
        ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  if(field.empty())
    return;

  const ThemeColors &c = theme_colors();
  if(const auto range = dose_table_energy_range(field))
  {
    text_wrapped_disabled("Coverage: %s - %s MeV",
                          number_text(range->first).c_str(),
                          number_text(range->second).c_str());
  }
  else
  {
    text_wrapped_colored(c.warning_amber, "Unknown dose table '%s'.",
                         field.c_str());
  }
  if(expected_species.has_value() &&
     !dose_table_matches_species(field, *expected_species))
  {
    text_wrapped_colored(
        c.warning_amber,
        "Dose table is intended for a different particle species.");
  }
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
