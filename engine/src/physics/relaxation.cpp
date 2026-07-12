#include "nse/physics/relaxation.hpp"

#include <array>
#include <cassert>
#include <cstddef>

namespace nse::physics
{

namespace
{

// Every transition moves the vacancy strictly outward (filling/ejected
// electrons come from less-bound subshells), so the number of vacancies
// alive at once is bounded by the electrons available to move — well under
// this for any element. Overflow (malformed data only) drops the pushed
// vacancy: its energy joins the local deposit via the closure rule, so the
// books stay exact even then.
constexpr std::size_t kMaxVacancies = 128;

} // namespace

double sample_vacancy_cascade(const data::RelaxationData::Element &el,
                              std::uint64_t d0, double production_cutoff,
                              random::Rng &rng,
                              std::vector<double> &photons_out)
{
  const double budget = el.binding_energy(d0); // RangeError if d0 unknown
  double emitted = 0.0;

  std::array<std::uint64_t, kMaxVacancies> stack;
  std::size_t top = 0;
  stack[top++] = d0;

  const auto push = [&](std::uint64_t d) {
    if(top < kMaxVacancies)
      stack[top++] = d;
  };

  while(top > 0)
  {
    const std::uint64_t d = stack[--top];
    // Branch termination: unknown subshell (malformed reference), binding
    // below the production cutoff, or no evaluated transitions. The
    // branch's energy joins the local deposit via the closure rule.
    if(!el.has_subshell(d) || el.binding_energy(d) < production_cutoff)
      continue;
    const data::RelaxationData::TransitionView tr = el.transitions(d);
    if(tr.empty())
      continue;

    // One transition, proportional to the tabulated probabilities
    // (normalised over the table — EADL rows sum to ~1).
    double total = 0.0;
    for(const double p : tr.probability)
      total += p;
    if(!(total > 0.0))
      continue;
    double u = rng.next_double() * total;
    std::size_t i = 0;
    for(; i + 1 < tr.size(); ++i)
    {
      u -= tr.probability[i];
      if(u <= 0.0)
        break;
    }

    if(tr.ejected[i] == data::kRadiativeTransition)
    {
      // Fluorescence: emit the photon if it clears the production cutoff
      // AND fits the remaining budget (EADL energies are approximate; an
      // overdraw is deposited locally instead — the closure rule).
      const double e_photon = tr.energy[i];
      if(e_photon >= production_cutoff && e_photon <= budget - emitted)
      {
        photons_out.push_back(e_photon);
        emitted += e_photon;
      }
      push(tr.filling[i]);
    }
    else
    {
      // Auger / Coster-Kronig: the ejected electron deposits locally
      // (kerma until Phase 7) — no explicit bookkeeping needed, it is
      // part of the closing residual. Both subshells end up vacant.
      push(tr.filling[i]);
      push(tr.ejected[i]);
    }
  }

  const double deposited = budget - emitted;
  assert(deposited >= 0.0 && "cascade emitted more than the binding budget");
  return deposited;
}

} // namespace nse::physics
