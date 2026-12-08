#include "ui/viewport_panel.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace nse::app
{
bool ViewportPanel::draw(unsigned int texture, GraphicsLimits limits,
                         bool *p_open, ViewportOverlayControls *controls)
{
  request_ = {};
  draw_list_ = nullptr;
  if(p_open != nullptr && !*p_open)
    return false;
  const bool body = ImGui::Begin("Viewport", p_open);
  if(body)
  {
    // Single-row compact top bar (kept <= 30 px total height so headless
    // viewport click/focus checks remain inside the scene region).
    request_.input.reset = ImGui::Button("Reset view");
    ImGui::SameLine();
    if(ImGui::Button("View"))
      ImGui::OpenPopup("##viewport_presets");
    ImGui::SetItemTooltip("Switch camera to a standard view preset.");
    if(ImGui::BeginPopup("##viewport_presets"))
    {
      auto preset_item = [&](const char *label, const char *tip,
                             CameraPreset preset) {
        if(ImGui::MenuItem(label) && controls != nullptr &&
           controls->preset_request != nullptr)
        {
          *controls->preset_request = preset;
        }
        ImGui::SetItemTooltip("%s", tip);
      };
      preset_item("Iso", "Isometric 3D view", CameraPreset::iso);
      preset_item("XY", "Top-down onto XY plane (+X right, +Y up)",
                  CameraPreset::xy);
      preset_item("XZ", "Front view onto XZ plane (+X right, +Z up)",
                  CameraPreset::xz);
      preset_item("YZ", "Side view onto YZ plane (+Y right, +Z up)",
                  CameraPreset::yz);
      ImGui::EndPopup();
    }

    const bool preview_active = controls != nullptr &&
                                controls->preview != nullptr &&
                                *controls->preview;
    if(controls != nullptr && controls->preview != nullptr)
    {
      ImGui::SameLine();
      ImGui::Checkbox("Preview", controls->preview);
      ImGui::SetItemTooltip("Preview working geometry edits immediately (hides "
                            "result overlays).");
    }
    if(controls != nullptr && controls->show_tracks != nullptr)
    {
      const bool tracks_available = !preview_active && controls->has_tracks;
      ImGui::SameLine();
      ImGui::BeginDisabled(!tracks_available);
      ImGui::Checkbox("Tracks", controls->show_tracks);
      ImGui::EndDisabled();
      if(preview_active)
      {
        ImGui::SetItemTooltip(
            "Track overlay is hidden while Working Preview is active.");
      }
      else if(!controls->has_tracks)
      {
        ImGui::SetItemTooltip(
            "No tracks in the active compiled run (enable track recording in "
            "the Tracks panel and run).");
      }
      else
      {
        ImGui::SetItemTooltip("Show or hide recorded particle tracks.");
      }
    }
    if(controls != nullptr && controls->show_heatmap != nullptr)
    {
      const bool heatmap_available = !preview_active && controls->has_mesh;
      ImGui::SameLine();
      ImGui::BeginDisabled(!heatmap_available);
      ImGui::Checkbox("Heatmap", controls->show_heatmap);
      ImGui::EndDisabled();
      if(preview_active)
      {
        ImGui::SetItemTooltip(
            "Heatmap overlay is hidden while Working Preview is active.");
      }
      else if(!controls->has_mesh)
      {
        ImGui::SetItemTooltip(
            "No mesh tally in the active compiled run (enable mesh tally in "
            "the Heatmap panel and run).");
      }
      else
      {
        ImGui::SetItemTooltip("Show or hide the mesh tally slice overlay.");
      }
    }
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    ImGui::SetItemTooltip("Left-drag: orbit | Right / middle / Shift-drag: pan "
                          "| Wheel: zoom | Click: select mesh voxel");
    if(preview_active)
    {
      ImGui::SameLine();
      const ImGuiStyle &style = ImGui::GetStyle();
      const char *badge = "Working Preview";
      const ImVec2 text_size = ImGui::CalcTextSize(badge);
      const float pad_x = style.FramePadding.x;
      const float pill_w = text_size.x + pad_x * 2.0f;
      const float pill_h = ImGui::GetFrameHeight();
      const ImVec2 p0 = ImGui::GetCursorScreenPos();
      const ImVec2 p1(p0.x + pill_w, p0.y + pill_h);
      ImGui::Dummy(ImVec2(pill_w, pill_h));
      ImDrawList *dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(p0, p1, IM_COL32(95, 68, 20, 210), style.FrameRounding);
      dl->AddRect(p0, p1, IM_COL32(230, 175, 70, 220), style.FrameRounding);
      dl->AddText(ImVec2(p0.x + pad_x, p0.y + (pill_h - text_size.y) * 0.5f),
                  IM_COL32(250, 215, 130, 255), badge);
      ImGui::SetItemTooltip("Showing live working geometry edits; compiled run "
                            "overlays are hidden.");
    }

    const auto avail = ImGui::GetContentRegionAvail();
    const auto &io = ImGui::GetIO();
    if(std::isfinite(avail.x) && std::isfinite(avail.y) && avail.x > 0 &&
       avail.y > 0 && io.DisplaySize.x > 0 && io.DisplaySize.y > 0)
    {
      ImGui::InvisibleButton("##scene", avail,
                             ImGuiButtonFlags_MouseButtonLeft |
                                 ImGuiButtonFlags_MouseButtonRight |
                                 ImGuiButtonFlags_MouseButtonMiddle);
      const auto lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
      request_.visible = ImGui::IsItemVisible();
      request_.rect = {lo.x, lo.y, hi.x - lo.x, hi.y - lo.y};
      request_.scale_x = io.DisplayFramebufferScale.x;
      request_.scale_y = io.DisplayFramebufferScale.y;
      request_.target = viewport_target(request_.rect, request_.scale_x,
                                        request_.scale_y, limits);
      auto &in = request_.input;
      in.hovered = ImGui::IsItemHovered();
      in.owns_item = ImGui::IsItemActive();
      in.foreign_active = ImGui::IsAnyItemActive() && !in.owns_item;
      in.shift = io.KeyShift;
      in.dx = io.MouseDelta.x;
      in.dy = io.MouseDelta.y;
      in.cursor_x = io.MousePos.x;
      in.cursor_y = io.MousePos.y;
      for(int i = 0; i < 3; ++i)
      {
        in.pressed[static_cast<std::size_t>(i)] = ImGui::IsMouseClicked(i);
        in.down[static_cast<std::size_t>(i)] = ImGui::IsMouseDown(i);
      }
      if(!in.foreign_active && ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY))
        in.wheel = io.MouseWheel;
      draw_list_ = ImGui::GetWindowDrawList();
      const auto clip_lo = draw_list_->GetClipRectMin();
      const auto clip_hi = draw_list_->GetClipRectMax();
      clip_ = {std::max(lo.x, clip_lo.x), std::max(lo.y, clip_lo.y),
               std::min(hi.x, clip_hi.x), std::min(hi.y, clip_hi.y)};
      if(request_.target.valid)
        draw_list_->AddImage(static_cast<ImTextureID>(texture), lo, hi,
                             ImVec2(0, 1), ImVec2(1, 0));
      else
        message("Viewport unavailable: target exceeds the graphics limits.");
    }
  }
  ImGui::End();
  return body;
}

