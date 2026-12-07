#pragma once

// FileModel (Phase 9 G5e-D1, G5e-D2, G5e-D6 - G5e-D9): new, open, save, save
// as, and the recent list. The app's ONE loader and its ONE writer.
//
// ONE LOADER (G5e-D2). `FileModel::open` is the only call to
// `sim::read_scenario_file` anywhere in the app, and the startup load goes
// through it too - so the file the app opens with and a file a user opens an
// hour later arrive down the same path, with the same error surface. It
// replaced `make_storage_cask`, which was that call plus a catch plus the
// derived cells; the cells are re-derived every frame from the MODEL since
// G5d-D9, so what was left of that function was the load.
//
// THE SAVE IS VERIFIED, AND THAT IS WHAT MAKES THE ROUND TRIP A PROPERTY OF
// EVERY SAVE RATHER THAN OF ONE CASE (G5e-D1). `save_scenario` writes the
// canonical bytes to a STRING, reads that string back, and compares the result
// to what it was handed with `Scenario::operator==` - the file's own equality
// (G1-D4), which is field-exact and, on doubles, bit-exact. Only then is the
// file opened. The engine states the round trip with a qualifier attached -
// `read(write(s)) == s` "for every `s` that validate() accepts" - and this
// stage is the first thing in the project that can produce an `s` outside that
// set: a text box takes any characters, and the reader TRIMS, so a name typed
// with an edge space comes back as a different scenario, quietly. That one is
// checked on the value actually being saved rather than assumed from a case
// about a different one.
//
// WHY NOT GATE SAVE ON validate(), which is what Run does. It refuses the
// wrong thing: a shell stack half way through being edited does not validate
// and round-trips perfectly, and a Save greyed exactly when a user most wants
// to keep their work - with a dirty-close guard on the other side of it - is a
// trap. And it would be a THIRD reading of the validate() message list, after
// `problems()` and `is_availability_message()`.
//
// THE BYTES ARE THE CANONICAL WRITER'S AND THERE IS NO SECOND ONE. This file
// formats no key, no section and no newline: `sim::write_scenario` is what
// `nse_cli print` emits verbatim, so "what the app saves is what the CLI
// prints, byte for byte" is structural rather than careful - the same shape
// `results_export` has one file over, where the CSV set and its dispatch are
// the engine's.
//
// EVERY FAILURE IS `ok == false` AND A MESSAGE IN THE USER'S TERMS, because an
// engine call from inside the frame loop may not throw (G5-D4). Nothing here
// escapes; `CsvExport`'s shape one file over.
//
// AND IT IS A CORE FILE, so every rule above has a case with no window
// anywhere near it.

