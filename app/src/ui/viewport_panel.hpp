#pragma once

#include "viewport_input.hpp"

#include <array>
#include <string>

struct ImDrawList;

namespace nse::app
{
class ViewportPanel
{
public:
  bool draw(unsigned int texture, GraphicsLimits limits,
            bool *p_open = nullptr);
  // Resolve blocking after every panel has had the chance to open a popup.
  // Focus is persistent platform state, not ImGui's one-frame loss event.
  ViewportRequest request(bool focused) const;
  // Same-frame unavailable overlay, after the selected scene is resolved.
  void message(const std::string &text);

private:
  ViewportRequest request_;
  ImDrawList *draw_list_ = nullptr; // valid only during this UI frame
  std::array<float, 4> clip_{};     // image intersected with its window clip
};
} // namespace nse::app
