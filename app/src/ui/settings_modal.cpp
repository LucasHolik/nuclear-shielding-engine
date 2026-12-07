#include "ui/settings_modal.hpp"

#include "budget.hpp"
#include "file_model.hpp"
#include "run_controller.hpp"
#include "ui/theme.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdint>
#include <string_view>

namespace nse::app
{

namespace
{

void copy_to_buf(std::string_view text, std::array<char, 1024> &buf)
{
  const std::size_t n = std::min(text.size(), buf.size() - 1);
  std::copy_n(text.begin(), n, buf.begin());
  buf[n] = '\0';
}

bool validate_recent_override(std::string_view text, std::string &canonical_out,
                              std::string &error_out)
{
  if(text.empty())
  {
    canonical_out.clear();
    error_out.clear();
    return true;
  }
  if(text.find('\n') != std::string_view::npos ||
     text.find('\r') != std::string_view::npos)
  {
    error_out = "Recent-file override must be a single line.";
    return false;
  }
  const std::filesystem::path parsed = path_from_text(text);
  if(parsed.empty() || !is_one_line_path(parsed))
  {
    error_out = "Recent-file override must be a valid one-line UTF-8 path.";
    return false;
  }
  canonical_out = path_text(parsed);
  error_out.clear();
  return true;
}

} // namespace

void SettingsModal::open(const AppSettings &settings)
{
  seed_from(settings);
  open_requested_ = true;
}

void SettingsModal::seed_from(const AppSettings &settings)
{
  draft_ = settings;
  budget_box_ = NumberBox{};
  budget_box_.set(number_text(settings.memory_budget_mib));
  max_fps_box_ = NumberBox{};
  max_fps_box_.set(number_text(std::uint64_t{settings.max_fps}));
  copy_to_buf(settings.recent_file_override, recent_override_buf_);
  recent_override_error_.clear();
  status_message_.clear();
  status_ok_ = true;
}

bool SettingsModal::validate_and_build(AppSettings &out)
{
  std::uint64_t mib = 0;
  const NumberRead budget_read = read_u64(budget_box_.view(), mib);
  if(!budget_read.ok)
  {
    budget_box_.message = "Memory budget " + budget_read.message;
    return false;
  }
  if(mib == 0)
  {
    budget_box_.message = "Memory budget must be at least 1 MiB.";
    return false;
  }
  budget_box_.message.clear();

  unsigned fps = 0;
  const NumberRead fps_read = read_unsigned(max_fps_box_.view(), fps);
  if(!fps_read.ok)
  {
    max_fps_box_.message = "Max FPS " + fps_read.message;
    return false;
  }
  max_fps_box_.message.clear();

  std::string recent_override;
  if(!validate_recent_override(recent_override_buf_.data(), recent_override,
                               recent_override_error_))
  {
    return false;
  }

  out = draft_;
  out.memory_budget_mib = mib;
  out.max_fps = fps;
  out.recent_file_override = std::move(recent_override);
  return true;
}

bool SettingsModal::commit_changes(
    AppSettings &settings, const std::filesystem::path &settings_file,
    const std::filesystem::path &default_recent_file, bool scripted,
    RunController &controller, FileModel &files)
{
  AppSettings validated;
  if(!validate_and_build(validated))
  {
    status_ok_ = false;
    status_message_ = "Fix the highlighted fields before applying.";
    return false;
  }

  const FileOutcome outcome = save_settings(settings_file, validated);
  if(!outcome.ok)
  {
    status_ok_ = false;
    status_message_ = outcome.message;
    return false;
  }

  settings = validated;
  draft_ = validated;
  const EffectiveSettings effective =
      resolve_effective_settings(settings, default_recent_file);
  controller.set_budget(effective.memory_budget);
  files.set_recent_file(scripted ? std::filesystem::path{}
                                 : effective.recent_file);
  status_ok_ = true;
  status_message_ = outcome.message;
  return true;
}

void SettingsModal::draw(AppSettings &settings,
                         const std::filesystem::path &settings_file,
                         const std::filesystem::path &default_recent_file,
                         int monitor_refresh_hz, bool scripted,
                         RunController &controller, FileModel &files)
{
  if(open_requested_)
  {
    ImGui::OpenPopup("Settings");
    open_requested_ = false;
  }

  bool modal_open = true;
  if(!ImGui::BeginPopupModal("Settings", &modal_open,
                             ImGuiWindowFlags_AlwaysAutoResize))
    return;

  const ThemeColors &c = theme_colors();
  const float scale = std::max(1.0f, ImGui::GetFontSize() / 16.0f);
  const EffectiveSettings effective =
      resolve_effective_settings(settings, default_recent_file);

  ImGui::SeparatorText("Memory & Files");

  ImGui::TextUnformatted("Memory budget (MiB)");
  ImGui::SetNextItemWidth(220.0f * scale);
  if(ImGui::InputText("##settings_budget_mib", budget_box_.text.data(),
                      budget_box_.text.size()))
  {
    std::uint64_t mib = 0;
    const NumberRead read = read_u64(budget_box_.view(), mib);
    if(!read.ok)
      budget_box_.message = "Memory budget " + read.message;
    else if(mib == 0)
      budget_box_.message = "Memory budget must be at least 1 MiB.";
    else
    {
      draft_.memory_budget_mib = mib;
      budget_box_.message.clear();
    }
  }
  if(!budget_box_.message.empty())
    ImGui::TextColored(c.error_red, "%s", budget_box_.message.c_str());
  if(effective.memory_budget_overridden)
  {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 440.0f * scale);
    ImGui::TextColored(c.warning_amber, "Notice: %s",
                       effective.memory_budget_note.c_str());
    ImGui::PopTextWrapPos();
  }

