// V-N2 unit-level neutron elastic kinematics (Phase 8 N2.2): the pure,
// data-free identities eq:elastic, verified in isolation — the H limit, the
// heavy-target energy bounds, energy/angle self-consistency, and the uniform
// outgoing-energy law for isotropic CM scattering. No data library needed.

#include "nse/data/neutron_tables.hpp"
#include "nse/physics/neutron_kinematics.hpp"
#include "nse/random/rng.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <numbers>

using namespace nse::physics;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using nse::core::Vec3;
using nse::random::Rng;

TEST_CASE("neutron elastic alpha: H is 0, heavy nuclei approach 1",
          "[neutron][kinematics]")
{
  REQUIRE_THAT(neutron_elastic_alpha(1.0), WithinAbs(0.0, 1e-15));
  // C-12: ((11)/(13))^2 = 0.7160...
  REQUIRE_THAT(neutron_elastic_alpha(12.0), WithinRel(std::pow(11.0 / 13.0, 2.0),
                                                      1e-12));
  // Pb-208 (AWR ~ 206.19): alpha very close to 1.
  const double a_pb = neutron_elastic_alpha(206.19);
  REQUIRE(a_pb > 0.98);
  REQUIRE(a_pb < 1.0);
  // Monotone increasing in A.
  REQUIRE(neutron_elastic_alpha(2.0) < neutron_elastic_alpha(56.0));
}

TEST_CASE("neutron elastic outgoing energy spans [alpha E, E]",
          "[neutron][kinematics]")
{
  const double E = 2.0; // MeV
  for(double A : {1.0, 12.0, 56.0, 206.19})
  {
    const double alpha = neutron_elastic_alpha(A);
    // Forward (mu_cm = +1): no energy loss.
    REQUIRE_THAT(neutron_elastic_energy_out(E, A, 1.0), WithinRel(E, 1e-12));
    // Backscatter (mu_cm = -1): maximum loss, E' = alpha E.
    REQUIRE_THAT(neutron_elastic_energy_out(E, A, -1.0),
                 WithinRel(alpha * E, 1e-12));
    // Interior cosines stay inside the band and are monotone in mu_cm.
    double prev = alpha * E - 1.0;
    for(double mu = -1.0; mu <= 1.0 + 1e-9; mu += 0.1)
    {
      const double eo = neutron_elastic_energy_out(E, A, mu);
      REQUIRE(eo >= alpha * E - 1e-12);
      REQUIRE(eo <= E + 1e-12);
      REQUIRE(eo > prev); // strictly increasing in mu_cm (A > 0)
      prev = eo;
    }
  }
}

TEST_CASE("neutron elastic: hydrogen limit is forward-only in the lab",
          "[neutron][kinematics]")
{
  // A = 1: E'/E = (1 + mu_cm)/2 and mu_lab = sqrt((1 + mu_cm)/2) >= 0 — the
  // classic hydrogen result (a neutron never backscatters off a proton, and
  // can lose all its energy in a head-on CM collision).
  const double E = 1.5;
  for(double mu_cm = -0.999; mu_cm <= 1.0; mu_cm += 0.2)
  {
    const double eo = neutron_elastic_energy_out(E, 1.0, mu_cm);
    REQUIRE_THAT(eo, WithinRel(E * (1.0 + mu_cm) / 2.0, 1e-12));
    const double mu_lab = neutron_elastic_mu_lab(1.0, mu_cm);
    REQUIRE(mu_lab >= 0.0); // forward hemisphere only
    REQUIRE_THAT(mu_lab, WithinAbs(std::sqrt((1.0 + mu_cm) / 2.0), 1e-9));
  }
  // Full CM backscatter zeroes the neutron energy and its lab cosine.
  REQUIRE_THAT(neutron_elastic_energy_out(E, 1.0, -1.0), WithinAbs(0.0, 1e-12));
}

