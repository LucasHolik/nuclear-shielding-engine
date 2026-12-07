#include "ui/spectrum_plot.hpp"

#include <imgui.h>
#include <implot.h>

#include <algorithm>

namespace nse::app
{

bool begin_spectrum_plot(const char *id, const char *y_label, bool log_x,
                         bool log_y, float min_height)
{
  const float height =
      min_height > 0.0f ? std::max(min_height, ImGui::GetContentRegionAvail().y)
                        : -1.0f;
  if(!ImPlot::BeginPlot(id, ImVec2(-1.0f, height)))
    return false;
  ImPlot::SetupAxes("energy (MeV)", y_label, ImPlotAxisFlags_AutoFit,
                    ImPlotAxisFlags_AutoFit);
  if(log_x)
    ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Log10);
  if(log_y)
    ImPlot::SetupAxisScale(ImAxis_Y1, ImPlotScale_Log10);
  return true;
}

void plot_spectrum_series(const char *label, const SpectrumSeries &series)
{
  // THE STAIRCASE, over the edges the invariants carry: bins+1 x values and
  // bins+1 y values with the last repeated, which a post-step plot holds across
  // each bin's own interval.
  ImPlot::PlotStairs(label, series.edges_MeV.data(), series.stair_flux.data(),
                     static_cast<int>(series.edges_MeV.size()));
  // ... and ImPlot's own error bars at the bin centres. The lengths are the
  // view-model's `flux_error`, which is zero wherever R is not finite - an
  // infinite R is a real answer and is reported in the table, never drawn as a
  // bar of infinite length.
  ImPlot::PlotErrorBars(label, series.centre_MeV.data(), series.flux.data(),
                        series.flux_error.data(),
                        static_cast<int>(series.centre_MeV.size()));
}

void end_spectrum_plot() { ImPlot::EndPlot(); }

} // namespace nse::app
