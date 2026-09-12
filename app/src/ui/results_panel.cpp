#include "ui/results_panel.hpp"

#include "file_model.hpp"
#include "results_view.hpp"
#include "run_controller.hpp"

#include <imgui.h>
#include <implot.h>

#include <cstdio>
#include <string>
#include <vector>

namespace nse::app
{

namespace
{

using transport::ParticleType;

// The three species a scenario tallies, in the order every writer in this
// project lists them - `write_report`'s, `write_summary_csv`'s and the cell
// table's - so a user reading the panel and the CSV side by side sees one
// order.
struct SpeciesEntry
{
  const char *name;
  ParticleType species;
};
constexpr SpeciesEntry kSpecies[] = {
    {"photon", ParticleType::photon},
    {"neutron", ParticleType::neutron},
    {"electron", ParticleType::electron},
};
constexpr int kSpeciesCount = static_cast<int>(std::size(kSpecies));

// A table cell holding one measured-or-not number. The DECISION is the
// view-model's (`format_value` renders a dash, "inf" or the number); this puts
// the text in a column.
void value_cell(const Value &value, int precision = 4)
{
  ImGui::TableNextColumn();
  ImGui::TextUnformatted(format_value(value, precision).c_str());
}

// ASCII only, like every other panel in this app: ImGui's default font is
// built with GetGlyphRangesDefault() (0x20-0xFF), so anything above Latin-1
// renders as the fallback glyph.
void draw_cell_table(const ResultsView &view)
{
  constexpr ImGuiTableFlags kFlags =
      ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
      ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollX;
  if(ImGui::BeginTable("deposition", 8, kFlags))
  {
    ImGui::TableSetupColumn("cell");
    ImGui::TableSetupColumn("label");
    ImGui::TableSetupColumn("material");
    ImGui::TableSetupColumn("volume cm3");
    ImGui::TableSetupColumn("deposited MeV/hist");
    ImGui::TableSetupColumn("R");
    ImGui::TableSetupColumn("FOM");
    ImGui::TableSetupColumn("max score");
    ImGui::TableHeadersRow();
    for(const CellRow &cell : view.cells)
    {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::Text("%zu", cell.index);
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(cell.label.c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(cell.material.c_str());
      ImGui::TableNextColumn();
      ImGui::Text("%.4g", cell.volume_cm3);
      if(!cell.deposition_available)
      {
        // A TALLY THAT IS OFF SAYS "off" AND NEVER 0 (G5c-D8). The flag is the
        // snapshot's, carried here for exactly this row.
        for(int i = 0; i < 4; ++i)
        {
          ImGui::TableNextColumn();
          ImGui::TextUnformatted("off");
        }
        continue;
      }
      value_cell(cell.deposited_MeV);
      value_cell(cell.relative_error);
      value_cell(cell.figure_of_merit);
      value_cell(cell.max_score);
    }
    ImGui::EndTable();
  }
}

void draw_flux_table(const ResultsView &view)
{
  constexpr ImGuiTableFlags kFlags =
      ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
      ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollX;
  if(!ImGui::BeginTable("flux", 2 + 2 * kSpeciesCount, kFlags))
    return;
  ImGui::TableSetupColumn("cell");
  ImGui::TableSetupColumn("label");
  for(const SpeciesEntry &entry : kSpecies)
  {
    ImGui::TableSetupColumn((std::string(entry.name) + " flux").c_str());
    ImGui::TableSetupColumn((std::string(entry.name) + " dose").c_str());
  }
  ImGui::TableHeadersRow();
  for(const CellRow &cell : view.cells)
  {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::Text("%zu", cell.index);
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(cell.label.c_str());
    for(const SpeciesEntry &entry : kSpecies)
    {
      const CellSpecies &here = cell.species(entry.species);
      if(!here.enabled)
      {
        ImGui::TableNextColumn();
        ImGui::TextUnformatted("off");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted("off");
        continue;
      }
      value_cell(here.integrated_flux);
      ImGui::TableNextColumn();
      // "not folded" IS NOT A DOSE OF ZERO. A tally with no dose table named
      // reports a spectrum and nothing else, which the view-model says with a
      // flag rather than with a number.
      if(here.dose_available)
        ImGui::TextUnformatted(format_value(here.dose).c_str());
      else
        ImGui::TextUnformatted("not folded");
      if(here.dose_available && !here.dose_table.empty())
        ImGui::SetItemTooltip("folded with %s", here.dose_table.c_str());
    }
  }
  ImGui::EndTable();
}

void draw_spectrum(const SpectrumView &spectrum, bool log_x, bool log_y)
{
  if(!spectrum.enabled)
  {
    ImGui::TextUnformatted("This tally is switched off in the scenario.");
    return;
  }
  if(!spectrum.binned)
  {
    // A one-bin total-flux tally is a real tally with no energy axis; the
    // number is in the table above and there is no picture to draw.
    ImGui::TextUnformatted("This tally has no energy bins - see the flux "
                           "column above.");
    return;
  }
  if(!ImPlot::BeginPlot("##spectrum", ImVec2(-1.0f, -1.0f)))
    return;
  ImPlot::SetupAxes("energy (MeV)", "flux /cm^2/history",
                    ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
  // A LOG AXIS AND AN EMPTY BIN DO NOT MIX, which is why this is a switch and
  // not a decision: a flux spectrum spans decades and wants a log axis, and a
  // bin no history reached is a real answer a log axis cannot place.
  if(log_x)
    ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Log10);
  if(log_y)
    ImPlot::SetupAxisScale(ImAxis_Y1, ImPlotScale_Log10);

  for(const SpectrumSeries &series : spectrum.cells)
  {
    const std::string label = series.label.empty()
                                  ? ("cell " + std::to_string(series.cell))
                                  : series.label;
    // THE STAIRCASE, over the edges the invariants carry: bins+1 x values and
    // bins+1 y values with the last repeated, which a post-step plot holds
    // across each bin's own interval.
    ImPlot::PlotStairs(label.c_str(), series.edges_MeV.data(),
                       series.stair_flux.data(),
                       static_cast<int>(series.edges_MeV.size()));
    // ... and ImPlot's own error bars at the bin centres. The lengths are the
    // view-model's `flux_error`, which is zero wherever R is not finite - an
    // infinite R is a real answer and is reported in the table, never drawn as
    // a bar of infinite length.
    ImPlot::PlotErrorBars(label.c_str(), series.centre_MeV.data(),
                          series.flux.data(), series.flux_error.data(),
                          static_cast<int>(series.centre_MeV.size()));
  }
  ImPlot::EndPlot();
}

void draw_energy_balance(const RunSummary &summary)
{
  if(!summary.available)
  {
    // THE AUDIT IS THE DRIVER'S AND ARRIVES ONLY WITH A RunResult - no
    // observer is ever handed it - so a run still going, or one that threw,
    // has none rather than a stale one.
    ImGui::TextUnformatted("energy audit: available when the run completes.");
    return;
  }
  ImGui::Text("energy audit (MeV/history): source %.4g | q released %.4g | "
              "deposited %.4g | escaped %.4g",
              summary.mean_source_energy, summary.mean_q_released,
              summary.mean_deposited_energy, summary.mean_escaped_energy);
  ImGui::Text("residual %.3e | %llu of %llu histories in %s at chunk %llu, "
              "%u threads%s",
              summary.energy_balance_residual,
              static_cast<unsigned long long>(summary.histories),
              static_cast<unsigned long long>(summary.histories_requested),
              format_duration(summary.seconds).c_str(),
              static_cast<unsigned long long>(summary.chunk), summary.threads,
              summary.cancelled ? " (stopped short)" : "");
}

} // namespace

bool ResultsPanel::draw(RunController &controller)
{
  if(!ImGui::Begin("Results"))
  {
    ImGui::End();
    return false;
  }

  // ONE CALL, AND EVERY NUMBER BELOW COMES OUT OF IT. The frame and the
  // invariants are a pair the controller resets together (G5c-D4), so this
  // cannot draw one run's numbers under another run's labels.
  const ResultsView view =
      results_view(controller.invariants(), controller.frame(),
                   controller.state(), controller.result());

  if(!view.available)
  {
    ImGui::TextWrapped("No results yet - press Run in the Run panel.");
    ImGui::End();
    return true;
  }

  ImGui::TextWrapped("Scenario '%s' (%s)", view.scenario_name.c_str(),
                     view.state_name);
  if(view.partial)
    ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.45f, 1.0f), "%s",
                       "The run failed. These numbers are how far it got, not "
                       "a result.");
  if(!view.measured)
    ImGui::TextWrapped("No history has merged yet - every number below is "
                       "still a dash rather than a zero.");

