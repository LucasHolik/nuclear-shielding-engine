#pragma once

#include <string_view>

// The dock layout's version rule (Phase 9 G6f-D8, closing O7).
//
// WHAT WENT WRONG WITHOUT IT. `ui.cpp` builds its default dock layout only when
// the dock root is EMPTY, which is true on a first run and false ever after -
// so every panel added since a user's `imgui.ini` was written has been
// invisible to that user. G5e's Files panel inherited the problem, G6d's Tracks
// panel inherited it again and said so in as many words, and the twelfth panel
// would have been the third. The fix is a VERSION written into the ini beside
// the layout: when the panel set moves, the stored version is behind this
// build's and the default layout is rebuilt once.
//
// G5-D2's SPLIT, APPLIED TO A LAYOUT: the panel plumbs and the core decides.
// Reading and writing the number is ImGui's settings seam and lives in ui.cpp;
// the RULE - which of the four inputs means "rebuild" - is a pure function with
// a headless case, because it is the half that can be wrong.
//
// A REBUILD COSTS THE USER THEIR ARRANGEMENT, and that is the accepted cost
// rather than an oversight: a panel that cannot be reached at all is worse than
// a column that has to be dragged back. docs/edge_cases.txt carries it.

namespace nse::app
{

// BUMPED WHENEVER THE PANEL SET CHANGES, and that is the whole contract - which
// is what makes the panel after this one somebody's easy case rather than this
// problem for the fourth time.
//
//   1  the eleven panels of G5e + G6d (Viewport, Stats, Run, Results,
//      Attenuation, Geometry, Source, Physics & VR, Tallies, Files, Tracks).
//      Never actually written to an ini - it is the version every layout
//      predating G6f is treated as, which `layout_decision` spells 0.
//   2  G6f adds Heatmap.
//   3  GUI Overhaul Part 5: three-zone workstation layout (9 docked panels:
//      Viewport, Results, Run, Geometry, Source, Physics & VR, Tallies,
//      Heatmap, Tracks; Files retired; Stats and Attenuation moved to tool
//      windows).
inline constexpr int kLayoutVersion = 3;

enum class LayoutPreset
{
  standard,
  split_analysis,
  focus_3d
};

// Human-readable name for `preset`, used in the View -> Layout Preset menu.
const char *layout_preset_name(LayoutPreset preset) noexcept;

// Stable persistence key for `preset` (`"standard"`, `"split_analysis"`,
// `"focus_3d"`) and its parser (falls back to `LayoutPreset::standard`).
const char *layout_preset_key(LayoutPreset preset) noexcept;
LayoutPreset parse_layout_preset(std::string_view text) noexcept;

struct LayoutDecision
{
  bool rebuild = false;
  // Why, in the user's terms. Always set, including when the answer is no, so a
  // reader of this value never has to infer the reason from the flag.
  const char *reason = "";
};

// Should the default dock layout be rebuilt this frame?
//
//   `dock_root_empty`  ImGui has no docked layout at all - a first run, or an
//                      ini that carries none.
//   `stored_version`   the version read out of the ini, or 0 for an ini that
//                      carries none (every layout written before G6f).
//   `forced`           the Reset layout menu item was pressed.
//
// A STORED VERSION FROM THE FUTURE IS LEFT ALONE. An ini written by a later
// build describes a panel set this one does not have, and rebuilding it here
// would throw away that build's arrangement every time the two were used in
// turn - a loop neither of them could win.
LayoutDecision layout_decision(bool dock_root_empty, int stored_version,
                               bool forced);

// WHAT TO WRITE BACK INTO THE INI, given what was read out of it. Never BEHIND
// what the file already carried, and that is the half `layout_decision`'s
// "a stored version from the future is left alone" needs to actually hold (the
// G6f review). ImGui rewrites the whole ini whenever settings are dirty and
// again on shutdown, so a handler that always wrote THIS build's number would
// leave the later build's layout in place and its VERSION behind - and the
// later build would then meet a stored version behind its own, rebuild, and
// throw the user's arrangement away every time the two were used in turn. That
// is exactly the loop the decision above refuses to enter, re-entered through
// the plumbing.
//
// A REBUILD IS WHERE THE NUMBER LEGITIMATELY GOES DOWN, and it does not go
// through here: ui.cpp sets the stored version to this build's when it
// rebuilds, because the layout in the file is then this build's.
int layout_version_to_store(int stored_version);

} // namespace nse::app