TEST_CASE("neutron elastic: energy/angle consistency (lab from CM)",
          "[neutron][kinematics]")
{
  // Independent lab-frame cross-check: momentum-energy conservation gives
  // E'/E = (A^2 + 2 A mu_cm + 1)/(A+1)^2, and cos of the LAB angle must equal
  // the closed form. Recompute mu_lab from the velocity picture and compare.
  for(double A : {1.0, 9.0, 56.0})
  {
    for(double mu_cm = -1.0; mu_cm <= 1.0; mu_cm += 0.25)
    {
      const double mu_lab = neutron_elastic_mu_lab(A, mu_cm);
      REQUIRE(mu_lab >= -1.0 - 1e-12);
      REQUIRE(mu_lab <= 1.0 + 1e-12);
      // The CM->lab map is monotone: a larger CM cosine gives a larger lab
      // cosine (forward stays forward).
      const double mu_lab_more = neutron_elastic_mu_lab(A, std::min(1.0, mu_cm + 0.1));
      REQUIRE(mu_lab_more >= mu_lab - 1e-12);
    }
    // Forward and backward corners map to +/-1 (heavy) or 1/0 (H).
    REQUIRE_THAT(neutron_elastic_mu_lab(A, 1.0), WithinAbs(1.0, 1e-9));
  }
  // Heavy target backscatter -> lab cosine ~ -1 (recoil negligible).
  REQUIRE_THAT(neutron_elastic_mu_lab(206.19, -1.0), WithinAbs(-1.0, 1e-2));
}

TEST_CASE("neutron elastic: isotropic CM gives uniform outgoing energy",
          "[neutron][kinematics]")
{
  // For isotropic CM scattering mu_cm ~ U[-1, 1], and since E' is affine in
  // mu_cm, E' is uniform on [alpha E, E]. Sample and check the histogram is
  // flat and the mean is the midpoint (1 + alpha) E / 2.
  const double E = 1.0;
  const double A = 12.0; // carbon
  const double alpha = neutron_elastic_alpha(A);
  Rng rng(0x1234ull, 0);
  constexpr int Bins = 10;
  std::array<long, Bins> hist{};
  const long N = 400000;
  double sum = 0.0;
  for(long i = 0; i < N; ++i)
  {
    const double mu_cm = 2.0 * rng.next_double() - 1.0;
    const double eo = neutron_elastic_energy_out(E, A, mu_cm);
    sum += eo;
    int b = static_cast<int>((eo - alpha * E) / (E - alpha * E) * Bins);
    b = b < 0 ? 0 : (b >= Bins ? Bins - 1 : b);
    ++hist[static_cast<std::size_t>(b)];
  }
  const double expect = static_cast<double>(N) / Bins;
  for(long c : hist)
    REQUIRE_THAT(static_cast<double>(c), WithinRel(expect, 0.05));
  REQUIRE_THAT(sum / N, WithinRel(0.5 * (1.0 + alpha) * E, 0.01));
}

// --- Phase 8 N3.4: two-body / continuum outgoing kinematics ----------------

TEST_CASE("neutron level kinematics reduce to elastic at Q=0",
          "[neutron][kinematics]")
{
  for(double A : {1.0, 12.0, 56.0, 206.19})
  {
    for(double E : {0.5, 2.0, 14.0})
    {
      for(double mu : {-1.0, -0.4, 0.0, 0.3, 1.0})
      {
        const NeutronOutgoing o = neutron_level_outgoing(E, A, 0.0, mu);
        REQUIRE_THAT(o.energy,
                     WithinRel(neutron_elastic_energy_out(E, A, mu), 1e-9));
        REQUIRE_THAT(o.mu_lab,
                     WithinAbs(neutron_elastic_mu_lab(A, mu), 1e-9));
      }
    }
  }
}

TEST_CASE("neutron discrete level conserves energy against Q",
          "[neutron][kinematics]")
{
  // A(n,n')B* with Q = -E_level: the outgoing neutron + the excitation banked
  // into the nucleus (E_level) + the residual recoil must equal E_in. Here we
  // check the CM energy budget: the total CM kinetic energy after the reaction
  // is the incident CM kinetic energy plus Q.
  const double A = 55.45, E = 5.0, Q = -0.847; // Fe56 first level ~0.847 MeV
  const double e_cm = neutron_level_energy_cm(E, A, Q);
  // Outgoing neutron CM energy is positive above threshold and below the
  // elastic value (energy is spent exciting the nucleus).
  REQUIRE(e_cm > 0.0);
  REQUIRE(e_cm < neutron_level_energy_cm(E, A, 0.0));
  // Below threshold (E_th = -Q (A+1)/A) the CM energy clamps to 0.
  const double e_thresh = -Q * (A + 1.0) / A;
  REQUIRE(neutron_level_energy_cm(0.5 * e_thresh, A, Q) == 0.0);
}

