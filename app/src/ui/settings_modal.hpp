#pragma once

// SettingsModal (FW-9, FW-10): modal editing AppSettings (`Tools ->
// Settings...`).
//
// Validates numeric fields strictly through `read_u64` and `read_unsigned`
// before applying, saves via `save_settings()`, surfaces environment-variable
// overrides (`NSE_MEMORY_BUDGET_MIB`, `NSE_RECENT_FILE`), and updates the live
// `AppSettings`, `RunController` memory budget, and `FileModel` recent path.

#include "edit_model.hpp"
#include "platform/file_dialog.hpp"
#include "settings.hpp"
#include "ui/theme.hpp"

#include <array>
#include <filesystem>
#include <string>

namespace nse::app
{

class FileModel;
class RunController;

class SettingsModal
{
public:
  void open(const AppSettings &settings);

  void draw(AppSettings &settings, const std::filesystem::path &settings_file,
            const std::filesystem::path &default_recent_file,
            int monitor_refresh_hz, bool scripted, RunController &controller,
            FileModel &files, const FileDialog &file_dialog,
            const UiFonts &fonts = {});

private:
  void seed_from(const AppSettings &settings);
  bool validate_and_build(AppSettings &out);
  bool commit_changes(AppSettings &settings,
                      const std::filesystem::path &settings_file,
                      const std::filesystem::path &default_recent_file,
                      bool scripted, RunController &controller,
                      FileModel &files);

  bool open_requested_ = false;
  AppSettings draft_;
  NumberBox budget_box_;
  NumberBox max_fps_box_;
  std::array<char, 1024> recent_override_buf_{};
  std::string recent_override_error_;
  std::string status_message_;
  bool status_ok_ = true;
};

} // namespace nse::app
