#pragma once

// NeutronLoop (hot path; SOLID relaxed) — the NEUTRON instantiation of the
// generic flight loop (Phase 8 N2, D11 / N2-D1). It shares the entire flight
// machinery with the photon TransportLoop: the two are the SAME code behind
// detail::FlightLoop<Physics>, differing only in the compile-time policy
// (flight-step Sigma_t from the flat material union grid, the data-window
// termination rule with no E_cut, and the joint (nuclide, channel) collision
// draw with the D10 Q ledger). That sharing is the point: implicit capture,
// Russian roulette and the Phase 5 cell importances carry to neutrons for
// free (D12).
//
// A NeutronLoop transports one neutron to termination: it scatters elastically
// off static nuclei (N2) and every absorption channel — capture, the
// charged-particle partials, the D8 residual lump, and (staged at N2, N2-D4)
// the inelastic channels — terminates it locally, booking the reaction Q on
// the audit's q_released ledger. Neutrons have NO energy cutoff (thermal
// neutrons are the signal); a neutron ends by absorption, escape, roulette,
// the weight floor, or falling below the material's data-window floor.

#include "nse/geometry/navigator.hpp"
#include "nse/random/rng.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"
#include "nse/transport/transport_loop.hpp" // LoopConfig/Tallies/StepAudit

#include <memory>

namespace nse::physics
{
class NeutronProcessManager;
}

namespace nse::transport
{

namespace detail
{
struct NeutronPhysics;
template <class Physics> class FlightLoop;
} // namespace detail

class NeutronLoop
{
public:
  // Throws std::invalid_argument when cfg.vr.importances is non-empty but
  // does not carry one positive value per Navigator cell (the FlightLoop
  // contract, shared with TransportLoop).
  // `instr` (Phase 9 G4) is the instrument wiring, defaulted to all-null - the
  // same trailing argument the other two loops take, and the same guarantee:
  // every pre-G4 call site compiles unchanged.
  NeutronLoop(const geometry::Navigator &nav,
              const physics::NeutronProcessManager &npm, LoopConfig cfg,
              Tallies tallies, Instrumentation instr = {});
  ~NeutronLoop();

  // Transport `p` (a neutron) to termination. Scores into the wired tallies
  // (does NOT commit — the driver commits once per history), pushes any
  // secondaries, and returns the energy audit (including q_released).
  StepAudit transport(Particle &p, random::Rng &rng,
                      ParticleStack &secondaries) const;

private:
  std::unique_ptr<detail::FlightLoop<detail::NeutronPhysics>> impl_;
};

} // namespace nse::transport
