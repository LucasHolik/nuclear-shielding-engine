#include "nse/sim/tally_set.hpp"

#include <stdexcept>
#include <utility>

namespace nse::sim
{

namespace
{
std::optional<tally::TrackLengthTally> make_flux(const FluxTallySpec &spec,
                                                 const std::vector<double> &v)
{
  if(!spec.enabled)
    return std::nullopt;
  return tally::TrackLengthTally(v, spec.edges_MeV);
}
} // namespace

TallySet::TallySet(const TallySpec &spec, std::vector<double> cell_volumes)
    : spec_(spec), volumes_(std::move(cell_volumes))
{
  if(volumes_.empty())
    throw std::invalid_argument("TallySet: no cells");
  flux_photon_ = make_flux(spec_.photon, volumes_);
  flux_neutron_ = make_flux(spec_.neutron, volumes_);
  flux_electron_ = make_flux(spec_.electron, volumes_);
  if(spec_.deposition)
    deposition_.emplace(volumes_.size());
}

transport::Tallies TallySet::view()
{
  transport::Tallies t;
  // The species-blind `flux` slot stays null: a Scenario tallies per species
  // (N5-D2), which is what a coupled run needs since the spectra fold with
  // different dose tables. A blind slot would double-count nothing but would
  // be a tally nobody asked for.
  if(flux_photon_)
    t.flux_photon = &*flux_photon_;
  if(flux_neutron_)
    t.flux_neutron = &*flux_neutron_;
  if(flux_electron_)
    t.flux_electron = &*flux_electron_;
  if(deposition_)
    t.deposition = &*deposition_;
  return t;
}

const tally::TrackLengthTally *
TallySet::flux(transport::ParticleType species) const
{
  switch(species)
  {
  case transport::ParticleType::photon:
    return flux_photon();
  case transport::ParticleType::neutron:
    return flux_neutron();
  case transport::ParticleType::electron:
  case transport::ParticleType::positron:
    return flux_electron();
  }
  return nullptr;
}

} // namespace nse::sim
