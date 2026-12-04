#pragma once

#include <imgui.h>

#include <filesystem>

namespace nse::app
{

// Semantic palette for the scientific workstation UI. Colours are calibrated
// against the dark slate theme applied by `apply_theme()`.
struct ThemeColors
{
  ImVec4 accent;
  ImVec4 accent_hover;
  ImVec4 accent_active;
  ImVec4 run_green;
  ImVec4 run_green_hover;
  ImVec4 run_green_active;
  ImVec4 stop_amber;
  ImVec4 stop_amber_hover;
  ImVec4 stop_red;
  ImVec4 stop_red_hover;
  ImVec4 ok_green;
  ImVec4 warning_amber;
  ImVec4 error_red;
  ImVec4 stale_blue;
  ImVec4 muted_text;
  ImVec4 toolbar_bg;
  ImVec4 status_bar_bg;
  ImVec4 panel_bg;
  ImVec4 border_subtle;
  ImU32 viewport_backdrop;
};

const ThemeColors &theme_colors();

// Apply the dark scientific workstation theme to `style` (and to ImPlot's
// active style when an ImPlot context is current).
void apply_theme(ImGuiStyle &style);

struct UiFonts
{
  ImFont *regular = nullptr;
  ImFont *semibold = nullptr;
  ImFont *mono = nullptr;
};

// Load bundled Inter (Regular, SemiBold) and JetBrains Mono fonts for
// `content_scale` (the logical UI scale not already covered by
// `io.DisplayFramebufferScale`), searching beside `exe_dir`, `NSE_ASSETS_DIR`,
// and `app/assets/fonts`. Falls back cleanly to `AddFontDefault()` if any
// asset file is absent or unreadable.
UiFonts load_fonts(ImGuiIO &io, float content_scale,
                   const std::filesystem::path &exe_dir = {});

} // namespace nse::app
