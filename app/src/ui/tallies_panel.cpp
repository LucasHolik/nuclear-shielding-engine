#include "ui/tallies_panel.hpp"

#include "budget.hpp"
#include "run_controller.hpp"
#include "ui/edit_widgets.hpp"

#include "nse/sim/report.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/dose_tables.hpp"
#include "nse/tally/mesh_tally.hpp"

#include <imgui.h>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nse::app
{

namespace
{

constexpr Choice<sim::MeshSpecies> kMeshSpecies[] = {
    {sim::MeshSpecies::any, "any species"},
    {sim::MeshSpecies::photon, "photon"},
    {sim::MeshSpecies::neutron, "neutron"},
    {sim::MeshSpecies::electron, "electron (and positron)"},
};

constexpr Choice<tally::MeshMode> kMeshModes[] = {
    {tally::MeshMode::ResponseWeighted, "response weighted (one per voxel)"},
    {tally::MeshMode::EnergyBinned, "energy binned (one per voxel per bin)"},
};

constexpr Choice<sim::MeshAxis> kAxes[] = {
    {sim::MeshAxis::x, "x"},
    {sim::MeshAxis::y, "y"},
    {sim::MeshAxis::z, "z"},
};

// The dose-table combo, over the engine's own catalogue plus the empty name.
//
// EMPTY IS A REAL CHOICE AND IS LABELLED AS ONE: for a flux tally it means "the
// spectrum is reported but not folded", and for a mode-A mesh it means plain
// track-length flux. Drawing it as a blank row would make the one selection a
// user makes most often look like a widget that failed to load.
void dose_table_combo(const char *label, std::string &field)
{
  const char *const shown =
      field.empty() ? "(none - not folded)" : field.c_str();
  if(!ImGui::BeginCombo(label, shown))
    return;
  if(ImGui::Selectable("(none - not folded)", field.empty()))
    field.clear();
  for(const std::string_view name : tally::dose_table_names())
  {
    const std::string text(name);
    const bool selected = text == field;
    if(ImGui::Selectable(text.c_str(), selected))
      field = text;
    if(selected)
      ImGui::SetItemDefaultFocus();
  }
  ImGui::EndCombo();
}

// The energy grid, as a list of boxes with add and remove.
//
// THE EDITS ARE DEFERRED PAST THE LOOP for the geometry table's reason: erasing
// from the vector being drawn re-indexes every button after it, which is how a
// press on one row comes to act on another. Ascending order and a length of at
// least two are validate()'s rules (R28), reported in the Run panel's list -
// this editor does not silently sort, because a sort would move a number the
// user typed somewhere they did not put it.
void edges_editor(const BoxScope &boxes, const char *id,
                  std::vector<double> &edges)
{
  ImGui::PushID(id);
  std::size_t remove_index = edges.size();
  for(std::size_t i = 0; i < edges.size(); ++i)
  {
    ImGui::PushID(static_cast<int>(i));
    double_box(boxes, (std::string("##edge") + id + std::to_string(i)).c_str(),
               edges[i]);
    ImGui::SameLine();
    if(ImGui::SmallButton("remove"))
      remove_index = i;
    ImGui::PopID();
  }
  if(ImGui::SmallButton("add edge"))
  {
    // Above the last one, so the grid stays ascending without anything being
    // reordered behind the user's back. An empty grid starts at 1 MeV.
    edges.push_back(edges.empty() ? 1.0 : edges.back() * 2.0);
  }
  if(remove_index < edges.size())
  {
    edges.erase(edges.begin() + static_cast<std::ptrdiff_t>(remove_index));
    // The boxes are keyed by row, so dropping one re-points every box after it
    // (see BoxScope::clear).
    boxes.clear();
  }
  ImGui::PopID();
}

void flux_tally(const BoxScope &boxes, const char *name,
                sim::FluxTallySpec &spec)
{
  ImGui::PushID(name);
  ImGui::Checkbox(name, &spec.enabled);
  ImGui::BeginDisabled(!spec.enabled);
  dose_table_combo("dose table", spec.dose_table);
  if(ImGui::TreeNode("energy edges (MeV)"))
  {
    edges_editor(boxes, name, spec.edges_MeV);
    ImGui::TreePop();
  }
  ImGui::EndDisabled();
  ImGui::PopID();
}

} // namespace

bool TalliesPanel::draw(EditModel &model, RunController &controller)
{
  if(!ImGui::Begin("Tallies"))
  {
    ImGui::End();
    return false;
  }

  // THE BOXES THIS PANEL IS DRAWING, TIED TO THE SCENARIO THEY BELONG TO
  // (G5e-D3). Building the scope is what drops a refused entry and its message
  // when a Revert, a New or an Open has replaced every field at once; it is
  // also the only way to reach a box, so this is a rule a panel cannot forget.
  const BoxScope boxes(boxes_, model);

  sim::TallySpec &tallies = model.edit().tallies;

  ImGui::SeparatorText("Per-cell");
  ImGui::Checkbox("energy deposition", &tallies.deposition);
  flux_tally(boxes, "photon flux", tallies.photon);
  flux_tally(boxes, "neutron flux", tallies.neutron);
  flux_tally(boxes, "electron flux", tallies.electron);

  ImGui::SeparatorText("Mesh");
  sim::MeshTallySpec &mesh = tallies.mesh;
  ImGui::Checkbox("mesh tally", &mesh.enabled);
  ImGui::BeginDisabled(!mesh.enabled);
  enum_combo("mesh species", kMeshSpecies, mesh.species);
  enum_combo("mesh mode", kMeshModes, mesh.mode);
  ImGui::TextDisabled("low corner (cm)");
  double_box(boxes, "x##lo", mesh.lo_cm.x);
  double_box(boxes, "y##lo", mesh.lo_cm.y);
  double_box(boxes, "z##lo", mesh.lo_cm.z);
  ImGui::TextDisabled("high corner (cm)");
  double_box(boxes, "x##hi", mesh.hi_cm.x);
  double_box(boxes, "y##hi", mesh.hi_cm.y);
  double_box(boxes, "z##hi", mesh.hi_cm.z);
  size_box(boxes, "nx", mesh.nx);
  size_box(boxes, "ny", mesh.ny);
  size_box(boxes, "nz", mesh.nz);
  size_box(boxes, "max accumulators", mesh.max_accumulators);
  ImGui::SetItemTooltip("A COMPATIBILITY CONSTANT as well as a knob: committed "
                        "scenarios carry the number rather than the word "
                        "'default', so this is what a file says and not what "
                        "this build thinks. The reduction holds one copy of "
                        "the mesh per pool slot as well as the master.");
  dose_table_combo("mesh dose table", mesh.dose_table);
  if(ImGui::TreeNode("mesh energy edges (MeV)"))
  {
    edges_editor(boxes, "mesh", mesh.edges_MeV);
    ImGui::TreePop();
  }

  // WHAT THIS MESH COSTS, from `sim::mesh_footprint` and `sim::run_footprint` -
  // the same two functions R27 refuses on and the budget is computed from, so
  // the number here and the number in the refusal are one arithmetic (G5d-D5).
  // THE BYTES ARE NOT MULTIPLIED HERE: a panel may format and call, and may not
  // derive (G5-D2), so the per-copy figure comes off the footprint rather than
  // out of an accumulator count times a constant.
  const sim::MeshFootprint footprint = sim::mesh_footprint(mesh);
  // OFF IS OFF, and the figure says so rather than reading zero: a disabled
  // mesh still HAS a spec (the canonical form writes every key), so the
  // accumulator count is meaningful and the run's byte figure is 0 - two
  // numbers that would contradict each other on one line.
  const sim::RunFootprint run =
      sim::run_footprint(model.scenario(), controller.options());
  if(!mesh.enabled)
  {
    ImGui::TextDisabled("mesh off - %zu accumulators when switched on",
                        footprint.accumulators);
  }
  else if(!footprint.representable)
  {
    ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.45f, 1.0f),
                       "more voxels than this machine can index");
  }
  else
  {
    ImGui::Text("%zu voxels x %zu bin%s = %zu accumulators, %s per copy",
                footprint.voxels, footprint.bins,
                footprint.bins == 1 ? "" : "s", footprint.accumulators,
                format_bytes(run.mesh_bytes_per_copy).c_str());
    ImGui::SetItemTooltip("A response weighting is not a dimension: a "
                          "response-weighted mesh holds ONE accumulator per "
                          "voxel however many energy edges it carries. The "
                          "WHOLE-RUN figure - this times the pool copies, plus "
                          "the recorder - is on the Run panel, beside the "
                          "thread count that multiplies it.");
  }
  ImGui::EndDisabled();

  ImGui::SeparatorText("Mesh slice");
  // THE PLANE THE PICTURE IS OF, AND THE PLANE THE EXPORT WRITES (G5d-D8). The
  // default is the CLI's middle plane, resolved by the controller at start()
  // where the plane count is first known; a choice here is never overridden by
  // a later recompile.
  SnapshotRequest request = controller.request();
  // TWO CONTROLS AND TWO CALLS, because they are two different statements: an
  // AXIS turns the mesh a different way up and a PLANE is a choice that stops
  // the default being resolved (G5d-D8). Both went through
  // `request_mesh_slice` until the second review pass, so picking x recorded a
  // plane the user had not picked and the run drew index 0 instead of the
  // middle one.
  if(enum_combo("slice axis", kAxes, request.mesh_axis))
    controller.request_mesh_axis(request.mesh_axis);
  if(size_box(boxes, "slice index", request.mesh_index))
    controller.request_mesh_slice(request.mesh_axis, request.mesh_index);
  if(const RunSnapshot *frame = controller.frame();
     frame != nullptr && frame->mesh.available)
  {
    ImGui::Text("showing %s:%zu of %zu planes",
                choice_name(kAxes, frame->mesh.axis), frame->mesh.index,
                frame->mesh.planes);
    // THE LINE THAT USED TO STAND HERE IS GONE WITH THE BEHAVIOUR IT DESCRIBED
    // (Phase 9 C-D6). It said that a slice moved after a run had ended changed
    // the label and the export and not the picture, which was true while
    // nothing refreshed a finished run; since G6c the controller re-fills the
    // frame from the master tallies once the worker is joined, so the picture
    // follows the box on the next frame. A control that is one frame behind is
    // not a control that does nothing, and a warning about the latter would now
    // be the misleading half.
    if(frame->mesh.sampled)
    {
      // AND A PICTURE THAT IS A PART OF THE PLANE SAYS SO, on the recorder's
      // own rule (G4-D7): a sampled picture can miss a narrow feature between
      // two sampled rows, and its extrema are the shown voxels' rather than the
      // plane's.
      ImGui::TextDisabled("sampled: %zu x %zu of %zu x %zu voxels",
                          frame->mesh.shown_rows, frame->mesh.shown_cols,
                          frame->mesh.rows, frame->mesh.cols);
    }
  }
  else
  {
    ImGui::TextDisabled("no mesh slice yet - press Run");
  }

  ImGui::SeparatorText("Track recorder");
  sim::TrackSpec &tracks = model.edit().tracks;
  ImGui::Checkbox("record tracks", &tracks.enabled);
  ImGui::BeginDisabled(!tracks.enabled);
  // ONE BOX PER FIELD'S OWN TYPE, and the two vertex caps are `std::size_t`
  // where `max_histories` is a `std::uint64_t` (track_recorder.hpp): a history
  // index is a count the format carries, and a vertex cap is a length something
  // is reserved to. The two spellings are the SAME TYPE on Linux and on Windows
  // and are NOT on macOS, where `size_t` is `unsigned long` and `uint64_t` is
  // `unsigned long long` - so a `size_t` field handed to `u64_box` is a
  // compile error on the one platform this stage has never been built on.
  u64_box(boxes, "max histories", tracks.caps.max_histories);
  size_box(boxes, "max vertices per track", tracks.caps.max_vertices_per_track);
  size_box(boxes, "max vertices", tracks.caps.max_vertices);
  ImGui::SetItemTooltip("Both of the recorder's arrays are reserved from this, "
                        "and the reduction holds one recorder per pool slot as "
                        "well as the master - so this box is the one that can "
                        "reserve tens of gigabytes. The Run panel refuses "
                        "above the memory ceiling rather than warning.");
  ImGui::EndDisabled();

  ImGui::End();
  return true;
}

} // namespace nse::app
