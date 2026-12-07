#include "platform/file_dialog.hpp"

#include "file_model.hpp"

#include <nfd.h>

#include <utility>

namespace nse::app
{

namespace
{

constexpr nfdu8filteritem_t kScenarioFilter{"Nuclear Shielding Scenario",
                                            "nse"};

std::string utf8_arg(const std::filesystem::path &path)
{
  if(path.empty())
    return {};
  return path_text(path);
}

DialogResult unavailable_result(std::string message)
{
  DialogResult out;
  out.unavailable = true;
  out.error = std::move(message);
  return out;
}

DialogResult finish_dialog(nfdresult_t result, nfdu8char_t *out_path)
{
  if(result == NFD_OKAY)
  {
    std::filesystem::path chosen;
    if(out_path != nullptr)
    {
      chosen = path_from_text(out_path);
      NFD_FreePathU8(out_path);
    }
    if(chosen.empty())
      return unavailable_result("Native file dialog returned an empty path.");
    DialogResult out;
    out.chosen = true;
    out.path = std::move(chosen);
    return out;
  }
  if(result == NFD_CANCEL)
  {
    DialogResult out;
    out.cancelled = true;
    return out;
  }
  std::string message = "Native file dialog failed.";
  if(const char *err = NFD_GetError())
  {
    if(*err != '\0')
      message = err;
  }
  NFD_ClearError();
  return unavailable_result(std::move(message));
}

} // namespace

FileDialog::FileDialog()
{
  if(NFD_Init() == NFD_OKAY)
  {
    available_ = true;
    return;
  }
  available_ = false;
  if(const char *err = NFD_GetError())
  {
    if(*err != '\0')
      init_error_ = err;
  }
  if(init_error_.empty())
    init_error_ = "Native file dialogs are unavailable.";
  NFD_ClearError();
}

FileDialog::~FileDialog()
{
  if(available_)
    NFD_Quit();
}

DialogResult
FileDialog::open_scenario(const std::filesystem::path &default_dir) const
{
  if(!available_)
    return unavailable_result(init_error_);
  const std::string dir_utf8 = utf8_arg(default_dir);
  nfdu8char_t *out_path = nullptr;
  const nfdresult_t result =
      NFD_OpenDialogU8(&out_path, &kScenarioFilter, 1,
                       dir_utf8.empty() ? nullptr : dir_utf8.c_str());
  return finish_dialog(result, out_path);
}

DialogResult FileDialog::save_scenario(const std::filesystem::path &default_dir,
                                       const std::string &default_name) const
{
  if(!available_)
    return unavailable_result(init_error_);
  const std::string dir_utf8 = utf8_arg(default_dir);
  nfdu8char_t *out_path = nullptr;
  const nfdresult_t result =
      NFD_SaveDialogU8(&out_path, &kScenarioFilter, 1,
                       dir_utf8.empty() ? nullptr : dir_utf8.c_str(),
                       default_name.empty() ? nullptr : default_name.c_str());
  return finish_dialog(result, out_path);
}

DialogResult
FileDialog::pick_export_folder(const std::filesystem::path &default_dir) const
{
  if(!available_)
    return unavailable_result(init_error_);
  const std::string dir_utf8 = utf8_arg(default_dir);
  nfdu8char_t *out_path = nullptr;
  const nfdresult_t result = NFD_PickFolderU8(
      &out_path, dir_utf8.empty() ? nullptr : dir_utf8.c_str());
  return finish_dialog(result, out_path);
}

DialogResult
FileDialog::pick_recent_file(const std::filesystem::path &default_dir,
                             const std::string &default_name) const
{
  if(!available_)
    return unavailable_result(init_error_);
  const std::string dir_utf8 = utf8_arg(default_dir);
  nfdu8char_t *out_path = nullptr;
  const nfdresult_t result =
      NFD_SaveDialogU8(&out_path, nullptr, 0,
                       dir_utf8.empty() ? nullptr : dir_utf8.c_str(),
                       default_name.empty() ? nullptr : default_name.c_str());
  return finish_dialog(result, out_path);
}

} // namespace nse::app
