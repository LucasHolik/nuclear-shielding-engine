#include "camera.hpp"
#include "viewport_input.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <limits>
#include <numbers>

using namespace nse::app;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using nse::core::Vec3;

namespace
{
const SceneBounds box{true, {-2, -3, -5}, {2, 3, 5}};
void contained(const CameraFrame &frame, const SceneBounds &bounds)
{
  REQUIRE(frame.valid);
  for(int i = 0; i < 8; ++i)
  {
    const auto p = project(frame, {i & 1 ? bounds.lo.x : bounds.hi.x,
                                   i & 2 ? bounds.lo.y : bounds.hi.y,
                                   i & 4 ? bounds.lo.z : bounds.hi.z});
    REQUIRE(p);
    CHECK(std::abs(p->x) < 1.0);
    CHECK(std::abs(p->y) < 1.0);
    CHECK(std::abs(p->z) < 1.0);
  }
}
void near(Vec3 a, Vec3 b, double tolerance = 1e-10)
{
  CHECK_THAT(a.x, WithinAbs(b.x, tolerance));
  CHECK_THAT(a.y, WithinAbs(b.y, tolerance));
  CHECK_THAT(a.z, WithinAbs(b.z, tolerance));
}
} // namespace

TEST_CASE("camera reset encloses corners across aspects and graphics scales",
          "[app][camera]")
{
  for(double scale :
      {static_cast<double>(std::numeric_limits<float>::min()), 1.0,
       std::sqrt(std::numeric_limits<float>::max()) / 640.0})
    for(double aspect : {0.01, 0.25, 1.0, 4.0, 100.0})
    {
      const SceneBounds bounds{true, Vec3{8, -23, 25} * scale,
                               Vec3{12, -17, 35} * scale};
      Camera camera;
      REQUIRE(camera.reset(bounds, aspect));
      contained(camera.frame(bounds, aspect), bounds);
      CHECK(camera.pose().target == Vec3{10 * scale, -20 * scale, 30 * scale});
      const auto map = render_mapping(bounds);
      REQUIRE(map);
      CHECK_THAT(map->scale / scale, WithinRel(std::sqrt(38.0), 1e-14));
    }
}

TEST_CASE("camera reset handles empty point flat and invalid bounds",
          "[app][camera]")
{
  Camera camera;
  REQUIRE(camera.reset({}, 1));
  CHECK(camera.frame({}, 1).valid);
  const SceneBounds point{true, {7, 8, 9}, {7, 8, 9}};
  REQUIRE(camera.reset(point, 1));
  CHECK(render_mapping(point)->scale == 1.0);
  contained(camera.frame(point, 1), point);
  const SceneBounds flat{true, {-2, 3, 8}, {7, 3, 20}};
  REQUIRE(camera.reset(flat, 0.2));
  contained(camera.frame(flat, 0.2), flat);
  const auto pose = camera.pose();
  const double nan = std::numeric_limits<double>::quiet_NaN();
  for(const auto invalid : {SceneBounds{true, {2, 0, 0}, {1, 1, 1}},
                            SceneBounds{true, {nan, 0, 0}, {1, 1, 1}}})
  {
    CHECK_FALSE(camera.reset(invalid, 1));
    CHECK_FALSE(camera.frame(invalid, 1).valid);
    CHECK(camera.pose() == pose);
  }
  for(double aspect : {0.0, -1.0, nan, std::numeric_limits<double>::infinity()})
  {
    CHECK_FALSE(camera.reset(box, aspect));
    CHECK_FALSE(camera.frame(box, aspect).valid);
    CHECK(camera.pose() == pose);
  }
}

TEST_CASE("camera orbit is z up orthonormal bounded and idle invariant",
          "[app][camera]")
{
  Camera camera;
  REQUIRE(camera.reset(box, 1));
  const auto original = camera.pose();
  const auto frame = camera.frame(box, 1);
  CHECK_FALSE(camera.orbit(0, 0));
  CHECK_FALSE(camera.pan(0, 0, 600));
  CHECK_FALSE(camera.zoom(0));
  CHECK(camera.pose() == original);
  CHECK(camera.frame(box, 1).mvp == frame.mvp);
  for(double dy : {-1e300, 1e300})
  {
    REQUIRE(camera.orbit(1e300, dy));
    CHECK(camera.pose().target == original.target);
    CHECK(camera.pose().distance == original.distance);
    CHECK(std::abs(camera.pose().yaw) <= std::numbers::pi);
    CHECK(std::abs(camera.pose().pitch) < std::numbers::pi / 2);
    const auto f = camera.frame(box, 1);
    REQUIRE(f.valid);
    const Vec3 right{f.mvp[0], f.mvp[4], f.mvp[8]};
    const Vec3 up{f.mvp[1], f.mvp[5], f.mvp[9]};
    CHECK_THAT(right.dot(up), WithinAbs(0, 1e-6));
    CHECK_THAT(right.norm(),
               WithinRel(1 / std::tan(std::numbers::pi / 8), 1e-6));
    CHECK_THAT(up.norm(), WithinRel(right.norm(), 1e-6));
  }
  const auto pose = camera.pose();
  const double nan = std::numeric_limits<double>::quiet_NaN();
  CHECK_FALSE(camera.orbit(nan, 1));
  CHECK_FALSE(camera.pan(1, nan, 600));
  CHECK_FALSE(camera.pan(1, 1, 0));
  CHECK_FALSE(camera.zoom(nan));
  CHECK(camera.pose() == pose);
}

