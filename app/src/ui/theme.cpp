#include "ui/theme.hpp"

#include "file_model.hpp"

#include <implot.h>

#include <algorithm>
#include <cmath>
#include <system_error>
#include <vector>

namespace nse::app
{

namespace
{

constexpr float kBodyFontSize = 16.0f;
constexpr float kMonoFontSize = 15.0f;
constexpr float kMinUiScale = 1.0f;
constexpr float kMaxUiScale = 3.0f;

float sanitize_scale(float scale)
{
  if(!std::isfinite(scale) || scale <= 0.0f)
    return 1.0f;
  return std::clamp(scale, kMinUiScale, kMaxUiScale);
}

std::filesystem::path find_fonts_dir(const std::filesystem::path &exe_dir)
{
  std::vector<std::filesystem::path> candidates;
  if(!exe_dir.empty())
    candidates.push_back(exe_dir / "assets" / "fonts");
#ifdef NSE_ASSETS_DIR
  candidates.push_back(std::filesystem::path(NSE_ASSETS_DIR) / "fonts");
#endif
  candidates.push_back(std::filesystem::path("app") / "assets" / "fonts");

  for(const std::filesystem::path &dir : candidates)
  {
    std::error_code ec;
    if(std::filesystem::is_directory(dir, ec))
      return dir;
  }
  return {};
}

ImFont *try_load_ttf(ImGuiIO &io, const std::filesystem::path &file,
                     float size_pixels)
{
  std::error_code ec;
  if(!std::filesystem::is_regular_file(file, ec))
    return nullptr;
  ImFontConfig cfg;
  cfg.Flags |= ImFontFlags_NoLoadError;
  const std::string utf8 = path_text(file);
  if(utf8.empty())
    return nullptr;
  return io.Fonts->AddFontFromFileTTF(utf8.c_str(), size_pixels, &cfg);
}

} // namespace

const ThemeColors &theme_colors()
{
  static const ThemeColors kColors{
      ImVec4(0.240f, 0.520f, 0.860f, 1.00f), // accent
      ImVec4(0.320f, 0.600f, 0.940f, 1.00f), // accent_hover
      ImVec4(0.200f, 0.450f, 0.780f, 1.00f), // accent_active
      ImVec4(0.180f, 0.560f, 0.360f, 1.00f), // run_green
      ImVec4(0.220f, 0.660f, 0.430f, 1.00f), // run_green_hover
      ImVec4(0.150f, 0.480f, 0.300f, 1.00f), // run_green_active
      ImVec4(0.760f, 0.500f, 0.140f, 1.00f), // stop_amber
      ImVec4(0.860f, 0.580f, 0.180f, 1.00f), // stop_amber_hover
      ImVec4(0.740f, 0.240f, 0.240f, 1.00f), // stop_red
      ImVec4(0.850f, 0.300f, 0.300f, 1.00f), // stop_red_hover
      ImVec4(0.450f, 0.840f, 0.550f, 1.00f), // ok_green
      ImVec4(0.940f, 0.730f, 0.320f, 1.00f), // warning_amber
      ImVec4(0.950f, 0.450f, 0.420f, 1.00f), // error_red
      ImVec4(0.440f, 0.720f, 0.960f, 1.00f), // stale_blue
      ImVec4(0.560f, 0.595f, 0.655f, 1.00f), // muted_text
      ImVec4(0.130f, 0.142f, 0.168f, 1.00f), // toolbar_bg
      ImVec4(0.090f, 0.098f, 0.118f, 1.00f), // status_bar_bg
      ImVec4(0.105f, 0.115f, 0.135f, 1.00f), // panel_bg
      ImVec4(0.240f, 0.265f, 0.315f, 0.70f), // border_subtle
      IM_COL32(22, 24, 30, 255),             // viewport_backdrop
  };
  return kColors;
}

void apply_theme(ImGuiStyle &style)
{
  ImGui::StyleColorsDark(&style);
  const ThemeColors &c = theme_colors();

  style.WindowRounding = 5.0f;
  style.ChildRounding = 4.0f;
  style.FrameRounding = 4.0f;
  style.PopupRounding = 5.0f;
  style.ScrollbarRounding = 5.0f;
  style.GrabRounding = 4.0f;
  style.TabRounding = 4.0f;

  style.WindowBorderSize = 1.0f;
  style.ChildBorderSize = 1.0f;
  style.PopupBorderSize = 1.0f;
  style.FrameBorderSize = 1.0f;
  style.TabBorderSize = 0.0f;
  style.TabBarBorderSize = 1.0f;
  style.TabBarOverlineSize = 2.0f;

  style.WindowPadding = ImVec2(10.0f, 10.0f);
  style.FramePadding = ImVec2(8.0f, 4.0f);
  style.CellPadding = ImVec2(6.0f, 4.0f);
  style.ItemSpacing = ImVec2(8.0f, 6.0f);
  style.ItemInnerSpacing = ImVec2(6.0f, 4.0f);
  style.IndentSpacing = 18.0f;
  style.ScrollbarSize = 12.0f;
  style.GrabMinSize = 10.0f;

  ImVec4 *colors = style.Colors;
  colors[ImGuiCol_Text] = ImVec4(0.910f, 0.925f, 0.950f, 1.00f);
  colors[ImGuiCol_TextDisabled] = c.muted_text;
  colors[ImGuiCol_WindowBg] = c.panel_bg;
  colors[ImGuiCol_ChildBg] = ImVec4(0.095f, 0.105f, 0.125f, 1.00f);
  colors[ImGuiCol_PopupBg] = ImVec4(0.120f, 0.130f, 0.155f, 0.98f);
  colors[ImGuiCol_Border] = c.border_subtle;
  colors[ImGuiCol_BorderShadow] = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);