  draw_energy_balance(view.summary);

  ImGui::Separator();
  ImGui::TextUnformatted("per-cell deposition");
  draw_cell_table(view);
  ImGui::TextUnformatted("per-cell flux and dose");
  draw_flux_table(view);

  ImGui::Separator();
  ImGui::SetNextItemWidth(140.0f);
  ImGui::Combo("spectrum", &species_,
               "photon\0neutron\0electron\0"); // kSpecies' own order
  ImGui::SameLine();
  ImGui::Checkbox("log x", &log_x_);
  ImGui::SameLine();
  ImGui::Checkbox("log y", &log_y_);
  ImGui::SameLine();
  ImGui::TextUnformatted("| error bars are the tally's own R");

  // --- the export ----------------------------------------------------------
  //
  // Drawn before the plot because the plot takes the rest of the window.
  ImGui::Separator();
  ImGui::SetNextItemWidth(-160.0f);
  ImGui::InputTextWithHint("##export_dir", "directory for the CSV export",
                           export_dir_.data(), export_dir_.size());
  ImGui::SameLine();
  // GREYED ON THE SAME QUERY THE REFUSAL USES (G5c-D6). The refusal is the
  // safety property - the engine's writers read the master tallies with no
  // lock - and this is only the affordance: pressing it anyway is answered
  // with a message, not a race.
  ImGui::BeginDisabled(!controller.can_export());
  if(ImGui::Button("Export CSV"))
  {
    const CsvExport wrote =
        controller.export_results(path_from_text(export_dir_.data()));
    export_ok_ = wrote.ok;
    export_message_ = wrote.ok ? "wrote " + std::to_string(wrote.files.size()) +
                                     " files to " + path_text(wrote.directory)
                               : wrote.message;
  }
  ImGui::EndDisabled();
  ImGui::SetItemTooltip("The same files `nse_cli run --csv` writes, for the "
                        "mesh plane this app is showing.");
  if(!export_message_.empty())
    ImGui::TextColored(export_ok_ ? ImVec4(0.55f, 0.9f, 0.55f, 1.0f)
                                  : ImVec4(1.0f, 0.55f, 0.45f, 1.0f),
                       "%s", export_message_.c_str());

  const int selected = species_ < 0 || species_ >= kSpeciesCount ? 0 : species_;
  draw_spectrum(view.spectrum(kSpecies[selected].species), log_x_, log_y_);

  ImGui::End();
  return true;
}

} // namespace nse::app
