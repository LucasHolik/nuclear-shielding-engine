#include "viewport_input.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <limits>

using namespace nse::app;
namespace
{
const SceneBounds box{true, {-2, -3, -5}, {2, 3, 5}};
ViewportRequest request()
{
  ViewportRequest r;
  r.visible = true;
  r.rect = {10, 20, 800, 600};
  r.target = viewport_target(r.rect, 2, 2, {4096, 4096});
  r.input.hovered = r.input.owns_item = true;
  return r;
}
} // namespace

TEST_CASE(
    "viewport targets check physical pixels without changing logical aspect",
    "[app][camera]")
{
  const ImageRect rect{10, 20, 100.25, 200.5};
  const auto t = viewport_target(rect, 1.25, 2.5, {4096, 4096});
  REQUIRE(t.valid);
  CHECK(t.width == 125);
  CHECK(t.height == 501);
  for(double bad : {0.0, -1.0, 1e300, std::numeric_limits<double>::quiet_NaN()})
  {
    CHECK_FALSE(viewport_target({0, 0, bad, 100}, 2, 2, {4096, 4096}).valid);
    CHECK_FALSE(viewport_target(rect, bad, 2, {4096, 4096}).valid);
  }
  CHECK_FALSE(viewport_target(rect, 1, 1, {99, 4096}).valid);
  CHECK_FALSE(viewport_target(rect, 1, 1, {4096, 200}).valid);
  Camera a, b;
  ViewportState sa, sb;
  auto r = request();
  const auto fa = sa.resolve(a, {}, box, r);
  r.scale_x = 1.25;
  r.scale_y = 2.5;
  r.target = viewport_target(r.rect, r.scale_x, r.scale_y, {4096, 4096});
  const auto fb = sb.resolve(b, {}, box, r);
  CHECK(fa.camera.mvp == fb.camera.mvp);
  const auto ray_a = viewport_ray(fa, 210, 170),
             ray_b = viewport_ray(fb, 210, 170);
  REQUIRE(ray_a);
  REQUIRE(ray_b);
  CHECK(ray_a->direction == ray_b->direction);
  CHECK_FALSE(viewport_ray(fa, 9, 20));
  CHECK_FALSE(viewport_ray(fa, 10, 621));
}

TEST_CASE("viewport scene identity resets only the selected presentation",
          "[app][camera]")
{
  Camera camera;
  ViewportState state;
  auto r = request();
  auto id = presentation_id(1, 7);
  REQUIRE(state.resolve(camera, id, box, r).camera.valid);
  const auto fit = camera.pose();
  r.input.wheel = 1;
  state.resolve(camera, id, box, r);
  const auto moved = camera.pose();
  REQUIRE(moved != fit);
  r.input.wheel = 0;
  // Progress, Stop, completion, failed Open/preflight and pending edits keep
  // the selected run ID. Preview generation is ignored behind that run.
  for(std::uint64_t generation : {7, 8, 9})
  {
    state.resolve(camera, presentation_id(1, generation), box, r);
    CHECK(camera.pose() == moved);
  }
  for(const auto next : {presentation_id(2, 9), presentation_id(0, 9),
                         presentation_id(0, 10), presentation_id(3, 10)})
  {
    r.input.wheel = 100; // replacement discards this frame's input
    state.resolve(camera, next, box, r);
    CHECK(camera.pose() == fit);
    state.resolve(camera, next, box, r);
    CHECK(camera.pose() != fit);
  }
}

TEST_CASE(
    "viewport bounds recovery resize and reset preserve the intended pose",
    "[app][camera]")
{
  Camera camera;
  ViewportState state;
  auto r = request();
  state.resolve(camera, {}, box, r);
  const auto fit = camera.pose();
  r.rect.width = 100;
  state.resolve(camera, {}, box, r);
  CHECK(camera.pose().distance > fit.distance);
  r.input.wheel = 1;
  state.resolve(camera, {}, box, r);
  const auto moved = camera.pose();
  r.input.wheel = 0;
  r.rect.width = 800;
  state.resolve(camera, {}, box, r);
  CHECK(camera.pose() == moved);
  auto bounds = box;
  bounds.hi.z = 10;
  state.resolve(camera, {}, bounds, r);
  CHECK(camera.pose().target.z == 2.5);
  state.resolve(camera, {}, {}, r);
  state.resolve(camera, {}, box, r);
  CHECK(camera.pose() == fit);
  const SceneBounds invalid{true, {10, 0, 0}, {1, 1, 1}};
  CHECK_FALSE(state.resolve(camera, {}, invalid, r).camera.valid);
  REQUIRE(state.resolve(camera, {}, box, r).camera.valid);
  CHECK(camera.pose() == fit);
  r.input.reset = true;
  r.input.wheel = 100;
  state.resolve(camera, {}, box, r);
  CHECK(camera.pose() == fit);
}