TEST_CASE("camera pan follows logical pixel direction and depth scale",
          "[app][camera]")
{
  Camera camera;
  REQUIRE(camera.reset(box, 2));
  const auto before = project(camera.frame(box, 2), {});
  REQUIRE(before);
  REQUIRE(camera.pan(60, 30, 600));
  const auto after = project(camera.frame(box, 2), {});
  REQUIRE(after);
  CHECK_THAT(after->x - before->x, WithinAbs(2 * 60.0 / 1200, 1e-6));
  CHECK_THAT(after->y - before->y, WithinAbs(-2 * 30.0 / 600, 1e-6));
  Camera other;
  REQUIRE(other.reset(box, 2));
  REQUIRE(other.pan(120, 60, 1200));
  CHECK(other.pose() == camera.pose());
  REQUIRE(camera.pan(1e10, 1e10, 600));
  CHECK_THAT(camera.pose().target.norm() / render_mapping(box)->scale,
             WithinRel(10000.0, 1e-12));
  CHECK(camera.frame(box, 2).valid);
}

TEST_CASE("camera multiplicative zoom stays finite and reset restores fit",
          "[app][camera]")
{
  Camera camera;
  REQUIRE(camera.reset(box, 0.001));
  const auto original = camera.pose();
  REQUIRE(camera.zoom(0.25));
  CHECK_THAT(camera.pose().distance,
             WithinRel(original.distance * std::exp(-0.15 * 0.25)));
  for(double wheel : {1e300, -1e300})
    for(int i = 0; i < 100; ++i)
    {
      REQUIRE(camera.zoom(wheel));
      CHECK(std::isfinite(camera.pose().distance));
      CHECK(camera.pose().distance > 0);
      CHECK(camera.frame(box, 0.001).valid);
    }
  REQUIRE(camera.reset(box, 0.001));
  CHECK(camera.pose() == original);
  contained(camera.frame(box, 0.001), box);
}

TEST_CASE("camera exact frame projects and unprojects centimetres and rays",
          "[app][camera]")
{
  for(double scale : {1e-37, 1.0, 1e16})
  {
    const SceneBounds bounds{true, Vec3{8, -23, 25} * scale,
                             Vec3{12, -17, 35} * scale};
    Camera camera;
    REQUIRE(camera.reset(bounds, 1.7));
    REQUIRE(camera.orbit(50, -20));
    REQUIRE(camera.pan(20, -10, 500));
    const auto frame = camera.frame(bounds, 1.7);
    REQUIRE(frame.valid);
    const auto p = Vec3{11, -21, 29} * scale;
    const auto ndc = project(frame, p);
    REQUIRE(ndc);
    const auto result = unproject(frame, *ndc);
    REQUIRE(result);
    near(*result / scale, p / scale, 1e-10);
    for(std::size_t c = 0; c < 4; ++c)
      for(std::size_t r = 0; r < 4; ++r)
      {
        double value = 0;
        for(std::size_t k = 0; k < 4; ++k)
          value += frame.mvp[k * 4 + r] * frame.inverse[c * 4 + k];
        CHECK_THAT(value, WithinAbs(c == r ? 1 : 0, 1e-10));
      }
    const auto ray = camera_ray(frame, (ndc->x + 1) / 2, (1 - ndc->y) / 2);
    REQUIRE(ray);
    CHECK_THAT(ray->direction.norm(), WithinAbs(1, 1e-12));
    const auto displacement = (p - ray->origin) / scale;
    CHECK(displacement.dot(ray->direction) > 0);
    CHECK(displacement.cross(ray->direction).norm() < 1e-10);
    const auto top = camera_ray(frame, 0.5, 0),
               bottom = camera_ray(frame, 0.5, 1);
    REQUIRE(top);
    REQUIRE(bottom);
    CHECK(top->direction.z > bottom->direction.z);
  }
  CHECK_FALSE(project({}, {}));
  CHECK_FALSE(unproject({}, {}));
  CHECK_FALSE(camera_ray({}, 0.5, 0.5));
  CameraFrame singular;
  singular.valid = true;
  CHECK_FALSE(project(singular, {})); // zero homogeneous divisor
  CHECK_FALSE(unproject(singular, {}));
  CHECK_FALSE(camera_ray(singular, 0.5, 0.5));
  Camera camera;
  REQUIRE(camera.reset(box, 1));
  CHECK_FALSE(camera_ray(camera.frame(box, 1), -0.001, 0.5));
  CHECK_FALSE(camera_ray(camera.frame(box, 1), 0.5, 1.001));
}

