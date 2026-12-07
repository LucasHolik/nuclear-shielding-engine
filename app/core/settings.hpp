#pragma once

// AppSettings and adaptive frame pacing policy (FW-9, FW-10, D-007).
//
// Strictly GUI-free: lives in nse_app_core so every rule - key/value parsing,
// canonical writing, empty-path scripted isolation, environment-variable
// precedence, and adaptive frame pacing - has headless unit tests in
// tests/app/ without opening a window.

#include "budget.hpp"
#include "file_model.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace nse::app
{

inline constexpr std::uint64_t kDefaultMemoryBudgetMiB = 4096;

struct AppSettings
{
  // Positive whole MiB; mirrors kDefaultMemoryCeilingBytes (4 GiB).
  std::uint64_t memory_budget_mib = kDefaultMemoryBudgetMiB;
  // Optional UTF-8 path overriding the platform recent-file location; empty
  // uses the platform default.
  std::string recent_file_override;
  // Default OFF per FW-10.
  bool vsync = false;
  // 0 follows the current monitor's refresh rate (falling back to 60 Hz when
  // unreported).
  unsigned max_fps = 0;
  // Drop to an event-driven wait when idle.
  bool idle_throttling = true;

  bool operator==(const AppSettings &) const = default;
};

struct SettingsLoadResult
{
  AppSettings settings;
  // False only on I/O failure (for example an unreadable file or directory).
  // An absent file returns ok == true with default settings.
  bool ok = true;
  bool file_present = false;
  std::vector<std::string> warnings;
  std::string message;
};

struct EffectiveSettings
{
  MemoryBudget memory_budget;
  std::uint64_t effective_memory_budget_mib = kDefaultMemoryBudgetMiB;
  bool memory_budget_overridden = false;
  std::string memory_budget_note;

  std::filesystem::path recent_file;
  bool recent_file_overridden = false;
  std::string recent_file_note;
};

struct FramePacingDecision
{
  bool vsync = false;
  bool wait_for_events = false;
  double wait_timeout_seconds = 0.0;
  // 0 when uncapped or driven by vsync / event wait; otherwise resolved FPS.
  unsigned target_fps = 0;
  // 0.0 when no software sleep is required; otherwise 1.0 / target_fps.
  double target_frame_seconds = 0.0;

  bool operator==(const FramePacingDecision &) const = default;
};

// Parse key/value settings text without touching disk. Unknown keys and
// invalid/out-of-range values produce warnings while keeping safe defaults.
SettingsLoadResult parse_settings(std::string_view text);

// Serialise `settings` to canonical key/value text.
std::string format_settings(const AppSettings &settings);

// Read settings from `path`. When `path` is empty, returns default AppSettings
// without touching disk (scripted --frames contract).
SettingsLoadResult load_settings(const std::filesystem::path &path);

// Write `settings` to `path`. When `path` is empty, succeeds as a no-op without
// touching disk (scripted --frames contract).
FileOutcome save_settings(const std::filesystem::path &path,
                          const AppSettings &settings);

// Resolve the effective MemoryBudget and recent-file path from persisted
// `settings`, `default_recent_path`, and explicit environment-variable values
// without mutating `settings` on disk. Split from std::getenv for hermetic
// testing on the same pattern as memory_budget_from_text.
EffectiveSettings
resolve_effective_settings(const AppSettings &settings,
                           const std::filesystem::path &default_recent_path,
                           const char *env_memory_budget_mib,
                           const char *env_recent_file);

// Read NSE_MEMORY_BUDGET_MIB and NSE_RECENT_FILE from the process environment
// and resolve effective settings.
EffectiveSettings
resolve_effective_settings(const AppSettings &settings,
                           const std::filesystem::path &default_recent_path);

// Pure adaptive frame pacing policy (FW-10):
// - scripted (--frames >= 0): disables idle wait and cap sleeps;
// - vsync: enables swap interval 1 with no extra software sleep;
// - !vsync && !active && idle_throttling: event-driven wait (0.05 s ceiling);
// - !vsync && (active || !idle_throttling): software frame cap to max_fps or
//   monitor_refresh_hz (falling back to 60 Hz when unreported).
FramePacingDecision resolve_frame_pacing(const AppSettings &settings,
                                         int monitor_refresh_hz, bool active,
                                         bool scripted);

} // namespace nse::app
