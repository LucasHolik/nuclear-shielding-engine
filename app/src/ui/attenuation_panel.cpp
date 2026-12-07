#include "ui/attenuation_panel.hpp"

#include "nse/data/errors.hpp"
#include "nse/physics/attenuation.hpp"
#include "preset_materials.hpp"
#include "ui/edit_widgets.hpp"
#include "ui/theme.hpp"

#include <imgui.h>
#include <implot.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace nse::app
{

namespace
{

namespace phys = nse::physics;

constexpr double kEnergyMin = 1.0e-3; // MeV
constexpr double kEnergyMax = 100.0;  // MeV

std::string thickness_str(double cm)
{
  if(std::isinf(cm))
    return "inf";
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.4g cm", cm);
  return buf;
}

} // namespace

bool AttenuationPanel::draw(const PresetMaterials *materials,
                            const UiFonts &fonts, bool *p_open)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Attenuation", p_open))
  {
    ImGui::End();
    return false;
  }

  const ThemeColors &c = theme_colors();

  if(materials == nullptr)
  {
    cache_valid_ = false;
    cached_materials_ = nullptr;
    ImGui::TextColored(c.accent, "Loading nuclear data...");
    ImGui::End();
    return true;
  }

  if(!materials->ok())
  {
    cache_valid_ = false;
    cached_materials_ = nullptr;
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
    cache_valid_ = false;
    cached_materials_ = nullptr;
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
        material_index_ = i;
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

  // Two clean checkbox rows so labels never clip at narrower tool widths.
  if(ImGui::BeginTable("##atten_toggles", 2, ImGuiTableFlags_SizingStretchSame))
  {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::Checkbox("Log X", &log_x_);
    ImGui::TableNextColumn();
    ImGui::Checkbox("Log Y", &log_y_);

    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::Checkbox("Without coherent", &show_without_coherent_);
    ImGui::TableNextColumn();
    ImGui::Checkbox("With coherent", &show_with_coherent_);
    ImGui::EndTable();
  }

  const double energy = static_cast<double>(energy_MeV_);
  const double max_x = static_cast<double>(max_thickness_cm_);
  const AttenuationCacheKey current_key{
      material_index_,     energy, max_x, show_without_coherent_,
      show_with_coherent_, true,
  };
  const bool same_materials = (cached_materials_ == materials);
  if(!same_materials || needs_recompute(cached_key_, current_key, cache_valid_))
  {
    cached_materials_ = materials;
    cached_key_ = current_key;
    cache_valid_ = true;
    cache_ok_ = true;
    cache_error_.clear();
    try
    {
      cached_mu_ =
          phys::linear_attenuation(mat, energy, phys::Coherent::exclude);
      cached_mu_rho_ = mat.mu_rho_total_without_coherent(energy);
      cached_t_without_ = phys::transmission_vs_thickness(
          mat, energy, 0.0, max_x, samples_, phys::Coherent::exclude);
      if(show_with_coherent_)
      {
        cached_t_with_ = phys::transmission_vs_thickness(
            mat, energy, 0.0, max_x, samples_, phys::Coherent::include);
      }
      else
      {
        cached_t_with_ = phys::Curve{};
      }
      if(!same_materials || cached_mu_material_ != material_index_ ||
         cached_mu_curve_.x.empty())
      {
        cached_mu_curve_ = phys::attenuation_vs_energy(
            mat, kEnergyMin, kEnergyMax, 256, phys::Coherent::exclude);
        cached_mu_material_ = material_index_;
      }
    }
    catch(const nse::data::RangeError &ex)
    {
      cache_ok_ = false;
      cache_error_ = ex.what();
    }
  }

  if(!cache_ok_)
  {
    text_wrapped_colored(c.error_red, "Energy out of data window: %s",
                         cache_error_.c_str());
    ImGui::End();
    return true;
  }

  const double t_at_max = phys::uncollided_transmission(cached_mu_, max_x);
  ImGui::Separator();
  if(fonts.mono != nullptr)
    ImGui::PushFont(fonts.mono);
  ImGui::Text("mu       = %.5g 1/cm", cached_mu_);
  ImGui::Text("mu/rho   = %.5g cm^2/g", cached_mu_rho_);
  ImGui::Text("MFP      = %s",
              thickness_str(phys::mean_free_path(cached_mu_)).c_str());
  ImGui::Text("HVL      = %s",
              thickness_str(phys::half_value_layer(cached_mu_)).c_str());
  ImGui::Text("TVL      = %s",
              thickness_str(phys::tenth_value_layer(cached_mu_)).c_str());
  ImGui::Text("T(%.4g cm) = %.5g", max_x, t_at_max);
  if(fonts.mono != nullptr)
    ImGui::PopFont();

  const float scale = ui_scale();
  if(ImPlot::BeginPlot("Transmission T(x)", ImVec2(-1.0f, 240.0f * scale)))
  {
    ImPlot::SetupAxes("thickness (cm)", "T = I/I0");
    if(log_y_)
      ImPlot::SetupAxisScale(ImAxis_Y1, ImPlotScale_Log10);
    if(log_x_)
      ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Log10);
    if(show_without_coherent_ && !cached_t_without_.x.empty())
    {
      ImPlot::PlotLine("without coherent", cached_t_without_.x.data(),
                       cached_t_without_.y.data(),
                       static_cast<int>(cached_t_without_.x.size()));
    }
    if(show_with_coherent_ && !cached_t_with_.x.empty())
    {
      ImPlot::PlotLine("with coherent", cached_t_with_.x.data(),
                       cached_t_with_.y.data(),
                       static_cast<int>(cached_t_with_.x.size()));
    }
    ImPlot::EndPlot();
  }

  if(ImPlot::BeginPlot("mu vs energy", ImVec2(-1.0f, 240.0f * scale)))
  {
    ImPlot::SetupAxes("energy (MeV)", "mu (1/cm)");
    ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Log10);
    ImPlot::SetupAxisScale(ImAxis_Y1, ImPlotScale_Log10);
    if(!cached_mu_curve_.x.empty())
    {
      ImPlot::PlotLine(entries[material_index_].name.c_str(),
                       cached_mu_curve_.x.data(), cached_mu_curve_.y.data(),
                       static_cast<int>(cached_mu_curve_.x.size()));
    }
    double marker_x = energy;
    ImPlot::PlotInfLines("E", &marker_x, 1);
    ImPlot::EndPlot();
  }

  ImGui::End();
  return true;
}

} // namespace nse::app
