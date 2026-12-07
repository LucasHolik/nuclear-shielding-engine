#pragma once

// SourcePanel: what the run emits (Phase 9 G5d A11, D12).
//
// IT MAPS ONTO EXISTING ENGINE CLASSES ONLY (D12): PointIsotropic / PencilBeam
// x species x (mono | Watt). No new source kind arrives in this stage - the
// enum has room and compile() is the one branch point - so this panel is a
// combo per enum and a box per number, and everything it can produce is
// something the engine already builds.
//
// THE FIELDS THAT ARE CONSUMED CONDITIONALLY ARE SHOWN CONDITIONALLY, which is
// the one judgement in the file: a direction only a pencil beam reads, and
// three Watt parameters only a Watt spectrum reads. They are still WRITTEN to
// the file either way (the canonical form emits every key), so hiding them
// hides a control rather than a value - and showing a direction box that
// changes nothing is the "a switch that quietly does nothing" shape the
// validator itself refuses one seam over.

#include "edit_model.hpp"

namespace nse::app
{

class SourcePanel
{
public:
  // Returns whether the BODY ran (G5-D8's coverage counter).
  bool draw(EditModel &model, bool *p_open = nullptr);

private:
  NumberBoxes boxes_;
};

} // namespace nse::app
