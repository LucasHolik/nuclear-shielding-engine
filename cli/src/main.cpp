// nse_cli — the headless front end (Phase 9 D14 / G1-D10).
//
// A third top-level target beside the engine and the GUI, linking nse::engine
// ONLY. It exists for three reasons:
//
//   1. numbers can leave the tool without a screenshot (the CSV export lives
//      in nse::sim::report, so the Results panel will emit the same bytes);
//   2. a scenario can be validated and canonicalised without launching a GUI;
//   3. it builds and RUNS in CI - in the NSE_BUILD_APP=OFF job, and in the
//      build-test job on all three OSes - so the exact run path the GUI drives
//      is exercised headlessly. That is the answer to "how do you test a GUI
//      phase". The three-OS half matters on its own: `print` is compared byte
//      for byte, and Windows is the one platform where that can fail.
//
// Commands:
//   nse_cli run FILE [--histories N] [--seed S] [--data-dir P] [--csv DIR]
//                    [--threads N] [--chunk C] [--mesh-slice AXIS:INDEX]
//                    [--quiet]
//   nse_cli validate FILE [--data-dir P]
//   nse_cli print FILE
//
// Exit codes: 0 ok, 1 the scenario file could not be read or parsed, the run
// failed, or output could not be written; 2 usage; 3 scenario invalid. A
// SYNTAX error is a 1 and a SEMANTIC one a 3, because the reader and
// validate() are one rule set each with no overlap (scenario_io.hpp) and only
// the second has a list of problems to print.
// `run` prints progress to STDERR and results to STDOUT, so
// `nse_cli run ... > out.txt` is clean.

#include "cli_io.hpp"

#include "nse/data/data_set.hpp"
#include "nse/sim/report.hpp"
#include "nse/sim/run_options.hpp"
#include "nse/sim/run_setup.hpp"
#include "nse/sim/scenario.hpp"
#include "nse/sim/scenario_io.hpp"
#include "nse/sim/simulation.hpp"
#include "nse/tally/mesh_tally.hpp"
#include "nse/transport/track_recorder.hpp"
#include "nse/version.hpp"

#include <charconv>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