#include "nse/sim/scenario.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace nse::app
{

class EditModel;
class RunController;

// How many paths the recent list keeps. Oldest off the end.
inline constexpr std::size_t kRecentPathCap = 8;

// The environment variable that names the recent file, on the data
// directory's own idiom (NSE_DATA_DIR / NSE_SCENARIO / NSE_MEMORY_BUDGET_MIB).
// Read by `main()`, never here: the file model is HANDED a path (G5e-D7).
inline constexpr const char *kRecentFileEnvVar = "NSE_RECENT_FILE";

// What a file operation did, in the shape a panel draws.
struct FileOutcome
{
  bool ok = false;
  // What happened, in the user's terms - what was written on a success, and
  // why not on a failure. Never empty after an operation.
  std::string message;
};

// --- New (G5e-D9) ----------------------------------------------------------

// The smallest scenario `validate()` accepts on a complete DataSet: a name,
// one shell of the first preset in the catalogue, a point-isotropic photon
// source at the origin, the engine's default physics, and a history count.
//
// A FUNCTION AND NOT A LITERAL IN A PANEL, and the rule it follows is
// `add_shell`'s one file over ("a new outermost shell ... so adding one yields
// a scenario that validates, rather than one that must be typed into before
// the Run button comes back"). A default-constructed `Scenario` has an empty
// name, no shells and no histories, so New over one would open on a red
// problem list, a greyed Run and a picture with nothing in it - which is the
// state a user reaches by DELETING everything, not the one they asked for.
//
// THE TALLIES ARE OFF, which is the engine's default and is what G5e-D9 names:
// what to measure is the decision a user makes in the Tallies panel, and a New
// that guessed at one would be a scenario nobody asked for wearing the same
// clothes as the empty one above.
sim::Scenario new_scenario();

// --- naming a path in something a person reads (G5-D4) ---------------------

// The text a MESSAGE, A LABEL OR A FIELD shows for `path`, and it NEVER THROWS.
//
// `std::filesystem::path::string()` converts a native path to the host's narrow
// encoding and can throw on Windows for one it cannot represent - a path a user
// can genuinely reach a file with. Every caller here is either composing a
// message about an operation that has ALREADY SUCCEEDED or drawing inside the
// frame loop, and in both places a throw is the wrong answer twice over: it
// would report a save that is safely on disk as a failure, and it would take
// the window down over the SPELLING of a name rather than over anything to do
// with the file. So this answers in the path's own UTF-8 spelling - which is
// what every reader of the answer (ImGui, and the recent file) reads - falls
// back to the host's narrow spelling for a path the UTF-8 conversion will not
// take, and if even that will not convert, to a fixed phrase: a message that
// names the file less exactly is still a message, and an exception out of a
// panel is not. UTF-8 IS FIRST BECAUSE THE OTHER ORDER WAS WRONG ON WINDOWS
// (found by the G5f dispatch): `string()` there does not throw for an accented
// name, it converts it to the ANSI code page, which ImGui then cannot draw.
//
// IT IS A CORE FUNCTION AND NOT A PANEL'S HELPER, on G5-D2's review test: the
// Files panel draws paths it was handed, and the answer to "what does this path
// look like" is the file model's the way every other answer it draws is.
std::string path_text(const std::filesystem::path &path);

// Read UTF-8 text from an ImGui field back into a native path. This is the
// inverse direction of `path_text`: using path(string) here would interpret
// UTF-8 bytes through the Windows ANSI code page and could silently name a
// different file. Never throws; a conversion failure returns an empty path,
// which the file model already refuses as a missing filename.
std::filesystem::path path_from_text(std::string_view text);

// --- the verified save (G5e-D1) --------------------------------------------

// Write `scenario` to `path`: canonical bytes, read back, compared, and only
// then opened. A scenario that does not come back is REFUSED with a message
// naming what it would have lost, and the target file is left untouched.
//
// NO DIRECTORY IS CREATED. A save writes ONE file, and building a directory
// tree out of a typed path is a surprise rather than a convenience - the
// refusal names the path instead. (`results_export` creates its directory
// because a CSV export writes a directory's worth of files, which is a
// different thing.)
FileOutcome save_scenario(const std::filesystem::path &path,
                          const sim::Scenario &scenario);

// What a round trip LOST, in the user's terms - the sentence a refused save
// carries. Empty when the two are equal, which is the ordinary case.
//
// IT NAMES A FIELD WHERE IT CAN AND A SECTION WHERE IT CANNOT, because the
// message exists to send a user to the box they have to fix. The reachable
// difference is a trimmed text field (a leading or trailing space in a name, a
// label or a dose table); the others the format cannot express either throw on
// the way out or on the way back, and their message is the exception's.
std::string round_trip_difference(const sim::Scenario &before,
                                  const sim::Scenario &after);

// --- the recent file's grammar (G5e-D7) ------------------------------------
//
// One text file of the app's own: one path per line, newest first, UTF-8. The
// three rules below have cases of their own because a file with a grammar has
// a grammar to get wrong, small as it is.

// Can this path be written as one line? POSIX permits a newline IN a path, and
// a line-per-entry file cannot hold one - a file that silently split it would
// offer a recent entry that opens something else. Such a path is DROPPED (it
// is simply not remembered); the scenario itself opens fine.
bool is_one_line_path(const std::filesystem::path &path);

// The paths a recent file's text names, in the order it lists them. Blank
// lines are skipped and a trailing CR is stripped - the writer emits LF, but a
// file a user has opened in an editor may come back with CRLF, and a CR cannot
// be part of a path we would ever have written by the rule above.
std::vector<std::filesystem::path> parse_recent_list(std::string_view text);

// The text for a recent file, LF-terminated per line. Anything that is not one
// line is dropped here too, so the two halves cannot disagree.
std::string format_recent_list(const std::vector<std::filesystem::path> &paths);

// --- the model -------------------------------------------------------------

class FileModel
{
public:
  // `recent_file` is A VALUE THE APP IS HANDED (G5e-D7), not a path this looks
  // up: the three platform branches and the getenv are `main()`'s, because
  // `nse_app_core` depends on the engine and the standard library and nothing
  // else, and a platform query in here would have to become a fakeable seam
  // before any case could reach the behaviour through it. G5d-D6's budget is
  // the precedent - a case sets a value, not a variable.
  //
  // AN EMPTY PATH IS "WRITE NOTHING", and that is how the headless rule is kept
  // (G5e-D6): `main()` passes a path only when `frames < 0`, so a scripted pass
  // holds a model that CANNOT write a recent file, whatever is done to it. Not
  // a branch inside a write - a value that makes the write impossible.
  //
  // THE LIST ITSELF STILL WORKS, in memory, for the session: it is ordinary
  // state, and a machine with none of the platform variables set has no reason
  // to stop offering the files opened since the app started. What it cannot do
  // is outlive the process.
  explicit FileModel(std::filesystem::path recent_file = {});

  // --- what the panel draws -------------------------------------------------

  // The file this model is over. EMPTY IS "UNTITLED" (G5e-D9): Save with no
  // path is Save As, and the panel says so rather than inventing a filename.
  const std::filesystem::path &path() const { return path_; }

  // Newest first, existing at the time they were loaded, at most
  // `kRecentPathCap`.
  const std::vector<std::filesystem::path> &recent() const { return recent_; }

  // The last operation's message and whether it succeeded, drawn until the
  // next one. Both are the model's; a panel composes neither.
  const std::string &message() const { return outcome_.message; }
  bool ok() const { return outcome_.ok; }

  // Where the recent list is kept, or empty when nothing is remembered.
  const std::filesystem::path &recent_file() const { return recent_file_; }

  // Update the recent-file backing path (for example when Settings changes
  // `recent_file_override`). Reloads from the target if it already exists,
  // or preserves and writes the current session's list if it does not.
  void set_recent_file(std::filesystem::path recent_file);

  // Clear all entries from the recent-files list and update the backing file.
  void clear_recent();

  // --- the four commands ----------------------------------------------------
  //
  // New and Open both REPLACE the scenario, so both discard the run (G5e-D8):
  // a result belongs to one scenario, and without this the Results panel would
  // draw one file's numbers under another file's name while `Export CSV` -
  // which greys on `can_export()`, and a finished run passes it - wrote them
  // into a directory the user believes holds the scenario they are looking at.
  // With a run in flight `discard_run()` is a REQUEST (cancel, wait, drop),
  // which is G5-D5's sequence with the restart taken off: opening a file is
  // not asking for a run.

  // The New scenario (G5e-D9), untitled and CLEAN - a scenario nobody has
  // edited has nothing to lose, so New followed by a close raises no guard.
  void create(EditModel &model, RunController &controller);

  // Open `path` into `model`. False leaves EVERYTHING standing - the model it
  // had, the current path, the recent list - with the reader's message
  // (carrying its line number) in `message()`. That is G1-D2's oldest promise:
  // a scenario that will not parse is a message, never an exception and never
  // an empty app.
  bool open(const std::filesystem::path &path, EditModel &model,
            RunController &controller);

  // Save to the current path. Refuses when there is none, which is Save As.
  bool save(EditModel &model);

  // Save to `path` and adopt it as the current one. The model is marked saved
  // only when the file was actually written.
  bool save_as(const std::filesystem::path &path, EditModel &model);

private:
  // Take `path` as the current one and put it at the head of the recent list.
  void adopt(const std::filesystem::path &path);
  // Read the recent file, pruning entries that no longer exist. AN UNREADABLE
  // ONE IS AN EMPTY LIST, not an error: it is the app's own bookkeeping, not
  // the user's data (G1-D2's non-fatal contract applied to the one file the
  // app owns).
  void load_recent();
  // Write it back. Silent on failure, for the same reason and stated as a
  // decision rather than an oversight: a save that SUCCEEDED must not be
  // reported as a failure because the app could not update its own
  // most-recently-used list, and there is nothing a user would do about it.
  // Booked in docs/edge_cases.txt.
  void store_recent() const;

  std::filesystem::path recent_file_;
  std::filesystem::path path_;
  std::vector<std::filesystem::path> recent_;
  FileOutcome outcome_;
};

} // namespace nse::app
