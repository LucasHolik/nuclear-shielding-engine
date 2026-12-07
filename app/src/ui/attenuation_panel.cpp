#include "ui/attenuation_panel.hpp"

#include "nse/data/errors.hpp"
#include "nse/physics/attenuation.hpp"
#include "preset_materials.hpp"

#include <imgui.h>
#include <implot.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace nse::app
{

namespace
{

namespace phys = nse::physics;

// Data window is ~100 eV..100 MeV; clamp the energy control to the useful
// photon-shielding band (1 keV..100 MeV) so the slider never asks for an
// out-of-window lookup.
constexpr double kEnergyMin = 1.0e-3; // MeV
constexpr double kEnergyMax = 100.0;  // MeV

// Format a possibly-infinite engineering thickness for a readout.
std::string thickness_str(double cm)
{
  if(std::isinf(cm))
    return "inf";
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.4g cm", cm);
  return buf;
}

} // namespace

bool AttenuationPanel::draw(const PresetMaterials *materials, bool *p_open)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Attenuation", p_open))
  {
    ImGui::End();
    return false;
  }

  if(materials == nullptr)
  {
    ImGui::TextWrapped("Loading nuclear data...");
    ImGui::End();
    return true;
  }

  if(!materials->ok())
  {
    // ASCII only, like the Geometry panel: ImGui's default font is built with
    // GetGlyphRangesDefault(), 0x20-0xFF, so anything above Latin-1 renders as
    // the fallback glyph. This sentence is the ONE the non-fatal contract
    // requires to reach a user with no data, and it carried an em-dash.
    ImGui::TextWrapped("Nuclear data unavailable - the analytic baseline needs "
                       "data/processed/photon.bin.");
    ImGui::TextWrapped("Reason: %s", materials->error().c_str());
    ImGui::TextWrapped(
        "Pass --data-dir PATH or set NSE_DATA_DIR to point at the data "
        "directory.");
    ImGui::End();
    return true;
  }

  const auto &entries = materials->materials();
  if(entries.empty())
  {
    // ok() with no presets shouldn't happen, but guard the clamp/index
    // below (std::clamp with hi < lo is UB) rather than trust it.
    ImGui::TextWrapped("No preset materials available.");
    ImGui::End();
    return true;
  }
  material_index_ =
      std::clamp(material_index_, 0, static_cast<int>(entries.size()) - 1);
  const nse::data::Material &mat = entries[material_index_].material;

  // --- controls -------------------------------------------------------
  if(ImGui::BeginCombo("Material", entries[material_index_].name.c_str()))
  {
    for(int i = 0; i < static_cast<int>(entries.size()); ++i)
    {
      const bool selected = i == material_index_;
      if(ImGui::Selectable(entries[i].name.c_str(), selected))
      {
        material_index_ = i;
      }
      if(selected)
        ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }

  ImGui::SliderFloat(
      "Energy (MeV)", &energy_MeV_, static_cast<float>(kEnergyMin),
      static_cast<float>(kEnergyMax), "%.4g", ImGuiSliderFlags_Logarithmic);
  energy_MeV_ = std::clamp(energy_MeV_, static_cast<float>(kEnergyMin),
                           static_cast<float>(kEnergyMax));

  ImGui::SliderFloat("Max thickness (cm)", &max_thickness_cm_, 0.01f, 200.0f,
                     "%.3g", ImGuiSliderFlags_Logarithmic);
  ImGui::Checkbox("log x", &log_x_);
  ImGui::SameLine();
  ImGui::Checkbox("log y", &log_y_);
  ImGui::SameLine();
  ImGui::Checkbox("without coherent", &show_without_coherent_);
  ImGui::SameLine();
  ImGui::Checkbox("with coherent", &show_with_coherent_);

  const double energy = static_cast<double>(energy_MeV_);
  const double max_x = static_cast<double>(max_thickness_cm_);

  // --- readouts + curves (guard the out-of-window lookup) -------------
  double mu = 0.0;
  double mu_rho = 0.0;
  phys::Curve t_without;
  phys::Curve t_with;
  phys::Curve mu_curve;
  bool ok = true;
  try
  {
    mu = phys::linear_attenuation(mat, energy, phys::Coherent::exclude);
    mu_rho = mat.mu_rho_total_without_coherent(energy);
    t_without = phys::transmission_vs_thickness(
        mat, energy, 0.0, max_x, samples_, phys::Coherent::exclude);
    if(show_with_coherent_)
    {
      t_with = phys::transmission_vs_thickness(
          mat, energy, 0.0, max_x, samples_, phys::Coherent::include);
    }
    mu_curve = phys::attenuation_vs_energy(mat, kEnergyMin, kEnergyMax, 256,
                                           phys::Coherent::exclude);
  }
  catch(const nse::data::RangeError &ex)
  {
    ok = false;
    ImGui::TextWrapped("Energy out of data window: %s", ex.what());
  }

  if(ok)
  {
    const double t_at_max = phys::uncollided_transmission(mu, max_x);
    ImGui::Separator();
    ImGui::Text("mu       = %.5g 1/cm", mu);
    ImGui::Text("mu/rho   = %.5g cm^2/g", mu_rho);
    ImGui::Text("MFP      = %s",
                thickness_str(phys::mean_free_path(mu)).c_str());
    ImGui::Text("HVL      = %s",
                thickness_str(phys::half_value_layer(mu)).c_str());
    ImGui::Text("TVL      = %s",
                thickness_str(phys::tenth_value_layer(mu)).c_str());
    ImGui::Text("T(%.4g cm) = %.5g", max_x, t_at_max);

    // --- transmission plot (log-y by default: T spans decades and an
    // exponential decay reads as a straight line; toggle to linear to see
    // the familiar curve) -----------------------------------------------
    if(ImPlot::BeginPlot("Transmission T(x)", ImVec2(-1.0f, 260.0f)))
    {
      ImPlot::SetupAxes("thickness (cm)", "T = I/I0");
      if(log_y_)
      {
        ImPlot::SetupAxisScale(ImAxis_Y1, ImPlotScale_Log10);
      }
      if(log_x_)
      {
        ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Log10);
      }
      if(show_without_coherent_ && !t_without.x.empty())
      {
        ImPlot::PlotLine("without coherent", t_without.x.data(),
                         t_without.y.data(),
                         static_cast<int>(t_without.x.size()));
      }
      if(show_with_coherent_ && !t_with.x.empty())
      {
        ImPlot::PlotLine("with coherent", t_with.x.data(), t_with.y.data(),
                         static_cast<int>(t_with.x.size()));
      }
      ImPlot::EndPlot();
    }

    // --- mu vs energy (log-log) with a marker at the current energy -
    if(ImPlot::BeginPlot("mu vs energy", ImVec2(-1.0f, 260.0f)))
    {
      ImPlot::SetupAxes("energy (MeV)", "mu (1/cm)");
      ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Log10);
      ImPlot::SetupAxisScale(ImAxis_Y1, ImPlotScale_Log10);
      if(!mu_curve.x.empty())
      {
        ImPlot::PlotLine(entries[material_index_].name.c_str(),
                         mu_curve.x.data(), mu_curve.y.data(),
                         static_cast<int>(mu_curve.x.size()));
      }
      double marker_x = energy;
      ImPlot::PlotInfLines("E", &marker_x, 1);
      ImPlot::EndPlot();
    }
  }

  ImGui::End();
  return true;
}

} // namespace nse::app