  colors[ImGuiCol_FrameBg] = ImVec4(0.155f, 0.170f, 0.200f, 1.00f);
  colors[ImGuiCol_FrameBgHovered] = ImVec4(0.200f, 0.220f, 0.260f, 1.00f);
  colors[ImGuiCol_FrameBgActive] = ImVec4(0.235f, 0.260f, 0.310f, 1.00f);

  colors[ImGuiCol_TitleBg] = ImVec4(0.090f, 0.098f, 0.116f, 1.00f);
  colors[ImGuiCol_TitleBgActive] = ImVec4(0.130f, 0.145f, 0.175f, 1.00f);
  colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.080f, 0.088f, 0.105f, 0.85f);
  colors[ImGuiCol_MenuBarBg] = c.toolbar_bg;

  colors[ImGuiCol_ScrollbarBg] = ImVec4(0.085f, 0.092f, 0.110f, 0.90f);
  colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.260f, 0.290f, 0.350f, 1.00f);
  colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.340f, 0.380f, 0.455f, 1.00f);
  colors[ImGuiCol_ScrollbarGrabActive] = c.accent;

  colors[ImGuiCol_CheckMark] = c.accent_hover;
  colors[ImGuiCol_SliderGrab] = c.accent;
  colors[ImGuiCol_SliderGrabActive] = c.accent_hover;

  colors[ImGuiCol_Button] = ImVec4(0.185f, 0.205f, 0.245f, 1.00f);
  colors[ImGuiCol_ButtonHovered] = ImVec4(0.245f, 0.275f, 0.330f, 1.00f);
  colors[ImGuiCol_ButtonActive] = c.accent_active;

  colors[ImGuiCol_Header] = ImVec4(0.185f, 0.210f, 0.255f, 0.85f);
  colors[ImGuiCol_HeaderHovered] = ImVec4(0.240f, 0.390f, 0.610f, 0.80f);
  colors[ImGuiCol_HeaderActive] = ImVec4(0.240f, 0.520f, 0.860f, 0.90f);

  colors[ImGuiCol_Separator] = ImVec4(0.230f, 0.255f, 0.305f, 0.70f);
  colors[ImGuiCol_SeparatorHovered] = c.accent;
  colors[ImGuiCol_SeparatorActive] = c.accent_hover;

  colors[ImGuiCol_ResizeGrip] = ImVec4(0.260f, 0.290f, 0.350f, 0.40f);
  colors[ImGuiCol_ResizeGripHovered] = c.accent;
  colors[ImGuiCol_ResizeGripActive] = c.accent_hover;

  colors[ImGuiCol_Tab] = ImVec4(0.125f, 0.138f, 0.165f, 1.00f);
  colors[ImGuiCol_TabHovered] = ImVec4(0.220f, 0.360f, 0.560f, 0.85f);
  colors[ImGuiCol_TabSelected] = ImVec4(0.180f, 0.295f, 0.460f, 1.00f);
  colors[ImGuiCol_TabSelectedOverline] = c.accent;
  colors[ImGuiCol_TabDimmed] = ImVec4(0.105f, 0.115f, 0.138f, 1.00f);
  colors[ImGuiCol_TabDimmedSelected] = ImVec4(0.150f, 0.215f, 0.320f, 1.00f);

  colors[ImGuiCol_DockingPreview] = ImVec4(0.240f, 0.520f, 0.860f, 0.60f);
  colors[ImGuiCol_DockingEmptyBg] = ImVec4(0.080f, 0.088f, 0.105f, 1.00f);

  colors[ImGuiCol_TableHeaderBg] = ImVec4(0.145f, 0.160f, 0.192f, 1.00f);
  colors[ImGuiCol_TableBorderStrong] = ImVec4(0.250f, 0.275f, 0.325f, 0.85f);
  colors[ImGuiCol_TableBorderLight] = ImVec4(0.200f, 0.220f, 0.265f, 0.55f);
  colors[ImGuiCol_TableRowBg] = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
  colors[ImGuiCol_TableRowBgAlt] = ImVec4(1.00f, 1.00f, 1.00f, 0.025f);

  colors[ImGuiCol_TextSelectedBg] = ImVec4(0.240f, 0.520f, 0.860f, 0.38f);
  colors[ImGuiCol_NavCursor] = c.accent_hover;

  if(ImPlot::GetCurrentContext() != nullptr)
  {
    ImPlotStyle &plot = ImPlot::GetStyle();
    plot.PlotPadding = ImVec2(8.0f, 8.0f);
    plot.LabelPadding = ImVec2(5.0f, 5.0f);
    plot.LegendPadding = ImVec2(8.0f, 6.0f);
    plot.LegendInnerPadding = ImVec2(6.0f, 4.0f);
    plot.Colors[ImPlotCol_PlotBg] = ImVec4(0.082f, 0.090f, 0.108f, 1.00f);
    plot.Colors[ImPlotCol_FrameBg] = c.panel_bg;
    plot.Colors[ImPlotCol_PlotBorder] = c.border_subtle;
    plot.Colors[ImPlotCol_AxisGrid] = ImVec4(0.350f, 0.385f, 0.455f, 0.28f);
    plot.Colors[ImPlotCol_AxisTick] = ImVec4(0.450f, 0.490f, 0.560f, 0.55f);
    plot.Colors[ImPlotCol_AxisText] = ImVec4(0.760f, 0.790f, 0.840f, 1.00f);
    plot.Colors[ImPlotCol_LegendBg] = ImVec4(0.110f, 0.120f, 0.145f, 0.92f);
    plot.Colors[ImPlotCol_LegendBorder] = c.border_subtle;
  }
}

