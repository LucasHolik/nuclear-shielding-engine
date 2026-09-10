#include "ui/files_panel.hpp"

#include "edit_model.hpp"
#include "file_model.hpp"
#include "run_controller.hpp"

#include <imgui.h>

#include <algorithm>
#include <string>
#include <utility>

namespace nse::app
{

std::filesystem::path FilesPanel::typed_path() const
{
  // AND IT NEVER THROWS, which is `path_text`'s contract in the other direction
  // and for the same reason (G5-D4). Building a `path` from a NARROW string is
  // a conversion out of the host's own encoding, and on Windows it can turn
  // down bytes it cannot read; this runs inside the frame loop, and a field
  // nobody can convert is a field with no file in it - which is a refusal the
  // file model already has a sentence for.
  try
  {
    return std::filesystem::path(std::string(path_.data()));
  }
  catch(...)
  {
    return {};
  }
}

void FilesPanel::set_path_field(const std::filesystem::path &path)
{
  // THROUGH THE MODEL'S OWN SPELLING, which never throws: `path::string()` can,
  // on Windows, for a path a user can genuinely reach a file with, and this
  // runs inside the frame loop (G5-D4).
  const std::string text = path_text(path);
  // TRUNCATED RATHER THAN OVERRUN, and a path this long is one nobody typed:
  // it came off a recent list or off `--scenario`. The model keeps the real
  // one; this is the field a user edits.
  const std::size_t n = std::min(text.size(), path_.size() - 1);
  std::copy_n(text.begin(), n, path_.begin());
  path_[n] = '\0';
}

FileRequest FilesPanel::take_request()
{
  FileRequest taken = std::move(request_);
  request_ = FileRequest{};
  return taken;
}

bool FilesPanel::draw(const FileModel &files, const EditModel &model,
                      const RunController &controller)
{
  if(!ImGui::Begin("Files"))
  {
    ImGui::End();
    return false;
  }

  // WHAT THIS SCENARIO IS. An empty path is "untitled" (G5e-D9), said in as
  // many words rather than by drawing an invented filename.
  if(files.path().empty())
    ImGui::TextWrapped("untitled - not saved anywhere yet");
  else
    ImGui::TextWrapped("%s", path_text(files.path()).c_str());
  // THE DIRTY ANSWER IS THE EDIT MODEL'S (G5d-D1), against the last saved
  // value. This panel reads it; it does not compute it.
  if(model.dirty())
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.4f, 1.0f), "unsaved changes");
  else
    ImGui::TextDisabled("no unsaved changes");

  ImGui::Separator();
  // THE FIELD STARTS AT THE CURRENT FILE, so Save As and Open are one keystroke
  // from what is already open - including the file `--scenario` resolved, which
  // nothing else would put here. Only when it is EMPTY, so it never fights what
  // a user is typing.
  if(path_[0] == '\0' && !files.path().empty())
    set_path_field(files.path());
  ImGui::SetNextItemWidth(-1.0f);
  ImGui::InputTextWithHint("##path", "path to a .nse scenario file",
                           path_.data(), path_.size());

  // A run in flight is not a reason to grey these (G5e-D8's rejected
  // alternative): the door that leaves is Stop plus a wait of up to a chunk
  // before the file surface comes back, which on the committed cask is tens of
  // seconds of a disabled button with no explanation attached to it. So they
  // stay live and raise a confirm instead.
  //
  // AND NONE OF THE FOUR NAMES A FILE, so each records an empty path - which is
  // "whatever is in the field above" for Open and Save As, and nothing at all
  // for New and Save, neither of which reads one (see `FileRequest`). The
  // recent list below is the one surface here that DOES name a file.
  if(ImGui::Button("New"))
    request(FileCommand::create);
  ImGui::SetItemTooltip("A scenario that already validates: one shell, a "
                        "photon source at the origin, the engine's default "
                        "physics.");
  ImGui::SameLine();
  if(ImGui::Button("Open"))
    request(FileCommand::open);
  ImGui::SameLine();
  if(ImGui::Button("Save"))
    request(FileCommand::save);
  ImGui::SetItemTooltip("Writes the same bytes `nse_cli print` emits for this "
                        "scenario. A scenario that would not read back the way "
                        "it went out is refused rather than written.");
  ImGui::SameLine();
  if(ImGui::Button("Save As"))
    request(FileCommand::save_as);

  ImGui::SeparatorText("Recent");
  if(files.recent().empty())
  {
    ImGui::TextDisabled("nothing yet");
  }
  else
  {
    for(std::size_t i = 0; i < files.recent().size(); ++i)
    {
      const std::filesystem::path &path = files.recent()[i];
      ImGui::PushID(static_cast<int>(i));
      // The FILENAME on the button and the whole path in the tooltip: a column
      // a third of the window wide cannot show an absolute path, and a button
      // labelled with a truncated one is a button a user cannot tell apart
      // from its neighbour. BOTH through the model's spelling, for the reason
      // `set_path_field` gives - a recent entry came off a FILE, so it is
      // exactly the path the narrow conversion can turn down.
      if(ImGui::Button(path_text(path.filename()).c_str()))
      {
        // THE REQUEST CARRIES THE PATH ITSELF and the field is only brought
        // into agreement with it. A recent entry is a `std::filesystem::path`
        // this panel already holds; putting it in the field and reading it back
        // would spell it (`path_text` degrades to UTF-8 and then to a phrase
        // for one the host cannot represent) and truncate that spelling at 512
        // characters, and a path re-read from either is a DIFFERENT file - the
        // very outcome `is_one_line_path` refuses one file over.
        request_ = {FileCommand::open, path};
        set_path_field(path);
      }
      ImGui::SetItemTooltip("%s", path_text(path).c_str());
      ImGui::PopID();
    }
  }
  if(files.recent_file().empty())
  {
    // SAID RATHER THAN SILENT. A headless pass is handed no path on purpose
    // (G5e-D6), and so is a machine with none of the platform variables set -
    // and a recent list that quietly forgot everything at exit would look like
    // a defect.
    ImGui::TextDisabled("(not remembered between sessions here)");
    ImGui::SetItemTooltip("No recent-file path was resolved. Set %s to choose "
                          "one.",
                          kRecentFileEnvVar);
  }

  ImGui::Separator();
  if(!files.message().empty())
  {
    ImGui::PushStyleColor(ImGuiCol_Text,
                          files.ok() ? ImVec4(0.55f, 0.9f, 0.55f, 1.0f)
                                     : ImVec4(1.0f, 0.55f, 0.45f, 1.0f));
    // WRAPPED, because a reader's message carries a path and a line number and
    // is routinely longer than this column.
    ImGui::TextWrapped("%s", files.message().c_str());
    ImGui::PopStyleColor();
  }

  // AND WHY SAVING IS NOT THE SAME QUESTION AS RUNNING (G5e-D1). Save is
  // deliberately NOT gated on validate(): a shell stack half way through being
  // edited does not validate and round-trips perfectly, and a Save greyed
  // exactly when a user most wants to keep their work would be a trap. Said
  // here so a user who sees a red problem list does not assume they cannot
  // save.
  if(!model.runnable())
  {
    ImGui::TextDisabled("This scenario has problems the Run panel lists - it "
                        "can still be saved.");
  }
  if(controller.busy())
  {
    ImGui::TextDisabled("A run is in flight. New and Open will ask before "
                        "discarding it.");
  }

  ImGui::End();
  return true;
}

} // namespace nse::app