namespace
{

constexpr int kOk = 0;
constexpr int kFailure = 1;
constexpr int kUsage = 2;
constexpr int kInvalid = 3;

int usage(std::string_view message = {})
{
  if(!message.empty())
    std::cerr << "nse_cli: " << message << "\n\n";
  std::cerr
      << "usage: nse_cli <command> [options]\n"
         "\n"
         "  run FILE       run a scenario and report tallies and dose\n"
         "    --histories N  override the scenario's history count\n"
         "    --seed S       override the scenario's RNG seed\n"
         "    --data-dir P   nuclear-data directory (contains processed/)\n"
         "    --csv DIR      also write summary.csv, deposition.csv,\n"
         "                   <species>_spectrum.csv, mesh_slice.csv and\n"
         "                   tracks.csv into DIR. Every one is written\n"
         "                   whatever the scenario asked for: a switched-off\n"
         "                   tally or recorder changes a file's contents,\n"
         "                   never the file list.\n"
         "    --mesh-slice AXIS:INDEX\n"
         "                   which plane of the mesh tally mesh_slice.csv\n"
         "                   holds: x, y or z and a 0-based voxel index\n"
         "                   (default z and the middle plane). Needs --csv\n"
         "                   and a scenario whose [tally.mesh] is on.\n"
         "    --threads N    workers including this one (default 1; 0 means\n"
         "                   every core). Changes the wall clock, never the\n"
         "                   answer.\n"
         "    --chunk C      histories per chunk (default 1024). CHANGES THE\n"
         "                   ARITHMETIC'S GROUPING, never the physics: it\n"
         "                   picks the order the partial sums fold in, so\n"
         "                   the last ulps of every error bar follow it.\n"
         "    --quiet        suppress the progress lines on stderr\n"
         "\n"
         "  validate FILE  report every semantic problem, one per line\n"
         "    --data-dir P   nuclear-data directory\n"
         "\n"
         "  print FILE     re-emit the scenario in canonical form\n"
         "\n"
         "exit codes: 0 ok, 1 unreadable/unparsable scenario, failed run or\n"
         "            failed output, 2 usage, 3 scenario invalid\n";
  return kUsage;
}

// Resolve the data directory: --data-dir wins, then NSE_DATA_DIR, then the
// compile-time default (the repo's data/) - the app's order. `flag` is empty
// only when --data-dir was not given at all: an empty --data-dir VALUE is
// refused in parse_options rather than silently meaning "unset".
std::filesystem::path resolve_data_dir(const std::string &flag)
{
  if(!flag.empty())
    return flag;
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
  const char *env = std::getenv("NSE_DATA_DIR");
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
  if(env != nullptr)
    return env;
#ifdef NSE_DATA_DIR
  return NSE_DATA_DIR;
#else
  return "data";
#endif
}

bool parse_u64(std::string_view text, std::uint64_t &out)
{
  if(text.empty())
    return false;
  for(char c : text)
    if(c < '0' || c > '9')
      return false;
  const auto [ptr, ec] =
      std::from_chars(text.data(), text.data() + text.size(), out);
  return ec == std::errc() && ptr == text.data() + text.size();
}

// The largest `--threads` this tool accepts. An accepted but absurd thread
// count is a RESOURCE failure rather than a usage one and would arrive as
// something unhelpful: workers are capped by the CHUNK COUNT and by nothing
// else (G2-D6), so `--threads 100000 --chunk 1 --histories 1000000` really does
// ask the engine for 100000 threads. Refused at parse with a stated bound, the
// way `--chunk 0` is, rather than capped silently - a tool that quietly runs
// something other than what it was asked cannot be told from one that did what
// it was asked. It is also the narrowing check: RunOptions::threads is
// `unsigned` and the parser reads a uint64.
constexpr std::uint64_t kMaxThreads = 1024;

struct Options
{
  std::string file;
  std::string data_dir;
  std::string csv_dir;
  bool quiet = false;
  bool has_histories = false;
  std::uint64_t histories = 0;
  bool has_seed = false;
  std::uint64_t seed = 0;
  // --mesh-slice. The axis and index are held SEPARATELY from "was the flag
  // given", because the default plane (z, nz/2) is not knowable at parse time:
  // it depends on the mesh, which is in the scenario the parser has not read.
  bool has_mesh_slice = false;
  nse::sim::MeshAxis mesh_axis = nse::sim::MeshAxis::z;
  std::uint64_t mesh_index = 0;
  // THE ABSENT FLAG CHANGES NOTHING (G2c, resolving D14 against G2-D13): the
  // defaults are the ENGINE'S defaults, taken from the struct rather than
  // copied out of it, so a tool run without --threads or --chunk does exactly
  // what it did before either flag existed - one thread, chunk 1024, the wall
  // clock of every existing CI step unchanged. `--threads 0` is the documented
  // opt-in to every core; a headless tool that took them all by default is the
  // kind of default a shared CI box notices.
  nse::sim::RunOptions run;
};

// Returns kOk when parsing succeeded, else the exit code to return.
//
// `allow_data_dir` is false for `print`, which never opens a library: a flag
// that is accepted and silently does nothing is worse than one that says so, so
// it is refused by name and told why rather than taken and ignored. (That was
// the argument --threads was carried on until G2c, where the engine grew the
// threads and the flag became a real one.)
int parse_options(int argc, char **argv, int first, Options &out,
                  bool allow_run_flags, bool allow_data_dir)
{
  for(int i = first; i < argc; ++i)
  {
    const std::string_view arg = argv[i];
    // Set when a flag's value was present but unusable, so the refusal can
    // name the token it refused rather than only the flag (D-H).
    bool saw_offender = false;
    std::string offender;
    // The next argument is this flag's VALUE, and it has to look like one.
    // Taking whatever came next made two flags silently inert, which is the
    // shape this tool rejects everywhere else (see --data-dir on `print`):
    //   * an EMPTY value disabled the flag it was meant to configure -
    //     `--csv ""` ran, wrote no CSV and said nothing, and `--data-dir ""`
    //     fell through to the compile-time default;
    //   * a value starting with '-' is a mistyped flag, not a path -
    //     `--csv --quiet` made a directory named "--quiet" AND dropped
    //     --quiet.
    // A path that really does begin with '-' is still reachable as './-name'.
    const auto value = [&](std::string &slot) {
      if(i + 1 >= argc)
        return false;
      const std::string_view next = argv[++i];
      if(next.empty() || next.front() == '-')
      {
        saw_offender = true;
        offender = next;
        return false;
      }
      slot = next;
      return true;
    };
    // "<flag> needs <what>", plus the offending token when there was one.
    const auto needs = [&](std::string_view what) {
      std::string message = std::string(arg) + " needs " + std::string(what);
      if(saw_offender)
        message += offender.empty() ? ", got an empty value"
                                    : ", got '" + offender + "'";
      return usage(message);
    };
    if(allow_data_dir && arg == "--data-dir")
    {
      if(!value(out.data_dir))
        return needs("a path");
    }
    else if(arg == "--data-dir")
    {
      return usage("--data-dir does not apply to 'print', which reads no "
                   "nuclear data");
    }
    else if(allow_run_flags && arg == "--csv")
    {
      if(!value(out.csv_dir))
        return needs("a directory");
    }
    else if(allow_run_flags && arg == "--quiet")
    {
      out.quiet = true;
    }
    else if(allow_run_flags && arg == "--histories")
    {
      std::string text;
      if(!value(text))
        return needs("a non-negative integer");
      if(!parse_u64(text, out.histories))
      {
        saw_offender = true;
        offender = text;
        return needs("a non-negative integer");
      }
      out.has_histories = true;
    }
    else if(allow_run_flags && arg == "--seed")
    {
      std::string text;
      if(!value(text))
        return needs("a non-negative integer");
      if(!parse_u64(text, out.seed))
      {
        saw_offender = true;
        offender = text;
        return needs("a non-negative integer");
      }
      out.has_seed = true;
    }
    else if(allow_run_flags && arg == "--threads")
    {
      // Inside allow_run_flags with the rest, which it was NOT while it was
      // being refused: `validate FILE --threads 4` used to reach the refusal
      // and come back with a message about stage G2, where every other run-only
      // flag on a non-run command is "unknown option".
      std::string text;
      std::uint64_t threads = 0;
      if(!value(text))
        return needs("a non-negative integer");
      if(!parse_u64(text, threads))
      {
        saw_offender = true;
        offender = text;
        return needs("a non-negative integer");
      }
      if(threads > kMaxThreads)
        return usage("--threads must be at most " +
                     std::to_string(kMaxThreads) + ", got '" + text +
                     "' (0 means every core)");
      out.run.threads = static_cast<unsigned>(threads);
    }
    else if(allow_run_flags && arg == "--chunk")
    {
      // Zero is refused HERE rather than left to the engine, which throws
      // std::invalid_argument for it - that arrives through the run's catch as
      // exit 1 and "run failed", where every other bad flag VALUE in this tool
      // is a usage error.
      std::string text;
      if(!value(text))
        return needs("a positive integer");
      if(!parse_u64(text, out.run.chunk) || out.run.chunk == 0)
      {
        saw_offender = true;
        offender = text;
        return needs("a positive integer");
      }
    }
    else if(allow_run_flags && arg == "--mesh-slice")
    {
      // AXIS:INDEX, refused at parse for every shape that is not one - an
      // unknown axis, a missing colon, a non-integer index, an empty or
      // leading-dash value - all through the same value()/needs() helpers
      // every other flag uses, and all exit 2. The index is range-checked
      // later, against the mesh, which is the only place its bound exists.
      std::string text;
      if(!value(text))
        return needs("AXIS:INDEX, e.g. z:4");
      const std::size_t colon = text.find(':');
      const std::string_view axis =
          colon == std::string::npos ? std::string_view{}
                                     : std::string_view(text).substr(0, colon);
      if(axis == "x")
        out.mesh_axis = nse::sim::MeshAxis::x;
      else if(axis == "y")
        out.mesh_axis = nse::sim::MeshAxis::y;
      else if(axis == "z")
        out.mesh_axis = nse::sim::MeshAxis::z;
      else
      {
        saw_offender = true;
        offender = text;
        return needs("an axis of x, y or z followed by ':' and a 0-based "
                     "voxel index");
      }
      if(!parse_u64(text.substr(colon + 1), out.mesh_index))
      {
        saw_offender = true;
        offender = text;
        return needs("a 0-based voxel index after the ':'");
      }
      out.has_mesh_slice = true;
    }
    else if(!arg.empty() && arg.front() == '-')
    {
      return usage("unknown option '" + std::string(arg) + "'");
    }
    else
    {
      return usage("unexpected argument '" + std::string(arg) + "'");
    }
  }
  // --mesh-slice SELECTS A PLANE OF A FILE, so without --csv there is no file
  // and the flag parsed and did nothing. That is the defect the value() helper
  // was written for, one level up: a tool that quietly does something other
  // than what it was asked cannot be told from one that did what it was asked.
  if(out.has_mesh_slice && out.csv_dir.empty())
    return usage("--mesh-slice selects which plane of the mesh goes into "
                 "mesh_slice.csv, so it needs --csv DIR");
  return kOk;
}

// Progress on stderr, ONE LINE PER UPDATE and no carriage return (G2-D13,
// deciding the shape the plan left open).
//
// A `\r` bar is right on a terminal and is a single 4000-character line in a CI
// log, which is where this tool spends most of its life: it is the headless
// front end, every existing CI step runs it with its stderr captured to a file,
// and a run driven from a terminal still reads perfectly well as a short list
// of lines. So: lines, on the stream the results are NOT on, suppressed
// entirely by
// --quiet.
//
// The throttle is the one thing this differs from RunOptions' default on. At
// 0.25 s a 20-second cask run is ~80 lines of log for a number a reader glances
// at; at 1 s it is ~20. The engine's default is for a GUI progress bar, which
// wants the finer cadence.
//
// HOW MANY OF THESE ARRIVE IS NOT DETERMINISTIC and nothing here should depend
// on it (G2-O7): above one thread the cadence is a race. Only the FINAL call is
// pinned, and it is the one that carries the run's own numbers - which is why
// the last line printed always says the whole history count, even for a run
// short enough that the throttle suppressed every other call.
class StderrProgress final : public nse::sim::RunObserver
{
public:
  void on_progress(const nse::sim::RunProgress &p,
                   const nse::transport::Tallies &,
                   const nse::transport::Instrumentation &) override
  {
    std::cerr << "  progress : " << p.histories_done << " / "
              << p.histories_requested << " histories, " << p.chunks_done
              << " / " << p.chunks_total << " chunks, " << p.seconds << " s"
              << (p.cancelled ? " (cancelled)" : "") << '\n';
  }
};

// Flush stdout and report whether it took the bytes. The CSV path already
// checked its stream; this is the same check on the stream that carries the
// tool's PRIMARY output. Returns kOk or kFailure.
//
// The policy itself lives in cli_io.cpp so it can be unit-tested on every
// platform (see the header): what stays here is the mapping onto this tool's
// exit-code table, which is main.cpp's to own.
int flush_stdout()
{
  return nse::cli::flush_or_report(std::cout, std::cerr) ? kOk : kFailure;
}

// Read a scenario, printing a syntax error to stderr on failure.
bool load(const std::string &path, nse::sim::Scenario &out)
{
  try
  {
    out = nse::sim::read_scenario_file(path);
    return true;
  }
  catch(const nse::sim::ScenarioSyntaxError &ex)
  {
    std::cerr << ex.what() << '\n';
    return false;
  }
}

int command_print(const std::string &path)
{
  nse::sim::Scenario scenario;
  if(!load(path, scenario))
    return kFailure;
  // Straight to stdout, byte for byte what write_scenario_file would produce,
  // so `nse_cli print f | diff - f` is the canonical-form check CI runs.
  //
  // Windows text-mode stdout would translate every '\n' into CRLF and break
  // that byte comparison, which is precisely the portability bug the check
  // exists to catch - so `print` puts stdout into binary mode first. Only
  // `print` does: the report is prose, and CRLF is right for a console there.
#if defined(_WIN32)
  std::cout.flush();
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  std::cout << nse::sim::write_scenario(scenario);
  return flush_stdout();
}

int command_validate(const Options &options)
{
  nse::sim::Scenario scenario;
  if(!load(options.file, scenario))
    return kFailure;
  const nse::data::DataSet data(resolve_data_dir(options.data_dir));
  const std::vector<std::string> problems = nse::sim::validate(scenario, data);
  for(const std::string &problem : problems)
    std::cout << problem << '\n';
  if(problems.empty())
    std::cout << options.file << ": valid\n";
  // A failed write outranks the verdict: a truncated problem list read as
  // "valid" would be worse than either exit code on its own.
  if(const int io = flush_stdout(); io != kOk)
    return io;
  return problems.empty() ? kOk : kInvalid;
}

// How many voxels the chosen axis has, and the middle plane along it. Both
// are questions only the compiled mesh can answer, which is why the flag's
// range check happens after the scenario is read rather than at parse.
//
// THE APP DEFAULTS TO THE SAME PLANE AND ASSERTS IT RATHER THAN SHARING THIS
// (Phase 9 G5d-D8), which is the one place that decision does not follow
// G3c-D11's "one definition, both readers call it". `nse_cli` links the engine
// and `nse_cli_io` and NOT `nse_app_core` (G5-Q1), so a shared home would have
// to be the engine - a third engine change in a stage that has declared two,
// for one division - and the two sides do not take the same input: this reads a
// compiled `MeshGrid`, the app's reads the plane counts its snapshot already
// carries. So a case in tests/app/ asserts the app's default index equals this
// one for the committed cask, and an export at each side's default differs in
// `seconds` and in nothing else. Same argument `mebibytes` above makes for
// keeping its own rendering, one seam over.
struct MeshPlane
{
  std::size_t count = 0; // voxels along the sliced axis
  std::size_t middle = 0;
};

MeshPlane mesh_plane(const nse::tally::MeshGrid &grid, nse::sim::MeshAxis axis)
{
  const std::size_t n = axis == nse::sim::MeshAxis::x   ? grid.nx()
                        : axis == nse::sim::MeshAxis::y ? grid.ny()
                                                        : grid.nz();
  return {n, n / 2};
}

const char *axis_name(nse::sim::MeshAxis axis)
{
  return axis == nse::sim::MeshAxis::x   ? "x"
         : axis == nse::sim::MeshAxis::y ? "y"
                                         : "z";
}

// A byte count as MiB, e.g. "1.5 MiB". One decimal, because the figures this
// renders are single-digit where the mesh's are hundreds.
//
// SPELLED HERE RATHER THAN REUSED FROM tally::accumulator_mebibytes, and it is
// a decision rather than an oversight. That function renders a count of
// ACCUMULATORS - it multiplies by kBytesPerAccumulator, which a recorder has
// none of - so the only way to share it is to change the tally layer, and G4's
// scope fence (G4-D14) puts every tally, the accumulator included, out of this
// stage's reach. Two DIFFERENT figures rendered in the same unit is a far
// weaker coupling than one figure computed twice, which is what G3c-D11 is
// about: the arithmetic each figure follows has exactly one home, and only the
// rendering of a byte count as "N MiB" happens in both. Unifying it is a
// tally-layer change and belongs to whatever stage next opens that file.
//
// AND IT WOULD BE A CHOICE THERE, NOT A MERGE, which is worth saying so that
// nobody arrives at it expecting a no-op: the two do not produce the same
// string. accumulator_mebibytes rounds to a WHOLE number of MiB, which is right
// for a mesh's hundreds; this one keeps a decimal, because 1600000 bytes is
// 1.5259 MiB and "2 MiB" is the wrong answer at a recorder's size. Unifying on
// either spelling changes the other caller's user-facing output.
//
// Through the classic locale for the reason every CSV column is: a GUI process
// may have imbued a comma-decimal global locale, and this is a diagnostic a
// user reads beside a number they typed.
std::string mebibytes(double bytes)
{
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::fixed << std::setprecision(1) << bytes / (1024.0 * 1024.0)
      << " MiB";
  return out.str();
}

// Open one file of the `--csv` set and let the ENGINE fill it.
//
// THE FILE LIST AND THE DISPATCH ARE NOT HERE ANY MORE (Phase 9 G5c-D5), and
// what is left is the only half that was ever the CLI's: opening a stream and
// saying which path could not be written. Until G5c this function held a chain
// of string comparisons and the caller below held a seven-entry table of
// (kind, filename), and the two were one statement in two places - which came
// apart once already, appending a file to the table without a branch here and
// producing a file with the right NAME and another file's contents, at exit 0,
// with every check in the tree green. The chain's last branch existed to catch
// that AT RUNTIME. It is now unreachable by construction: `nse::sim::write_csv`
// is a switch over `nse::sim::CsvFile` with no `default:`, so a file added
// without a writer is a BUILD failure here and in the app both, rather than a
// refusal one of them prints.
bool write_csv_file(const std::filesystem::path &path,
                    const nse::sim::RunSetup &setup,
                    const nse::sim::RunResult &result, nse::sim::CsvFile which,
                    nse::sim::MeshAxis mesh_axis, std::size_t mesh_index)
{
  std::ofstream out(path, std::ios::binary);
  if(!out)
  {
    std::cerr << "nse_cli: cannot write " << path.string() << '\n';
    return false;
  }
  nse::sim::write_csv(out, which, setup, result, mesh_axis, mesh_index);
  return static_cast<bool>(out);
}

int command_run(const Options &options)
{
  nse::sim::Scenario scenario;
  if(!load(options.file, scenario))
    return kFailure;
  if(options.has_histories)
    scenario.histories = options.histories;
  if(options.has_seed)
    scenario.seed = options.seed;

  const nse::data::DataSet data(resolve_data_dir(options.data_dir));
  const std::vector<std::string> problems = nse::sim::validate(scenario, data);
  if(!problems.empty())
  {
    for(const std::string &problem : problems)
      std::cerr << options.file << ": " << problem << '\n';
    return kInvalid;
  }

  std::unique_ptr<nse::sim::RunSetup> setup;
  try
  {
    setup = nse::sim::compile(scenario, data);
  }
  catch(const std::exception &ex)
  {
    std::cerr << "nse_cli: " << ex.what() << '\n';
    return kFailure;
  }

  // --mesh-slice's SECOND refusal, and the reason it is here rather than at
  // parse: the bound is the mesh's own, and the mesh only exists once the
  // scenario has been read and compiled. Still exit 2 and not 3 - nothing
  // about the scenario is invalid, the flag is - and still BEFORE the run, so
  // a user does not pay for the transport to be told they typed z:40.
  const nse::tally::MeshTally *mesh = setup->tallies().mesh();
  std::size_t mesh_index = 0;
  if(mesh != nullptr)
  {
    const MeshPlane plane = mesh_plane(mesh->grid(), options.mesh_axis);
    // COMPARED IN THE FLAG'S OWN WIDTH, before it is narrowed to the
    // std::size_t the grid indexes with. On a machine where size_t is the
    // narrower of the two, an index above SIZE_MAX would truncate and land
    // INSIDE the mesh, so a user who typed a plane that does not exist would
    // silently be handed a different one - which is the same defect
    // scenario_io.cpp's count_value guards the same step against, and the one
    // this flag's nine refusals exist to rule out.
    if(options.has_mesh_slice &&
       options.mesh_index >= static_cast<std::uint64_t>(plane.count))
      return usage("--mesh-slice " + std::string(axis_name(options.mesh_axis)) +
                   ":" + std::to_string(options.mesh_index) +
                   " is past this mesh, which is " +
                   std::to_string(mesh->grid().nx()) + " x " +
                   std::to_string(mesh->grid().ny()) + " x " +
                   std::to_string(mesh->grid().nz()) + " voxels, so " +
                   axis_name(options.mesh_axis) + " runs 0 to " +
                   std::to_string(plane.count - 1));
    mesh_index = options.has_mesh_slice
                     ? static_cast<std::size_t>(options.mesh_index)
                     : plane.middle;
  }
  else if(options.has_mesh_slice)
  {
    return usage("--mesh-slice was given but " + options.file +
                 " has no mesh tally: its [tally.mesh] section is missing or "
                 "has enabled = false");
  }

  nse::sim::RunOptions opts = options.run;
  StderrProgress progress;
  if(!options.quiet)
  {
    opts.observer = &progress;
    opts.observer_interval_seconds = 1.0;
    std::cerr << "running '" << scenario.name << "': " << scenario.histories
              << " histories, seed " << scenario.seed << "\n"
              << "  data     : " << data.directory().string() << '\n'
              << "  cells    : " << setup->navigator().num_cells()
              << ", materials: " << setup->material_count() << '\n'
              << "  reduction: chunk " << opts.chunk << ", threads "
              << opts.threads << (opts.threads == 0 ? " (every core)" : "")
              << '\n';
    // A MESHED RUN SAYS WHAT IT WILL COST, because a mesh is the first tally
    // whose size is part of the design and the number a user needs is the
    // WHOLE-RUN one: the reduction allocates one copy per pool slot as well as
    // the master, so a 78 MiB mesh is 860 MiB on eight threads.
    //
    // SINCE G5d THE WHOLE FIGURE COMES OFF `sim::run_footprint` (G5d-D5), and
    // that is what this commit is for. The GUI refuses a run over a memory
    // budget and has to answer BEFORE compile(), so the arithmetic moved to the
    // spec side; the figure a user is refused with, the figure they are told
    // before a run and the number the pool actually allocates are now one
    // definition with three readers, which is G3c-D11's rule applied to the
    // reader G3c-D11 could not have. What is still read off the COMPILED mesh
    // here is its SHAPE - the grid and the bin count - which is a description
    // and not a cost.
    const nse::sim::RunFootprint footprint =
        nse::sim::run_footprint(scenario, opts);
    const std::uint64_t copies = footprint.copies;
    if(mesh != nullptr)
    {
      // THE RENDERING IS STILL THE TALLY LAYER'S: accumulator_mebibytes is the
      // same function MeshTally's cap refusal quotes, so the number a user is
      // refused with and the number they are told before a run cannot drift
      // apart the day an accumulator's size changes. It takes a COUNT of
      // accumulators, which is why the footprint hands one back beside its two
      // byte figures.
      const double accumulators =
          static_cast<double>(footprint.mesh_accumulators);
      std::cerr << "  mesh     : " << mesh->grid().nx() << " x "
                << mesh->grid().ny() << " x " << mesh->grid().nz()
                << " voxels x " << mesh->bins() << " bin"
                << (mesh->bins() == 1 ? "" : "s") << ", "
                << footprint.mesh_accumulators << " accumulators ("
                << nse::tally::accumulator_mebibytes(accumulators)
                << " per tally, "
                << nse::tally::accumulator_mebibytes(
                       accumulators * static_cast<double>(copies))
                << " across " << copies << " copies)\n";
    }
    // AND A RECORDING RUN SAYS THE SAME THING, under its OWN condition rather
    // than as part of the mesh's. Until G4e this arithmetic did not exist and
    // the only memory line there was sat inside `if(mesh != nullptr)`, so a
    // scenario that recorded tracks and had no mesh printed nothing at all
    // about what it was about to reserve - which is the one case where the
    // recorder is the whole of the run's footprint.
    //
    // TWO ROUNDINGS AND TWO LINES, which is why the footprint carries the mesh
    // and the recorder separately: this one keeps a decimal, because 1600000
    // bytes is 1.5 MiB and "2 MiB" is the wrong answer at a recorder's size.
    if(const nse::transport::TrackRecorder *recorder = setup->recorder();
       recorder != nullptr)
    {
      const nse::transport::TrackCaps &caps = recorder->caps();
      const double bytes = footprint.track_bytes_per_copy;
      std::cerr << "  tracks   : histories under " << caps.max_histories << ", "
                << caps.max_vertices << " vertices (" << mebibytes(bytes)
                << " per recorder, "
                << mebibytes(bytes * static_cast<double>(copies)) << " across "
                << copies << " copies)\n";
    }
  }

  nse::sim::RunResult result;
  try
  {
    result = nse::sim::make_simulation(*setup).run(scenario.histories, opts);
  }
  catch(const std::exception &ex)
  {
    std::cerr << "nse_cli: run failed: " << ex.what() << '\n';
    return kFailure;
  }
  if(!options.quiet)
    std::cerr << "  done in " << result.seconds << " s\n";

  nse::sim::write_report(std::cout, *setup, result);
  if(const int io = flush_stdout(); io != kOk)
    return io;

  if(!options.csv_dir.empty())
  {
    const std::filesystem::path dir(options.csv_dir);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    // THE SET AND THE NAMES ARE THE ENGINE'S (G5c-D5), so this loop cannot
    // disagree with the Results panel's export about which files a `--csv`
    // directory holds - there is one list and both read it. Every file is
    // written whatever the scenario asked for: a switched-off tally, a
    // scenario with no mesh (G3c-D7) or one that recorded no tracks (G4-D13)
    // changes a file's CONTENTS to a header and no rows, never the file list,
    // because a directory whose shape depends on the scenario is one every
    // consumer downstream has to special-case.
    for(const nse::sim::CsvFile which : nse::sim::csv_files())
      if(!write_csv_file(dir / nse::sim::csv_file_name(which), *setup, result,
                         which, options.mesh_axis, mesh_index))
        return kFailure;
    if(!options.quiet)
      std::cerr << "  csv written to " << dir.string() << '\n';
  }
  return kOk;
}

} // namespace

int main(int argc, char **argv)
{
  if(argc < 2)
    return usage();
  const std::string_view command = argv[1];
  if(command == "--help" || command == "-h" || command == "help")
  {
    // Asking for help is not a usage error.
    usage();
    return kOk;
  }
  if(command == "--version")
  {
    std::cout << "nse_cli " << nse::version() << '\n';
    return kOk;
  }
  if(command != "run" && command != "validate" && command != "print")
    return usage("unknown command '" + std::string(command) + "'");
  if(argc < 3)
    return usage("'" + std::string(command) + "' needs a scenario file");

  Options options;
  options.file = argv[2];
  const int parsed = parse_options(argc, argv, 3, options,
                                   /*allow_run_flags=*/command == "run",
                                   /*allow_data_dir=*/command != "print");
  if(parsed != kOk)
    return parsed;

  try
  {
    if(command == "print")
      return command_print(options.file);
    if(command == "validate")
      return command_validate(options);
    return command_run(options);
  }
  catch(const std::exception &ex)
  {
    // Nothing above should reach here, but a CLI must never abort on an
    // exception the way a test binary may.
    std::cerr << "nse_cli: " << ex.what() << '\n';
    return kFailure;
  }
}