UiFonts load_fonts(ImGuiIO &io, float content_scale,
                   const std::filesystem::path &exe_dir)
{
  const float scale = sanitize_scale(content_scale);
  const bool dynamic_atlas =
      (io.BackendFlags & ImGuiBackendFlags_RendererHasTextures) != 0;
  const float font_factor = dynamic_atlas ? 1.0f : scale;

  if(dynamic_atlas && ImGui::GetCurrentContext() != nullptr)
    ImGui::GetStyle().FontScaleDpi = scale;

  UiFonts fonts;
  const std::filesystem::path fonts_dir = find_fonts_dir(exe_dir);
  if(!fonts_dir.empty())
  {
    fonts.regular = try_load_ttf(io, fonts_dir / "Inter-Regular.ttf",
                                 kBodyFontSize * font_factor);
    fonts.semibold = try_load_ttf(io, fonts_dir / "Inter-SemiBold.ttf",
                                  kBodyFontSize * font_factor);
    fonts.mono = try_load_ttf(io, fonts_dir / "JetBrainsMono-Regular.ttf",
                              kMonoFontSize * font_factor);
  }

  if(fonts.regular == nullptr)
    fonts.regular = io.Fonts->AddFontDefault();
  if(fonts.semibold == nullptr)
    fonts.semibold = fonts.regular;
  if(fonts.mono == nullptr)
    fonts.mono = fonts.regular;

  io.FontDefault = fonts.regular;
  return fonts;
}

} // namespace nse::app
