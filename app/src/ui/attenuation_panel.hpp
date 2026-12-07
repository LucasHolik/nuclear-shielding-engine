#pragma once

// AttenuationPanel: interactive Beer-Lambert transmission and linear
// attenuation curve calculator with input-keyed curve caching.

#include "attenuation_cache.hpp"
#include "nse/physics/attenuation.hpp"
#include "ui/theme.hpp"

#include <string>

namespace nse::app
{

class PresetMaterials;

class AttenuationPanel
{
public:
  // Draw the "Attenuation" tool window for this frame against `materials`
  // (nullable while background loading is in flight).
  bool draw(const PresetMaterials *materials, const UiFonts &fonts = {},
            bool *p_open = nullptr);

private:
  int material_index_ = 0;
  float energy_MeV_ = 1.0f;
  float max_thickness_cm_ = 10.0f;
  bool log_x_ = false;
  bool log_y_ = true;
  bool show_without_coherent_ = true;
  bool show_with_coherent_ = false;
  int samples_ = 256;

  // Cached curves keyed by AttenuationCacheKey so idle frames avoid
  // recomputing 3 x 256 physics points every frame.
  AttenuationCacheKey cached_key_{};
  const PresetMaterials *cached_materials_ = nullptr;
  int cached_mu_material_ = -1;
  bool cache_valid_ = false;
  bool cache_ok_ = false;
  std::string cache_error_;
  double cached_mu_ = 0.0;
  double cached_mu_rho_ = 0.0;
  nse::physics::Curve cached_t_without_;
  nse::physics::Curve cached_t_with_;
  nse::physics::Curve cached_mu_curve_;
};

} // namespace nse::app
