#pragma once

// FilesPanel: the tenth panel, and the file surface a user looks at (Phase 9
// G5e-D4, A13).
//
// WHAT IT DRAWS: the current path and whether there is unsaved work, a path
// field, New / Open / Save / Save As, the recent list as a column of buttons,
// and the last operation's message. The File menu on the main menu bar carries
// the same four commands - a menu is where a user looks first - and the two are
// not two implementations of anything, for the reason below.
//
// AND IT DERIVES NOTHING, on G5-D2's review test: the recent list, the dirty
// answer, the refusals and every message are the file model's, and what is left
// here is buttons and an `InputText` over a fixed buffer - the export path
// field's own shape one panel over. THERE IS NO NATIVE FILE DIALOGUE anywhere
// in this app (G5-D7): it would be a new dependency, and a native modal opened
// in the scripted headless pass is a HANG rather than a failure.
//
// A PRESS RECORDS A COMMAND RATHER THAN DOING IT, and that is the one piece of
// machinery in this file worth explaining. New and Open with a run in flight
// raise a confirm (G5e-D8), and the DIRTY-CLOSE GUARD's modal cannot live in a
// panel body at all: ImGui skips a docked window that is not the selected tab,
// so a guard drawn here would cancel the close and show nothing - a window that
// will not shut and says nothing about why, which is the hang the smoke run
// exists to catch wearing different clothes. So the guard, the confirm and the
// one place a file command is EXECUTED all sit in `Ui::draw`'s top-level block,
// beside the menu bar, which runs every frame. This panel and the File menu
// both record into the same request, so there is one confirm and one executor
// rather than one of each per surface.

#include <array>
#include <cstddef>
#include <filesystem>

namespace nse::app
{

class EditModel;
class FileModel;
class RunController;

// What a user asked the file model to do.
enum class FileCommand
{
  none,
  create,
  open,
  save,
  save_as
};

class FilesPanel
{
public:
  // Nothing here CHANGES anything - hence the const model and controller. A
  // press records a command; `Ui` executes it. Returns whether the BODY ran,
  // which is what the coverage counter counts (G5-D8).
  bool draw(const FileModel &files, const EditModel &model,
            const RunController &controller);

  // The command the presses asked for, taken and cleared.
  FileCommand take_command();

  // The path field. SHARED with the File menu and with the close guard's Save,
  // which needs somewhere to put a filename when the scenario has none
  // (G5e-D5) - one buffer, so what a user typed here is what the guard offers
  // to save to.
  std::array<char, 512> &path_field() { return path_; }
  std::filesystem::path typed_path() const;
  // Put a path in the field - what pressing a recent entry does, and what an
  // Open or a Save As leaves behind so the field agrees with the title.
  void set_path_field(const std::filesystem::path &path);

  // Ask for a command from somewhere that is not this panel's body - the File
  // menu. The close guard does not come through here: it is answering a
  // question it asked, so it calls the save it offered directly rather than
  // recording a press for the next frame to pick up.
  void request(FileCommand command) { command_ = command; }

private:
  // A fixed buffer because that is what ImGui's `InputText` takes, and 512 is
  // the export field's own size one panel over.
  std::array<char, 512> path_{};
  FileCommand command_ = FileCommand::none;
};

} // namespace nse::app