TEST_CASE("camera checked render mapping refuses overflow and underflow",
          "[app][camera]")
{
  CHECK(render_position({11, 18, 33}, {{10, 20, 30}, 2}) ==
        std::array<float, 3>{0.5f, -1, 1.5f});
  CHECK_FALSE(render_position({1e300, 0, 0}, {}));
  CHECK_FALSE(render_position({1e-300, 0, 0}, {}));
  CHECK_FALSE(render_position({}, {{}, 0}));
  CHECK_FALSE(render_position({}, {{}, -1}));
  CHECK_FALSE(
      render_position({}, {{}, std::numeric_limits<double>::infinity()}));
}

TEST_CASE("camera apply_preset frames all four views and rejects invalid input",
          "[app][camera]")
{
  Camera iso_cam;
  Camera reset_cam;
  REQUIRE(iso_cam.apply_preset(CameraPreset::iso, box, 1.5));
  REQUIRE(reset_cam.reset(box, 1.5));
  CHECK(iso_cam.pose() == reset_cam.pose());
  CHECK(iso_cam.frame(box, 1.5).mvp == reset_cam.frame(box, 1.5).mvp);

  struct PresetExpectation
  {
    CameraPreset preset;
    double yaw;
    double pitch;
    Vec3 right_axis;
    Vec3 up_axis;
  };
  const double pi = std::numbers::pi;
  const PresetExpectation cases[] = {
      {CameraPreset::iso, -pi / 3.0, 0.45, {}, {}},
      {CameraPreset::xy, -pi / 2.0, pi / 2.0 - 0.001, {1, 0, 0}, {0, 1, 0}},
      {CameraPreset::xz, -pi / 2.0, 0.0, {1, 0, 0}, {0, 0, 1}},
      {CameraPreset::yz, 0.0, 0.0, {0, 1, 0}, {0, 0, 1}},
  };

  for(const auto &c : cases)
  {
    Camera cam;
    REQUIRE(cam.apply_preset(c.preset, box, 1.5));
    CHECK_THAT(cam.pose().yaw, WithinAbs(c.yaw, 1e-12));
    CHECK_THAT(cam.pose().pitch, WithinAbs(c.pitch, 1e-12));
    CHECK(cam.pose().target == Vec3{0, 0, 0});
    const auto f = cam.frame(box, 1.5);
    contained(f, box);
    if(c.preset != CameraPreset::iso)
    {
      const auto origin = project(f, {0, 0, 0});
      const auto rx = project(f, c.right_axis);
      const auto uy = project(f, c.up_axis);
      REQUIRE(origin);
      REQUIRE(rx);
      REQUIRE(uy);
      CHECK(rx->x > origin->x);
      CHECK_THAT(rx->y - origin->y, WithinAbs(0.0, 1e-5));
      CHECK(uy->y > origin->y);
      CHECK_THAT(uy->x - origin->x, WithinAbs(0.0, 1e-5));
    }
  }

  Camera cam;
  REQUIRE(cam.apply_preset(CameraPreset::xz, box, 1.25));
  const auto saved = cam.pose();
  const double nan = std::numeric_limits<double>::quiet_NaN();
  for(const auto invalid : {SceneBounds{true, {2, 0, 0}, {1, 1, 1}},
                            SceneBounds{true, {nan, 0, 0}, {1, 1, 1}}})
  {
    CHECK_FALSE(cam.apply_preset(CameraPreset::yz, invalid, 1.25));
    CHECK(cam.pose() == saved);
  }
  for(double aspect : {0.0, -1.0, nan, std::numeric_limits<double>::infinity()})
  {
    CHECK_FALSE(cam.apply_preset(CameraPreset::xy, box, aspect));
    CHECK(cam.pose() == saved);
  }
}

TEST_CASE("viewport state preserves camera preset until reset or scene change",
          "[app][camera]")
{
  Camera camera;
  ViewportState state;
  ViewportRequest r;
  r.visible = true;
  r.rect = {0, 0, 800, 600};
  r.target = viewport_target(r.rect, 1, 1, {4096, 4096});
  r.input.hovered = r.input.owns_item = true;

  REQUIRE(state.resolve(camera, presentation_id(0, 1), box, r).camera.valid);
  const auto iso_pose = camera.pose();

  r.input.preset = CameraPreset::xy;
  REQUIRE(state.resolve(camera, presentation_id(0, 1), box, r).camera.valid);
  const auto xy_pose = camera.pose();
  CHECK(xy_pose != iso_pose);

  // Subsequent frames and viewport resizes keep the chosen preset fitted.
  r.input.preset.reset();
  r.rect.width = 1000;
  REQUIRE(state.resolve(camera, presentation_id(0, 1), box, r).camera.valid);
  CHECK_THAT(camera.pose().yaw, WithinAbs(xy_pose.yaw, 1e-12));
  CHECK_THAT(camera.pose().pitch, WithinAbs(xy_pose.pitch, 1e-12));

  // Explicit reset restores iso.
  r.input.reset = true;
  REQUIRE(state.resolve(camera, presentation_id(0, 1), box, r).camera.valid);
  CHECK_THAT(camera.pose().yaw, WithinAbs(iso_pose.yaw, 1e-12));
  CHECK_THAT(camera.pose().pitch, WithinAbs(iso_pose.pitch, 1e-12));
}
