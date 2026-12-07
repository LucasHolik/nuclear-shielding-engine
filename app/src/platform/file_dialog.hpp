#pragma once

#include <filesystem>
#include <string>

namespace nse::app
{

struct DialogResult
{
  bool chosen = false;
  bool cancelled = false;
  bool unavailable = false;
  std::filesystem::path path;
  std::string error;
};

// RAII owner of nativefiledialog-extended (NFD_Init / NFD_Quit).
// Initialisation failure (for example on headless Linux without an XDG Desktop
// Portal daemon) is non-fatal: `available()` becomes false and every dialog
// call returns `unavailable = true` so callers can fall back to an ImGui path
// modal.
class FileDialog
{
public:
  FileDialog();
  ~FileDialog();

  FileDialog(const FileDialog &) = delete;
  FileDialog &operator=(const FileDialog &) = delete;
  FileDialog(FileDialog &&) = delete;
  FileDialog &operator=(FileDialog &&) = delete;

  bool available() const noexcept { return available_; }
  const std::string &init_error() const noexcept { return init_error_; }

  DialogResult
  open_scenario(const std::filesystem::path &default_dir = {}) const;
  DialogResult save_scenario(const std::filesystem::path &default_dir = {},
                             const std::string &default_name = {}) const;
  DialogResult
  pick_export_folder(const std::filesystem::path &default_dir = {}) const;
  DialogResult pick_recent_file(const std::filesystem::path &default_dir = {},
                                const std::string &default_name = {}) const;

private:
  bool available_ = false;
  std::string init_error_;
};

} // namespace nse::app
