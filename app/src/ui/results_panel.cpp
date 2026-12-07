#include "ui/results_panel.hpp"

#include "edit_model.hpp"
#include "results_view.hpp"
#include "run_controller.hpp"
#include "ui/edit_widgets.hpp"
#include "ui/spectrum_plot.hpp"
#include "ui/theme.hpp"

#include <imgui.h>
#include <implot.h>

#include <algorithm>
#include <cstdio>
#include <string>

namespace nse::app
{

namespace
{

using transport::ParticleType;

struct SpeciesEntry
{
  const char *name;
  ParticleType species;
};
constexpr SpeciesEntry kSpecies[] = {
    {"Photon", ParticleType::photon},
    {"Neutron", ParticleType::neutron},
    {"Electron", ParticleType::electron},
};
constexpr int kSpeciesCount = static_cast<int>(std::size(kSpecies));

void value_cell(const Value &value, ImFont *mono_font, int precision = 4)
{
  ImGui::TableNextColumn();
  if(mono_font != nullptr)
    ImGui::PushFont(mono_font);
  ImGui::TextUnformatted(format_value(value, precision).c_str());
  if(mono_font != nullptr)
    ImGui::PopFont();
}

void draw_overview_tab(const ResultsView &view, const UiFonts &fonts)
{
  ImGui::SeparatorText("Run summary");
  if(begin_form_table("##results_run_meta"))
  {
    form_label("Scenario");
    ImGui::TextWrapped("%s", view.scenario_name.c_str());

    form_label("Status");
    ImGui::TextUnformatted(view.state_name);

    const std::uint64_t done = view.summary.available
                                   ? view.summary.histories
                                   : view.progress.histories_done;
    const std::uint64_t req = view.summary.available
                                  ? view.summary.histories_requested
                                  : view.progress.histories_requested;
    const double secs =
        view.summary.available ? view.summary.seconds : view.progress.seconds;
    form_label("Histories");
    if(fonts.mono != nullptr)
      ImGui::PushFont(fonts.mono);
    ImGui::TextWrapped("%llu / %llu%s", static_cast<unsigned long long>(done),
                       static_cast<unsigned long long>(req),
                       (view.summary.available && view.summary.cancelled)
                           ? " (stopped short)"
                           : "");
    if(fonts.mono != nullptr)
      ImGui::PopFont();

    form_label("Elapsed time");
    if(fonts.mono != nullptr)
      ImGui::PushFont(fonts.mono);
    ImGui::TextUnformatted(format_duration(secs).c_str());
    if(fonts.mono != nullptr)
      ImGui::PopFont();

    if(view.summary.available)
    {
      form_label("Chunk / threads");
      if(fonts.mono != nullptr)
        ImGui::PushFont(fonts.mono);
      ImGui::Text("%llu / %u",
                  static_cast<unsigned long long>(view.summary.chunk),
                  view.summary.threads);
      if(fonts.mono != nullptr)
        ImGui::PopFont();
    }
    ImGui::EndTable();
  }

  ImGui::SeparatorText("Energy conservation audit");
  if(!view.summary.available)
  {
    text_wrapped_disabled("Available when the simulation completes.");
  }
  else
  {
    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_Borders |
                                       ImGuiTableFlags_RowBg |
                                       ImGuiTableFlags_SizingStretchProp;
    if(ImGui::BeginTable("##energy_audit", 2, kFlags))
    {
      ImGui::TableSetupColumn("Quantity (MeV/history)");
      ImGui::TableSetupColumn("Value");
      ImGui::TableHeadersRow();

      const auto row = [&](const char *name, double val, bool sci) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(name);
        ImGui::TableNextColumn();
        if(fonts.mono != nullptr)
          ImGui::PushFont(fonts.mono);
        if(sci)
          ImGui::Text("%.3e", val);
        else
          ImGui::Text("%.5g", val);
        if(fonts.mono != nullptr)
          ImGui::PopFont();
      };
      row("Mean source energy", view.summary.mean_source_energy, false);
      row("Mean Q released", view.summary.mean_q_released, false);
      row("Mean deposited energy", view.summary.mean_deposited_energy, false);
      row("Mean escaped energy", view.summary.mean_escaped_energy, false);
      row("Energy balance residual", view.summary.energy_balance_residual,
          true);
      ImGui::EndTable();
    }
  }