TEST_CASE("viewport latches orbit pan and modifier only on an owned press",
          "[app][camera]")
{
  for(std::size_t button = 0; button < 3; ++button)
    for(bool shift : {false, true})
    {
      Camera camera;
      ViewportState state;
      auto r = request();
      state.resolve(camera, {}, box, r);
      const auto initial = camera.pose();
      r.input.shift = shift;
      r.input.pressed[button] = r.input.down[button] = true;
      r.input.dx = 500;
      state.resolve(camera, {}, box, r);
      CHECK(camera.pose() == initial);
      r.input.pressed = {};
      r.input.shift = !shift;
      r.input.hovered = false; // owned drag continues outside
      r.input.dx = 20;
      state.resolve(camera, {}, box, r);
      CHECK(state.dragging());
      if(button != 0 || shift)
      {
        CHECK(camera.pose().target != initial.target);
        CHECK(camera.pose().yaw == initial.yaw);
      }
      else
      {
        CHECK(camera.pose().target == initial.target);
        CHECK(camera.pose().yaw != initial.yaw);
      }
      r.input.down = {};
      state.resolve(camera, {}, box, r);
      CHECK_FALSE(state.dragging());
    }
}

TEST_CASE("viewport cancels blocked hidden foreign and replacement gestures",
          "[app][camera]")
{
  for(int reason = 0; reason < 7; ++reason)
  {
    Camera camera;
    ViewportState state;
    auto r = request();
    PresentationId id{};
    state.resolve(camera, id, box, r);
    r.input.pressed[0] = r.input.down[0] = true;
    state.resolve(camera, id, box, r);
    REQUIRE(state.dragging());
    r.input.pressed = {};
    r.input.dx = 30;
    if(reason == 0)
      r.input.blocked = true;
    if(reason == 1)
      r.input.focused = false;
    if(reason == 2)
      r.visible = false;
    if(reason == 3)
      r.target.valid = false;
    if(reason == 4)
      r.input.owns_item = false;
    if(reason == 5)
      id.run = 1;
    if(reason == 6)
      r.input.reset = true;
    state.resolve(camera, id, box, r);
    CHECK_FALSE(state.dragging());
    const auto stopped = camera.pose();
    r = request();
    r.input.down[0] = true; // still held, but no fresh press
    r.input.dx = 50;
    state.resolve(camera, id, box, r);
    CHECK_FALSE(state.dragging());
    CHECK(camera.pose() == stopped);
  }
  Camera camera;
  ViewportState state;
  auto r = request();
  state.resolve(camera, {}, box, r);
  const auto initial = camera.pose();
  r.input.owns_item = false;
  r.input.foreign_active = true;
  r.input.down[0] = true;
  r.input.wheel = 1;
  r.input.dx = 50;
  state.resolve(camera, {}, box, r);
  CHECK_FALSE(state.dragging());
  CHECK(camera.pose() == initial);
}

TEST_CASE("viewport upload key changes with mapping and geometry only",
          "[app][camera]")
{
  CylinderUploadKey key;
  std::vector<SceneCylinder> cylinders{{2, 5, {1, 0, 0}}};
  Camera camera;
  REQUIRE(camera.reset(box, 1));
  auto frame = camera.frame(box, 1);
  CHECK(key.update(cylinders, frame.mapping));
  CHECK_FALSE(key.update(cylinders, frame.mapping));
  camera.orbit(10, 20);
  camera.pan(20, 30, 600);
  camera.zoom(1);
  CHECK_FALSE(key.update(cylinders, camera.frame(box, 1).mapping));
  frame.mapping.origin.x += 1;
  CHECK(key.update(cylinders, frame.mapping));
  frame.mapping.scale *= 2;
  CHECK(key.update(cylinders, frame.mapping));
  cylinders[0].color[0] = 0;
  CHECK(key.update(cylinders, frame.mapping));
  CHECK(key.update({}, frame.mapping));
}
