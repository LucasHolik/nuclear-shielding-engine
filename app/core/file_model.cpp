#include "file_model.hpp"

#include "edit_model.hpp"
#include "run_controller.hpp"

#include "nse/sim/scenario_io.hpp"

#include <algorithm>
#include <exception>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>

namespace nse::app
{

namespace
{

// PATHS ARE UTF-8 ON EVERY PLATFORM (G5e-D7), so a list written on one machine
// means the same thing when it is read back on it, and Windows' native wide
// paths do not go through a narrow conversion that can throw. `u8string` and
// the `char8_t` constructor are the standard's own spellings of that; the
// reinterpret is the standard's own advice for getting the bytes in and out of
// a `std::string`, which is what a file is made of.
std::string to_utf8(const std::filesystem::path &path)
{
  const std::u8string text = path.u8string();
  return std::string(reinterpret_cast<const char *>(text.data()), text.size());
}

std::filesystem::path from_utf8(std::string_view text)
{
  return std::filesystem::path(std::u8string(
      reinterpret_cast<const char8_t *>(text.data()), text.size()));
}

// The path a recent entry is DE-DUPLICATED AND STORED BY (G5e-D7). A list of
// relative paths would mean something different from another working
// directory, and "the same file twice" is a question about the file rather
// than about how it was typed. `weakly_canonical` is the one that answers for a
// path whose tail may not exist yet (a Save As to a new name); `absolute` is
// the fallback when the filesystem will not answer at all, and the path as
// typed is the last resort - a list is bookkeeping, so it degrades rather than
// failing.
std::filesystem::path resolve_path(const std::filesystem::path &path)
{
  std::error_code failed;
  std::filesystem::path resolved =
      std::filesystem::weakly_canonical(path, failed);
  if(!failed && !resolved.empty())
    return resolved;
  failed.clear();
  resolved = std::filesystem::absolute(path, failed);
  if(!failed && !resolved.empty())
    return resolved;
  return path;
}

// A user's text in a message, bounded. A scenario name comes off a box that
// holds 63 characters, but a label read from a FILE has no such bound, and a
// refusal is a sentence somebody reads rather than a dump of what they typed.
std::string quoted(std::string_view text)
{
  constexpr std::size_t kMaxQuoted = 60;
  if(text.size() <= kMaxQuoted)
    return "\"" + std::string(text) + "\"";
  return "\"" + std::string(text.substr(0, kMaxQuoted)) + "...\"";
}

// The sentence a trimmed text field earns: what it is, what it would come back
// as, and what it is now. Both halves are shown because the DIFFERENCE is
// invisible otherwise - an edge space looks like nothing at all.
std::string text_change(const std::string &what, std::string_view before,
                        std::string_view after)
{
  return what + " would come back as " + quoted(after) + " rather than " +
         quoted(before) + ".";
}

// One shell's text fields, in the order a user meets them. Empty when this
// shell survives the trip.
std::string shell_difference(std::size_t index, const sim::ShellSpec &before,
                             const sim::ShellSpec &after)
{
  const std::string who = "shell " + std::to_string(index + 1);
  if(before.label != after.label)
    return text_change(who + "'s label", before.label, after.label);
  if(before.material.preset != after.material.preset)
    return text_change(who + "'s material name", before.material.preset,
                       after.material.preset);
  // BOTH A PRESET AND AN INLINE COMPOSITION is the one difference here that is
  // not a trim: docs/scenario_format.md S13 has exactly one of the two in
  // force, the writer emits the preset, and the whole composition - elements,
  // fractions, density, a thermal law - would go.
  if(!before.material.preset.empty() &&
     !(before.material.inline_spec == after.material.inline_spec))
  {
    return who +
           " carries a preset material name AND an inline composition, and a "
           "file holds only one of the two - the inline composition would be "
           "lost.";
  }
  if(before.material.inline_spec.name != after.material.inline_spec.name)
    return text_change(who + "'s inline material name",
                       before.material.inline_spec.name,
                       after.material.inline_spec.name);
  if(!(before.material == after.material))
    return who + "'s material would not come back unchanged.";
  if(!(before == after))
    return who + " would not come back unchanged.";
  return {};
}

// A flux tally's one text field.
std::string flux_difference(const std::string &what,
                            const sim::FluxTallySpec &before,
                            const sim::FluxTallySpec &after)
{
  if(before.dose_table != after.dose_table)
    return text_change(what + "'s dose table", before.dose_table,
                       after.dose_table);
  if(!(before == after))
    return what + " would not come back unchanged.";
  return {};
}

} // namespace

std::string path_text(const std::filesystem::path &path)
{
  // UTF-8 FIRST, AND THE ORDER IS THE FIX (found by the G5f close-out's hosted
  // dispatch, CI run #57, `engine-headless (windows-11-arm)`). This shipped
  // the other way round - `path.string()` first, "because that is the one a
  // user recognises" - and on Windows `string()` does not throw for
  // "réacteur.nse": it SUCCEEDS, in the process's ANSI code page, so the é
  // came back as the one byte 0xE9. Every consumer of this text is ImGui,
  // which draws UTF-8, so that byte is the fallback glyph on screen, and the
  // case that pinned "a non-ASCII name comes back as its own bytes" failed on
  // exactly it. On POSIX `u8string()` is the native bytes passed through, so
  // nothing changes there; on Windows it is the wide path converted to the one
  // encoding every reader of this string - the panels, the guard, the recent
  // file (G5e-D7) - actually reads.
  try
  {
    return to_utf8(path);
  }
  catch(...)
  {}
  // THEN THE HOST'S NARROW SPELLING, for a path the wide-to-UTF-8 conversion
  // will not take (an unpaired surrogate, on Windows), which is a path a user
  // is unlikely to recognise in any spelling.
  try
  {
    return path.string();
  }
  catch(...)
  {}
  // AND A PHRASE RATHER THAN AN EXCEPTION. Reached only by a path neither
  // conversion will spell, which is a path nothing here could print anyway.
  return "(a path this system cannot show)";
}

std::filesystem::path path_from_text(std::string_view text)
{
  if(text.empty())
    return {};
  try
  {
    return from_utf8(text);
  }
  catch(...)
  {
    return {};
  }
}

sim::Scenario new_scenario()
{
  sim::Scenario scenario;
  scenario.name = "untitled";
  // A COUNT SOMEBODY WOULD ACTUALLY PRESS RUN ON. R2 wants at least 1; 1 is a
  // scenario that validates and measures nothing, which is the empty-app shape
  // this function exists to avoid one field over.
  scenario.histories = 10000;
  // ONE SHELL, THROUGH THE FUNCTION THAT ALREADY KNOWS THE RULE (G5d's
  // `add_shell`): over an empty scenario it makes a 10 cm x 10 cm cylinder of
  // the first preset in the catalogue, which is chosen precisely so the result
  // validates. A second literal here would be a second answer to "what is a
  // shell that validates".
  add_shell(scenario);
  // AND EVERYTHING ELSE IS THE ENGINE'S DEFAULT, which is already a
  // point-isotropic 1 MeV photon source at the origin - inside that shell,
  // which is what R6 asks - with the default cutoffs and the photon cascade
  // on. Written down rather than restated in code: a scenario built by
  // assigning the defaults back over themselves is a copy of `scenario.hpp`
  // that can drift from it.
  return scenario;
}

std::string round_trip_difference(const sim::Scenario &before,
                                  const sim::Scenario &after)
{
  if(before == after)
    return {};

  // THE TEXT FIELDS FIRST, because they are the ones this function exists for:
  // they come back DIFFERENT rather than throwing. The reader trims a value's
  // surrounding whitespace (scenario_io.hpp), so a name typed with an edge
  // space is a different scenario when it is read back - quietly, which is the
  // worse shape.
  if(before.name != after.name)
    return text_change("the scenario name", before.name, after.name);

  if(before.shells.size() != after.shells.size())
  {
    return "the shell stack would come back with " +
           std::to_string(after.shells.size()) + " shells rather than " +
           std::to_string(before.shells.size()) + ".";
  }
  for(std::size_t i = 0; i < before.shells.size(); ++i)
  {
    if(std::string lost =
           shell_difference(i, before.shells[i], after.shells[i]);
       !lost.empty())
      return lost;
  }

  if(std::string lost = flux_difference(
         "the photon flux tally", before.tallies.photon, after.tallies.photon);
     !lost.empty())
    return lost;
  if(std::string lost =
         flux_difference("the neutron flux tally", before.tallies.neutron,
                         after.tallies.neutron);
     !lost.empty())
    return lost;
  if(std::string lost =
         flux_difference("the electron flux tally", before.tallies.electron,
                         after.tallies.electron);
     !lost.empty())
    return lost;
  if(before.tallies.mesh.dose_table != after.tallies.mesh.dose_table)
    return text_change("the mesh tally's dose table",
                       before.tallies.mesh.dose_table,
                       after.tallies.mesh.dose_table);

  // AND THEN THE SECTIONS, in the order the file writes them. A difference
  // that gets this far is not a trim - it is a value the format spells
  // differently from the way it is held - and naming the section is what sends
  // a user to the panel that draws it.
  if(!(before.tallies == after.tallies))
    return "the tally settings would not come back unchanged.";
  if(!(before.source == after.source))
    return "the source would not come back unchanged.";
  if(!(before.physics == after.physics))
    return "the physics settings would not come back unchanged.";
  if(!(before.vr == after.vr))
    return "the variance-reduction settings would not come back unchanged.";
  if(!(before.tracks == after.tracks))
    return "the track recorder settings would not come back unchanged.";
  if(before.seed != after.seed)
    return "the seed would not come back unchanged.";
  if(before.histories != after.histories)
    return "the history count would not come back unchanged.";

  // UNREACHABLE WHILE THE LIST ABOVE COVERS EVERY MEMBER OF `Scenario`, and
  // here anyway: a field added to the struct without a line above would
  // otherwise make this function answer "nothing was lost" about a scenario
  // that was not equal, which is the silence the whole check exists to break.
  return "it would not come back field for field.";
}

FileOutcome save_scenario(const std::filesystem::path &path,
                          const sim::Scenario &scenario)
{
  FileOutcome out;
  if(path.empty())
  {
    out.message = "no file to save to - type a path first.";
    return out;
  }

  // THE WHOLE BODY IS FENCED (G5-D4), on `export_results_csv`'s precedent one
  // file over: `std::filesystem` throws on the paths with no `error_code`
  // overload, `std::ofstream` can throw building its buffer, and this is
  // called from inside the frame loop by a button.
  //
  // AND THE NAME IS TAKEN THROUGH `path_text`, WHICH IS NOT DECORATION. Every
  // message below carries the path, and the LAST of them is composed after the
  // file is on disk - so a `path::string()` there would be caught by the fence
  // and turn a save that SUCCEEDED into `ok == false`, which leaves the model
  // dirty and the close guard insisting the work is unsaved. A name is not
  // worth an operation.
  try
  {
    // 0. THE NAME EVERY MESSAGE BELOW USES, taken once and inside the fence
    //    like everything else.
    const std::string shown = path_text(path);

    // 1. THE CANONICAL BYTES, BUILT ONCE. This is what `nse_cli print` emits
    //    verbatim, and the bytes verified below are the identical object that
    //    reaches the file - not a second call to the same writer.
    std::string text;
    try
    {
      text = sim::write_scenario(scenario);
    }
    catch(const std::exception &ex)
    {
      // The writer refuses an enum the format has no spelling for, and
      // deliberately emits no placeholder: a file the reader would reject is
      // worse than a refusal (scenario_io.hpp).
      out.message = std::string("this scenario cannot be written to a file: ") +
                    ex.what() + " Nothing was written to " + shown + ".";
      return out;
    }

    // 2. READ THEM BACK, which is where a non-finite double lands: no scenario
    //    file can spell one outside the three keys that admit `inf`, so the
    //    reader throws on the token the writer produced.
    sim::Scenario reread;
    try
    {
      reread = sim::read_scenario(text, "<the file this save would write>");
    }
    catch(const std::exception &ex)
    {
      out.message = std::string("this scenario would not read back after "
                                "being saved: ") +
                    ex.what() + " Nothing was written to " + shown + ".";
      return out;
    }

    // 3. COMPARE, with the file's own equality - field-exact and, on doubles,
    //    bit-exact (G1-D4). This is the arm that catches the quiet one.
    if(const std::string lost = round_trip_difference(scenario, reread);
       !lost.empty())
    {
      out.message = "this scenario would not survive being saved and read "
                    "back: " +
                    lost + " Nothing was written to " + shown + ".";
      return out;
    }

    // 4. AND ONLY NOW IS THE FILE OPENED, so a refusal above leaves an
    //    existing target untouched rather than truncated - `write_scenario_
    //    file`'s own rule, which this keeps by building the bytes before it
    //    opens anything.
    //
    //    BINARY, so the LF newlines the canonical form specifies survive on
    //    Windows: a text stream there turns every '\n' into "\r\n", which
    //    would make the app's file differ from `nse_cli print`'s bytes on that
    //    platform alone.
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if(!stream)
    {
      out.message = "cannot write " + shown;
      return out;
    }
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
    stream.close();
    if(!stream)
    {
      // A WRITE THAT FAILED AT THE CLOSE IS A FAILURE: a stream's error state
      // may not surface until the buffer is flushed, and a scenario a full
      // disk silently truncated is worse than one that never appeared.
      out.message = "failed while writing " + shown;
      return out;
    }

    out.ok = true;
    out.message = "saved " + shown;
    return out;
  }
  catch(const std::exception &ex)
  {
    out.ok = false;
    out.message = std::string("the save failed: ") + ex.what();
    return out;
  }
  catch(...)
  {
    // The same backstop the controller and the export both carry, and for the
    // same reason: a fence with one hole in it holds until the day something
    // throws through the hole.
    out.ok = false;
    out.message = "the save failed with an exception that is not a "
                  "std::exception";
    return out;
  }
}

bool is_one_line_path(const std::filesystem::path &path)
{
  const std::string text = to_utf8(path);
  return !text.empty() && text.find('\n') == std::string::npos &&
         text.find('\r') == std::string::npos;
}

std::vector<std::filesystem::path> parse_recent_list(std::string_view text)
{
  std::vector<std::filesystem::path> paths;
  std::size_t start = 0;
  while(start <= text.size())
  {
    const std::size_t newline = text.find('\n', start);
    const std::size_t end =
        newline == std::string_view::npos ? text.size() : newline;
    std::string_view line = text.substr(start, end - start);
    if(!line.empty() && line.back() == '\r')
      line.remove_suffix(1);
    if(!line.empty())
      paths.push_back(from_utf8(line));
    if(newline == std::string_view::npos)
      break;
    start = newline + 1;
  }
  return paths;
}

std::string format_recent_list(const std::vector<std::filesystem::path> &paths)
{
  std::string text;
  for(const std::filesystem::path &path : paths)
  {
    // ONE DEFINITION OF "CAN BE WRITTEN AS ONE LINE", shared with the
    // remembering side, so the file and the list cannot disagree about which
    // paths are holdable.
    if(!is_one_line_path(path))
      continue;
    text += to_utf8(path);
    text += '\n';
  }
  return text;
}

FileModel::FileModel(std::filesystem::path recent_file)
    : recent_file_(std::move(recent_file))
{
  load_recent();
}

void FileModel::set_recent_file(std::filesystem::path recent_file)
{
  if(recent_file == recent_file_)
    return;
  recent_file_ = std::move(recent_file);
  if(recent_file_.empty())
    return;
  std::error_code failed;
  if(std::filesystem::exists(recent_file_, failed) && !failed)
    load_recent();
  else if(!recent_.empty())
    store_recent();
}

void FileModel::create(EditModel &model, RunController &controller)
{
  // THE RUN'S NUMBERS GO WITH THE SCENARIO (G5e-D8). With a run in flight this
  // cancels and drops it when it has been collected; with none it drops what
  // the last one left.
  controller.discard_run();
  // REPLACE, so the model arrives SAVED and every numeric box forgets what was
  // typed into it (G5e-D3, G5e-D9). A scenario nobody has edited has nothing
  // to lose, so New followed by a close raises no guard.
  model.replace(new_scenario());
  // AND THE PATH IS EMPTY, which is what "untitled" means here: Save with no
  // path is Save As, and the panel says so rather than inventing a filename.
  path_.clear();
  outcome_.ok = true;
  outcome_.message = "new scenario - untitled, not saved anywhere yet.";
}

bool FileModel::open(const std::filesystem::path &path, EditModel &model,
                     RunController &controller)
{
  if(path.empty())
  {
    outcome_.ok = false;
    outcome_.message = "no file to open - type a path first.";
    return false;
  }

  // THE APP'S ONE CALL TO `read_scenario_file` (G5e-D2), and the only place a
  // reader failure is turned into a message. Non-fatal throughout: the model
  // it had is still standing, the current path is unchanged, and the window
  // never sees an exception (G1-D2, G5-D4).
  sim::Scenario scenario;
  try
  {
    scenario = sim::read_scenario_file(path);
  }
  catch(const std::exception &ex)
  {
    // `ScenarioSyntaxError::what()` is "<origin>:<line>: <detail>", which is
    // what a GUI should print verbatim - so the line number reaches the user
    // without this file knowing how one is spelled.
    outcome_.ok = false;
    outcome_.message = ex.what();
    return false;
  }
  catch(...)
  {
    outcome_.ok = false;
    // `path_text` and not `path::string()`: an exception thrown INSIDE a catch
    // block leaves this function, and a handler that can itself throw is not a
    // handler.
    outcome_.message = "could not read " + path_text(path) +
                       ": an exception that is not a std::exception";
    return false;
  }

  // Only now is anything replaced - a failed open changes nothing at all.
  controller.discard_run();
  model.replace(std::move(scenario));
  // FENCED TOO, AND NOT ONLY THE READ (G5-D4). `adopt` resolves the path
  // against the filesystem and rewrites the recent file, and `weakly_canonical`
  // is not the only thing under it that can throw; the scenario is already in
  // the model by then, so a failure here is a message about the BOOKKEEPING
  // rather than a lost load, and `ok` stays true. The NAME cannot fail -
  // `path_text` is what makes that true rather than the fence.
  try
  {
    adopt(path);
    outcome_.ok = true;
    outcome_.message = "opened " + path_text(path_);
  }
  catch(const std::exception &ex)
  {
    outcome_.ok = true;
    outcome_.message = std::string("opened, but its path could not be written "
                                   "out here: ") +
                       ex.what();
  }
  catch(...)
  {
    outcome_.ok = true;
    outcome_.message = "opened, but its path could not be written out here.";
  }
  return true;
}

bool FileModel::save(EditModel &model)
{
  if(path_.empty())
  {
    outcome_.ok = false;
    outcome_.message = "this scenario has no file yet - type a path and press "
                       "Save As.";
    return false;
  }
  // A COPY OF THE MEMBER, because `save_as` adopts the path it is handed - and
  // handing it `path_` itself would have that member assigned from a reference
  // to itself.
  return save_as(std::filesystem::path(path_), model);
}

bool FileModel::save_as(const std::filesystem::path &path, EditModel &model)
{
  outcome_ = save_scenario(path, model.scenario());
  if(!outcome_.ok)
    return false;
  // THE WRITE SUCCEEDED, so what follows may not turn it into a failure: the
  // file is on disk. Fenced for `adopt`'s filesystem calls and for the copy
  // `mark_saved` makes (G5-D4).
  //
  // AND THE MODEL IS MARKED SAVED HERE rather than beside the press, which is
  // the whole point of doing it in the model: a refused save (G5e-D1) never
  // reaches this line, so it leaves the model dirty, the close guard still
  // fires, and the work is still there to fix.
  try
  {
    model.mark_saved();
    adopt(path);
  }
  catch(const std::exception &ex)
  {
    outcome_.message += std::string(" (the file is written; ") + ex.what() +
                        " getting to the rest)";
  }
  catch(...)
  {
    outcome_.message += " (the file is written; something went wrong getting "
                        "to the rest)";
  }
  return true;
}

void FileModel::clear_recent()
{
  recent_.clear();
  store_recent();
}

void FileModel::adopt(const std::filesystem::path &path)
{
  path_ = path;

  // AT THE HEAD, DE-DUPLICATED BY RESOLVED PATH, CAPPED (G5e-D7). A path that
  // cannot be written as one line is DROPPED rather than mangled - the
  // scenario itself opens fine, it is simply not remembered.
  if(!is_one_line_path(path))
    return;
  std::filesystem::path resolved;
  try
  {
    resolved = resolve_path(path);
  }
  catch(...)
  {
    // Bookkeeping degrades; it never throws into the frame loop.
    return;
  }
  if(!is_one_line_path(resolved))
    return;

  recent_.erase(std::remove(recent_.begin(), recent_.end(), resolved),
                recent_.end());
  recent_.insert(recent_.begin(), std::move(resolved));
  if(recent_.size() > kRecentPathCap)
    recent_.resize(kRecentPathCap);
  store_recent();
}

void FileModel::load_recent()
{
  recent_.clear();
  if(recent_file_.empty())
    return;

  try
  {
    std::ifstream in(recent_file_, std::ios::binary);
    if(!in)
      return; // an unreadable recent file is an empty list, not an error
    const std::string text((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    for(std::filesystem::path &path : parse_recent_list(text))
    {
      // PRUNED ON LOAD (G5e-D7): a recent entry for a file that has been moved
      // or deleted is a button that can only fail.
      std::error_code failed;
      if(!std::filesystem::exists(path, failed) || failed)
        continue;
      std::filesystem::path resolved = resolve_path(path);
      if(std::find(recent_.begin(), recent_.end(), resolved) != recent_.end())
        continue;
      recent_.push_back(std::move(resolved));
      if(recent_.size() >= kRecentPathCap)
        break;
    }
  }
  catch(...)
  {
    // The app's own bookkeeping, and the app's oldest promise is that it opens
    // anyway. An empty list is the answer to every way this can go wrong.
    recent_.clear();
  }
}

void FileModel::store_recent() const
{
  // THE HEADLESS RULE, AND IT IS A VALUE RATHER THAN A BRANCH (G5e-D6): a
  // model with no recent-file path writes nothing, whatever is done to it.
  if(recent_file_.empty())
    return;

  try
  {
    if(recent_file_.has_parent_path())
    {
      std::error_code failed;
      std::filesystem::create_directories(recent_file_.parent_path(), failed);
    }
    std::ofstream out(recent_file_, std::ios::binary | std::ios::trunc);
    if(!out)
      return;
    const std::string text = format_recent_list(recent_);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
  }
  catch(...)
  {
    // Silent, and see the header: a save that SUCCEEDED must not be reported
    // as a failure because the app could not update its own list of recently
    // opened files.
  }
}

} // namespace nse::app
