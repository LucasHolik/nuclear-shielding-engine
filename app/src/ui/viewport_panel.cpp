#include "ui/viewport_panel.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace nse::app
{
bool ViewportPanel::draw(unsigned int texture, GraphicsLimits limits,
                         bool *p_open, bool *preview, bool *show_tracks,
                         bool *show_heatmap)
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
    if(preview != nullptr)
    {
      ImGui::SameLine();
      ImGui::Checkbox("Preview", preview);
      ImGui::SetItemTooltip("Preview working geometry edits immediately (hides "
                            "result overlays).");
    }
    if(show_tracks != nullptr)
    {
      ImGui::SameLine();
      ImGui::Checkbox("Tracks", show_tracks);
      ImGui::SetItemTooltip("Show or hide recorded particle tracks.");
    }
    if(show_heatmap != nullptr)
    {
      ImGui::SameLine();
      ImGui::Checkbox("Heatmap", show_heatmap);
      ImGui::SetItemTooltip("Show or hide the mesh tally slice overlay.");
    }
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    ImGui::SetItemTooltip("Left-drag: orbit | Right / middle / Shift-drag: pan "
                          "| Wheel: zoom | Click: select mesh voxel");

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
