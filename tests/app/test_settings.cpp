// Persisted AppSettings and adaptive frame pacing policy (FW-9, FW-10).
//
// Strictly headless and offline: tests key/value serialisation, validation,
// empty-path scripted isolation, environment-variable precedence, and pure
// frame-pacing decisions without opening a window.

#include "settings.hpp"

#include "file_model.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

using nse::app::AppSettings;
using nse::app::EffectiveSettings;
using nse::app::FileOutcome;
using nse::app::FramePacingDecision;
using nse::app::SettingsLoadResult;

namespace
{

std::filesystem::path work_dir(const std::string &name)
{
  const std::filesystem::path dir =
      std::filesystem::path(NSE_TEST_WORK_DIR) / name;
  std::error_code failed;
  std::filesystem::remove_all(dir, failed);
  std::filesystem::create_directories(dir, failed);
  return dir;
}

std::string read_text(const std::filesystem::path &path)
{
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

void write_text(const std::filesystem::path &path, const std::string &text)
{
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

} // namespace

TEST_CASE("settings: defaults match FW-9 and FW-10 policy", "[app][settings]")
{
  const AppSettings defaults;
  CHECK(defaults.memory_budget_mib == 4096);
  CHECK(defaults.recent_file_override.empty());
  CHECK_FALSE(defaults.vsync);
  CHECK(defaults.max_fps == 0);
  CHECK(defaults.idle_throttling);
}

TEST_CASE("settings: round-trip save and load preserves fields including "
          "UTF-8 path",
          "[app][settings]")
{
  const std::filesystem::path dir = work_dir("settings_roundtrip");
  const std::filesystem::path path = dir / "nested" / "settings.cfg";

  AppSettings saved;
  saved.memory_budget_mib = 16384;
  saved.recent_file_override = "/tmp/r\xc3\xa9"
                               "acteur/recent_list";
  saved.vsync = true;
  saved.max_fps = 144;
  saved.idle_throttling = false;

  const FileOutcome outcome = nse::app::save_settings(path, saved);
  INFO("save message: " << outcome.message);
  REQUIRE(outcome.ok);
  REQUIRE(std::filesystem::exists(path));
  CHECK_FALSE(std::filesystem::exists(dir / "nested" / "settings.cfg.tmp"));

  const SettingsLoadResult loaded = nse::app::load_settings(path);
  CHECK(loaded.ok);
  CHECK(loaded.file_present);
  CHECK(loaded.warnings.empty());
  CHECK(loaded.message.empty());
  CHECK(loaded.settings == saved);

  // Overwriting an existing file preserves canonical output.
  saved.vsync = false;
  saved.max_fps = 0;
  saved.recent_file_override.clear();
  REQUIRE(nse::app::save_settings(path, saved).ok);
  const SettingsLoadResult reloaded = nse::app::load_settings(path);
  CHECK(reloaded.ok);
  CHECK(reloaded.warnings.empty());
  CHECK(reloaded.settings == saved);
}

TEST_CASE("settings: absent file returns defaults and I/O or invalid-write "
          "paths fail cleanly",
          "[app][settings]")
{
  const std::filesystem::path dir = work_dir("settings_io_errors");
  const std::filesystem::path missing = dir / "does_not_exist.cfg";

  const SettingsLoadResult absent = nse::app::load_settings(missing);
  CHECK(absent.ok);
  CHECK_FALSE(absent.file_present);
  CHECK(absent.warnings.empty());
  CHECK(absent.settings == AppSettings{});

  const SettingsLoadResult dir_read = nse::app::load_settings(dir);
  CHECK_FALSE(dir_read.ok);
  CHECK_FALSE(dir_read.message.empty());
  CHECK(dir_read.settings == AppSettings{});

  const FileOutcome dir_write = nse::app::save_settings(dir, AppSettings{});
  CHECK_FALSE(dir_write.ok);
  CHECK_FALSE(dir_write.message.empty());

  const std::filesystem::path target = dir / "settings.cfg";
  const AppSettings valid;
  REQUIRE(nse::app::save_settings(target, valid).ok);
  const std::string before = read_text(target);

  AppSettings bad_budget;
  bad_budget.memory_budget_mib = 0;
  const FileOutcome refused_zero = nse::app::save_settings(target, bad_budget);
  CHECK_FALSE(refused_zero.ok);
  CHECK_FALSE(refused_zero.message.empty());
  CHECK(read_text(target) == before);

  AppSettings bad_recent;
  bad_recent.recent_file_override = "/tmp/first\n/tmp/second";
  const FileOutcome refused_multiline =
      nse::app::save_settings(target, bad_recent);
  CHECK_FALSE(refused_multiline.ok);
  CHECK_FALSE(refused_multiline.message.empty());
  CHECK(read_text(target) == before);
}

TEST_CASE("settings: parser warns on unknown keys and rejects corrupt or "
          "out-of-range values",
          "[app][settings]")
{
  const std::filesystem::path dir = work_dir("settings_parse_warnings");
  const std::filesystem::path path = dir / "settings.cfg";

  write_text(path, "# comment\r\n"
                   "\r\n"
                   "malformed line without equals\r\n"
                   "unknown_key = 123\r\n"
                   "memory_budget_mib = 0\r\n"
                   "memory_budget_mib = -1\r\n"
                   "memory_budget_mib = lots\r\n"
                   "vsync = maybe\r\n"
                   "idle_throttling = yes\r\n"
                   "max_fps = -5\r\n"
                   "max_fps = 99999999999999999999\r\n"
                   "recent_file_override = /bad\rpath\r\n");

  const SettingsLoadResult loaded = nse::app::load_settings(path);
  CHECK(loaded.ok);
  CHECK(loaded.file_present);
  CHECK(loaded.warnings.size() == 10);
  CHECK_FALSE(loaded.message.empty());
  CHECK(loaded.settings == AppSettings{});

  // Strict 1/0 booleans and valid values still parse alongside unknown keys.
  const SettingsLoadResult numeric_bools =
      nse::app::parse_settings("memory_budget_mib = 8192\n"
                               "vsync = 1\n"
                               "idle_throttling = 0\n"
                               "max_fps = 120\n"
                               "future_option = ignored\n");
  CHECK(numeric_bools.ok);
  CHECK(numeric_bools.warnings.size() == 1);
  CHECK(numeric_bools.settings.memory_budget_mib == 8192);
  CHECK(numeric_bools.settings.vsync);
  CHECK_FALSE(numeric_bools.settings.idle_throttling);
  CHECK(numeric_bools.settings.max_fps == 120);
}

TEST_CASE("settings: empty path never reads or writes disk", "[app][settings]")
{
  const SettingsLoadResult loaded = nse::app::load_settings({});
  CHECK(loaded.ok);
  CHECK_FALSE(loaded.file_present);
  CHECK(loaded.warnings.empty());
  CHECK(loaded.message.empty());
  CHECK(loaded.settings == AppSettings{});

  AppSettings custom;
  custom.memory_budget_mib = 8192;
  custom.vsync = true;
  custom.max_fps = 90;
  const FileOutcome saved = nse::app::save_settings({}, custom);
  CHECK(saved.ok);
  CHECK_FALSE(saved.message.empty());
}

TEST_CASE("settings: environment variables override persisted settings without "
          "mutating disk",
          "[app][settings]")
{
  const std::filesystem::path dir = work_dir("settings_env_override");
  const std::filesystem::path settings_path = dir / "settings.cfg";
  const std::filesystem::path default_recent = dir / "default_recent";

  AppSettings persisted;
  persisted.memory_budget_mib = 8192;
  persisted.recent_file_override =
      nse::app::path_text(dir / "persisted_recent");
  REQUIRE(nse::app::save_settings(settings_path, persisted).ok);
  const std::string disk_before = read_text(settings_path);

  const EffectiveSettings no_env = nse::app::resolve_effective_settings(
      persisted, default_recent, nullptr, nullptr);
  CHECK_FALSE(no_env.memory_budget_overridden);
  CHECK(no_env.memory_budget_note.empty());
  CHECK(no_env.effective_memory_budget_mib == 8192);
  CHECK(no_env.memory_budget.ceiling_bytes == 8192.0 * 1024.0 * 1024.0);
  CHECK_FALSE(no_env.recent_file_overridden);
  CHECK(no_env.recent_file_note.empty());
  CHECK(no_env.recent_file == dir / "persisted_recent");

  // Empty override falls back to platform default recent path.
  AppSettings empty_override = persisted;
  empty_override.recent_file_override.clear();
  const EffectiveSettings uses_default_recent =
      nse::app::resolve_effective_settings(empty_override, default_recent,
                                           nullptr, nullptr);
  CHECK(uses_default_recent.recent_file == default_recent);

  // Environment variables take precedence and surface informational notes.
  const std::filesystem::path env_recent = dir / "env_recent";
  const std::string env_recent_utf8 = nse::app::path_text(env_recent);
  const EffectiveSettings overridden = nse::app::resolve_effective_settings(
      persisted, default_recent, "32768", env_recent_utf8.c_str());
  CHECK(overridden.memory_budget_overridden);
  CHECK(overridden.effective_memory_budget_mib == 32768);
  CHECK(overridden.memory_budget.ceiling_bytes == 32768.0 * 1024.0 * 1024.0);
  CHECK(overridden.memory_budget.from_environment);
  CHECK(overridden.memory_budget_note.find("overridden by environment "
                                           "variable") != std::string::npos);
  CHECK(overridden.memory_budget_note.find(nse::app::kMemoryBudgetEnvVar) !=
        std::string::npos);

  CHECK(overridden.recent_file_overridden);
  CHECK(overridden.recent_file == env_recent);
  CHECK(overridden.recent_file_note.find("overridden by environment "
                                         "variable") != std::string::npos);
  CHECK(overridden.recent_file_note.find(nse::app::kRecentFileEnvVar) !=
        std::string::npos);

  // Invalid NSE_MEMORY_BUDGET_MIB preserves persisted setting with a note.
  const EffectiveSettings invalid_env =
      nse::app::resolve_effective_settings(persisted, default_recent, "-5", "");
  CHECK_FALSE(invalid_env.memory_budget_overridden);
  CHECK(invalid_env.effective_memory_budget_mib == 8192);
  CHECK(invalid_env.memory_budget.ceiling_bytes == 8192.0 * 1024.0 * 1024.0);
  CHECK_FALSE(invalid_env.memory_budget.message.empty());
  CHECK_FALSE(invalid_env.recent_file_overridden);
  CHECK(invalid_env.recent_file == dir / "persisted_recent");

  // Persisted settings file on disk is untouched.
  CHECK(read_text(settings_path) == disk_before);
}

TEST_CASE("settings: frame pacing resolves refresh rate, vsync, idle wait, "
          "and scripted bypass",
          "[app][settings]")
{
  AppSettings settings; // vsync=false, max_fps=0, idle_throttling=true

  // Active with monitor refresh reported.
  const FramePacingDecision active_120 =
      nse::app::resolve_frame_pacing(settings, 120, true, false);
  CHECK_FALSE(active_120.vsync);
  CHECK_FALSE(active_120.wait_for_events);
  CHECK(active_120.target_fps == 120);
  CHECK(active_120.target_frame_seconds == Catch::Approx(1.0 / 120.0));

  const FramePacingDecision active_60 =
      nse::app::resolve_frame_pacing(settings, 60, true, false);
  CHECK(active_60.target_fps == 60);
  CHECK(active_60.target_frame_seconds == Catch::Approx(1.0 / 60.0));

  // Unreported monitor refresh (0 or negative) falls back to 60 Hz.
  for(int unreported : {0, -1})
  {
    const FramePacingDecision fallback =
        nse::app::resolve_frame_pacing(settings, unreported, true, false);
    CHECK(fallback.target_fps == 60);
    CHECK(fallback.target_frame_seconds == Catch::Approx(1.0 / 60.0));
  }

  // Explicit max_fps overrides monitor refresh rate.
  settings.max_fps = 144;
  const FramePacingDecision capped =
      nse::app::resolve_frame_pacing(settings, 120, true, false);
  CHECK(capped.target_fps == 144);
  CHECK(capped.target_frame_seconds == Catch::Approx(1.0 / 144.0));

  // Idle throttling drops to event-driven wait with 0.05 s timeout ceiling.
  const FramePacingDecision idle_wait =
      nse::app::resolve_frame_pacing(settings, 120, false, false);
  CHECK_FALSE(idle_wait.vsync);
  CHECK(idle_wait.wait_for_events);
  CHECK(idle_wait.wait_timeout_seconds == Catch::Approx(0.05));
  CHECK(idle_wait.target_fps == 0);
  CHECK(idle_wait.target_frame_seconds == 0.0);

  // Idle throttling disabled falls back to active frame cap.
  settings.idle_throttling = false;
  const FramePacingDecision idle_capped =
      nse::app::resolve_frame_pacing(settings, 120, false, false);
  CHECK_FALSE(idle_capped.vsync);
  CHECK_FALSE(idle_capped.wait_for_events);
  CHECK(idle_capped.target_fps == 144);
  CHECK(idle_capped.target_frame_seconds == Catch::Approx(1.0 / 144.0));

  // vsync enabled uses swap interval 1 with no software sleep or event wait.
  settings.vsync = true;
  settings.idle_throttling = true;
  for(bool active : {true, false})
  {
    const FramePacingDecision vsync_decision =
        nse::app::resolve_frame_pacing(settings, 120, active, false);
    CHECK(vsync_decision.vsync);
    CHECK_FALSE(vsync_decision.wait_for_events);
    CHECK(vsync_decision.wait_timeout_seconds == 0.0);
    CHECK(vsync_decision.target_fps == 0);
    CHECK(vsync_decision.target_frame_seconds == 0.0);
  }

  // Scripted (--frames >= 0) bypasses vsync, idle wait, and software sleeps.
  for(bool active : {true, false})
  {
    const FramePacingDecision scripted =
        nse::app::resolve_frame_pacing(settings, 120, active, true);
    CHECK_FALSE(scripted.vsync);
    CHECK_FALSE(scripted.wait_for_events);
    CHECK(scripted.wait_timeout_seconds == 0.0);
    CHECK(scripted.target_fps == 0);
    CHECK(scripted.target_frame_seconds == 0.0);
  }
}
