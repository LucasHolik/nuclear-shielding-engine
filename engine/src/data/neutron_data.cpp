#include "nse/data/neutron_data.hpp"

#include "nse/data/errors.hpp"
#include "nse/data/nsdb.hpp"

#include <string>

namespace nse::data
{

namespace
{

std::string index_str(std::size_t index)
{
  return "nuclide index " + std::to_string(index);
}

} // namespace

NeutronData::NeutronData(const DataLibrary &lib) : lib_(&lib)
{
  za_ = lib.u64(0, neutron::dir_za, nsdb::comp_value);
  awr_ = lib.f64(0, neutron::dir_awr, nsdb::comp_value);
  abundance_ = lib.f64(0, neutron::dir_abundance, nsdb::comp_value);
  if(za_.empty() || awr_.size() != za_.size() ||
     abundance_.size() != za_.size())
  {
    throw FormatError("neutron directory: ZA/AWR/abundance vectors must be "
                      "non-empty and equal length");
  }
  for(std::size_t i = 1; i < za_.size(); ++i)
  {
    if(za_[i] <= za_[i - 1])
      throw FormatError("neutron directory: ZA not ascending/unique");
  }
  for(std::size_t index = 1; index <= za_.size(); ++index)
  {
    const int idx = static_cast<int>(index);
    if(!lib.has(idx, neutron::table_grid, nsdb::comp_e) ||
       !lib.has(idx, neutron::table_total, nsdb::comp_value))
    {
      throw FormatError("neutron " + index_str(index) +
                        ": grid or transport total missing");
    }
    if(awr_[index - 1] <= 0.0)
      throw FormatError("neutron " + index_str(index) + ": non-positive AWR");
  }
}

std::size_t NeutronData::index_of_za(std::uint64_t za) const
{
  for(std::size_t i = 0; i < za_.size(); ++i)
    if(za_[i] == za)
      return i + 1;
  return 0;
}

std::vector<std::size_t> NeutronData::isotopes_of_element(int z) const
{
  std::vector<std::size_t> out;
  for(std::size_t i = 0; i < za_.size(); ++i)
    if(static_cast<int>(za_[i] / 1000) == z)
      out.push_back(i + 1);
  return out;
}

std::span<const double> NeutronData::grid(std::size_t index) const
{
  return lib_->f64(static_cast<int>(index), neutron::table_grid, nsdb::comp_e);
}

bool NeutronData::has_table(std::size_t index, int table_id) const
{
  return lib_->has(static_cast<int>(index), table_id, nsdb::comp_value);
}

LinearXsTable NeutronData::xs(std::size_t index, int table_id) const
{
  return LinearXsTable(*lib_, static_cast<int>(index), table_id);
}

LinearXsTable NeutronData::total(std::size_t index) const
{
  return xs(index, neutron::table_total);
}

NeutronThermalData::NeutronThermalData(const DataLibrary &lib) : lib_(&lib)
{
  law_ids_ = lib.u64(0, neutron::dir_thermal_laws, nsdb::comp_value);
  awr_ = lib.f64(0, neutron::dir_awr, nsdb::comp_value);
  if(law_ids_.empty() || awr_.size() != law_ids_.size())
  {
    throw FormatError("thermal directory: law/AWR vectors must be non-empty "
                      "and equal length");
  }
  for(std::size_t index = 1; index <= law_ids_.size(); ++index)
  {
    const int idx = static_cast<int>(index);
    if(!lib.has(idx, neutron::table_grid, nsdb::comp_e) ||
       !lib.has(idx, neutron::table_total, nsdb::comp_value))
    {
      throw FormatError("thermal law index " + std::to_string(index) +
                        ": grid or inelastic xs missing");
    }
    // The elastic parameter vector, when present, is [sigma_b, W].
    if(lib.has(idx, neutron::thermal_elastic_params, nsdb::comp_value) &&
       lib.f64(idx, neutron::thermal_elastic_params, nsdb::comp_value).size() !=
           2)
    {
      throw FormatError("thermal law index " + std::to_string(index) +
                        ": elastic parameter vector must be [sigma_b, W]");
    }
  }
}

std::size_t NeutronThermalData::index_of_law(neutron::ThermalLaw law) const
{
  for(std::size_t i = 0; i < law_ids_.size(); ++i)
    if(law_ids_[i] == static_cast<std::uint64_t>(law))
      return i + 1;
  return 0;
}

std::span<const double> NeutronThermalData::grid(std::size_t index) const
{
  return lib_->f64(static_cast<int>(index), neutron::table_grid, nsdb::comp_e);
}

double NeutronThermalData::cutoff_energy(std::size_t index) const
{
  return grid(index).back();
}

LinearXsTable NeutronThermalData::inelastic_xs(std::size_t index) const
{
  return LinearXsTable(*lib_, static_cast<int>(index), neutron::table_total);
}

bool NeutronThermalData::has_elastic(std::size_t index) const
{
  return lib_->has(static_cast<int>(index), neutron::thermal_elastic_params,
                   nsdb::comp_value);
}

double NeutronThermalData::elastic_bound_xs(std::size_t index) const
{
  return lib_->f64(static_cast<int>(index), neutron::thermal_elastic_params,
                   nsdb::comp_value)[0];
}

double NeutronThermalData::elastic_debye_waller(std::size_t index) const
{
  return lib_->f64(static_cast<int>(index), neutron::thermal_elastic_params,
                   nsdb::comp_value)[1];
}

} // namespace nse::data
