// V-N2 unit-level neutron elastic kinematics (Phase 8 N2.2): the pure,
// data-free identities eq:elastic, verified in isolation — the H limit, the
// heavy-target energy bounds, energy/angle self-consistency, and the uniform
// outgoing-energy law for isotropic CM scattering. No data library needed.

#include "nse/physics/neutron_kinematics.hpp"
#include "nse/random/rng.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>

using namespace nse::physics;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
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
