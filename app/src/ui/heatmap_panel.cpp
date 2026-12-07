#include "ui/heatmap_panel.hpp"

#include "budget.hpp"
#include "mesh_plane.hpp"
#include "results_view.hpp"
#include "run_controller.hpp"
#include "ui/edit_widgets.hpp"
#include "ui/spectrum_plot.hpp"
#include "ui/theme.hpp"

#include "nse/sim/simulation.hpp"
#include "nse/tally/mesh_tally.hpp"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace nse::app
{

namespace
{

constexpr Choice<sim::MeshAxis> kAxes[] = {
    {sim::MeshAxis::x, "X"},
    {sim::MeshAxis::y, "Y"},
    {sim::MeshAxis::z, "Z"},
};

constexpr Choice<HeatmapScale> kScales[] = {
    {HeatmapScale::linear, "Linear"},
    {HeatmapScale::log, "Logarithmic"},
};

constexpr Choice<sim::MeshSpecies> kMeshSpecies[] = {
    {sim::MeshSpecies::any, "Any species"},
    {sim::MeshSpecies::photon, "Photon"},
    {sim::MeshSpecies::neutron, "Neutron"},
    {sim::MeshSpecies::electron, "Electron (and positron)"},
};

constexpr Choice<tally::MeshMode> kMeshModes[] = {
    {tally::MeshMode::ResponseWeighted, "Response weighted"},
    {tally::MeshMode::EnergyBinned, "Energy binned"},
};

std::optional<transport::ParticleType>
mesh_expected_species(sim::MeshSpecies species)
{
  switch(species)
  {
  case sim::MeshSpecies::any:
    return std::nullopt;
  case sim::MeshSpecies::photon:
    return transport::ParticleType::photon;
  case sim::MeshSpecies::neutron:
    return transport::ParticleType::neutron;
  case sim::MeshSpecies::electron:
    return transport::ParticleType::electron;
  }
  return std::nullopt;
}

void sanitise_mesh_caps(sim::MeshTallySpec &mesh)
{
  if(mesh.nx == 0)
    mesh.nx = 1;
  if(mesh.ny == 0)
    mesh.ny = 1;
  if(mesh.nz == 0)
    mesh.nz = 1;
  if(mesh.max_accumulators == 0)
    mesh.max_accumulators = tally::kDefaultMeshAccumulatorCap;
}

void seed_manual_range(HeatmapDisplay &display, const HeatmapRange &source,
                       const BoxScope &boxes)
{
  if(source.available && std::isfinite(source.lo) && std::isfinite(source.hi))
  {
    if(display.scale == HeatmapScale::log)
    {
      const double lo = source.lo > 0.0 ? source.lo : 1e-12;
      const double hi = source.hi > lo ? source.hi : lo * 10.0;
      display.manual_lo = lo;
      display.manual_hi = hi;
    }
    else
    {
      display.manual_lo = source.lo;
      display.manual_hi = source.hi;
    }
  }
  else if(display.scale == HeatmapScale::log)
  {
    if(!std::isfinite(display.manual_lo) || !(display.manual_lo > 0.0))
      display.manual_lo = 1e-12;
    if(!std::isfinite(display.manual_hi) ||
       !(display.manual_hi > display.manual_lo))
      display.manual_hi = display.manual_lo * 10.0;
  }
  boxes.erase_prefix("##range_");
}

ImVec4 swatch(const std::array<float, 3> &color)
{
  return ImVec4(color[0], color[1], color[2], 1.0f);
}

void draw_mesh_setup(EditModel &model, RunController &controller,
                     const BoxScope &boxes, EdgeGeneratorState &edges_gen,
                     const UiFonts &fonts, const ThemeColors &c,
                     bool default_open)
{
  const ImGuiTreeNodeFlags flags =
      default_open ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None;
  if(!ImGui::CollapsingHeader(
         "Mesh setup (scenario - requires Apply/Re-run)###mesh_setup", flags))
    return;

  draw_validation_banner(model.mesh_problems());

  sim::MeshTallySpec &mesh = model.edit().tallies.mesh;
  if(ImGui::Checkbox("Enable mesh tally", &mesh.enabled) && mesh.enabled)
  {
    sanitise_mesh_caps(mesh);
    boxes.erase_prefix("##mesh_cap_");
  }

  const bool no_shells = model.scenario().shells.empty();
  ImGui::BeginDisabled(no_shells);
  if(ImGui::SmallButton("Fit to geometry"))
  {
    if(fit_mesh_to_geometry(model.edit()))
      boxes.erase_prefix("##mesh_bound_");
  }
  ImGui::EndDisabled();
  if(no_shells)
  {
    ImGui::SetItemTooltip("Add at least one shell in Geometry first.");
  }
  else
  {
    ImGui::SetItemTooltip(
        "Set mesh bounds symmetrically around the geometry's outer shell "
        "radius and half-height.");
  }

  if(begin_form_table("##heatmap_mesh_setup"))
  {
    form_label("Species");
    enum_combo("##mesh_species", kMeshSpecies, mesh.species);

    form_label("Mode",
               "Response weighted stores one value per voxel. Energy binned "
               "stores per-bin spectra so clicked voxels show energy spectra.");
    enum_combo("##mesh_mode", kMeshModes, mesh.mode);

    form_label("Low corner X (cm)");
    double_box(boxes, "##mesh_bound_lo_x", mesh.lo_cm.x, fonts.mono,
               "Mesh low X");
    form_label("Low corner Y (cm)");
    double_box(boxes, "##mesh_bound_lo_y", mesh.lo_cm.y, fonts.mono,
               "Mesh low Y");
    form_label("Low corner Z (cm)");
    double_box(boxes, "##mesh_bound_lo_z", mesh.lo_cm.z, fonts.mono,
               "Mesh low Z");

    form_label("High corner X (cm)");
    double_box(boxes, "##mesh_bound_hi_x", mesh.hi_cm.x, fonts.mono,
               "Mesh high X");
    form_label("High corner Y (cm)");
    double_box(boxes, "##mesh_bound_hi_y", mesh.hi_cm.y, fonts.mono,
               "Mesh high Y");
    form_label("High corner Z (cm)");
    double_box(boxes, "##mesh_bound_hi_z", mesh.hi_cm.z, fonts.mono,
               "Mesh high Z");

    form_label("Voxels nx");
    size_box(boxes, "##mesh_cap_nx", mesh.nx, fonts.mono, "nx");
    form_label("Voxels ny");
    size_box(boxes, "##mesh_cap_ny", mesh.ny, fonts.mono, "ny");
    form_label("Voxels nz");
    size_box(boxes, "##mesh_cap_nz", mesh.nz, fonts.mono, "nz");

    form_label("Max accumulators",
               "Upper limit on mesh accumulators per tally copy. One copy is "
               "allocated per worker thread plus the master.");
    size_box(boxes, "##mesh_cap_max_acc", mesh.max_accumulators, fonts.mono,
             "Max accumulators");

    form_label("Dose table");
    dose_table_picker("##mesh_dose_table", mesh.dose_table,
                      mesh_expected_species(mesh.species));
    ImGui::EndTable();
  }

  if(mesh.nx >= 1 && mesh.ny >= 1 && mesh.nz >= 1 &&
     std::isfinite(mesh.lo_cm.x) && std::isfinite(mesh.lo_cm.y) &&
     std::isfinite(mesh.lo_cm.z) && std::isfinite(mesh.hi_cm.x) &&
     std::isfinite(mesh.hi_cm.y) && std::isfinite(mesh.hi_cm.z) &&
     mesh.hi_cm.x > mesh.lo_cm.x && mesh.hi_cm.y > mesh.lo_cm.y &&
     mesh.hi_cm.z > mesh.lo_cm.z)
  {
    const double dx =
        (mesh.hi_cm.x - mesh.lo_cm.x) / static_cast<double>(mesh.nx);
    const double dy =
        (mesh.hi_cm.y - mesh.lo_cm.y) / static_cast<double>(mesh.ny);
    const double dz =
        (mesh.hi_cm.z - mesh.lo_cm.z) / static_cast<double>(mesh.nz);
    if(dx > 0.0 && dy > 0.0 && dz > 0.0 && std::isfinite(dx) &&
       std::isfinite(dy) && std::isfinite(dz))
    {
      text_wrapped_disabled("Voxel spacing: %.4g x %.4g x %.4g cm", dx, dy, dz);
    }
  }

  edges_editor(boxes, "mesh", "Mesh energy edges", mesh.edges_MeV, edges_gen,
               fonts.mono);

  const sim::MeshFootprint footprint = sim::mesh_footprint(mesh);
  const sim::RunFootprint run =
      sim::run_footprint(model.scenario(), controller.options());
  if(!mesh.enabled)
  {
    if(footprint.representable)
    {
      text_wrapped_disabled("Mesh off (%zu accumulators when enabled)",
                            footprint.accumulators);
    }
    else
    {
      text_wrapped_disabled("Mesh off");
    }
  }
  else if(!footprint.representable)
  {
    text_wrapped_colored(c.error_red,
                         "Mesh dimensions exceed addressable voxel count.");
  }
  else
  {
    ImGui::TextDisabled("Mesh footprint");
    help_marker("Response-weighted meshes store one accumulator per voxel "
                "regardless of energy edges. Total memory across worker copies "
                "is shown in the Run panel.");
    if(fonts.mono != nullptr)
      ImGui::PushFont(fonts.mono);
    ImGui::TextWrapped(
        "%zu voxels x %zu bin%s = %zu accumulators (%s/copy, %s across %llu "
        "copies)",
        footprint.voxels, footprint.bins, footprint.bins == 1 ? "" : "s",
        footprint.accumulators, format_bytes(run.mesh_bytes_per_copy).c_str(),
        format_bytes(run.mesh_bytes_per_copy * static_cast<double>(run.copies))
            .c_str(),
        static_cast<unsigned long long>(run.copies));
    if(fonts.mono != nullptr)
      ImGui::PopFont();
  }
  ImGui::Spacing();
}

void draw_color_bar(const HeatmapRange &range, const UiFonts &fonts)
{
  const auto table = heatmap_color_table();
  const float height = ImGui::GetTextLineHeight() * 1.2f;
  const float width = ImGui::GetContentRegionAvail().x;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImDrawList *list = ImGui::GetWindowDrawList();
  const float scale = ui_scale();
  if(width > 4.0f * scale && list != nullptr)
  {
    const float step = width / static_cast<float>(table.size());
    for(std::size_t n = 0; n < table.size(); ++n)
    {
      const float x = origin.x + static_cast<float>(n) * step;
      list->AddRectFilled({x, origin.y}, {x + step + 1.0f, origin.y + height},
                          ImGui::ColorConvertFloat4ToU32(swatch(table[n])));
    }
  }
  ImGui::Dummy(ImVec2(width, height));

  const std::vector<HeatmapTick> ticks = heatmap_ticks(range, 3);
  if(ticks.empty())
  {
    text_wrapped_disabled("No range to label");
    return;
  }

  if(fonts.mono != nullptr)
    ImGui::PushFont(fonts.mono);
  const float start_x = ImGui::GetCursorPosX();
  const float spacing = ImGui::GetStyle().ItemSpacing.x;
  if(ticks.size() == 1)
  {
    const float w = ImGui::CalcTextSize(ticks[0].label.c_str()).x;
    ImGui::SetCursorPosX(start_x + std::max(0.0f, (width - w) * 0.5f));
    ImGui::TextDisabled("%s", ticks[0].label.c_str());
  }
  else if(ticks.size() == 2)
  {
    const float left_w = ImGui::CalcTextSize(ticks[0].label.c_str()).x;
    const float right_w = ImGui::CalcTextSize(ticks[1].label.c_str()).x;
    const float right_x = start_x + std::max(0.0f, width - right_w);
    ImGui::TextDisabled("%s", ticks[0].label.c_str());
    if(start_x + left_w + spacing <= right_x)
    {
      ImGui::SameLine();
      ImGui::SetCursorPosX(right_x);
    }
    ImGui::TextDisabled("%s", ticks[1].label.c_str());
  }
  else
  {
    const std::string &left = ticks.front().label;
    const std::string &mid = ticks[ticks.size() / 2].label;
    const std::string &right = ticks.back().label;
    const float left_w = ImGui::CalcTextSize(left.c_str()).x;
    const float mid_w = ImGui::CalcTextSize(mid.c_str()).x;
    const float right_w = ImGui::CalcTextSize(right.c_str()).x;
    const float mid_x = start_x + std::max(0.0f, (width - mid_w) * 0.5f);
    const float right_x = start_x + std::max(0.0f, width - right_w);

    ImGui::TextDisabled("%s", left.c_str());
    if(start_x + left_w + spacing <= mid_x &&
       mid_x + mid_w + spacing <= right_x)
    {
      ImGui::SameLine();
      ImGui::SetCursorPosX(mid_x);
      ImGui::TextDisabled("%s", mid.c_str());
      ImGui::SameLine();
      ImGui::SetCursorPosX(right_x);
      ImGui::TextDisabled("%s", right.c_str());
    }
    else if(start_x + left_w + spacing <= right_x)
    {
      ImGui::SameLine();
      ImGui::SetCursorPosX(right_x);
      ImGui::TextDisabled("%s", right.c_str());
    }
    else
    {
      ImGui::TextDisabled("%s", right.c_str());
    }
  }
  if(fonts.mono != nullptr)
    ImGui::PopFont();
}

void draw_off_ramp_key()
{
  const float line_max_x =
      ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  const float spacing = ImGui::GetStyle().ItemSpacing.x;
  ImGui::TextColored(swatch(heatmap_no_value_color()), "No value");
  ImGui::SetItemTooltip("No history scored in this voxel, or the value is "
                        "not finite.");
  const float second_w = ImGui::CalcTextSize("At or below zero").x;
  if(ImGui::GetItemRectMax().x + spacing + second_w <= line_max_x)
    ImGui::SameLine();
  ImGui::TextColored(swatch(heatmap_under_range_color()), "At or below zero");
  ImGui::SetItemTooltip("Zero measurement cannot be placed on a logarithmic "
                        "colour scale.");
}

void draw_selected(EditModel &model, RunController &controller,
                   const HeatmapView &view, const BoxScope &boxes,
                   const UiFonts &fonts, bool &log_x, bool &log_y)
{
  const HeatmapVoxelView &voxel = view.selected;
  if(!voxel.available)
  {
    text_wrapped_disabled(
        "No voxel selected - click the slice in the Viewport.");
    return;
  }
  if(ImGui::SmallButton("Clear selection"))
    controller.clear_mesh_voxel();

  if(fonts.mono != nullptr)
    ImGui::PushFont(fonts.mono);
  ImGui::TextWrapped("Voxel (i, j, k) = (%zu, %zu, %zu), plane (%zu, %zu)",
                     voxel.i, voxel.j, voxel.k, voxel.row, voxel.col);
  ImGui::TextWrapped("Centre: (%.4g, %.4g, %.4g) cm", voxel.centre_cm.x,
                     voxel.centre_cm.y, voxel.centre_cm.z);
  ImGui::TextWrapped("%s: %s", view.quantity.c_str(),
                     format_value(voxel.value, 6).c_str());
  const std::string err_label = capitalise_label(voxel.error_label);
  ImGui::TextWrapped("%s: %s", err_label.c_str(),
                     format_value(voxel.relative_error, 4).c_str());
  if(fonts.mono != nullptr)
    ImGui::PopFont();

  if(!voxel.shown && voxel.cell_available)
  {
    text_wrapped_disabled("Downsampled view: displayed cell shows nearby "
                          "voxel value %s.",
                          format_value(voxel.cell_value, 6).c_str());
  }
  if(!voxel.within_range && view.range.available)
    text_wrapped_disabled("Value lies outside the displayed colour range.");

  if(!voxel.spectrum_available)
  {
    text_wrapped_disabled("Response weighted - no per-voxel spectrum");
    sim::MeshTallySpec &mesh = model.edit().tallies.mesh;
    if(mesh.mode != tally::MeshMode::EnergyBinned)
    {
      if(ImGui::SmallButton("Switch mesh to Energy binned"))
      {
        mesh.mode = tally::MeshMode::EnergyBinned;
        if(mesh.edges_MeV.size() < 2)
        {
          std::vector<double> seeded =
              generate_energy_edges(0.01, 20.0, 16, true);
          if(!seeded.empty())
          {
            mesh.edges_MeV = std::move(seeded);
            boxes.erase_prefix("##edge_mesh_");
          }
        }
      }
    }
    else
    {
      text_wrapped_disabled(
          "Mesh mode switched to Energy binned - re-run for per-voxel "
          "spectra.");
    }
    return;
  }

  ImGui::SeparatorText("Selected voxel spectrum");
  ImGui::Checkbox("log x##voxel_spec", &log_x);
  ImGui::SameLine();
  ImGui::Checkbox("log y##voxel_spec", &log_y);
  if(begin_spectrum_plot("##voxel_spectrum", view.quantity.c_str(), log_x,
                         log_y, 240.0f * ui_scale()))
  {
    plot_spectrum_series("Selected voxel", voxel.spectrum);
    end_spectrum_plot();
  }
}

} // namespace

bool HeatmapPanel::has_input_errors(const EditModel &model)
{
  const BoxScope boxes(boxes_, model);
  return boxes.any_error();
}

bool HeatmapPanel::draw(EditModel &model, RunController &controller,
                        const UiFonts &fonts, bool *p_open, bool *run_requested)
{
  // HARD INVARIANT: derive `view_` and assert display budget BEFORE `Begin`
  // so a deselected tab still drives the 3D viewport overlay.
  if(controller.request().max_display_voxels != kDisplayVoxelCeiling)
    controller.request_display_budget(kDisplayVoxelCeiling);
  view_ = heatmap_view(controller.state(), controller.invariants(),
                       controller.frame(), controller.request(), display_);

  if(p_open != nullptr && !*p_open)
    return false;

  if(!ImGui::Begin("Heatmap", p_open))
  {
    ImGui::End();
    return false;
  }

  const BoxScope boxes(boxes_, model);
  const ThemeColors &c = theme_colors();
  const LiveRunView live = controller.live_view(model.scenario());
  const bool can_start =
      model.runnable() && controller.refuse_footprint(model.scenario()).empty();

  if(live.stale)
  {
    draw_stale_banner(
        "Heatmap is out of date - scenario has changed since this run.",
        run_requested, "Re-run##heatmap_stale_rerun", can_start);
  }

  const bool no_mesh_view =
      !view_.available || view_.picture == HeatmapPicture::no_mesh;
  draw_mesh_setup(model, controller, boxes, mesh_edges_gen_, fonts, c,
                  no_mesh_view);

  if(controller.working_preview() &&
     draw_working_preview_notice("##heatmap_preview_notice"))
  {
    controller.show_working_preview(false);
  }

  const bool in_flight = live.state == RunState::compiling ||
                         live.state == RunState::running ||
                         live.state == RunState::cancelling;
  if(in_flight &&
     (view_.picture == HeatmapPicture::waiting ||
      view_.picture == HeatmapPicture::unmeasured || !view_.available))
  {
    text_wrapped_colored(c.accent,
                         "Simulation running - awaiting mesh slice updates...");
    if(fonts.mono != nullptr)
      ImGui::PushFont(fonts.mono);
    ImGui::TextWrapped(
        "%llu / %llu simulated \xc2\xb7 %llu / %llu chunks merged \xc2\xb7 %u "
        "worker%s",
        static_cast<unsigned long long>(live.counts.histories_simulated),
        static_cast<unsigned long long>(live.counts.histories_requested),
        static_cast<unsigned long long>(live.counts.chunks_merged),
        static_cast<unsigned long long>(live.counts.chunks_total),
        live.counts.active_workers, live.counts.active_workers == 1 ? "" : "s");
    if(fonts.mono != nullptr)
      ImGui::PopFont();
    ImGui::Spacing();
  }

  if(no_mesh_view)
  {
    sim::MeshTallySpec &mesh = model.edit().tallies.mesh;
    ImGui::SeparatorText("Status");
    if(!mesh.enabled)
    {
      text_wrapped_disabled("Mesh tally is disabled for this scenario.");
      if(ImGui::Button("Enable mesh tally"))
      {
        mesh.enabled = true;
        sanitise_mesh_caps(mesh);
        boxes.erase_prefix("##mesh_cap_");
      }
    }
    else
    {
      ImGui::TextWrapped(
          "%s", capitalise_label(heatmap_picture_name(view_.picture)).c_str());
      if(view_.picture == HeatmapPicture::no_mesh)
      {
        text_wrapped_disabled(
            "The compiled run had no mesh tally. Mesh tally is now enabled - "
            "re-run to compute slices.");
      }
      else
      {
        ImGui::TextWrapped("%s", view_.note.c_str());
      }
      if(!in_flight && run_requested != nullptr)
      {
        ImGui::BeginDisabled(!can_start);
        if(ImGui::SmallButton(view_.picture == HeatmapPicture::no_mesh
                                  ? "Re-run##heatmap_empty_run"
                                  : "Run##heatmap_empty_run"))
        {
          *run_requested = true;
        }
        ImGui::EndDisabled();
        if(!can_start)
          ImGui::SetItemTooltip(
              "Fix validation or memory issues before running.");
      }
    }
    ImGui::End();
    return true;
  }

  ImGui::SeparatorText("Status");
  ImGui::TextWrapped(
      "%s", capitalise_label(heatmap_picture_name(view_.picture)).c_str());
  ImGui::TextWrapped("%s", view_.note.c_str());

  ImGui::SeparatorText("Slice");
  SnapshotRequest request = controller.request();
  const RunInvariants *inv = controller.invariants();
  const std::size_t req_planes =
      inv != nullptr ? plane_extent(request.mesh_axis, inv->mesh_nx,
                                    inv->mesh_ny, inv->mesh_nz)
                           .planes
                     : view_.planes;
  const std::size_t max_index = req_planes > 0 ? req_planes - 1 : 0;
  const float scale = ui_scale();

  if(begin_form_table("##heatmap_slice"))
  {
    form_label("Axis");
    if(enum_combo("##slice_axis", kAxes, request.mesh_axis))
    {
      controller.request_mesh_axis(request.mesh_axis);
      boxes.erase_prefix("##slice_index");
    }

    form_label("Plane");
    const float avail_w = ImGui::GetContentRegionAvail().x;
    const float btn_w = 24.0f * scale;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float slider_w = std::max(32.0f * scale,
                                    avail_w - 2.0f * (btn_w + spacing));

    ImGui::BeginDisabled(req_planes == 0 || request.mesh_index == 0);
    if(ImGui::Button("-##slice_prev", ImVec2(btn_w, 0.0f)))
    {
      const std::size_t prev =
          request.mesh_index > 0
              ? std::min(request.mesh_index - 1, max_index)
              : 0;
      controller.request_mesh_slice(request.mesh_axis, prev);
      boxes.erase_prefix("##slice_index");
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::BeginDisabled(req_planes <= 1);
    std::uint64_t slider_val =
        static_cast<std::uint64_t>(std::min(request.mesh_index, max_index));
    const std::uint64_t slider_min = 0;
    const std::uint64_t slider_max = static_cast<std::uint64_t>(max_index);
    ImGui::SetNextItemWidth(slider_w);
    if(ImGui::SliderScalar("##slice_slider", ImGuiDataType_U64, &slider_val,
                           &slider_min, &slider_max, "%llu"))
    {
      const std::size_t clamped =
          std::min(static_cast<std::size_t>(slider_val), max_index);
      controller.request_mesh_slice(request.mesh_axis, clamped);
      boxes.erase_prefix("##slice_index");
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::BeginDisabled(req_planes == 0 || request.mesh_index >= max_index);
    if(ImGui::Button("+##slice_next", ImVec2(btn_w, 0.0f)))
    {
      const std::size_t next = std::min(request.mesh_index + 1, max_index);
      controller.request_mesh_slice(request.mesh_axis, next);
      boxes.erase_prefix("##slice_index");
    }
    ImGui::EndDisabled();

    form_label("Index");
    const std::string of_label = "of " + std::to_string(req_planes);
    const float of_w = ImGui::CalcTextSize(of_label.c_str()).x + spacing;
    const float box_w =
        std::max(44.0f * scale, ImGui::GetContentRegionAvail().x - of_w);
    ImGui::SetNextItemWidth(box_w);
    if(size_box(boxes, "##slice_index", request.mesh_index, fonts.mono,
                "Slice index"))
    {
      const std::size_t clamped =
          req_planes > 0 ? std::min(request.mesh_index, max_index) : 0;
      controller.request_mesh_slice(request.mesh_axis, clamped);
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", of_label.c_str());

    const MeshPlaneGeometry req_plane =
        inv != nullptr
            ? mesh_plane_geometry(*inv, request.mesh_axis,
                                  std::min(request.mesh_index, max_index))
            : view_.plane;
    if(req_plane.available)
    {
      form_label("Position");
      if(fonts.mono != nullptr)
        ImGui::PushFont(fonts.mono);
      ImGui::TextWrapped("%s = %.4g cm", mesh_axis_name(req_plane.axis),
                         req_plane.normal_centre_cm);
      if(fonts.mono != nullptr)
        ImGui::PopFont();
    }

    form_label("Show slice",
               "Show or hide the mesh slice in the 3D viewport without "
               "rebuilding GPU buffers. Picking is disabled while hidden.");
    ImGui::Checkbox("##show_slice", &display_.visible);

    form_label("Opacity");
    ImGui::SliderFloat("##opacity", &display_.opacity, 0.05f, 1.0f, "%.2f");
    ImGui::EndTable();
  }

  ImGui::SeparatorText("Quantity");
  ImGui::TextWrapped("%s", view_.quantity.c_str());
  ImGui::TextWrapped("%s", view_.description.c_str());
  if(!view_.dose_table.empty())
    ImGui::SetItemTooltip("Folded with %s", view_.dose_table.c_str());

  ImGui::SeparatorText("Plane");
  ImGui::TextWrapped("Showing %s:%zu of %zu plane%s", view_.axis_name,
                     view_.index, view_.planes, view_.planes == 1 ? "" : "s");
  if(view_.pending)
    text_wrapped_disabled("Requested: %s:%zu", view_.requested_axis_name,
                          view_.requested_index);
  if(view_.axis != view_.requested_axis)
    text_wrapped_disabled(
        "Voxel picking pauses until the requested axis arrives.");
  if(view_.sampled)
  {
    ImGui::TextDisabled("Sampling active");
    help_marker(
        "Each displayed cell shows an individual sampled voxel value "
        "without averaging. Auto-range bounds use the displayed voxels.");
    text_wrapped_disabled("Downsampled: %zu x %zu of %zu x %zu voxels",
                          view_.shown_rows, view_.shown_cols, view_.rows,
                          view_.cols);
  }
  else
  {
    text_wrapped_disabled("%zu x %zu voxels (full resolution)", view_.rows,
                          view_.cols);
  }
  if(view_.budget == kNoDisplayCap)
    text_wrapped_disabled("Display cap: unlimited");
  else
    text_wrapped_disabled("Display cap: %zu voxels", view_.budget);

  ImGui::SeparatorText("Colour scale");
  const RunSnapshot *frame = controller.frame();
  const HeatmapRange auto_range =
      (frame != nullptr && frame->mesh.available)
          ? heatmap_auto_range(frame->mesh.value, view_.measured,
                               display_.scale)
          : HeatmapRange{};
  if(begin_form_table("##heatmap_colour"))
  {
    form_label("Scale");
    if(enum_combo("##scale", kScales, display_.scale) &&
       display_.scale == HeatmapScale::log && !display_.auto_range)
    {
      if(!std::isfinite(display_.manual_lo) || !(display_.manual_lo > 0.0) ||
         !std::isfinite(display_.manual_hi) ||
         !(display_.manual_hi > display_.manual_lo))
      {
        seed_manual_range(display_,
                          auto_range.available ? auto_range : view_.range,
                          boxes);
      }
    }

    form_label("Auto range");
    if(ImGui::Checkbox("##auto_range", &display_.auto_range) &&
       !display_.auto_range)
    {
      seed_manual_range(
          display_, view_.range.available ? view_.range : auto_range, boxes);
    }

    ImGui::BeginDisabled(display_.auto_range);
    form_label("Range min");
    double_box(boxes, "##range_lo", display_.manual_lo, fonts.mono,
               "Range min");
    form_label("Range max");
    double_box(boxes, "##range_hi", display_.manual_hi, fonts.mono,
               "Range max");
    ImGui::EndDisabled();
    ImGui::EndTable();
  }
  if(!display_.auto_range && (auto_range.available || view_.range.available))
  {
    if(ImGui::SmallButton("Match auto"))
    {
      seed_manual_range(display_,
                        auto_range.available ? auto_range : view_.range, boxes);
    }
  }
  if(view_.range.available)
  {
    if(fonts.mono != nullptr)
      ImGui::PushFont(fonts.mono);
    ImGui::TextWrapped("%s: %s to %s", heatmap_scale_name(view_.range.scale),
                       format_value({view_.range.lo, true}, 4).c_str(),
                       format_value({view_.range.hi, true}, 4).c_str());
    if(fonts.mono != nullptr)
      ImGui::PopFont();
  }
  if(!view_.range.note.empty())
    text_wrapped_disabled("%s", view_.range.note.c_str());
  draw_color_bar(view_.range, fonts);
  draw_off_ramp_key();

  ImGui::SeparatorText("Selected voxel");
  draw_selected(model, controller, view_, boxes, fonts, spectrum_log_x_,
                spectrum_log_y_);

  ImGui::SeparatorText("Display memory");
  ImGui::TextDisabled("Buffer usage");
  help_marker("Display buffer memory only; simulation tally memory is shown "
              "in Mesh setup above and in the Run panel.");
  const HeatmapDisplayCost cost = heatmap_display_cost(view_);
  ImGui::TextWrapped(
      "%zu cells, %zu vertices (%s staged, %s GPU)", cost.cells, cost.vertices,
      format_bytes(static_cast<double>(cost.staging_bytes)).c_str(),
      format_bytes(static_cast<double>(cost.gpu_bytes)).c_str());

  ImGui::End();
  return true;
}

} // namespace nse::app
