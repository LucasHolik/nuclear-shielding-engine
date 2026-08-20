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
//                    [--threads N] [--chunk C] [--quiet]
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
#include "nse/version.hpp"

#include <charconv>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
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
         "    --csv DIR      also write summary.csv, deposition.csv and\n"
         "                   <species>_spectrum.csv into DIR\n"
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
    else if(!arg.empty() && arg.front() == '-')
    {
      return usage("unknown option '" + std::string(arg) + "'");
    }
    else
    {
      return usage("unexpected argument '" + std::string(arg) + "'");
    }
  }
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
                   const nse::transport::Tallies &) override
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

bool write_csv(const std::filesystem::path &path,
               const nse::sim::RunSetup &setup,
               const nse::sim::RunResult &result, const char *which)
{
  std::ofstream out(path, std::ios::binary);
  if(!out)
  {
    std::cerr << "nse_cli: cannot write " << path.string() << '\n';
    return false;
  }
  const std::string_view kind = which;
  if(kind == "summary")
    nse::sim::write_summary_csv(out, setup, result);
  else if(kind == "deposition")
    nse::sim::write_deposition_csv(out, setup);
  else if(kind == "photon")
    nse::sim::write_spectrum_csv(out, setup,
                                 nse::transport::ParticleType::photon);
  else if(kind == "neutron")
    nse::sim::write_spectrum_csv(out, setup,
                                 nse::transport::ParticleType::neutron);
  else
    nse::sim::write_spectrum_csv(out, setup,
                                 nse::transport::ParticleType::electron);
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
    const std::pair<const char *, const char *> files[] = {
        {"summary", "summary.csv"},
        {"deposition", "deposition.csv"},
        {"photon", "photon_spectrum.csv"},
        {"neutron", "neutron_spectrum.csv"},
        {"electron", "electron_spectrum.csv"},
    };
    for(const auto &[which, name] : files)
      if(!write_csv(dir / name, *setup, result, which))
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
