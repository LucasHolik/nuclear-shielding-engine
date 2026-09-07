#include "results_export.hpp"

#include "nse/sim/report.hpp"

#include <exception>
#include <fstream>
#include <system_error>

namespace nse::app
{

CsvExport export_results_csv(const std::filesystem::path &directory,
                             const sim::RunSetup &setup,
                             const sim::RunResult &result,
                             const SnapshotRequest &request)
{
  CsvExport out;
  out.directory = directory;

  // THE WHOLE BODY IS FENCED (G5-D4). `std::filesystem` throws on the paths
  // that have no `error_code` overload, `std::ofstream` can throw a
  // `bad_alloc` building its buffer, and this is called from inside the frame
  // loop by a button. A failure here is a message; nothing reaches main()'s
  // backstop.
  try
  {
    if(directory.empty())
    {
      out.message = "no directory to export into - type a path first.";
      return out;
    }

    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    // NOT `if(ec)` ALONE: create_directories reports "already there" by
    // creating nothing and setting no error, and a path that exists as a FILE
    // reports no error on some implementations either. What the caller
    // actually needs is a directory, so that is what is asked.
    if(!std::filesystem::is_directory(directory, ec))
    {
      out.message = "cannot create the export directory " + directory.string() +
                    (ec ? " (" + ec.message() + ")" : "");
      return out;
    }

    for(const sim::CsvFile file : sim::csv_files())
    {
      const char *name = sim::csv_file_name(file);
      const std::filesystem::path path = directory / name;
      // BINARY, so the bytes on disk are the bytes the writer produced. A text
      // stream on Windows turns every '\n' into "\r\n", which would make the
      // app's export differ from `nse_cli`'s on that platform alone - and
      // `nse_cli` opens these with `std::ios::binary` for exactly this reason.
      std::ofstream stream(path, std::ios::binary);
      if(!stream)
      {
        out.message = "cannot write " + path.string();
        return out;
      }
      // THE ENGINE'S OWN DISPATCH (G5c-D5): one definition of which writer
      // fills which file, read here and in `nse_cli` both, so the two cannot
      // disagree about the contents of a name.
      sim::write_csv(stream, file, setup, result, request.mesh_axis,
                     request.mesh_index);
      stream.close();
      if(!stream)
      {
        // A WRITE THAT FAILED AT THE CLOSE IS A FAILURE, which is the rule
        // `cli_io` exists for one target over: a stream's error state may not
        // surface until the buffer is flushed, and a report that a full disk
        // silently truncated is worse than one that never appeared.
        out.message = "failed while writing " + path.string();
        return out;
      }
      out.files.emplace_back(name);
    }
    out.ok = true;
    return out;
  }
  catch(const std::exception &ex)
  {
    out.files.clear();
    out.ok = false;
    out.message = std::string("the export failed: ") + ex.what();
    return out;
  }
  catch(...)
  {
    // The same backstop the controller carries at both its fences, and for the
    // same reason: a fence with one hole in it holds until the day something
    // throws through the hole.
    out.files.clear();
    out.ok = false;
    out.message = "the export failed with an exception that is not a "
                  "std::exception";
    return out;
  }
}

} // namespace nse::app