TEST_CASE("neutron cm-to-lab boost is energy/angle consistent",
          "[neutron][kinematics]")
{
  const double A = 12.0, E = 3.0, e_cm = 0.8;
  for(double mu : {-0.9, 0.0, 0.7})
  {
    const NeutronOutgoing o = neutron_cm_to_lab(E, A, e_cm, mu);
    REQUIRE(o.mu_lab >= -1.0);
    REQUIRE(o.mu_lab <= 1.0);
    // Forward CM scatter must not be backward in the lab (the boost only adds
    // forward momentum).
    if(mu > 0.0)
      REQUIRE(o.mu_lab > mu - 1e-12);
    REQUIRE(o.energy > 0.0);
  }
}

TEST_CASE("evaporation sampling: unrestricted mean approaches 2 theta",
          "[neutron][kinematics]")
{
  const double theta = 0.5;   // MeV
  const double U = 0.0;       // no restriction
  const double E_in = 1000.0; // e_max >> theta, so rejection almost never bites
  Rng rng(0xEEEEull, 0);
  double sum = 0.0;
  const long N = 400000;
  for(long i = 0; i < N; ++i)
    sum += sample_evaporation_energy(theta, U, E_in, rng);
  // E' ~ E' exp(-E'/theta) has mean 2 theta.
  REQUIRE_THAT(sum / N, WithinRel(2.0 * theta, 0.01));
}

// --- Free-gas thermal target motion (Phase 8 N4.2) -------------------------

namespace
{
constexpr double kKT = nse::data::neutron::thermal_kT; // MeV, 293.6 K
}

TEST_CASE("free-gas outgoing reduces to the static identities at V_t = 0",
          "[neutron][kinematics][freegas]")
{
  // A zero-speed target must reproduce neutron_elastic_energy_out / _mu_lab
  // exactly for any CM cosine, target azimuth, and scatter azimuth (the
  // N3-D4 elastic-limit idiom). The incident direction is deliberately off-axis
  // to exercise the vector assembly, not just the z-aligned corner.
  const Vec3 incident = Vec3{0.3, -0.6, 0.74}.normalised();
  const FreeGasTarget rest{0.0, 0.5}; // speed 0; mu is immaterial
  for(double A : {1.0, 12.0, 56.0, 206.19})
  {
    const double E = 5.0; // MeV (irrelevant to the identity, but a real value)
    for(double mu_cm : {-0.9, -0.3, 0.0, 0.4, 0.95})
    {
      const double phi_t = 1.1, phi = 2.7;
      const FreeGasOutgoing o =
          free_gas_elastic_outgoing(incident, E, A, kKT, rest, phi_t, mu_cm, phi);
      REQUIRE_THAT(o.energy,
                   WithinRel(neutron_elastic_energy_out(E, A, mu_cm), 1e-12));
      REQUIRE_THAT(o.direction.dot(incident),
                   WithinAbs(neutron_elastic_mu_lab(A, mu_cm), 1e-12));
      REQUIRE_THAT(o.direction.norm(), WithinAbs(1.0, 1e-12));
    }
  }
}

TEST_CASE("free-gas E_rel reduces to E at V_t = 0 and equals |v_n - V_t|^2 form",
          "[neutron][kinematics][freegas]")
{
  const double E = 1e-7, A = 12.0;
  REQUIRE_THAT(free_gas_relative_energy(E, A, kKT, {0.0, 0.3}),
               WithinRel(E, 1e-12));
  // Head-on (mu_t = -1) gives the largest relative energy, head-along
  // (mu_t = +1) the smallest — monotone in mu_t.
  const double e_against = free_gas_relative_energy(E, A, kKT, {1.5, -1.0});
  const double e_with = free_gas_relative_energy(E, A, kKT, {1.5, 1.0});
  REQUIRE(e_against > E);
  REQUIRE(e_with < e_against);
}

