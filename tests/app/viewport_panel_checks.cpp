// ImGui adapter regressions, with no window, backend initialisation or GL.
#include "ui/viewport_panel.hpp"

#include <imgui.h>
#include <imgui_internal.h> // inspect the window clip and emitted draw commands

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string_view>

namespace
{
int checks = 0;
void require(bool condition, const char *message)
{
  ++checks;
  if(!condition)
    throw std::runtime_error(message);
}

struct Context
{
  Context()
  {
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = {800, 600};
    io.DeltaTime = 1.0f / 60;
    io.ConfigInputTrickleEventQueue = false;
    unsigned char *pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  }
  ~Context() { ImGui::DestroyContext(); }
};

void begin(ImVec2 size, ImVec2 position = {20, 20})
{
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(position);
  ImGui::SetNextWindowSize(size);
}

void focus()
{
  const Context context;
  auto &io = ImGui::GetIO();
  nse::app::ViewportPanel panel;
  nse::app::Camera camera;
  nse::app::ViewportState state;
  const nse::app::SceneBounds bounds{true, {-2, -2, -5}, {2, 2, 5}};
  nse::app::CameraPose initial, lost, zoomed;
  for(int frame = 0; frame < 14; ++frame)
  {
    io.AddMousePosEvent(frame == 4 || frame == 12 ? 120.0f : 100.0f, 90);
    if(frame == 3 || frame == 11)
      io.AddMouseButtonEvent(0, true);
    if(frame == 13)
      io.AddMouseButtonEvent(0, false);
    if(frame == 5)
      io.AddFocusEvent(false);
    if(frame == 9)
      io.AddFocusEvent(true);
    if((frame >= 6 && frame <= 8) || frame == 10)
      io.AddMouseWheelEvent(0, 1);
    begin({300, 180});
    panel.draw(1, {4096, 4096});
    const bool platform_focused = frame < 5 || frame >= 9;
    const auto request = panel.request(platform_focused);
    require(request.input.focused == platform_focused,
            "focus was restored without a platform focus-gained event");
    require(state.resolve(camera, {}, bounds, request).camera.valid,
            "focus changes made the camera unavailable");
    if(frame == 2)
      initial = camera.pose();
    if(frame == 3)
      require(state.dragging(), "an owned press did not start a drag");
    if(frame == 4)
    {
      lost = camera.pose();
      require(lost != initial, "focused drag did not move the camera");
    }
    if(frame >= 5 && frame <= 9)
    {
      require(!state.dragging(), "focus loss did not cancel the drag");
      require(camera.pose() == lost,
              "unfocused input or focus recovery changed the camera");
    }
    if(frame >= 6 && frame <= 8)
    {
      require(!io.AppFocusLost, "the focus-loss pulse did not expire");
      require(request.input.hovered && io.MouseWheel == 1,
              "the unfocused wheel event did not reach the image");
    }
    if(frame == 10)
    {
      zoomed = camera.pose();
      require(zoomed.distance < lost.distance,
              "wheel zoom did not recover after platform focus returned");
    }
    if(frame == 11)
      require(state.dragging() && camera.pose() == zoomed,
              "a fresh press did not latch without replaying motion");
    if(frame == 12)
      require(camera.pose().yaw != zoomed.yaw,
              "a fresh drag did not recover after focus returned");
    if(frame == 13)
      require(!state.dragging(), "release did not end the recovered drag");
    ImGui::Render();
  }
}

void clipping()
{
  // Include tiny images, wrapped text taller than the image, ordinary sizes,
  // and a window partially outside the display. Exercise the deferred path.
  for(const ImVec2 size :
      {ImVec2{300, 80}, ImVec2{300, 90}, ImVec2{32, 180}, ImVec2{300, 180}})
    for(const ImVec2 position : {ImVec2{20, 20}, ImVec2{-40, -30}})
    {
      const Context context;
      nse::app::ViewportPanel panel;
      for(int frame = 0; frame < 2; ++frame)
      {
        begin(size, position);
        panel.draw(1,
                   {4096, 4096}); // includes End(), which pops the inner clip
        const auto request = panel.request(true);
        auto *window = ImGui::FindWindowByName("Viewport");
        auto *list = window->DrawList;
        const auto inner = window->InnerClipRect;
        const auto &r = request.rect;
        const ImVec4 expected{
            std::max(static_cast<float>(r.x), inner.Min.x),
            std::max(static_cast<float>(r.y), inner.Min.y),
            std::min(static_cast<float>(r.x + r.width), inner.Max.x),
            std::min(static_cast<float>(r.y + r.height), inner.Max.y)};
        const auto saved_lo = list->GetClipRectMin();
        const auto saved_hi = list->GetClipRectMax();
        const int first_index = list->IdxBuffer.Size;
        const int first_vertex = list->VtxBuffer.Size;
        panel.message("Viewport unavailable: camera or full geometry cannot "
                      "be represented.");
        require(list->GetClipRectMin().x == saved_lo.x &&
                    list->GetClipRectMin().y == saved_lo.y &&
                    list->GetClipRectMax().x == saved_hi.x &&
                    list->GetClipRectMax().y == saved_hi.y,
                "the error overlay leaked its clip into later drawing");
        if(!request.visible)
          require(list->IdxBuffer.Size == first_index,
                  "an invisible image emitted an error overlay");
        else
        {
          require(list->IdxBuffer.Size > first_index,
                  "the visible unavailable image has no background");
          for(const auto &command : list->CmdBuffer)
          {
            if(command.IdxOffset + command.ElemCount <=
                   static_cast<unsigned>(first_index) ||
               command.ElemCount == 0)
              continue;
            require(command.ClipRect.x >= expected.x &&
                        command.ClipRect.y >= expected.y &&
                        command.ClipRect.z <= expected.z &&
                        command.ClipRect.w <= expected.w,
                    "deferred error drawing escapes the clipped image");
          }
          const int vertices = list->VtxBuffer.Size - first_vertex;
          if(r.width <= 24 || r.height <= 24)
            require(vertices == 4, "a tiny image emitted unpadded text");
          else
            require(vertices > 4, "a usable image lost its error text");
        }
        ImGui::Render();
      }
    }
}
// THE CLICK, THROUGH THE REAL PANEL (Phase 9 G6f-D6). It is here rather than in
// a headless Catch case because the question is about the ADAPTER: whether
// ImGui's hover, activity and mouse state - as the production `ViewportPanel`
// reads them out of a real `ImGuiIO` - reach `ViewportState` as a press that
// ended on the image without motion. A Catch case can hand `resolve` a
// hand-built `ViewportInput`; only this can drive the panel that builds one.
//
// FIVE GESTURES, and four of them must NOT be clicks: a press that dragged the
// camera, a press released away from the image, a right-button press (which is
// a pan), and - since the G6f review - a press with a WHEEL NOTCH inside it,
// which is the camera moving just as much as an orbit is. The remaining one is
// the click, and its POSITION is checked too - the pick is a ray through that
// point, so a coordinate in the wrong space is a voxel in the wrong place.
void click()
{
  const Context context;
  auto &io = ImGui::GetIO();
  nse::app::ViewportPanel panel;
  nse::app::Camera camera;
  nse::app::ViewportState state;
  const nse::app::SceneBounds bounds{true, {-2, -2, -5}, {2, 2, 5}};
  // The image sits inside the window at {20, 20} + padding; 100, 90 is over it
  // for a 300 x 180 window, which the focus check above already relies on.
  int clicks = 0;
  for(int frame = 0; frame < 27; ++frame)
  {
    // frames 2-3: press and release with no motion - a click.
    // frames 6-8: press, move, release - a drag, and no click.
    // frames 11-13: press on the image, move the pointer off it, release.
    // frames 16-17: a RIGHT press and release, which is a pan and no click.
    // frames 20-22: press, WHEEL, release - a zoom, and no click.
    const bool off_item = frame == 12 || frame == 13;
    io.AddMousePosEvent(off_item ? 5.0f
                                 : (frame == 7 || frame == 8 ? 140.0f : 100.0f),
                        off_item ? 5.0f : 90.0f);
    if(frame == 2 || frame == 6 || frame == 11 || frame == 20)
      io.AddMouseButtonEvent(0, true);
    if(frame == 3 || frame == 8 || frame == 13 || frame == 22)
      io.AddMouseButtonEvent(0, false);
    if(frame == 16)
      io.AddMouseButtonEvent(1, true);
    if(frame == 17)
      io.AddMouseButtonEvent(1, false);
    // THE ZOOM INSIDE THE PRESS, on the frame between them: the wheel acts in
    // one frame where an orbit needs a press frame and a motion frame.
    if(frame == 21)
      io.AddMouseWheelEvent(0.0f, -1.0f);
    begin({300, 180});
    panel.draw(1, {4096, 4096});
    const auto request = panel.request(true);
    const auto resolved = state.resolve(camera, {}, bounds, request);
    if(resolved.click.happened)
    {
      ++clicks;
      require(frame == 3, "a gesture that was not a click reported one");
      require(std::abs(resolved.click.x - 100.0) < 0.001 &&
                  std::abs(resolved.click.y - 90.0) < 0.001,
              "the click did not carry the pointer's own position");
      // AND IT IS THE POSITION A RAY IS TAKEN FROM. The image rect is the
      // panel's own, so this is the whole of the picking seam's screen half.
      require(
          nse::app::viewport_ray(resolved, resolved.click.x, resolved.click.y)
              .has_value(),
          "a click inside the image produced no ray");
    }
    ImGui::Render();
  }
  require(clicks == 1, "expected exactly one click out of five gestures");
}
} // namespace

int main(int argc, char **argv)
{
  try
  {
    if(argc != 2)
      throw std::runtime_error("expected focus, clipping or click");
    const std::string_view name = argv[1];
    if(name == "focus")
      focus();
    else if(name == "clipping")
      clipping();
    else if(name == "click")
      click();
    else
      throw std::runtime_error("unknown viewport check");
    std::printf("%s passed (%d checks)\n", argv[1], checks);
    return 0;
  }
  catch(const std::exception &error)
  {
    std::fprintf(stderr, "viewport adapter: %s\n", error.what());
    return 1;
  }
}
