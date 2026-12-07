#pragma once

namespace nse::app
{

// Cache key for the Attenuation tool window's T(x) and mu(E) curve evaluation
// so unchanging frames reuse cached physics curves instead of recomputing
// 3 x 256 lookups every frame.
struct AttenuationCacheKey
{
  int material_index = -1;
  double energy_MeV = 0.0;
  double max_thickness_cm = 0.0;
  bool show_without_coherent = true;
  bool show_with_coherent = false;
  bool data_ready = false;

  friend bool operator==(const AttenuationCacheKey &,
                         const AttenuationCacheKey &) = default;
};

inline bool needs_recompute(const AttenuationCacheKey &cached,
                            const AttenuationCacheKey &current,
                            bool has_valid_cache) noexcept
{
  return !has_valid_cache || !current.data_ready || !(cached == current);
}

} // namespace nse::app