ViewportRequest ViewportPanel::request(bool focused) const
{
  auto result = request_;
  result.input.blocked = ImGui::IsPopupOpen(
      nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
  result.input.focused = focused && !ImGui::GetIO().AppFocusLost;
  return result;
}

void ViewportPanel::message(const std::string &text)
{
  if(text.empty() || draw_list_ == nullptr || !request_.visible ||
     clip_[0] >= clip_[2] || clip_[1] >= clip_[3])
    return;
  const auto &r = request_.rect;
  const ImVec2 lo(static_cast<float>(r.x), static_cast<float>(r.y));
  const ImVec2 hi(static_cast<float>(r.x + r.width),
                  static_cast<float>(r.y + r.height));
  // End() has already popped the window clip on the deferred error path.
  draw_list_->PushClipRect({clip_[0], clip_[1]}, {clip_[2], clip_[3]}, true);
  draw_list_->AddRectFilled(lo, hi, IM_COL32(26, 28, 33, 255));
  // Non-positive wrap width means unwrapped text in ImGui. Tiny images show
  // the unavailable background until there is space inside the padding.
  if(r.width > 24 && r.height > 24)
    draw_list_->AddText(nullptr, 0, ImVec2(lo.x + 12, lo.y + 12),
                        IM_COL32(235, 205, 155, 255), text.c_str(), nullptr,
                        static_cast<float>(r.width - 24));
  draw_list_->PopClipRect();
}
} // namespace nse::app
