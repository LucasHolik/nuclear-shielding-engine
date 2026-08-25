#include "nse/sim/tally_set.hpp"

#include "nse/tally/dose_tables.hpp"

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

// The mesh, from its spec. Every throw site below is one validate() has
// already ruled out (R25-R30), which is the contract between those two
// functions; a scenario that reached here has been through it.
//
// THE TWO MODES ARE TWO CONSTRUCTORS, not one with a flag, so the mode is
// unmistakable at the call site and a mode-A tally cannot be built with an
// edge list it would silently ignore.
std::optional<tally::MeshTally> make_mesh(const MeshTallySpec &spec)
{
  if(!spec.enabled)
    return std::nullopt;
  tally::MeshGrid grid(spec.lo_cm, spec.hi_cm, spec.nx, spec.ny, spec.nz);
  if(spec.mode == tally::MeshMode::EnergyBinned)
    return tally::MeshTally(std::move(grid), spec.edges_MeV,
                            spec.max_accumulators);
  // MODE A. The response is EMPTY when no table is named - the null response,
  // R = 1 everywhere, i.e. plain track-length flux - and that is spelled as an
  // empty MeshResponse rather than as a null pointer, so the scoring path has
  // no branch and the shape check no special case (G3-D5).
  tally::MeshResponse response;
  if(!spec.dose_table.empty())
  {
    const tally::FluxToDoseTable *table =
        tally::find_dose_table(spec.dose_table);
    if(table == nullptr)
      throw std::invalid_argument(
          "TallySet: the mesh tally names dose table '" + spec.dose_table +
          "', which is not in the catalogue (sim::validate() reports this "
          "before it reaches here).");
    response = tally::MeshResponse::from_flux_to_dose(spec.edges_MeV, *table);
  }
  return tally::MeshTally(std::move(grid), std::move(response),
                          spec.max_accumulators);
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
  mesh_ = make_mesh(spec_.mesh);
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
  // ONE MESH, ONE SLOT (G3-D9). The engine carries four; `species` picks
  // which, `any` being the species-blind one. A switch rather than a table so
  // that -Wswitch turns a fifth MeshSpecies into a compile error here, where
  // someone has to decide which slot it means.
  if(mesh_)
  {
    switch(spec_.mesh.species)
    {
    case MeshSpecies::any:
      t.mesh = &*mesh_;
      break;
    case MeshSpecies::photon:
      t.mesh_photon = &*mesh_;
      break;
    case MeshSpecies::neutron:
      t.mesh_neutron = &*mesh_;
      break;
    case MeshSpecies::electron:
      t.mesh_electron = &*mesh_;
      break;
    }
  }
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
