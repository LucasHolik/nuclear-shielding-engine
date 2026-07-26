// Standalone storage-cask convergence driver (Phase 8 N5, the
// compute-provisioned R < 10% acceptance run the plan defers OUT of CI).
//
// This is NOT part of the ctest suite: a single full-cask Watt history is
// heavy-tailed and ~50 ms, so driving the detector-shell neutron flux to
// R < 10% needs many thousands of histories - minutes to tens of minutes, far
// past a CI budget. The V-N5c regression in test_neutron_n5.cpp therefore stays
// a bounded smoke; THIS binary reuses the exact same cask harness
// (cask_harness.hpp - one definition, pinned to the app preset) to produce and
// record the converged acceptance numbers on demand.
//
// Usage:
//   nse_cask_convergence [kerma_histories] [coupled_histories] [seed]
// Defaults: 20000 kerma, 400 coupled, the harness seed. Prints a report and
// exits 0 iff the detector-shell neutron flux reached R < 10% (the acceptance
// target); non-zero otherwise, so it can double as a manual acceptance gate.

#include "cask_harness.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace nse::cask_test;

int main(int argc, char **argv)
{
  std::uint64_t kerma_n = 20000;
  std::uint64_t coupled_n = 400;
  std::uint64_t seed = kSeed;
  if(argc > 1)
    kerma_n = std::strtoull(argv[1], nullptr, 0);
  if(argc > 2)
    coupled_n = std::strtoull(argv[2], nullptr, 0);
  if(argc > 3)
    seed = std::strtoull(argv[3], nullptr, 0);

  std::printf("storage-cask convergence run (N5, standalone)\n");
  std::printf("  kerma histories   = %llu\n",
              static_cast<unsigned long long>(kerma_n));
  std::printf("  coupled histories = %llu\n",
              static_cast<unsigned long long>(coupled_n));
  std::printf("  seed              = 0x%llX\n",
              static_cast<unsigned long long>(seed));
  std::fflush(stdout);

  // --- Kerma arm with the importance map ON: the headline acceptance run. ---
  const CaskResult kerma = run_cask(kerma_n, /*coupled=*/false,
                                    /*importances_on=*/true, seed);
  std::printf("\n[KERMA arm, importance map ON]\n");
  std::printf("  detector neutron flux      = %.6e  (R = %.4f)\n",
              kerma.neutron_flux, kerma.neutron_re);
  std::printf("  detector capture-gamma flux= %.6e  (R = %.4f)\n",
              kerma.photon_flux, kerma.photon_re);
  std::printf("  detector neutron dose      = %.6e pSv/src\n",
              kerma.neutron_dose);
  std::printf("  detector photon  dose      = %.6e pSv/src\n",
              kerma.photon_dose);
  std::printf("  detector TOTAL   dose      = %.6e pSv/src\n",
              kerma.total_dose);
  std::printf("  resin residual fraction    = %.3e\n",
              kerma.resin_residual_fraction);
  std::printf("  ensemble energy residual   = %.3e\n", kerma.energy_residual);
  std::printf("  wall clock                 = %.1f s  (%.1f ms/history)\n",
              kerma.seconds, 1e3 * kerma.seconds / double(kerma_n));
  std::fflush(stdout);

  // --- FOM A/B (D12): the importance map's statistical-efficiency win. ------
  const CaskResult without = run_cask(kerma_n, /*coupled=*/false,
                                      /*importances_on=*/false, seed);
  auto fom = [](const CaskResult &r) {
    return r.neutron_re > 0.0 && r.seconds > 0.0
               ? 1.0 / (r.neutron_re * r.neutron_re * r.seconds)
               : 0.0;
  };
  std::printf("\n[FOM A/B]\n");
  std::printf("  R  (map on ) = %.4f    FOM = %.4e\n", kerma.neutron_re,
              fom(kerma));
  std::printf("  R  (map off) = %.4f    FOM = %.4e\n", without.neutron_re,
              fom(without));
  const double ratio = fom(without) > 0.0 ? fom(kerma) / fom(without) : 0.0;
  std::printf("  FOM improvement factor     = %.2f x\n", ratio);
  std::fflush(stdout);

  // --- Coupled arm (O4 cross-check): full n->gamma->e cascade dose. ---------
  const CaskResult coupled = run_cask(coupled_n, /*coupled=*/true,
                                      /*importances_on=*/true, seed);
  std::printf("\n[COUPLED arm (electron transport ON), O4 cross-check]\n");
  std::printf("  detector neutron dose      = %.6e pSv/src\n",
              coupled.neutron_dose);
  std::printf("  detector photon  dose      = %.6e pSv/src\n",
              coupled.photon_dose);
  std::printf("  detector TOTAL   dose      = %.6e pSv/src\n",
              coupled.total_dose);
  std::printf("  wall clock                 = %.1f s  (%.1f ms/history)\n",
              coupled.seconds, 1e3 * coupled.seconds / double(coupled_n));
  const double kerma_tot = kerma.total_dose;
  if(kerma_tot > 0.0)
    std::printf("  kerma-vs-coupled dose delta = %.2f %%\n",
                1e2 * (coupled.total_dose - kerma_tot) / kerma_tot);
  std::fflush(stdout);

  // Acceptance verdict: R < 10% on the detector-shell neutron flux.
  const bool pass = kerma.neutron_re > 0.0 && kerma.neutron_re < 0.10;
  std::printf("\n=== ACCEPTANCE: detector neutron flux R = %.4f -> %s ===\n",
              kerma.neutron_re, pass ? "PASS (< 0.10)" : "NOT YET (>= 0.10)");
  return pass ? 0 : 1;
}
