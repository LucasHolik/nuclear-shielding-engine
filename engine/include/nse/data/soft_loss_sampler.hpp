#pragma once

// Soft-loss straggling sampler (Phase 7 E5, D-E5-2) — the small non-virtual
// helper beside the Material tables that turns the per-step MEAN restricted
// loss (from the range inversion) and the per-step VARIANCE (Omega2 * ds,
// Material::electron_soft_loss_variance) into one sampled soft energy loss.
// It is stepping mechanics, not a Process: the ElectronLoop calls it once per
// step when LoopConfig::electron_straggling is on, and the V4 audit books the
// SAMPLED loss — fluctuation moves energy between histories, never out of
// one.
//
// Moment-matched two-branch scheme (the PENELOPE-style artificial
// distribution; analytic Landau/Vavilov is the committed VALIDATION
// reference, never the runtime sampler):
//
//   * GAUSSIAN branch (mean >= 3 sigma — the many-soft-collision regime,
//     where the true Vavilov distribution is already near-Gaussian): loss =
//     mean + sigma * z (Box-Muller, 2 uniforms), truncated SYMMETRICALLY to
//     [mean - w, mean + w] with w = min(mean, max_loss - mean). The
//     symmetric window preserves the MEAN exactly under truncation (the
//     ensemble deposition must match straggling-off within statistics); at
//     the 3-sigma branch point the clipped tail mass is ~0.3%, so the
//     variance distortion is negligible (measured, not assumed — see the
//     unit tests).
//   * TWO-POINT branch (mean < 3 sigma — too few soft collisions for a
//     Gaussian): loss = x with probability p, else 0, with x = mean +
//     var/mean and p = mean/x — the two-point distribution matching BOTH
//     first moments exactly (1 uniform). When x would overdraw (x >
//     max_loss) it is clamped to max_loss and p rescaled to mean/max_loss:
//     the mean stays exact, the variance is distorted by the clamp (the
//     documented low-energy corner; measured in the unit tests).
//
// Degenerate corners draw NOTHING (the U6 "no RNG when the channel is
// closed" grain applies per call): mean <= 0 returns 0, variance <= 0
// returns the clamped mean — both deterministic, so toy fixtures without
// recoil spectra (Omega2 = 0) keep deterministic books with straggling on.

#include "nse/random/rng.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace nse::data
{

// One sampled soft loss in [0, max_loss]; `mean` and `variance` are the
// step's restricted-loss moments, `max_loss` the overdraw bound
// (E - cutoff-floor). Requires max_loss >= mean (the caller's mean comes
// from the restricted range over a path within the residual range).
inline double sample_soft_loss(double mean, double variance, double max_loss,
                               random::Rng &rng)
{
  if(!(mean > 0.0))
    return 0.0;
  if(!(variance > 0.0))
    return std::clamp(mean, 0.0, max_loss);

  if(mean * mean >= 9.0 * variance)
  {
    // Gaussian branch. Box-Muller: exactly two uniforms, u1 in (0, 1].
    const double u1 = 1.0 - rng.next_double();
    const double u2 = rng.next_double();
    const double z =
        std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * std::numbers::pi * u2);
    const double w = std::min(mean, max_loss - mean);
    if(!(w > 0.0))
      return std::clamp(mean, 0.0, max_loss);
    const double loss = mean + std::sqrt(variance) * z;
    return std::clamp(loss, mean - w, mean + w);
  }

  // Two-point branch: {0, x} with p x = mean and p x^2 = variance + mean^2.
  double x = mean + variance / mean;
  if(x > max_loss)
    x = max_loss;
  const double p = mean / x;
  return rng.next_double() < p ? x : 0.0;
}

} // namespace nse::data