  ImGui::Spacing();
  ImGui::TextUnformatted(
      "Recent-file path override (optional; empty uses platform default)");
  const std::string default_recent_text = path_text(default_recent_file);
  const char *hint = default_recent_text.empty() ? "platform default"
                                                 : default_recent_text.c_str();
  ImGui::SetNextItemWidth(440.0f * scale);
  if(ImGui::InputTextWithHint("##settings_recent_override", hint,
                              recent_override_buf_.data(),
                              recent_override_buf_.size()))
  {
    validate_recent_override(recent_override_buf_.data(),
                             draft_.recent_file_override,
                             recent_override_error_);
  }
  if(!recent_override_error_.empty())
    ImGui::TextColored(c.error_red, "%s", recent_override_error_.c_str());
  if(effective.recent_file_overridden)
  {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 440.0f * scale);
    ImGui::TextColored(c.warning_amber, "Notice: %s",
                       effective.recent_file_note.c_str());
    ImGui::PopTextWrapPos();
  }

  ImGui::SeparatorText("Display & Frame Pacing");

  ImGui::Checkbox("Vertical sync (VSync)", &draft_.vsync);
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 440.0f * scale);
  ImGui::TextColored(
      c.muted_text,
      "Default is OFF: on Apple Silicon / OpenGL, enabling VSync can cause "
      "quantised frame-rate drops during interactive viewport panning.");
  ImGui::PopTextWrapPos();

  ImGui::Spacing();
  ImGui::TextUnformatted("Max FPS (0 = follow current monitor refresh rate)");
  ImGui::SetNextItemWidth(160.0f * scale);
  if(ImGui::InputText("##settings_max_fps", max_fps_box_.text.data(),
                      max_fps_box_.text.size()))
  {
    unsigned fps = 0;
    const NumberRead read = read_unsigned(max_fps_box_.view(), fps);
    if(!read.ok)
      max_fps_box_.message = "Max FPS " + read.message;
    else
    {
      draft_.max_fps = fps;
      max_fps_box_.message.clear();
    }
  }
  if(!max_fps_box_.message.empty())
    ImGui::TextColored(c.error_red, "%s", max_fps_box_.message.c_str());

  ImGui::Checkbox("Reduce frame rate when idle", &draft_.idle_throttling);

  if(monitor_refresh_hz > 0)
  {
    ImGui::Text("Detected monitor refresh rate: %d Hz", monitor_refresh_hz);
  }
  else
  {
    ImGui::TextDisabled(
        "Detected monitor refresh rate: Unavailable (60 Hz fallback)");
  }

  ImGui::Separator();
  const bool valid = budget_box_.message.empty() &&
                     max_fps_box_.message.empty() &&
                     recent_override_error_.empty();
  ImGui::BeginDisabled(!valid);
  if(ImGui::Button("Apply"))
  {
    commit_changes(settings, settings_file, default_recent_file, scripted,
                   controller, files);
  }
  ImGui::SameLine();
  if(ImGui::Button("Save"))
  {
    if(commit_changes(settings, settings_file, default_recent_file, scripted,
                      controller, files))
    {
      ImGui::CloseCurrentPopup();
    }
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if(ImGui::Button("Cancel"))
    ImGui::CloseCurrentPopup();
  ImGui::SameLine();
  if(ImGui::Button("Reset Defaults"))
  {
    seed_from(AppSettings{});
    status_ok_ = true;
    status_message_ = "Defaults loaded (click Apply or Save to keep).";
  }

  if(!status_message_.empty())
  {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 440.0f * scale);
    ImGui::TextColored(status_ok_ ? c.ok_green : c.error_red, "%s",
                       status_message_.c_str());
    ImGui::PopTextWrapPos();
  }

  ImGui::EndPopup();
}

} // namespace nse::app
