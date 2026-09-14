#pragma once

#include "viewport_input.hpp"

#include <string>

struct ImDrawList;

namespace nse::app
{
class ViewportPanel
{
public:
  bool draw(unsigned int texture, GraphicsLimits limits);
  // Resolve blocking after every panel has had the chance to open a popup.
  ViewportRequest request() const;
  // Same-frame unavailable overlay, after the selected scene is resolved.
  void message(const std::string &text);

private:
  ViewportRequest request_;
  ImDrawList *draw_list_ = nullptr; // valid only during this UI frame
};
} // namespace nse::app
