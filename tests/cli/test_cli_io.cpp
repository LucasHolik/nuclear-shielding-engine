// The CLI's I/O-failure policy (cli/src/cli_io.hpp), on every platform.
//
// This exists because the rule it pins - a failed write to the primary output
// stream is a FAILURE, not a success - was reachable only through a process
// case redirecting stdout to /dev/full, and /dev/full is a Linux device. macOS
// has none, Windows has none, so on two of the three platforms the project
// ships on, the rule was asserted by nothing. A streambuf that refuses to sync
// reproduces the same condition with no device, no shell and no redirection.
//
// The /dev/full process cases still exist and still matter: they prove main()
// actually ROUTES each command's exit through this function. These prove the
// function does the right thing once reached.

#include "cli_io.hpp"

#include <catch2/catch_test_macros.hpp>

#include <ostream>
#include <sstream>
#include <streambuf>
#include <string>

namespace
{

// A sink that accepts nothing: every route out of a stream fails. sync() is
// what flush() calls, and xsputn/overflow cover the writes that precede it, so
// a caller cannot get bytes through by any path.
class RefusingBuf : public std::streambuf
{
protected:
  int_type overflow(int_type) override { return traits_type::eof(); }
  std::streamsize xsputn(const char *, std::streamsize) override { return 0; }
  int sync() override { return -1; }
};

} // namespace

TEST_CASE("cli_io: a stream that took the bytes is not reported",
          "[cli][cli_io]")
{
  std::ostringstream out;
  std::ostringstream err;
  out << "a report";

  REQUIRE(nse::cli::flush_or_report(out, err));
  // Silence is the contract: a working stdout produces no diagnostic at all,
  // which is what "cli run under --quiet writes nothing to stderr" depends on.
  REQUIRE(err.str().empty());
  REQUIRE(out.good());
}

TEST_CASE("cli_io: a stream that could not be written is reported once",
          "[cli][cli_io]")
{
  RefusingBuf refusing;
  std::ostream out(&refusing);
  std::ostringstream err;
  out << "a report that goes nowhere";

  REQUIRE_FALSE(nse::cli::flush_or_report(out, err));

  // The exact line, exactly once, newline-terminated - it is what the two
  // /dev/full process cases match on, so a reword here must be a deliberate
  // change to both.
  REQUIRE(err.str() == "nse_cli: cannot write to standard output\n");

  // And the stream is LEFT failed on purpose, so anything main() writes after
  // this point is a no-op rather than a half-written report.
  REQUIRE_FALSE(out.good());
  out << "this must not reach anywhere";
  REQUIRE(err.str() == "nse_cli: cannot write to standard output\n");
}

TEST_CASE("cli_io: a stream already failed before the flush still reports",
          "[cli][cli_io]")
{
  // The realistic shape of a full disk: an earlier write already failed, and
  // the flush at the end of the command is where anyone notices. A check that
  // only looked at the flush's own return value would miss this.
  std::ostringstream out;
  std::ostringstream err;
  out.setstate(std::ios::badbit);

  REQUIRE_FALSE(nse::cli::flush_or_report(out, err));
  REQUIRE(err.str() == "nse_cli: cannot write to standard output\n");
}
