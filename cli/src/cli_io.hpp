#pragma once

// The CLI's I/O-failure policy, as a linkable seam rather than a static in
// main.cpp.
//
// WHY THIS IS ITS OWN FILE. The rule it holds - "a failed write to the primary
// output stream is exit 1, not success" - can only be reached from a test if
// the write actually fails, and the only OS handle that reliably accepts an
// open and then fails every write is /dev/full, which is a LINUX device. macOS
// has none and Windows has none, so as a static in main.cpp this policy was
// testable on exactly one of the three platforms the project ships on. Behind a
// seam it takes any std::ostream, so a streambuf whose sync() fails exercises
// it identically everywhere, with no device at all.
//
// The /dev/full process cases in tests/CMakeLists.txt stay: they prove the
// WIRING - that main() actually routes each command's exit through here - which
// a unit test on this function cannot see. This file is the policy; those are
// the plumbing.

#include <iosfwd>

namespace nse::cli
{

// Flush `out` and report whether it took the bytes. Without this a full disk or
// a failing device is silent: the report or the canonical form is truncated and
// the process still exits 0, which the exit-code table calls success.
//
// Returns true when `out` is still good. On failure writes exactly
// "nse_cli: cannot write to standard output\n" to `err` and returns false, and
// deliberately LEAVES `out` in its failed state - every later `out <<` is then
// a no-op, so nothing half-writes on the way out and that one line is all the
// user sees.
bool flush_or_report(std::ostream &out, std::ostream &err);

} // namespace nse::cli
