#pragma once

// EditModel (Phase 9 G5d-D1 - G5d-D4): THE scenario the app is editing, the
// live validation over it, and the reader every numeric box goes through.
//
// ONE WORKING SCENARIO, AND THIS IS IT (G5d-D1). Until G5d the app carried
// three copies of one value - the cask's verbatim load, the controller's copy
// taken at construction, and the cylinder list main() built once before the
// loop - and none of them could be edited, which is what kept that arrangement
// honest. The moment a panel can type into one, three copies are three answers
// to "what is this app about to run". So: the model owns the scenario, the
// cask keeps only what it DERIVES from one (cells, colours, labels - re-derived
// when it changes), and `RunController::start()` takes the model's scenario BY
// VALUE. That is not a new mechanism; it is the one start() already used for
// `histories` and `seed`, applied to the whole value.
//
// WHICH MAKES THE PENDING SCENARIO A CONSEQUENCE RATHER THAN A SECOND BUFFER.
// D11 asks that an edit made during a run stage into a PENDING scenario, so a
// run's results belong to exactly one scenario. Here the model IS the pending
// scenario while a run is in flight, and what makes it pending is that nothing
// has copied it yet: an edit lands here and reaches no compiled RunSetup,
// whatever the run is doing. G5-D5's dangerous case - a setup replaced under a
// live worker - is therefore not a rule anybody has to keep, it is a state that
// cannot be reached from here.
//
// THE DIRTY FLAG IS AGAINST THE LAST SAVED VALUE, not against the running one
// (G5d-D1), because `Scenario` has `operator==` and the file model needs the
// answer. This file ships the comparison; `file_model.hpp` ships the thing
// that clears it - a save, an open and a New all mark the value saved.
//
// VALIDATION IS LIVE, TOTAL AND SPLIT IN TWO (G5d-D4). `sim::validate()` runs
// every frame - no caching, because a cached validation is a rule about when
// to invalidate, which is a second thing to get wrong - and its messages land
// in one of TWO lists:
//   * PROBLEMS: rules about the SCENARIO ("shell 3's outer radius does not
//     exceed shell 2's"), which the user can fix by typing. Run and Apply are
//     greyed on this list alone;
//   * UNAVAILABLE: rules about this INSTALLATION ("this scenario needs
//     neutron.bin, which did not load"), which they cannot. In the app-smoke
//     job's second arm every scenario carries these, and a list that presented
//     "neutron.bin did not load" beside "shell 3 has no volume" would show a
//     machine problem and a typing mistake as the same kind of thing. A run is
//     still refused - by compile(), through the controller's message, which is
//     where G5-D4 puts every engine failure (G5-O5's other direction).
// IT IS THE ENGINE'S SPLIT AND NOT A NEW ONE: `validate()`'s own header says
// `data` is consulted "only for availability questions ... never for physics",
// and `is_availability_message` below reads that distinction out of the
// messages rather than restating the seven rules that produce them.

