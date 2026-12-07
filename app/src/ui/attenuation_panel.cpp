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

void draw_single_mode_metrics(double mu, double mu_rho, double max_x,
                              const UiFonts &fonts)
{
  const double t_at_max = phys::uncollided_transmission(mu, max_x);
  if(fonts.mono != nullptr)
    ImGui::PushFont(fonts.mono);
  ImGui::Text("mu         = %.5g 1/cm", mu);
  ImGui::Text("mu/rho     = %.5g cm^2/g", mu_rho);
  ImGui::Text("MFP        = %s",
              thickness_str(phys::mean_free_path(mu)).c_str());
  ImGui::Text("HVL        = %s",
              thickness_str(phys::half_value_layer(mu)).c_str());
  ImGui::Text("TVL        = %s",
              thickness_str(phys::tenth_value_layer(mu)).c_str());
  ImGui::Text("T(%.4g cm) = %.5g", max_x, t_at_max);
  if(fonts.mono != nullptr)
    ImGui::PopFont();
}

} // namespace

bool AttenuationPanel::draw(const PresetMaterials *materials,
                            const EditModel *model, const UiFonts &fonts,
                            bool *p_open)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Attenuation Calculator", p_open))
  {
    ImGui::End();
    return false;
  }

  const ThemeColors &c = theme_colors();
  ImGui::SeparatorText("Photon Attenuation (Analytic)");

  const auto reset_cache = [&]() {
    cache_valid_ = false;
    cached_materials_ = nullptr;
    cached_mu_material_ = -1;
    cached_t_without_ = phys::Curve{};
    cached_t_with_ = phys::Curve{};
    cached_mu_curve_without_ = phys::Curve{};
    cached_mu_curve_with_ = phys::Curve{};
  };

  if(materials == nullptr)
  {
    reset_cache();
    ImGui::TextColored(c.accent, "Loading nuclear data...");
    ImGui::End();
    return true;
  }

  if(!materials->ok())
  {
    reset_cache();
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
    reset_cache();
    ImGui::TextWrapped("No preset materials available.");
    ImGui::End();
    return true;
  }
  material_index_ =
      std::clamp(material_index_, 0, static_cast<int>(entries.size()) - 1);

  // --- sync buttons from active scenario ----------------------------------
  if(model != nullptr)
  {
    const sim::Scenario &scen = model->scenario();
    const double src_e =
        scen.source.spectrum == sim::SpectrumKind::mono
            ? scen.source.energy_MeV
            : (1.5 * scen.source.watt_a_MeV + 0.25 * scen.source.watt_a_MeV *
                                                  scen.source.watt_a_MeV *
                                                  scen.source.watt_b_per_MeV);
    const bool valid_src_e = std::isfinite(src_e) && src_e > 0.0;
    ImGui::BeginDisabled(!valid_src_e);
    if(ImGui::SmallButton("From active source"))
    {
      energy_MeV_ = src_e;
      energy_box_ = NumberBox{};
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip(
        "Sync photon energy from the active scenario's source.");

    int shell_mat_idx = -1;
    double shell_thick = 0.0;
    for(auto it = scen.shells.rbegin(); it != scen.shells.rend(); ++it)
    {
      if(it->material.preset.empty())
        continue;
      for(int i = 0; i < static_cast<int>(entries.size()); ++i)
      {
        if(entries[i].name == it->material.preset)
        {
          shell_mat_idx = i;
          shell_thick = it->outer_radius_cm;
          break;
        }
      }
      if(shell_mat_idx >= 0)
        break;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(shell_mat_idx < 0);
    if(ImGui::SmallButton("From outer shell"))
    {
      material_index_ = shell_mat_idx;
      if(std::isfinite(shell_thick) && shell_thick > 0.0)
      {
        max_thickness_cm_ = shell_thick;
        thickness_box_ = NumberBox{};
      }
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip(
        shell_mat_idx >= 0
            ? "Sync material and max thickness from the outermost preset shell."
            : "No preset-material shell found in the active geometry.");
  }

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

  if(begin_form_table("##atten_inputs"))
  {
    form_label("Energy (MeV)");
    double_box(energy_box_, "##atten_energy", energy_MeV_, fonts.mono, "Energy",
               "Photon energy in MeV (> 0).", false, 0.0f, true);

    form_label("Max thickness (cm)");
    double_box(thickness_box_, "##atten_thickness", max_thickness_cm_,
               fonts.mono, "Max thickness",
               "Maximum slab thickness in cm (> 0).", false, 0.0f, true);
    ImGui::EndTable();
  }

  float energy_slider =
      static_cast<float>(std::clamp(energy_MeV_, kEnergyMin, kEnergyMax));
  if(ImGui::SliderFloat("##atten_energy_slider", &energy_slider,
                        static_cast<float>(kEnergyMin),
                        static_cast<float>(kEnergyMax), "E = %.4g MeV",
                        ImGuiSliderFlags_Logarithmic))
  {
    energy_MeV_ = static_cast<double>(energy_slider);
    energy_box_ = NumberBox{};
  }

  float thick_slider =
      static_cast<float>(std::clamp(max_thickness_cm_, 0.01, 200.0));
  if(ImGui::SliderFloat("##atten_thick_slider", &thick_slider, 0.01f, 200.0f,
                        "max x = %.3g cm", ImGuiSliderFlags_Logarithmic))
  {
    max_thickness_cm_ = static_cast<double>(thick_slider);
    thickness_box_ = NumberBox{};
  }

  // Two clean checkbox rows so labels never clip at narrower tool widths.
  if(ImGui::BeginTable("##atten_toggles", 2, ImGuiTableFlags_SizingStretchSame))
  {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::Checkbox("log x", &log_x_);
    ImGui::TableNextColumn();
    ImGui::Checkbox("log y", &log_y_);

    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::Checkbox("Without coherent", &show_without_coherent_);
    ImGui::TableNextColumn();
    ImGui::Checkbox("With coherent", &show_with_coherent_);
    ImGui::EndTable();
  }

  if(!show_without_coherent_ && !show_with_coherent_)
  {
    text_wrapped_colored(
        c.warning_amber,
        "Select at least one mode ('Without coherent' or 'With coherent').");
    ImGui::End();
    return true;
  }

  const AttenuationCacheKey current_key{
      material_index_,        energy_MeV_,         max_thickness_cm_,
      show_without_coherent_, show_with_coherent_, true,
  };
  const bool same_materials = (cached_materials_ == materials);
  const bool same_log_x = (cached_log_x_ == log_x_);
  if(!same_materials || !same_log_x ||
     needs_recompute(cached_key_, current_key, cache_valid_))
  {
    if(!same_materials || cached_mu_material_ != material_index_)
    {
      cached_mu_material_ = -1;
      cached_mu_curve_without_ = phys::Curve{};
      cached_mu_curve_with_ = phys::Curve{};
    }
    cached_materials_ = materials;
    cached_key_ = current_key;
    cached_log_x_ = log_x_;
    cache_valid_ = true;
    cache_ok_ = true;
    cache_error_.clear();
    const double x_min =
        log_x_ ? std::max(1.0e-6,
                          std::min(0.01, max_thickness_cm_ /
                                             static_cast<double>(samples_)))
               : 0.0;
    try
    {
      if(show_without_coherent_)
      {
        cached_mu_without_ =
            phys::linear_attenuation(mat, energy_MeV_, phys::Coherent::exclude);
        cached_mu_rho_without_ = mat.mu_rho_total_without_coherent(energy_MeV_);
        cached_t_without_ = phys::transmission_vs_thickness(
            mat, energy_MeV_, x_min, max_thickness_cm_, samples_,
            phys::Coherent::exclude);
      }
      else
      {
        cached_t_without_ = phys::Curve{};
      }
      if(show_with_coherent_)
      {
        cached_mu_with_ =
            phys::linear_attenuation(mat, energy_MeV_, phys::Coherent::include);
        cached_mu_rho_with_ = mat.mu_rho_total(energy_MeV_);
        cached_t_with_ = phys::transmission_vs_thickness(
            mat, energy_MeV_, x_min, max_thickness_cm_, samples_,
            phys::Coherent::include);
      }
      else
      {
        cached_t_with_ = phys::Curve{};
      }
      if(cached_mu_material_ != material_index_ ||
         (show_without_coherent_ && cached_mu_curve_without_.x.empty()) ||
         (show_with_coherent_ && cached_mu_curve_with_.x.empty()))
      {
        if(show_without_coherent_)
        {
          cached_mu_curve_without_ = phys::attenuation_vs_energy(
              mat, kEnergyMin, kEnergyMax, 256, phys::Coherent::exclude);
        }
        if(show_with_coherent_)
        {
          cached_mu_curve_with_ = phys::attenuation_vs_energy(
              mat, kEnergyMin, kEnergyMax, 256, phys::Coherent::include);
        }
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

  ImGui::Separator();
  if(show_without_coherent_ && show_with_coherent_)
  {
    constexpr ImGuiTableFlags kMetricFlags = ImGuiTableFlags_Borders |
                                             ImGuiTableFlags_RowBg |
                                             ImGuiTableFlags_SizingStretchProp;
    if(ImGui::BeginTable("##atten_compare", 3, kMetricFlags))
    {
      ImGui::TableSetupColumn("Quantity");
      ImGui::TableSetupColumn("Without coherent");
      ImGui::TableSetupColumn("With coherent");
      ImGui::TableHeadersRow();

      const auto row = [&](const char *name, const std::string &a,
                           const std::string &b) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(name);
        if(fonts.mono != nullptr)
          ImGui::PushFont(fonts.mono);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(a.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(b.c_str());
        if(fonts.mono != nullptr)
          ImGui::PopFont();
      };
      const auto fmt = [](const char *pattern, double val) {
        char buf[48];
        std::snprintf(buf, sizeof(buf), pattern, val);
        return std::string(buf);
      };
      row("mu (1/cm)", fmt("%.5g", cached_mu_without_),
          fmt("%.5g", cached_mu_with_));
      row("mu/rho (cm^2/g)", fmt("%.5g", cached_mu_rho_without_),
          fmt("%.5g", cached_mu_rho_with_));
      row("MFP", thickness_str(phys::mean_free_path(cached_mu_without_)),
          thickness_str(phys::mean_free_path(cached_mu_with_)));
      row("HVL", thickness_str(phys::half_value_layer(cached_mu_without_)),
          thickness_str(phys::half_value_layer(cached_mu_with_)));
      row("TVL", thickness_str(phys::tenth_value_layer(cached_mu_without_)),
          thickness_str(phys::tenth_value_layer(cached_mu_with_)));
      row(("T(" + thickness_str(max_thickness_cm_) + ")").c_str(),
          fmt("%.5g", phys::uncollided_transmission(cached_mu_without_,
                                                    max_thickness_cm_)),
          fmt("%.5g", phys::uncollided_transmission(cached_mu_with_,
                                                    max_thickness_cm_)));
      ImGui::EndTable();
    }
  }
  else if(show_without_coherent_)
  {
    draw_single_mode_metrics(cached_mu_without_, cached_mu_rho_without_,
                             max_thickness_cm_, fonts);
  }
  else
  {
    draw_single_mode_metrics(cached_mu_with_, cached_mu_rho_with_,
                             max_thickness_cm_, fonts);
  }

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
    if(show_without_coherent_ && !cached_mu_curve_without_.x.empty())
    {
      const std::string label =
          entries[material_index_].name + " (without coherent)";
      ImPlot::PlotLine(label.c_str(), cached_mu_curve_without_.x.data(),
                       cached_mu_curve_without_.y.data(),
                       static_cast<int>(cached_mu_curve_without_.x.size()));
    }
    if(show_with_coherent_ && !cached_mu_curve_with_.x.empty())
    {
      const std::string label =
          entries[material_index_].name + " (with coherent)";
      ImPlot::PlotLine(label.c_str(), cached_mu_curve_with_.x.data(),
                       cached_mu_curve_with_.y.data(),
                       static_cast<int>(cached_mu_curve_with_.x.size()));
    }
    double marker_x = energy_MeV_;
    ImPlot::PlotInfLines("E", &marker_x, 1);
    ImPlot::EndPlot();
  }

  ImGui::End();
  return true;
}

} // namespace nse::app
