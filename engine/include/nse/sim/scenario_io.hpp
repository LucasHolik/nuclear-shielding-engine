#pragma once

// Reading and writing `.nse` scenario files (Phase 9 D3 / G1-D7).
//
// The format is specified in docs/scenario_format.md, which was written and
// reviewed BEFORE this parser existed (the data_format.md discipline). This
// header implements exactly that document and nothing more; if the two ever
// disagree, the document is right.
//
// The reader is STRICT. An unknown key, an unknown section, a missing required
// key, a duplicate scalar key, a malformed number, a number no double can hold
// (too large, or small enough to round away to nothing - both are errors, not
// silent substitutions), or a version this build does not implement is a hard
// error carrying the 1-based line number and the offending text. It never
// guesses and never defaults silently (the Phase 0 loader precedent: never
// extrapolate, hard-error instead).
//
// The number GRAMMAR and that range rule are the format's own, not the host
// standard library's: num_get's differ between libstdc++ and libc++ in both
// directions, which made the same file mean two things (docs/scenario_format.md
// 1.1).
//
// SYNTAX is all this layer judges. Whether the radii increase, whether the
// source sits inside the geometry, whether a dose table covers the bins - those
// are semantics and belong to sim::validate(). One rule set each, no overlap.
//
// The writer emits the CANONICAL form: fixed section order, fixed key order,
// every key explicit, LF newlines, doubles at 17 significant digits through a
// classic-locale stream. write(read(f)) == f byte for byte on canonical files,
// and read(write(s)) == s field for field with every double bit-identical for
// every `s` that validate() accepts — the qualifier matters, because the THREE
// things a file cannot express are validate() rules precisely so that this
// holds (docs/scenario_format.md 5):
//   * surrounding whitespace in a text field (values are trimmed on read);
//   * a non-finite double outside the three keys that admit `inf`;
//   * a shell holding BOTH a preset name and an inline composition — the
//     writer emits only the preset, so the composition would be dropped.
// The first two throw on read-back; the third comes back as a different
// scenario, quietly, which is the worse shape.

#include "nse/sim/scenario.hpp"

#include <cstddef>
#include <filesystem>
#include <iosfwd>
#include <stdexcept>
#include <string>

namespace nse::sim
{

// The only format version this build implements. Adding an optional key or a
// new section keeps this at 1 (the reader always ships with the writer);
// removing a key, renaming one, or changing a value's meaning bumps it.
inline constexpr unsigned kScenarioFormatVersion = 1;

// A syntax error in a scenario file. what() reads
// "<origin>:<line>: <detail>", which is what a CLI or a GUI should print
// verbatim.
class ScenarioSyntaxError : public std::runtime_error
{
public:
  ScenarioSyntaxError(std::string origin, std::size_t line,
                      std::string detail);

  // 1-based line number, or 0 when the problem is the file as a whole.
  std::size_t line() const { return line_; }
  const std::string &detail() const { return detail_; }
  const std::string &origin() const { return origin_; }

private:
  std::string origin_;
  std::size_t line_;
  std::string detail_;
};

// Parse a scenario. `origin` is the name the error messages carry (a path, or
// something like "<memory>" for a string). Throws ScenarioSyntaxError.
Scenario read_scenario(std::istream &in, const std::string &origin);
Scenario read_scenario(const std::string &text, const std::string &origin);
// Opens in binary mode (the reader owns newline handling) and throws
// ScenarioSyntaxError with line 0 when the file cannot be read.
Scenario read_scenario_file(const std::filesystem::path &path);

// Emit the canonical form. The stream is imbued with the classic locale for
// the duration, so a process-wide comma-decimal locale cannot leak in.
void write_scenario(std::ostream &out, const Scenario &scenario);
std::string write_scenario(const Scenario &scenario);
// Opens in binary mode so the LF newlines survive on Windows. Throws
// std::runtime_error when the file cannot be written.
void write_scenario_file(const std::filesystem::path &path,
                         const Scenario &scenario);

} // namespace nse::sim
