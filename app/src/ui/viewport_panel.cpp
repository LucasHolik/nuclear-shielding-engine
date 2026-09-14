#include "ui/viewport_panel.hpp"

#include <imgui.h>

#include <cmath>

namespace nse::app
{
bool ViewportPanel::draw(unsigned int texture, GraphicsLimits limits)
{
  request_ = {};
  draw_list_ = nullptr;
  const bool body = ImGui::Begin("Viewport");
  if(body)
  {
    request_.input.reset = ImGui::Button("Reset view");
    ImGui::SameLine();
    ImGui::TextDisabled(
        "Drag: orbit | Right / middle / Shift-drag: pan | Wheel: zoom");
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
      in.focused = !io.AppFocusLost;
      in.shift = io.KeyShift;
      in.dx = io.MouseDelta.x;
      in.dy = io.MouseDelta.y;
      for(int i = 0; i < 3; ++i)
      {
        in.pressed[static_cast<std::size_t>(i)] = ImGui::IsMouseClicked(i);
        in.down[static_cast<std::size_t>(i)] = ImGui::IsMouseDown(i);
      }
      if(!in.foreign_active && ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY))
        in.wheel = io.MouseWheel;
      draw_list_ = ImGui::GetWindowDrawList();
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

ViewportRequest ViewportPanel::request() const
{
  auto result = request_;
  result.input.blocked = ImGui::IsPopupOpen(
      nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
  result.input.focused = !ImGui::GetIO().AppFocusLost;
  return result;
}

void ViewportPanel::message(const std::string &text)
{
  if(text.empty() || draw_list_ == nullptr)
    return;
  const auto &r = request_.rect;
  const ImVec2 lo(static_cast<float>(r.x), static_cast<float>(r.y));
  const ImVec2 hi(static_cast<float>(r.x + r.width),
                  static_cast<float>(r.y + r.height));
  draw_list_->AddRectFilled(lo, hi, IM_COL32(26, 28, 33, 255));
  draw_list_->AddText(nullptr, 0, ImVec2(lo.x + 12, lo.y + 12),
                      IM_COL32(235, 205, 155, 255), text.c_str(), nullptr,
                      static_cast<float>(r.width - 24));
}
} // namespace nse::app
