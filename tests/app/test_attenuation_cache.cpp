#include "attenuation_cache.hpp"

#include <catch2/catch_test_macros.hpp>

#include <limits>

using nse::app::AttenuationCacheKey;
using nse::app::needs_recompute;

TEST_CASE("attenuation cache: invalidates only when inputs or readiness change",
          "[app][attenuation]")
{
  const AttenuationCacheKey base{0, 1.0, 10.0, true, false, true};

  SECTION("cold or unready cache always triggers recompute")
  {
    CHECK(needs_recompute(base, base, false));

    AttenuationCacheKey unready = base;
    unready.data_ready = false;
    CHECK(needs_recompute(unready, unready, true));
    CHECK(needs_recompute(base, unready, true));
  }

  SECTION("identical ready inputs reuse cached curves")
  {
    CHECK_FALSE(needs_recompute(base, base, true));
  }

  SECTION("changing any key field invalidates cache")
  {
    AttenuationCacheKey diff_material = base;
    diff_material.material_index = 1;
    CHECK(needs_recompute(base, diff_material, true));

    AttenuationCacheKey diff_energy = base;
    diff_energy.energy_MeV = 2.0;
    CHECK(needs_recompute(base, diff_energy, true));

    AttenuationCacheKey diff_thickness = base;
    diff_thickness.max_thickness_cm = 20.0;
    CHECK(needs_recompute(base, diff_thickness, true));

    AttenuationCacheKey diff_without = base;
    diff_without.show_without_coherent = false;
    CHECK(needs_recompute(base, diff_without, true));

    AttenuationCacheKey diff_with = base;
    diff_with.show_with_coherent = true;
    CHECK(needs_recompute(base, diff_with, true));
  }

  SECTION("non-finite slider values never produce a false cache hit")
  {
    AttenuationCacheKey nan_energy = base;
    nan_energy.energy_MeV = std::numeric_limits<double>::quiet_NaN();
    CHECK(needs_recompute(nan_energy, nan_energy, true));
  }
}