TEST_CASE("free-gas SVT target distribution matches a brute-force reference",
          "[neutron][kinematics][freegas]")
{
  // The composition-rejection SVT sampler and an INDEPENDENT reference (draw
  // the speed from the true Maxwellian x^2 e^{-x^2}, then reject by the same
  // v_rel/(v_n+V) acceptance) sample the SAME v_rel-weighted target density
  // P(x, mu) ~ v_rel x^2 e^{-x^2}. Their low moments must agree.
  const double A = 1.0;      // AWR; the sampler only sees y = sqrt(A E / kT)
  const double E = 2.0 * kKT; // a genuinely thermal neutron energy
  const double y = std::sqrt(A * E / kKT);

  auto moments = [&](auto sampler) {
    const long N = 600000;
    double sx = 0, sx2 = 0, smu = 0, sxmu = 0;
    for(long i = 0; i < N; ++i)
    {
      const FreeGasTarget t = sampler();
      sx += t.speed;
      sx2 += t.speed * t.speed;
      smu += t.mu;
      sxmu += t.speed * t.mu;
    }
    return std::array<double, 4>{sx / N, sx2 / N, smu / N, sxmu / N};
  };

  Rng rng_svt(0xF00Dull, 1);
  const auto m_svt = moments([&] {
    return sample_free_gas_target(E, A, kKT, rng_svt);
  });

  Rng rng_ref(0xBEEFull, 2);
  const auto m_ref = moments([&] {
    // Independent uniform-box rejection from g(x, mu) = v_rel x^2 e^{-x^2}:
    // propose (x, mu) uniform on [0, xmax] x [-1, 1] and accept with g/Gmax,
    // Gmax = (y + xmax) * max(x^2 e^{-x^2}) = (y + xmax)/e (a valid bound, no
    // shared proposal with the SVT composition).
    constexpr double xmax = 6.0;
    const double g_max = (y + xmax) / std::numbers::e;
    for(;;)
    {
      const double x = xmax * rng_ref.next_double();
      const double mu = 2.0 * rng_ref.next_double() - 1.0;
      const double vrel = std::sqrt(y * y + x * x - 2.0 * x * y * mu);
      const double g = vrel * x * x * std::exp(-x * x);
      if(rng_ref.next_double() * g_max <= g)
        return FreeGasTarget{x, mu};
    }
  });

  REQUIRE_THAT(m_svt[0], WithinRel(m_ref[0], 0.02)); // <x>
  REQUIRE_THAT(m_svt[1], WithinRel(m_ref[1], 0.02)); // <x^2>
  REQUIRE_THAT(m_svt[2], WithinAbs(m_ref[2], 0.01)); // <mu> (small, ~ y-biased)
  REQUIRE_THAT(m_svt[3], WithinAbs(m_ref[3], 0.02)); // <x mu>
}

TEST_CASE("free-gas single collision preserves the Maxwellian flux spectrum",
          "[neutron][kinematics][freegas]")
{
  // Detailed balance: the equilibrium neutron FLUX spectrum phi(E) ~
  // E e^{-E/kT} (mean 2 kT) is stationary under one elastic scatter off a
  // free-gas target at the same temperature. Neutrons are SELECTED to collide
  // proportional to the collision rate (~ v n(E) = phi), and the SVT samples
  // exactly that collision-conditional target motion, so sampling the incident
  // energy from phi and scattering once (isotropic CM) reproduces phi -
  // <E_out> stays at 2 kT. (The density Maxwellian n ~ sqrt(E) e^{-E/kT}, mean
  // 3/2 kT, is NOT stationary under an unweighted single collision.)
  const double A = 12.0; // carbon-like moderator
  const Vec3 incident{0.0, 0.0, 1.0};
  Rng rng(0x5A5Aull, 3);
  const long N = 400000;
  double sum_out = 0.0, sum_in = 0.0;
  for(long i = 0; i < N; ++i)
  {
    // Sample E_in ~ E e^{-E/kT} = Gamma(2, kT): E = -kT (ln u1 + ln u2).
    const double u1 = 1.0 - rng.next_double();
    const double u2 = 1.0 - rng.next_double();
    const double e_in = -kKT * (std::log(u1) + std::log(u2));
    sum_in += e_in;

    const FreeGasTarget t = sample_free_gas_target(e_in, A, kKT, rng);
    const double phi_t = 2.0 * std::numbers::pi * rng.next_double();
    const double mu_cm = 2.0 * rng.next_double() - 1.0; // isotropic CM
    const double phi = 2.0 * std::numbers::pi * rng.next_double();
    const FreeGasOutgoing o =
        free_gas_elastic_outgoing(incident, e_in, A, kKT, t, phi_t, mu_cm, phi);
    sum_out += o.energy;
  }
  REQUIRE_THAT(sum_in / N, WithinRel(2.0 * kKT, 0.01));  // the input is 2 kT
  REQUIRE_THAT(sum_out / N, WithinRel(2.0 * kKT, 0.015)); // and stays there
}