#include "nse/data/data_set.hpp"
#include "nse/sim/scenario.hpp"
#include "nse/transport/particle.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nse::app
{

// --- the numeric reader every box goes through (G5d-D3) --------------------
//
// WHY A READER AND NOT A WIDGET SETTING. `ImGui::InputScalar` cannot be made to
// refuse: it parses a U64 box with `sscanf("%llu")`, which is `strtoull`'s
// reading of a leading minus, so a typed "-1" arrives as
// 18446744073709551615 - the wrap `refuse_parameters` turns down one file away
// and the one `--autorun`'s own reader refuses in as many words ("never guess,
// hard-error instead"). Its sibling defect is the threads box, which CLAMPED a
// negative to 0 and 0 means "every core": a value silently substituted, which
// is the same defect wearing the opposite sign.
//
// So every numeric box in this app is a TEXT box over these functions. A
// refused keystroke leaves the model alone, keeps the characters the user
// typed, and carries the reader's message; nothing is ever clamped and nothing
// is ever substituted.
//
// THE MESSAGE NAMES NO FIELD, deliberately: a panel prefixes it with the label
// it drew, so one reader serves the source's eleven boxes, the mesh's ten and
// three per shell without knowing what any of them is called.

struct NumberRead
{
  bool ok = false;
  // Why the text does not read, in the user's terms. Empty when it does.
  std::string message;
};

// A count. Refuses: empty, a leading sign, trailing rubbish, and a value past
// the top of the type - never wrapped, never clamped.
NumberRead read_u64(std::string_view text, std::uint64_t &out);
// The same reader, held to a narrower type. `read_unsigned` is the threads
// box's and refuses what it cannot hold rather than taking the low bits.
NumberRead read_unsigned(std::string_view text, unsigned &out);
NumberRead read_size(std::string_view text, std::size_t &out);

// A measurement. A LEADING MINUS IS LEGITIMATE HERE and that is the whole
// difference from the three above: a box corner at -50 cm and a source at
// z = -3 are ordinary values, where a count of -1 is not. Refuses: empty,
// trailing rubbish, a magnitude no double can hold, and the non-finite
// spellings ("inf", "nan"), which no scenario file can carry (R25, R17) and
// which a box is the only way to type.
//
// LOCALE-PROOF, on the scenario writer's own argument: the text is read
// through a classic-locale stream rather than `strtod`, because a GUI process
// may be running under a comma-decimal global locale and this is a number the
// user typed beside one the app printed.
NumberRead read_double(std::string_view text, double &out);

// The text a box starts from - the model's value, rendered so that reading it
// back gives the same bits. Written here rather than shared with
// `scenario_io.cpp`'s formatter, which is file-private, and on the CLI's own
// precedent for its `mebibytes`: this is a DISPLAY spelling, and the property
// it has to keep is the round trip below, which a case asserts.
std::string number_text(std::uint64_t value);
std::string number_text(double value);

// One numeric box's state: the characters the user has typed and the reader's
// refusal, if they do not read.
//
// IT IS CORE STATE AND NOT PANEL STATE, because the rule "a refused keystroke
// leaves the field alone and says so" is a rule about the MODEL, and a panel
// that held the buffer would be the place that rule could be forgotten.
struct NumberBox
{
  // Long enough for any number this app edits (a 17-digit double plus its
  // exponent, or a 20-digit u64) and short enough to live in the map by value.
  std::array<char, 64> text{};
  std::string message;
  // Was this box the focused widget when it was last drawn? The seeding rule
  // needs the answer and ImGui's own is in its INTERNAL header, which app/src
  // is welcome to but this file is not going near for one bool - so the widget
  // records what it saw and the rule reads it. One frame behind, which is the
  // right side to be on: the frame a user clicks INTO a box is a frame the box
  // should still be showing the model's value.
  bool focused = false;

  // Replace the text, truncating at the buffer. Nothing this app FORMATS
  // reaches it - but a name or a label read from a file can, which is why the
  // text widget checks the length itself and shows an over-long value rather
  // than drawing a box that would write the truncation back.
  void set(std::string_view value);
  // The characters up to the terminator - what the reader is handed.
  std::string_view view() const;
};

// Dynamic string-edit buffer for arbitrary-length scenario names and labels.
struct StringBox
{
  std::string text;
  bool focused = false;
};

// The boxes one panel is showing, keyed by the label it drew them with. A box
// appears on first use, so a panel adds a field by drawing it.
//
// A BOX IS REACHED THROUGH A `BoxScope` AND NOT DIRECTLY (G5e-D3, below): the
// scope is what carries the model generation these boxes belong to, and a
// lookup that could be made without one is a lookup that could outlive the
// scenario its text was typed against.
class NumberBoxes
{
private:
  // NOTHING PUBLIC, and that is the enforcement rather than a style: a panel
  // holds one of these as a member and reaches it ONLY through a `BoxScope`,
  // which is what carries the model generation these boxes belong to.
  friend class BoxScope;

  NumberBox &box(std::string_view key);
  StringBox &string_box(std::string_view key);

  // Forget every box. Called when a LIST the boxes are keyed by index into has
  // changed shape - a shell removed, an energy edge dropped - because after
  // that the box named "##r_out2" belongs to a different shell than it did.
  // A box whose text READS re-seeds itself from the model on the next frame
  // anyway; what this is for is the one that does not, whose refused text and
  // message would otherwise appear against its successor.
  //
  // IT IS STILL HERE AFTER G5e-D3, and the reason is the seam rather than
  // tidiness: `remove_shell` and `swap_shell_contents` are free functions over
  // a `sim::Scenario` (they have to be - a panel may not derive, and a
  // Scenario has no member functions by G1-D4's containment rule), so they
  // cannot bump a counter on a model they never see. This answers the narrower
  // question - the list changed shape - and the generation answers the wider
  // one.
  void clear()
  {
    boxes_.clear();
    strings_.clear();
  }
  bool any_error() const;
  void erase_prefix(std::string_view prefix);

  // Drop every box if `generation` is not the one they were last used at.
  // Called by `BoxScope`'s constructor and by nothing else.
  void sync(std::uint64_t generation);

  std::map<std::string, NumberBox, std::less<>> boxes_;
  std::map<std::string, StringBox, std::less<>> strings_;
  // The generation these boxes were last drawn at. 0 is "never drawn", which
  // is also `EditModel`'s first generation - a panel's boxes are empty then, so
  // the two agreeing costs nothing.
  std::uint64_t generation_ = 0;
};

// --- the edits that have a RULE in them (G5-D2) ----------------------------
//
// A panel may format, lay out and call, and it may not derive. "Add a shell",
// "move this layer inward" and "switch on the recommended electron set" are
// each a rule about a scenario rather than a widget, so they are functions
// here with cases in `tests/app/` and the panels are the buttons.

// A new outermost shell, at a radius and half height that CLEAR the shell
// inside it - so adding one yields a scenario that validates (R3 wants both
// dimensions strictly increasing outward), rather than one that must be typed
// into before the Run button comes back. Its material is the outermost shell's,
// because a new layer of the same stuff is the edit a user then changes; the
// first shell of an empty scenario gets the first preset in the catalogue.
void add_shell(sim::Scenario &scenario);

// Remove shell `index`. Out of range is a no-op, not a crash: a panel's
// buttons and the model can be a frame apart.
void remove_shell(sim::Scenario &scenario, std::size_t index);

// Radial and axial thickness of shell `index` in cm. Returns 0.0 when `index`
// is out of range; for shell 0 returns its own dimension, and for i > 0 returns
// the difference from shell i - 1.
double shell_radial_thickness_cm(const sim::Scenario &scenario,
                                 std::size_t index);
double shell_axial_thickness_cm(const sim::Scenario &scenario,
                                std::size_t index);

// Insert a new shell immediately after `index` at the midpoint dimensions to
// the next shell, copying `index`'s material and importance. Falls back to
// `add_shell()` when empty or at the outermost shell.
void insert_shell_after(sim::Scenario &scenario, std::size_t index);

// Swap what shells `a` and `b` are MADE OF - their label and their material -
// and leave the radii and the importance where they are.
//
// WHY NOT THE WHOLE ShellSpec, which is what "swap two entries" would mean: the
// radii are the NESTING. Carrying them along would produce a stack that no
// longer increases outward, which R3 refuses and which is not what anyone means
// by moving a layer inward - they mean the lead should be inside the concrete,
// not that the geometry should turn inside out. Written down here because the
// alternative reading is the one that "silently measured the wrong material" if
// the swap were half done.
//
// AND THE IMPORTANCE IS THE NESTING TOO, which is the half this used to carry
// along (found in the second review pass). `importance` is the cell's
// GEOMETRY-SPLITTING importance (docs/scenario_format.md 3.2): a schedule over
// DEPTH, one rung per layer, which is why the committed cask reads 1, 1, 2, 4,
// 8, 16 outward. Moving what a layer is made of and taking its rung with it
// leaves a ladder that steps DOWN somewhere on the way out - photons rouletted
// at the interface where the shield begins - and unlike an inverted radius, no
// rule refuses it: R4 asks only that an importance be finite and positive. So
// the run stays correct and quietly gets much noisier, which is the one failure
// a user cannot see. The material moves; the rung it stood on does not.
void swap_shell_contents(sim::Scenario &scenario, std::size_t a, std::size_t b);

// D13's recommended production electron set, as a ONE-CLICK NAMED PRESET:
// w_cut = k_cut = 0.01 MeV, Goudsmit-Saunderson multiple scattering with the
// mixed/class-II split at mu_cut = 0.9, exact boundaries, straggling and
// in-flight annihilation.
//
// A PRESET AND NOT A DEFAULT, which is the Phase 7 close-out's own answer to
// "should the recommended set flip on by default": the ENGINE defaults stay as
// they are, so every committed regression keeps its meaning, and this is the
// discoverable button. It touches the electron switches and NOTHING else - not
// the coupling, not the cutoffs - because those are separate decisions a user
// makes for their own reasons.
void apply_recommended_electron_switches(sim::Scenario &scenario);

// Would applying that preset change anything? The button says so, so a user can
// tell whether they are looking at it. It asks about the fields the preset
// WRITES and no others: `f_max` and `s_max` are step-size controls the preset
// deliberately leaves alone, and the panel puts a box on each - so a user who
// tuned one has not stopped having the recommended set.
bool has_recommended_electron_switches(const sim::Scenario &scenario);

// Set `scenario.tallies.mesh` bounds symmetrically around the geometry's
// maximum shell radius and half height. Returns false without modifying the
// mesh if `shells` is empty or any dimension is non-finite or non-positive.
bool fit_mesh_to_geometry(sim::Scenario &scenario);

// Generate `bins + 1` strictly ascending energy bin edges in MeV with exact
// endpoints. Returns an empty vector on non-finite bounds, `low_MeV <= 0.0`,
// `high_MeV <= low_MeV`, `bins == 0`, `bins > 4096`, or collapsed doubles.
std::vector<double> generate_energy_edges(double low_MeV, double high_MeV,
                                          std::size_t bins, bool log_spaced);

// Energy coverage `[e_min, e_max]` in MeV for a named dose table, or
// `std::nullopt` if unknown.
std::optional<std::pair<double, double>>
dose_table_energy_range(std::string_view table_name);

// Whether `table_name` applies to `species` (an empty name means no folding
// and matches any species).
bool dose_table_matches_species(std::string_view table_name,
                                transport::ParticleType species);

// --- the split validate() already makes ------------------------------------

// Is this message about what this INSTALLATION has, rather than about what the
// scenario says? The seven rules that consult the DataSet all report a library
// that "did not load" (validate()'s availability half, scenario_validate.cpp
// R9/R11/R13/R14), and this is that marker read out.
//
// ON A COMPLETE DataSet THE QUESTION DOES NOT ARISE, and `EditModel` uses that
// rather than this: a DataSet with every library open produces no availability
// message at all, so the split is exact by construction wherever the data is
// present, which is every ordinary install and every job but the smoke run's
// second arm.
bool is_availability_message(std::string_view message);

// Authoring panel a validation message belongs to, so Geometry, Source,
// Physics & VR, and Tallies can show inline problems next to the fields that
// caused them.
enum class ScenarioSection
{
  geometry,
  source,
  physics,
  tallies,
  general
};

ScenarioSection problem_section(std::string_view message);

// --- the model -------------------------------------------------------------

class EditModel
{
public:
  // `data` is SHARED with the RunController, from `PresetMaterials`, which is
  // where that invariant already lives. It may be a DataSet that failed to
  // load - that is the app's non-fatal contract (G1-D2), and it surfaces here
  // as the `unavailable()` list rather than as a constructor that throws.
  EditModel(std::shared_ptr<const data::DataSet> data, sim::Scenario scenario);

  // What the app is about to run, and what a panel draws.
  const sim::Scenario &scenario() const { return scenario_; }

  // What a widget writes through. NO BOOKKEEPING, AND THAT IS DELIBERATE:
  // `dirty()` is a comparison against the saved value and the derived cells are
  // compared too, so there is no "changed" flag for a caller to forget to set
  // and none to be set spuriously by a panel that hands this out every frame.
  sim::Scenario &edit() { return scenario_; }

  // Replace the DataSet handle (for example when startup AsyncDataLoader
  // finishes), recomputing data_complete_ and re-running live validation.
  void set_data(std::shared_ptr<const data::DataSet> data);

  // Re-run validate() over the current scenario. Called once per frame, at
  // frame start, before anything draws (G5d-D4).
  void refresh();

  // What the user can fix by typing. Run and Apply are greyed on this.
  const std::vector<std::string> &problems() const { return problems_; }
  // Problems filtered to one authoring panel via problem_section().
  std::vector<std::string> section_problems(ScenarioSection section) const;
  // Sub-panel problem filters under ScenarioSection::tallies.
  std::vector<std::string> mesh_problems() const;
  std::vector<std::string> tracks_problems() const;
  std::vector<std::string> cell_tally_problems() const;
  // What this installation cannot serve. Reported as what it is; a run is
  // refused by compile() rather than here.
  const std::vector<std::string> &unavailable() const { return unavailable_; }
  // Would a run be allowed to start, as far as the SCENARIO is concerned?
  bool runnable() const { return problems_.empty(); }

  // --- the file model's half (A12 clears it, A9 computes it) ---------------

  // Against the LAST SAVED VALUE, not against the running one.
  bool dirty() const { return !(scenario_ == saved_); }
  const sim::Scenario &saved() const { return saved_; }
  // The scenario was written out (or opened): this value is now the file's.
  void mark_saved();
  // Back to the last saved value, messages included.
  void revert();
  // A different scenario entirely - New and Open. It arrives SAVED, because it
  // is what the file says (and, for New, because a scenario nobody has edited
  // has nothing to lose - G5e-D9).
  void replace(sim::Scenario scenario);

  // WHICH SCENARIO THE FIELDS ON SCREEN BELONG TO (G5e-D3). Bumped by
  // `replace()` and `revert()` - the two calls that change EVERY field at once
  // - and by nothing else, because every other edit goes through one field and
  // the box over it is the one that made it.
  //
  // WHAT IT IS FOR. A numeric box that is refusing keeps the characters the
  // user typed and its message indefinitely: that is the whole of "a refused
  // keystroke leaves the field alone", and it is right while the box is drawn
  // over the field it was typed against. Open, New and Revert change every
  // field at once, across five panels that each hold a private `NumberBoxes`,
  // and there is no call that reaches all of them - so a "12abc" typed against
  // one file would sit there, with its message, against the next one. The
  // model is what remembers, and `BoxScope` below is how the answer reaches a
  // panel that never asked.
  std::uint64_t generation() const { return generation_; }

private:
  std::shared_ptr<const data::DataSet> data_;
  sim::Scenario scenario_;
  sim::Scenario saved_;
  std::vector<std::string> problems_;
  std::vector<std::string> unavailable_;
  // Every library open? Then no message validate() produces is an availability
  // one, and the split needs no marker at all.
  bool data_complete_ = false;
  std::uint64_t generation_ = 0;
};

// --- one frame's view of one panel's boxes (G5e-D3) ------------------------
//
// A REPLACED SCENARIO FORGETS EVERY BOX, AND NO PANEL HAS TO SAY SO. A panel
// builds one of these at the top of its `draw()` and hands it to every widget
// it draws; building it is what checks the model's generation against the one
// those boxes were last used at, and drops them when it has moved.
//
// IT IS THE ONLY WAY TO A BOX, deliberately: `NumberBoxes::box` is private and
// this is its one friend, so a panel that draws a box gets the rule whether or
// not its author knew about it - and a panel that tried to skip it would not
// compile rather than quietly showing the previous file's refusals. That is the
// difference between this and five `clear()` calls in five panels.
//
// IT IS BUILT FROM THE MODEL rather than from a number, so there is no
// generation for a caller to invent.
class BoxScope
{
public:
  BoxScope(NumberBoxes &boxes, const EditModel &model);

  BoxScope(const BoxScope &) = delete;
  BoxScope &operator=(const BoxScope &) = delete;

  // The box `key` names, created empty on first use - so a panel adds a field
  // by drawing it.
  NumberBox &box(std::string_view key) const { return boxes_.box(key); }
  StringBox &string_box(std::string_view key) const
  {
    return boxes_.string_box(key);
  }

  // The NARROWER clear: a LIST the boxes are keyed by index into has changed
  // shape, so "##r_out2" is a different shell's box than it was. The generation
  // answers the wider question (every field replaced at once); this one stays
  // because `remove_shell` and the edge editor change a list without replacing
  // the scenario.
  void clear() const { boxes_.clear(); }
  bool any_error() const { return boxes_.any_error(); }
  void erase_prefix(std::string_view prefix) const
  {
    boxes_.erase_prefix(prefix);
  }

private:
  NumberBoxes &boxes_;
};

} // namespace nse::app