  ImGui::SeparatorText("Headline cell doses & deposition");
  constexpr ImGuiTableFlags kDoseFlags =
      ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
      ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX;
  if(ImGui::BeginTable("##headline_doses", 5, kDoseFlags))
  {
    ImGui::TableSetupColumn("Cell");
    ImGui::TableSetupColumn("Deposited (MeV/hist)");
    ImGui::TableSetupColumn("Photon dose (pSv/hist)");
    ImGui::TableSetupColumn("Neutron dose (pSv/hist)");
    ImGui::TableSetupColumn("Electron dose (pSv/hist)");
    ImGui::TableHeadersRow();

    for(const CellRow &cell : view.cells)
    {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      const std::string fallback = "Cell " + std::to_string(cell.index + 1);
      ImGui::TextUnformatted(cell.label.empty() ? fallback.c_str()
                                                : cell.label.c_str());
      if(cell.deposition_available)
      {
        value_cell(cell.deposited_MeV, fonts.mono);
      }
      else
      {
        ImGui::TableNextColumn();
        ImGui::TextDisabled("off");
      }

      for(const ParticleType sp :
          {ParticleType::photon, ParticleType::neutron, ParticleType::electron})
      {
        const CellSpecies &here = cell.species(sp);
        ImGui::TableNextColumn();
        if(!here.enabled)
        {
          ImGui::TextDisabled("off");
        }
        else if(here.dose_available)
        {
          if(fonts.mono != nullptr)
            ImGui::PushFont(fonts.mono);
          ImGui::TextUnformatted(format_value(here.dose).c_str());
          if(fonts.mono != nullptr)
            ImGui::PopFont();
          if(!here.dose_table.empty())
            ImGui::SetItemTooltip("Folded with %s", here.dose_table.c_str());
        }
        else
        {
          ImGui::TextDisabled("not folded");
        }
      }
    }
    ImGui::EndTable();
  }
}

void draw_cell_table(const ResultsView &view, const UiFonts &fonts)
{
  constexpr ImGuiTableFlags kFlags =
      ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
      ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX;
  if(ImGui::BeginTable("deposition", 8, kFlags))
  {
    ImGui::TableSetupColumn("Cell");
    ImGui::TableSetupColumn("Label");
    ImGui::TableSetupColumn("Material");
    ImGui::TableSetupColumn("Volume (cm^3)");
    ImGui::TableSetupColumn("Deposited (MeV/hist)");
    ImGui::TableSetupColumn("Rel. error");
    ImGui::TableSetupColumn("FOM");
    ImGui::TableSetupColumn("Max score");
    ImGui::TableHeadersRow();
    for(const CellRow &cell : view.cells)
    {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      if(fonts.mono != nullptr)
        ImGui::PushFont(fonts.mono);
      ImGui::Text("%zu", cell.index + 1);
      if(fonts.mono != nullptr)
        ImGui::PopFont();

      ImGui::TableNextColumn();
      ImGui::TextUnformatted(cell.label.c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(cell.material.c_str());

      ImGui::TableNextColumn();
      if(fonts.mono != nullptr)
        ImGui::PushFont(fonts.mono);
      ImGui::Text("%.4g", cell.volume_cm3);
      if(fonts.mono != nullptr)
        ImGui::PopFont();

      if(!cell.deposition_available)
      {
        for(int i = 0; i < 4; ++i)
        {
          ImGui::TableNextColumn();
          ImGui::TextDisabled("off");
        }
        continue;
      }
      value_cell(cell.deposited_MeV, fonts.mono);
      value_cell(cell.relative_error, fonts.mono);
      value_cell(cell.figure_of_merit, fonts.mono);
      value_cell(cell.max_score, fonts.mono);
    }
    ImGui::EndTable();
  }
}

void draw_flux_table(const ResultsView &view, const UiFonts &fonts)
{
  constexpr ImGuiTableFlags kFlags =
      ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
      ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX;
  if(!ImGui::BeginTable("flux", 2 + 3 * kSpeciesCount, kFlags))
    return;
  ImGui::TableSetupColumn("Cell");
  ImGui::TableSetupColumn("Label");
  for(const SpeciesEntry &entry : kSpecies)
  {
    ImGui::TableSetupColumn(
        (std::string(entry.name) + " flux (/cm2/history)").c_str());
    ImGui::TableSetupColumn((std::string(entry.name) + " Rel. error").c_str());
    ImGui::TableSetupColumn(
        (std::string(entry.name) + " dose (pSv/history)").c_str());
  }
  ImGui::TableHeadersRow();
  for(const CellRow &cell : view.cells)
  {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    if(fonts.mono != nullptr)
      ImGui::PushFont(fonts.mono);
    ImGui::Text("%zu", cell.index + 1);
    if(fonts.mono != nullptr)
      ImGui::PopFont();

    ImGui::TableNextColumn();
    ImGui::TextUnformatted(cell.label.c_str());
    for(const SpeciesEntry &entry : kSpecies)
    {
      const CellSpecies &here = cell.species(entry.species);
      if(!here.enabled)
      {
        ImGui::TableNextColumn();
        ImGui::TextDisabled("off");
        ImGui::TableNextColumn();
        ImGui::TextDisabled("off");
        ImGui::TableNextColumn();
        ImGui::TextDisabled("off");
        continue;
      }
      value_cell(here.integrated_flux, fonts.mono);
      value_cell(here.worst_relative_error, fonts.mono);
      ImGui::SetItemTooltip(
          "Relative error (exact for single-bin tallies, or maximum "
          "contributing bin for binned spectra).");
      ImGui::TableNextColumn();
      if(here.dose_available)
      {
        if(fonts.mono != nullptr)
          ImGui::PushFont(fonts.mono);
        ImGui::TextUnformatted(format_value(here.dose).c_str());
        if(fonts.mono != nullptr)
          ImGui::PopFont();
      }
      else
      {
        ImGui::TextDisabled("not folded");
      }
      if(here.dose_available && !here.dose_table.empty())
        ImGui::SetItemTooltip("Folded with %s", here.dose_table.c_str());
    }
  }
  ImGui::EndTable();
}

void draw_spectrum(const SpectrumView &spectrum, bool log_x, bool log_y,
                   bool *focus_tallies_requested, bool *switch_to_cell_tallies)
{
  if(!spectrum.enabled)
  {
    text_wrapped_disabled("This flux tally is switched off in the scenario.");
    if(focus_tallies_requested != nullptr &&
       ImGui::SmallButton("Enable in Tallies"))
    {
      *focus_tallies_requested = true;
    }
    return;
  }
  if(!spectrum.binned)
  {
    text_wrapped_disabled("This tally has no energy bins - see the Cell "
                          "Tallies tab for total flux.");
    if(switch_to_cell_tallies != nullptr &&
       ImGui::SmallButton("Switch to Cell Tallies"))
    {
      *switch_to_cell_tallies = true;
    }
    return;
  }
  if(!begin_spectrum_plot("##spectrum", "flux /cm^2/history", log_x, log_y,
                          240.0f * ui_scale()))
    return;
  for(const SpectrumSeries &series : spectrum.cells)
  {
    const std::string label = series.label.empty()
                                  ? ("Cell " + std::to_string(series.cell + 1))
                                  : series.label;
    plot_spectrum_series(label.c_str(), series);
  }
  end_spectrum_plot();
}

} // namespace

bool ResultsPanel::draw(const EditModel &model, const RunController &controller,
                        const UiFonts &fonts, bool *export_requested,
                        bool *p_open, bool *run_requested, bool can_run,
                        const char *run_label, bool *focus_tallies_requested)
{
  if(p_open != nullptr && !*p_open)
    return false;
  if(!ImGui::Begin("Results", p_open))
  {
    ImGui::End();
    return false;
  }

  const ThemeColors &c = theme_colors();
  const LiveRunView live = controller.live_view(model.scenario());
  const ResultsView view =
      results_view(controller.invariants(), controller.frame(),
                   controller.state(), controller.result(), live);

  // Header bar with Export CSV button.
  constexpr ImGuiTableFlags kHeaderFlags = ImGuiTableFlags_SizingStretchProp;
  if(ImGui::BeginTable("##results_header", 2, kHeaderFlags))
  {
    ImGui::TableSetupColumn("Title", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed, 0.0f);
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    if(fonts.semibold != nullptr)
      ImGui::PushFont(fonts.semibold);
    ImGui::AlignTextToFramePadding();
    ImGui::TextWrapped("%s",
                       view.available ? view.scenario_name.c_str() : "Results");
    if(fonts.semibold != nullptr)
      ImGui::PopFont();

    ImGui::TableNextColumn();
    ImGui::BeginDisabled(!controller.can_export());
    if(ImGui::Button("Export CSV...") && export_requested != nullptr)
      *export_requested = true;
    ImGui::EndDisabled();
    ImGui::SetItemTooltip(controller.can_export()
                              ? "Export summary, cell deposition, spectra, "
                                "mesh slice, and tracks "
                                "CSV files."
                              : "Available once a simulation completes.");
    ImGui::EndTable();
  }

  ImGui::Separator();

  if(view.stale)
  {
    draw_stale_banner(
        "Results are out of date - scenario has changed since this run.",
        run_requested, run_label, can_run);
  }

  if(view.in_flight && (!view.available || !view.measured))
  {
    const char *headline =
        view.state == RunState::compiling
            ? "Compiling scenario..."
            : (view.state == RunState::cancelling
                   ? (live.apply_pending
                          ? "Restarting with edited scenario..."
                          : "Simulation stopping at next history boundary...")
                   : "Simulation running - awaiting first completed chunk...");
    text_wrapped_colored(c.accent, "%s", headline);
    ImGui::Spacing();
    const std::uint64_t denom = live.counts.histories_requested > 0
                                    ? live.counts.histories_requested
                                    : model.scenario().histories;
    if(fonts.mono != nullptr)
      ImGui::PushFont(fonts.mono);
    ImGui::TextWrapped(
        "%llu / %llu simulated \xc2\xb7 %llu / %llu chunks merged \xc2\xb7 %u "
        "worker%s",
        static_cast<unsigned long long>(live.counts.histories_simulated),
        static_cast<unsigned long long>(denom),
        static_cast<unsigned long long>(live.counts.chunks_merged),
        static_cast<unsigned long long>(live.counts.chunks_total),
        live.counts.active_workers, live.counts.active_workers == 1 ? "" : "s");
    ImGui::TextWrapped(
        "Elapsed %s \xc2\xb7 ETA %s",
        format_duration(live.live_elapsed_seconds).c_str(),
        live.simulated_rates.eta_available
            ? format_duration(live.simulated_rates.eta_seconds).c_str()
            : "-");
    if(fonts.mono != nullptr)
      ImGui::PopFont();
    ImGui::End();
    return true;
  }

  if(!view.available)
  {
    text_wrapped_disabled("No results yet - run a simulation to view tallies "
                          "and spectra.");
    if(run_requested != nullptr)
    {
      ImGui::BeginDisabled(!can_run);
      if(ImGui::SmallButton("Run##results_empty"))
        *run_requested = true;
      ImGui::EndDisabled();
    }
    ImGui::End();
    return true;
  }

  if(view.partial)
  {
    text_wrapped_colored(c.error_red,
                         "The run failed. These numbers show progress recorded "
                         "before failure, not a complete result.");
  }
  if(!view.measured)
  {
    text_wrapped_disabled(
        "No histories completed yet - unmeasured values appear as '-'.");
  }

  if(ImGui::BeginTabBar("ResultsSubTabs"))
  {
    if(ImGui::BeginTabItem("Overview"))
    {
      draw_overview_tab(view, fonts);
      ImGui::EndTabItem();
    }
    const ImGuiTabItemFlags cell_flags = switch_to_cell_tallies_
                                             ? ImGuiTabItemFlags_SetSelected
                                             : ImGuiTabItemFlags_None;
    switch_to_cell_tallies_ = false;
    if(ImGui::BeginTabItem("Cell Tallies", nullptr, cell_flags))
    {
      ImGui::SeparatorText("Per-cell energy deposition");
      draw_cell_table(view, fonts);
      ImGui::Spacing();
      ImGui::SeparatorText("Per-cell flux and folded dose");
      draw_flux_table(view, fonts);
      ImGui::EndTabItem();
    }
    if(ImGui::BeginTabItem("Spectra"))
    {
      const float scale = ui_scale();
      const float avail = ImGui::GetContentRegionAvail().x;
      const int selected =
          species_ < 0 || species_ >= kSpeciesCount ? 0 : species_;
      const auto species_label = [&](int idx) -> std::string {
        const SpeciesEntry &e = kSpecies[idx];
        return view.spectrum(e.species).enabled
                   ? std::string(e.name)
                   : std::string(e.name) + " (off)";
      };
      ImGui::SetNextItemWidth(160.0f * scale);
      if(ImGui::BeginCombo("Species", species_label(selected).c_str()))
      {
        for(int i = 0; i < kSpeciesCount; ++i)
        {
          const bool is_selected = i == selected;
          const std::string item = species_label(i);
          if(ImGui::Selectable(item.c_str(), is_selected))
            species_ = i;
          if(is_selected)
            ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
      }
      if(avail >= 360.0f * scale)
        ImGui::SameLine();
      ImGui::Checkbox("log x", &log_x_);
      ImGui::SameLine();
      ImGui::Checkbox("log y", &log_y_);
      help_marker("Error bars show each tally bin's relative uncertainty (R).");

      draw_spectrum(view.spectrum(kSpecies[selected].species), log_x_, log_y_,
                    focus_tallies_requested, &switch_to_cell_tallies_);
      ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
  }

  ImGui::End();
  return true;
}

} // namespace nse::app
