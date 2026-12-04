#include "settings.hpp"

#include "edit_model.hpp"

#include <cstdlib>
#include <exception>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>

namespace nse::app
{

namespace
{

constexpr double kMiBBytes = 1024.0 * 1024.0;
constexpr double kIdleWaitTimeoutSeconds = 0.05;

std::string_view trim_horizontal(std::string_view text)
{
  while(!text.empty() &&
        (text.front() == ' ' || text.front() == '\t' || text.front() == '\r'))
    text.remove_prefix(1);
  while(!text.empty() &&
        (text.back() == ' ' || text.back() == '\t' || text.back() == '\r'))
    text.remove_suffix(1);
  return text;
}

bool parse_strict_bool(std::string_view text, bool &out)
{
  if(text == "true" || text == "1")
  {
    out = true;
    return true;
  }
  if(text == "false" || text == "0")
  {
    out = false;
    return true;
  }
  return false;
}

bool valid_one_line_utf8_override(std::string_view text)
{
  if(text.empty())
    return true;
  if(text.find('\n') != std::string_view::npos ||
     text.find('\r') != std::string_view::npos)
    return false;
  const std::filesystem::path parsed = path_from_text(text);
  return !parsed.empty() && is_one_line_path(parsed);
}

std::string join_warnings(const std::vector<std::string> &warnings)
{
  std::string out;
  for(std::size_t i = 0; i < warnings.size(); ++i)
  {
    if(i > 0)
      out += '\n';
    out += warnings[i];
  }
  return out;
}

const char *getenv_compat(const char *name)
{
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
  const char *const value = std::getenv(name);
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
  return value;
}

} // namespace

SettingsLoadResult parse_settings(std::string_view text)
{
  SettingsLoadResult result;
  std::size_t start = 0;
  std::size_t line_no = 0;

  while(start <= text.size())
  {
    const std::size_t newline = text.find('\n', start);
    const std::size_t end =
        newline == std::string_view::npos ? text.size() : newline;
    std::string_view raw_line = text.substr(start, end - start);
    ++line_no;

    if(line_no == 1 && raw_line.size() >= 3 &&
       static_cast<unsigned char>(raw_line[0]) == 0xEF &&
       static_cast<unsigned char>(raw_line[1]) == 0xBB &&
       static_cast<unsigned char>(raw_line[2]) == 0xBF)
    {
      raw_line.remove_prefix(3);
    }

    const std::string_view line = trim_horizontal(raw_line);
    if(!line.empty() && line.front() != '#')
    {
      const std::size_t eq = line.find('=');
      if(eq == std::string_view::npos)
      {
        result.warnings.push_back("line " + std::to_string(line_no) +
                                  ": expected 'key = value'.");
      }
      else
      {
        const std::string_view key = trim_horizontal(line.substr(0, eq));
        const std::string_view value = trim_horizontal(line.substr(eq + 1));
        if(key.empty())
        {
          result.warnings.push_back("line " + std::to_string(line_no) +
                                    ": empty setting key ignored.");
        }
        else if(key == "memory_budget_mib")
        {
          std::uint64_t mib = 0;
          const NumberRead read = read_u64(value, mib);
          if(!read.ok)
          {
            result.warnings.push_back(
                "line " + std::to_string(line_no) + ": memory_budget_mib " +
                read.message + " Keeping " +
                std::to_string(result.settings.memory_budget_mib) + ".");
          }
          else if(mib == 0)
          {
            result.warnings.push_back(
                "line " + std::to_string(line_no) +
                ": memory_budget_mib must be at least 1 MiB. Keeping " +
                std::to_string(result.settings.memory_budget_mib) + ".");
          }
          else
          {
            result.settings.memory_budget_mib = mib;
          }
        }
        else if(key == "recent_file_override")
        {
          if(value.empty())
          {
            result.settings.recent_file_override.clear();
          }
          else if(!valid_one_line_utf8_override(value))
          {
            result.warnings.push_back(
                "line " + std::to_string(line_no) +
                ": recent_file_override must be a valid one-line UTF-8 path. "
                "Ignored.");
          }
          else
          {
            result.settings.recent_file_override =
                path_text(path_from_text(value));
          }
        }
        else if(key == "vsync")
        {
          bool parsed = false;
          if(!parse_strict_bool(value, parsed))
          {
            result.warnings.push_back(
                "line " + std::to_string(line_no) +
                ": vsync expects true/false or 1/0. Keeping " +
                std::string(result.settings.vsync ? "true" : "false") + ".");
          }
          else
          {
            result.settings.vsync = parsed;
          }
        }
        else if(key == "max_fps")
        {
          unsigned fps = 0;
          const NumberRead read = read_unsigned(value, fps);
          if(!read.ok)
          {
            result.warnings.push_back(
                "line " + std::to_string(line_no) + ": max_fps " +
                read.message + " Keeping " +
                std::to_string(result.settings.max_fps) + ".");
          }
          else
          {
            result.settings.max_fps = fps;
          }
        }
        else if(key == "idle_throttling")
        {
          bool parsed = true;
          if(!parse_strict_bool(value, parsed))
          {
            result.warnings.push_back(
                "line " + std::to_string(line_no) +
                ": idle_throttling expects true/false or 1/0. Keeping " +
                std::string(result.settings.idle_throttling ? "true"
                                                            : "false") +
                ".");
          }
          else
          {
            result.settings.idle_throttling = parsed;
          }
        }
        else
        {
          result.warnings.push_back("line " + std::to_string(line_no) +
                                    ": unknown setting '" + std::string(key) +
                                    "' ignored.");
        }
      }
    }

    if(newline == std::string_view::npos)
      break;
    start = newline + 1;
  }

  if(!result.warnings.empty())
    result.message = join_warnings(result.warnings);
  return result;
}

std::string format_settings(const AppSettings &settings)
{
  std::string out;
  out += "# Nuclear Shielding Engine settings\n";
  out += "memory_budget_mib = " + std::to_string(settings.memory_budget_mib) +
         '\n';
  out += "recent_file_override =";
  if(!settings.recent_file_override.empty())
  {
    out += ' ';
    out += settings.recent_file_override;
  }
  out += '\n';
  out += std::string("vsync = ") + (settings.vsync ? "true" : "false") + '\n';
  out += "max_fps = " + std::to_string(settings.max_fps) + '\n';
  out += std::string("idle_throttling = ") +
         (settings.idle_throttling ? "true" : "false") + '\n';
  return out;
}

SettingsLoadResult load_settings(const std::filesystem::path &path)
{
  SettingsLoadResult result;
  if(path.empty())
    return result;

  try
  {
    const std::string shown = path_text(path);
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec);
    if(ec)
    {
      result.ok = false;
      result.message =
          "cannot check settings file " + shown + ": " + ec.message();
      return result;
    }
    if(!exists)
      return result;

    if(std::filesystem::is_directory(path, ec) || ec)
    {
      result.ok = false;
      result.message = "cannot read settings from " + shown +
                       (ec ? ": " + ec.message() : ": path is a directory.");
      return result;
    }

    std::ifstream in(path, std::ios::binary);
    if(!in)
    {
      result.ok = false;
      result.message = "cannot open settings file " + shown;
      return result;
    }
    const std::string text((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    if(in.bad())
    {
      result.ok = false;
      result.message = "failed while reading settings file " + shown;
      return result;
    }

    result = parse_settings(text);
    result.ok = true;
    result.file_present = true;
    return result;
  }
  catch(const std::exception &ex)
  {
    result = SettingsLoadResult{};
    result.ok = false;
    result.message = std::string("cannot read settings: ") + ex.what();
    return result;
  }
  catch(...)
  {
    result = SettingsLoadResult{};
    result.ok = false;
    result.message = "cannot read settings: unknown error.";
    return result;
  }
}

FileOutcome save_settings(const std::filesystem::path &path,
                          const AppSettings &settings)
{
  FileOutcome out;
  if(path.empty())
  {
    out.ok = true;
    out.message = "settings not written (in-memory session only).";
    return out;
  }

  try
  {
    const std::string shown = path_text(path);
    if(settings.memory_budget_mib == 0)
    {
      out.message = "cannot save settings to " + shown +
                    ": memory_budget_mib must be at least 1 MiB.";
      return out;
    }
    if(!valid_one_line_utf8_override(settings.recent_file_override))
    {
      out.message = "cannot save settings to " + shown +
                    ": recent_file_override must be a valid one-line UTF-8 "
                    "path.";
      return out;
    }

    std::error_code ec;
    if(std::filesystem::is_directory(path, ec))
    {
      out.message =
          "cannot write settings to " + shown + ": path is a directory.";
      return out;
    }
    ec.clear();
    if(path.has_parent_path())
    {
      std::filesystem::create_directories(path.parent_path(), ec);
      if(ec)
      {
        out.message = "cannot create settings directory for " + shown + ": " +
                      ec.message();
        return out;
      }
    }

    const std::string text = format_settings(settings);
    std::filesystem::path tmp = path;
    tmp += ".tmp";

    {
      std::ofstream stream(tmp, std::ios::binary | std::ios::trunc);
      if(!stream)
      {
        out.message = "cannot write settings to " + shown;
        return out;
      }
      stream.write(text.data(), static_cast<std::streamsize>(text.size()));
      stream.close();
      if(!stream)
      {
        std::filesystem::remove(tmp, ec);
        out.message = "failed while writing settings to " + shown;
        return out;
      }
    }

    std::filesystem::rename(tmp, path, ec);
    if(ec)
    {
      std::error_code cleanup_ec;
      std::filesystem::remove(tmp, cleanup_ec);
      out.message =
          "failed to write settings file " + shown + ": " + ec.message();
      return out;
    }

    out.ok = true;
    out.message = "saved settings to " + shown;
    return out;
  }
  catch(const std::exception &ex)
  {
    out.ok = false;
    out.message = std::string("cannot save settings: ") + ex.what();
    return out;
  }
  catch(...)
  {
    out.ok = false;
    out.message = "cannot save settings: unknown error.";
    return out;
  }
}

EffectiveSettings
resolve_effective_settings(const AppSettings &settings,
                           const std::filesystem::path &default_recent_path,
                           const char *env_memory_budget_mib,
                           const char *env_recent_file)
{
  EffectiveSettings effective;

  const std::uint64_t base_mib = settings.memory_budget_mib > 0
                                     ? settings.memory_budget_mib
                                     : kDefaultMemoryBudgetMiB;
  MemoryBudget base_budget;
  base_budget.ceiling_bytes = static_cast<double>(base_mib) * kMiBBytes;

  if(env_memory_budget_mib != nullptr)
  {
    const MemoryBudget env_budget =
        memory_budget_from_text(env_memory_budget_mib);
    if(env_budget.from_environment)
    {
      std::uint64_t env_mib = base_mib;
      (void)read_u64(env_memory_budget_mib, env_mib);
      effective.memory_budget = env_budget;
      effective.effective_memory_budget_mib = env_mib;
      effective.memory_budget_overridden = true;
      effective.memory_budget_note =
          std::string("overridden by environment variable ") +
          kMemoryBudgetEnvVar + ".";
    }
    else
    {
      effective.memory_budget = base_budget;
      effective.effective_memory_budget_mib = base_mib;
      effective.memory_budget.message =
          base_mib == kDefaultMemoryBudgetMiB
              ? env_budget.message
              : std::string(kMemoryBudgetEnvVar) +
                    " could not be parsed and was ignored. Keeping configured "
                    "budget of " +
                    format_bytes(base_budget.ceiling_bytes) + ".";
      effective.memory_budget_note = effective.memory_budget.message;
    }
  }
  else
  {
    effective.memory_budget = base_budget;
    effective.effective_memory_budget_mib = base_mib;
  }

  std::filesystem::path base_recent = default_recent_path;
  if(!settings.recent_file_override.empty())
  {
    const std::filesystem::path parsed =
        path_from_text(settings.recent_file_override);
    if(!parsed.empty() && is_one_line_path(parsed))
      base_recent = parsed;
  }

  if(env_recent_file != nullptr && *env_recent_file != '\0')
  {
    const std::filesystem::path env_path = path_from_text(env_recent_file);
    if(!env_path.empty())
    {
      effective.recent_file = env_path;
      effective.recent_file_overridden = true;
      effective.recent_file_note =
          std::string("overridden by environment variable ") +
          kRecentFileEnvVar + ".";
    }
    else
    {
      effective.recent_file = std::move(base_recent);
      effective.recent_file_note = std::string(kRecentFileEnvVar) +
                                   " is not valid UTF-8 and was ignored.";
    }
  }
  else
  {
    effective.recent_file = std::move(base_recent);
  }

  return effective;
}

EffectiveSettings
resolve_effective_settings(const AppSettings &settings,
                           const std::filesystem::path &default_recent_path)
{
  return resolve_effective_settings(settings, default_recent_path,
                                    getenv_compat(kMemoryBudgetEnvVar),
                                    getenv_compat(kRecentFileEnvVar));
}

FramePacingDecision resolve_frame_pacing(const AppSettings &settings,
                                         int monitor_refresh_hz, bool active,
                                         bool scripted)
{
  FramePacingDecision decision;
  if(scripted)
    return decision;

  if(settings.vsync)
  {
    decision.vsync = true;
    return decision;
  }

  if(!active && settings.idle_throttling)
  {
    decision.wait_for_events = true;
    decision.wait_timeout_seconds = kIdleWaitTimeoutSeconds;
    return decision;
  }

  const unsigned resolved_fps =
      settings.max_fps > 0
          ? settings.max_fps
          : (monitor_refresh_hz > 0 ? static_cast<unsigned>(monitor_refresh_hz)
                                    : 60u);
  decision.target_fps = resolved_fps;
  decision.target_frame_seconds = 1.0 / static_cast<double>(resolved_fps);
  return decision;
}

} // namespace nse::app
