#include "nse/sim/scenario_io.hpp"

#include "sim/classic_locale.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <initializer_list>
#include <iomanip>
#include <ios>
#include <istream>
#include <limits>
#include <locale>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

namespace nse::sim
{

ScenarioSyntaxError::ScenarioSyntaxError(std::string origin, std::size_t line,
                                         std::string detail)
    : std::runtime_error(origin + ":" +
                         (line == 0 ? std::string("") : std::to_string(line)) +
                         (line == 0 ? " " : ": ") + detail),
      origin_(std::move(origin)), line_(line), detail_(std::move(detail))
{}

namespace
{

// --- lexical helpers -------------------------------------------------------

std::string_view trim(std::string_view s)
{
  const auto is_space = [](char c) { return c == ' ' || c == '\t'; };
  while(!s.empty() && is_space(s.front()))
    s.remove_prefix(1);
  while(!s.empty() && is_space(s.back()))
    s.remove_suffix(1);
  return s;
}

// What a scan of a `double` token yields: whether it IS one, and how big it
// is, both decided from the text alone.
struct ScannedReal
{
  bool valid = false; // matches the grammar in docs/scenario_format.md 1.1
  bool zero = true;   // no significant digit, so the value is exactly 0
  long magnitude = 0; // decimal exponent of the first significant digit:
                      // 1.5e3 -> 3, 0.004 -> -3. Meaningless when `zero`.
};

// The format's own grammar for a `double` (docs/scenario_format.md 1.1): an
// optional sign, digits with an optional '.', an optional decimal exponent.
// Written out here rather than left to `istringstream >> double`, because
// num_get's grammar is neither the same across standard libraries nor stated
// by the standard in enough detail to rely on: libc++'s accepts a C99 hex
// float ("0x10" -> 16) where libstdc++'s does not, and a scenario file has to
// mean one thing on every platform we ship a CI leg for. `inf` is handled
// before this is reached - it is a value, not a spelling of a decimal.
//
// The magnitude comes from the same single pass because the caller needs it
// for the range question, and needs it from the TEXT: see parse_real.
ScannedReal scan_real(std::string_view s)
{
  ScannedReal out;
  std::size_t i = 0;
  if(i < s.size() && (s[i] == '+' || s[i] == '-'))
    ++i;

  const auto digit_run = [&] {
    const std::size_t from = i;
    while(i < s.size() && s[i] >= '0' && s[i] <= '9')
      ++i;
    return s.substr(from, i - from);
  };

  const std::string_view whole = digit_run();
  std::string_view fraction;
  if(i < s.size() && s[i] == '.')
  {
    ++i;
    fraction = digit_run();
  }
  if(whole.empty() && fraction.empty())
    return out; // "", "-", ".", ".e3"

  long exponent = 0;
  if(i < s.size() && (s[i] == 'e' || s[i] == 'E'))
  {
    ++i;
    const bool negative = i < s.size() && s[i] == '-';
    if(i < s.size() && (s[i] == '+' || s[i] == '-'))
      ++i;
    const std::string_view written = digit_run();
    if(written.empty())
      return out; // "1e", "1e+"
    for(const char c : written)
      if(exponent < 1000000) // saturating: nothing near this is representable
        exponent = exponent * 10 + (c - '0');
    if(negative)
      exponent = -exponent;
  }
  if(i != s.size())
    return out; // trailing anything: "1.0abc", "0x10", "1 0"

  out.valid = true;
  // The decimal place of the first significant digit: in "123.45" the '1' sits
  // at 10^2 (length - 1 - index), in "0.004" the '4' sits at 10^-3.
  for(std::size_t p = 0; p < whole.size(); ++p)
    if(whole[p] != '0')
    {
      out.zero = false;
      out.magnitude = static_cast<long>(whole.size() - 1 - p) + exponent;
      return out;
    }
  for(std::size_t q = 0; q < fraction.size(); ++q)
    if(fraction[q] != '0')
    {
      out.zero = false;
      out.magnitude = -static_cast<long>(q + 1) + exponent;
      return out;
    }
  return out; // valid, and exactly zero
}

// write_scenario(ostream &) promises locale independence in its header; the
// guard that keeps it is shared with report.cpp, which makes the same promise
// (sim/classic_locale.hpp).
using detail::ImbueClassic;

// A double, written so it round-trips bit-exactly, through a classic-locale
// stream (never printf: a GUI process may have imbued a comma-decimal global
// locale, and %.17g would honour it).
std::string format_double(double v)
{
  if(std::isinf(v) && v > 0.0)
    return "inf";
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::setprecision(17) << std::defaultfloat << v;
  return out.str();
}

// --- the raw section/entry model -------------------------------------------

struct Entry
{
  std::string key;
  std::string value;
  std::size_t line = 0;
};

struct RawSection
{
  std::string name;
  std::size_t line = 0;
  std::vector<Entry> entries;
};

// Everything a parse needs to report a problem against one file.
class Cursor
{
public:
  explicit Cursor(std::string origin) : origin_(std::move(origin)) {}

  [[noreturn]] void fail(std::size_t line, const std::string &detail) const
  {
    throw ScenarioSyntaxError(origin_, line, detail);
  }

private:
  std::string origin_;
};

// `const char *const`, not `const char *`: the const has to reach the POINTERS
// and not just the characters, or this is an array of writable pointers at
// namespace scope - one object every worker thread shares (D16). Same spelling
// as chunk_partial.cpp's slot-name table, and for the same reason.
constexpr const char *const kSectionNames[] = {
    "scenario",
    "shell",
    "shell.material",
    "source",
    "physics",
    "vr",
    "tally",
    "tally.flux.photon",
    "tally.flux.neutron",
    "tally.flux.electron",
    "tally.mesh",
    "tracks",
};

bool known_section(std::string_view name)
{
  for(const char *n : kSectionNames)
    if(name == n)
      return true;
  return false;
}

// ADDING A CAP TO `transport::TrackCaps` MUST BREAK THIS BUILD until this file
// carries a key for it, and the guard is here because this TU is the one that
// holds BOTH halves of the format - the reader below and the writer at the foot
// of the file.
//
// `sim::TrackSpec` holds a TrackCaps whole rather than restating its fields
// (scenario.hpp), which is what stops compile() transposing two caps - and the
// price of that is exactly this drift: a fourth cap would become a Scenario
// field with no key in the .nse format, so it would be written by nobody, read
// by nobody, and come back as its default. NO EXISTING TEST WOULD SEE IT. The
// round-trip cases compare a written scenario against the one read back, and
// both sides would hold the same default; validate() has no rule to fail; the
// byte-exact fixed point still holds, because the writer and examples/cask.nse
// would agree about a key neither has. The only visible symptom would be a GUI
// setting a cap that silently did not survive a save.
//
// Spelled as the SUM OF THE MEMBERS rather than as a magic number, so it says
// which three fields it is counting, and follows chunk_partial.hpp's two
// assertions over `transport::Tallies` and `transport::Instrumentation` - the
// same idiom against the same class of defect, a wiring struct growing a slot
// nobody taught the layer above about.
static_assert(sizeof(transport::TrackCaps) ==
                  sizeof(std::uint64_t) + 2 * sizeof(std::size_t),
              "transport::TrackCaps grew or lost a cap: give it a key in this "
              "file's [tracks] reader AND writer, a range rule beside R31 "
              "(engine/src/sim/scenario_validate.cpp), a line in section 3.10 "
              "of docs/scenario_format.md, and a value in the round-trip "
              "fixture - then update this assertion. A cap with no key is a "
              "scenario field that no file can carry and no test can see.");

// AND THE SAME GUARD OVER `sim::TrackSpec` ITSELF, which is the half the
// assertion above cannot see. A cap added to TrackCaps and a field added to
// TrackSpec are the SAME drift under two spellings - a scenario field with no
// key, written by nobody and read by nobody - and plan_finished.txt's G4d
// record says so
// when it calls them one edit. Only one of the two was being refused: a
// `record_secondaries` on TrackSpec was driven through the whole suite and left
// all 662 cases green, for every reason the paragraph above gives.
//
// IT IS NOT A `sizeof`, AND THAT IS THE POINT RATHER THAN A DIFFERENCE IN
// TASTE. TrackCaps is three integers with no padding, so any member added to it
// grows it and a size assertion is exact. TrackSpec is a `bool` followed by a
// TrackCaps, so it carries seven bytes of padding after `enabled` and a second
// `bool` field lands INSIDE them - `sizeof` stays 32 and a size assertion sees
// nothing at all. Measured, not assumed. A structured binding names EVERY
// non-static member of an aggregate, so it fails on a field of any width,
// padding or none; the cost is that the arity failure is the compiler's own
// diagnostic on the line below rather than this message, which is why the
// instruction is written here beside it.
constexpr bool track_spec_fields_all_have_keys()
{
  const auto &[enabled, caps] = TrackSpec{};
  return !enabled && caps == transport::TrackCaps{};
}
static_assert(track_spec_fields_all_have_keys(),
              "sim::TrackSpec grew, lost or re-defaulted a field: give it a "
              "key in this file's [tracks] reader AND writer, a rule beside "
              "R31 (engine/src/sim/scenario_validate.cpp), a line in section "
              "3.10 of docs/scenario_format.md, and a value in the round-trip "
              "fixture (tests/engine/sim/test_scenario_io.cpp) - then name it "
              "in the binding above. A field with no key is a scenario field "
              "that no file can carry and no test can see.");

// --- value parsers ---------------------------------------------------------
// Every one takes the entry so a failure can name the key, the offending text
// and the line.

class ValueReader
{
public:
  ValueReader(const Cursor &cursor, const Entry &entry)
      : cursor_(cursor), entry_(entry)
  {}

  [[noreturn]] void bad(const std::string &what) const
  {
    cursor_.fail(entry_.line, "key '" + entry_.key + "': " + what + " (got '" +
                                  entry_.value + "')");
  }

  std::string string_value() const { return entry_.value; }

  bool boolean() const
  {
    if(entry_.value == "true")
      return true;
    if(entry_.value == "false")
      return false;
    bad("expected 'true' or 'false'");
  }

  std::uint64_t integer() const
  {
    if(entry_.value.empty())
      bad("expected a decimal integer");
    for(char c : entry_.value)
      if(c < '0' || c > '9')
        bad("expected a decimal integer (digits only, no sign)");
    std::uint64_t v = 0;
    const char *first = entry_.value.data();
    const char *last = first + entry_.value.size();
    const auto [ptr, ec] = std::from_chars(first, last, v);
    if(ec != std::errc() || ptr != last)
      bad("integer does not fit in 64 bits");
    return v;
  }

  // `allow_inf` is true for exactly the three documented keys whose "no
  // limit" state is +inf. NaN and -inf are never legal anywhere.
  double real(bool allow_inf = false) const
  {
    return parse_real(entry_.value, allow_inf);
  }

  core::Vec3 vec3() const
  {
    const std::vector<std::string> parts = split(entry_.value);
    if(parts.size() != 3)
      bad("expected three comma-separated numbers");
    return {parse_real(parts[0], false), parse_real(parts[1], false),
            parse_real(parts[2], false)};
  }

  std::vector<double> list() const
  {
    std::vector<double> out;
    if(trim(entry_.value).empty())
      return out;
    for(const std::string &p : split(entry_.value))
      out.push_back(parse_real(p, false));
    return out;
  }

  std::vector<int> int_list() const
  {
    std::vector<int> out;
    if(trim(entry_.value).empty())
      return out;
    for(const std::string &p : split(entry_.value))
    {
      if(p.empty())
        bad("empty entry in an integer list");
      for(char c : p)
        if(c < '0' || c > '9')
          bad("expected a comma-separated list of decimal integers");
      std::uint64_t v = 0;
      const auto [ptr, ec] = std::from_chars(p.data(), p.data() + p.size(), v);
      if(ec != std::errc() || ptr != p.data() + p.size() ||
         v > static_cast<std::uint64_t>(std::numeric_limits<int>::max()))
        bad("integer out of range");
      out.push_back(static_cast<int>(v));
    }
    return out;
  }

  // One of a fixed set of identifiers; the message lists them all.
  template <class T, std::size_t N>
  T enumeration(const std::pair<const char *, T> (&options)[N]) const
  {
    for(const auto &[name, value] : options)
      if(entry_.value == name)
        return value;
    std::string known;
    for(const auto &[name, value] : options)
    {
      (void)value;
      known += (known.empty() ? "" : ", ");
      known += name;
    }
    bad("expected one of: " + known);
  }

private:
  std::vector<std::string> split(const std::string &s) const
  {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while(true)
    {
      const std::size_t comma = s.find(',', start);
      const std::string_view piece =
          comma == std::string::npos
              ? std::string_view(s).substr(start)
              : std::string_view(s).substr(start, comma - start);
      parts.emplace_back(trim(piece));
      if(comma == std::string::npos)
        break;
      start = comma + 1;
    }
    return parts;
  }

  double parse_real(const std::string &text, bool allow_inf) const
  {
    if(text.empty())
      bad("expected a number");
    if(text == "inf")
    {
      if(!allow_inf)
        bad("'inf' is legal only for electron_w_cut_MeV, electron_k_cut_MeV "
            "and electron_s_max");
      return std::numeric_limits<double>::infinity();
    }
    // Reject every other spelling of a non-finite value up front, so the
    // stream never gets the chance to accept "nan", "-inf" or "INF".
    std::string lowered = text;
    std::transform(
        lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char c) {
          return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        });
    if(lowered.find("inf") != std::string::npos ||
       lowered.find("nan") != std::string::npos)
      bad("not a finite number");

    // The GRAMMAR is ours, checked before the stream ever sees the text
    // (docs/scenario_format.md 1.1). Delegating it to the host's `num_get`
    // makes what a scenario file MEANS depend on which standard library the
    // build used: libc++ accepts a C99 hex float, so `energy_MeV = 0x10`
    // reads as 16 MeV there and is refused here.
    const ScannedReal scanned = scan_real(text);
    if(!scanned.valid)
      bad("expected a number");

    std::istringstream in(text);
    in.imbue(std::locale::classic());
    double v = 0.0;
    in >> v;
    // BEFORE any peek(): at end of input peek() constructs a failed sentry and
    // sets failbit ITSELF, so the conversion's own verdict has to be taken
    // first. The previous single condition `in.fail() || in.peek() != eof`
    // depended on short-circuit evaluation for that; splitting it does not.
    const bool conversion_failed = in.fail();
    if(!conversion_failed && in.peek() != std::char_traits<char>::eof())
      bad("expected a number"); // unreachable via decimal_real, kept as a belt

    // The text is a well-formed real, so a failure here is a MAGNITUDE
    // question - and which magnitudes the host reports is the second half of
    // the same portability problem: libc++ forwards every strtod ERANGE as
    // failbit, and POSIX leaves it up to the C library whether a SUBNORMAL
    // result sets ERANGE ("may"), which glibc does. Measured with libc++ on
    // glibc: `weight_cutoff = 1e-320` is a hard "expected a number" there and a
    // subnormal under libstdc++. Decide it once, in our own terms:
    //   * a magnitude no double can hold is a hard error, like an integer that
    //     does not fit (S9) - it is a number, so saying "expected a number"
    //     tells the user nothing;
    //   * so is one too SMALL to hold, for the symmetric reason: a value that
    //     rounds all the way to zero is not the number that was written, and a
    //     file that means zero spells it `0`.
    // WHICH of the two a failure was is decided from the TEXT, not from the
    // value the failed conversion happened to leave behind - that value is
    // numeric_limits::max() under one library ([facet.num.get.virtuals]) and
    // strtod's own +-inf under another, and a third could leave anything at
    // all. It needs no guessing: the grammar already passed, so a failure is a
    // range failure, and a number whose leading digit sits at or above 10^308
    // is the only kind that can be too LARGE (DBL_MAX is 1.79e308).
    if(conversion_failed && !scanned.zero && scanned.magnitude >= 308)
      bad("number too large for a double; the largest magnitude a scenario "
          "file can carry is about 1.8e308");

    // The small end needs no threshold of its own, which is why there is no
    // constant here to argue about: the boundary is where the number stops
    // existing. A written value with a significant digit that comes back as
    // exactly zero lost EVERY digit of what it said, and -0.0 == 0.0 catches
    // the negative side. Ordinary rounding is untouched - 1e-320 is a real
    // (subnormal) value and loads as itself, exactly as 0.1 loads as the
    // nearest double to 0.1.
    if(!scanned.zero && v == 0.0)
      bad("number too small for a double; it rounds to zero, and a scenario "
          "file that means zero spells it '0' (the smallest magnitude one can "
          "carry is about 4.9e-324)");
    return v;
  }

  const Cursor &cursor_;
  const Entry &entry_;
};

// Reads one section's keys against the fixed set the section admits.
//
// The unknown-key sweep (S4) runs FIRST, in the constructor, deliberately: a
// mistyped key would otherwise surface as "missing required key 'roulette'"
// pointing at the section header, when what the user wants to be told is
// "unknown key 'rouletteish'" pointing at the line they typed.
class SectionReader
{
public:
  SectionReader(const Cursor &cursor, const RawSection &section,
                std::initializer_list<const char *> allowed)
      : cursor_(cursor), section_(section)
  {
    for(const Entry &e : section_.entries)
    {
      bool ok = false;
      for(const char *key : allowed)
        if(e.key == key)
        {
          ok = true;
          break;
        }
      if(!ok)
        cursor_.fail(e.line, "unknown key '" + e.key + "' in section [" +
                                 section_.name + "]");
    }
  }

  ValueReader require(const char *key) const
  {
    for(const Entry &e : section_.entries)
      if(e.key == key)
        return ValueReader(cursor_, e);
    cursor_.fail(section_.line, "section [" + section_.name +
                                    "] is missing required key '" +
                                    std::string(key) + "'");
  }

  bool has(const char *key) const
  {
    for(const Entry &e : section_.entries)
      if(e.key == key)
        return true;
    return false;
  }

private:
  const Cursor &cursor_;
  const RawSection &section_;
};

// --- enum tables (shared by the reader and the writer) ---------------------

const std::pair<const char *, SourceKind> kSourceKinds[] = {
    {"point_isotropic", SourceKind::point_isotropic},
    {"pencil_beam", SourceKind::pencil_beam},
};
const std::pair<const char *, transport::ParticleType> kSpecies[] = {
    {"photon", transport::ParticleType::photon},
    {"electron", transport::ParticleType::electron},
    {"positron", transport::ParticleType::positron},
    {"neutron", transport::ParticleType::neutron},
};
const std::pair<const char *, SpectrumKind> kSpectra[] = {
    {"mono", SpectrumKind::mono},
    {"watt", SpectrumKind::watt},
};
const std::pair<const char *, CouplingMode> kCouplings[] = {
    {"kerma", CouplingMode::kerma},
    {"coupled", CouplingMode::coupled},
};
const std::pair<const char *, transport::MsModel> kMsModels[] = {
    {"goudsmit_saunderson", transport::MsModel::goudsmit_saunderson},
    {"highland", transport::MsModel::highland},
};
const std::pair<const char *, data::FractionKind> kFractionKinds[] = {
    {"atom", data::FractionKind::atom},
    {"weight", data::FractionKind::weight},
};
const std::pair<const char *, data::neutron::ThermalLaw> kThermalLaws[] = {
    {"none", data::neutron::ThermalLaw::none},
    {"h_in_h2o", data::neutron::ThermalLaw::h_in_h2o},
    {"h_in_ch2", data::neutron::ThermalLaw::h_in_ch2},
};
const std::pair<const char *, MeshSpecies> kMeshSpecies[] = {
    {"any", MeshSpecies::any},
    {"photon", MeshSpecies::photon},
    {"neutron", MeshSpecies::neutron},
    {"electron", MeshSpecies::electron},
};
const std::pair<const char *, tally::MeshMode> kMeshModes[] = {
    {"response_weighted", tally::MeshMode::ResponseWeighted},
    {"energy_binned", tally::MeshMode::EnergyBinned},
};

// The writer's half of the tables above. It takes the KEY as well, because the
// only interesting thing it can do is fail, and a failure has to say where.
//
// There is no placeholder for a value the table does not hold. It used to
// return "?", which is a spelling no reader accepts, so a Scenario carrying an
// enum value outside its table - `static_cast<ParticleType>(4)`, or a
// ParticleType that GAINS a fourth species without a row here - was written to
// a file that could never be read back, silently, and write_scenario_file
// truncated the user's existing file to write it. validate()'s R24 refuses
// such a scenario first, in the user's terms; this is the backstop for a
// caller who did not ask, and it is loud on purpose.
template <class T, std::size_t N>
const char *name_of(const char *key,
                    const std::pair<const char *, T> (&options)[N], T value)
{
  for(const auto &[name, v] : options)
    if(v == value)
      return name;
  throw std::invalid_argument(
      "cannot write scenario: key '" + std::string(key) + "' holds the value " +
      std::to_string(static_cast<long long>(
          static_cast<std::underlying_type_t<T>>(value))) +
      ", which the .nse format has no spelling for (sim::validate() reports "
      "this before it reaches the writer).");
}

// --- the parse -------------------------------------------------------------

std::vector<RawSection> tokenise(const std::string &text, const Cursor &cursor)
{
  // S1: ASCII only, anywhere, including comments.
  {
    std::size_t line = 1;
    for(char raw : text)
    {
      if(static_cast<unsigned char>(raw) > 0x7f)
        cursor.fail(line, "non-ASCII byte; scenario files are ASCII only");
      if(raw == '\n')
        ++line;
    }
  }

  std::vector<RawSection> sections;
  bool version_seen = false;
  std::size_t line_no = 0;
  std::size_t start = 0;

  while(start <= text.size())
  {
    const std::size_t newline = text.find('\n', start);
    std::string_view raw =
        newline == std::string::npos
            ? std::string_view(text).substr(start)
            : std::string_view(text).substr(start, newline - start);
    ++line_no;
    // Tolerate ONE trailing CR per line, so a file that has been through a
    // Windows editor still loads.
    if(!raw.empty() && raw.back() == '\r')
      raw.remove_suffix(1);
    const std::string_view content = trim(raw);

    if(newline == std::string::npos && content.empty() && start >= text.size())
      break;

    if(!content.empty() && content.front() != '#')
    {
      if(content.front() == '[')
      {
        if(content.back() != ']')
          cursor.fail(line_no, "malformed section header '" +
                                   std::string(content) + "'");
        const std::string name(trim(content.substr(1, content.size() - 2)));
        if(!version_seen)
          cursor.fail(line_no,
                      "format_version must be the first non-comment line");
        if(!known_section(name))
          cursor.fail(line_no, "unknown section '[" + name + "]'");
        sections.push_back({name, line_no, {}});
      }
      else
      {
        const std::size_t equals = content.find('=');
        if(equals == std::string_view::npos)
          cursor.fail(line_no, "expected 'key = value', got '" +
                                   std::string(content) + "'");
        const std::string key(trim(content.substr(0, equals)));
        const std::string value(trim(content.substr(equals + 1)));
        if(key.empty())
          cursor.fail(line_no, "empty key");

        if(!version_seen)
        {
          // S10: format_version, first, and a version we implement.
          if(key != "format_version")
            cursor.fail(line_no, "the first non-comment line must be "
                                 "'format_version = " +
                                     std::to_string(kScenarioFormatVersion) +
                                     "', got '" + key + "'");
          const Entry entry{key, value, line_no};
          const std::uint64_t version = ValueReader(cursor, entry).integer();
          if(version != kScenarioFormatVersion)
            cursor.fail(line_no, "unsupported format_version " +
                                     std::to_string(version) +
                                     "; this build implements version " +
                                     std::to_string(kScenarioFormatVersion) +
                                     " only");
          version_seen = true;
        }
        else if(sections.empty())
        {
          cursor.fail(line_no,
                      "key '" + key + "' appears before any [section]");
        }
        else
        {
          // S5: a duplicate scalar key within one section instance.
          for(const Entry &e : sections.back().entries)
            if(e.key == key)
              cursor.fail(line_no, "duplicate key '" + key + "' in section [" +
                                       sections.back().name +
                                       "] (first seen "
                                       "on line " +
                                       std::to_string(e.line) + ")");
          sections.back().entries.push_back({key, value, line_no});
        }
      }
    }

    if(newline == std::string::npos)
      break;
    start = newline + 1;
  }

  if(!version_seen)
    cursor.fail(0, "no 'format_version' line; this is not a scenario file");
  return sections;
}

// A voxel count or an accumulator cap, as the std::size_t the engine indexes
// with. The format's `int` is a uint64 (section 1.1) and on every platform
// this project ships a CI leg for the two are the same width; the
// `if constexpr` is what makes that a CHECKED assumption rather than an
// assumed one, and it costs nothing where it is true.
std::size_t count_value(const ValueReader &v)
{
  const std::uint64_t raw = v.integer();
  if constexpr(sizeof(std::size_t) < sizeof(std::uint64_t))
  {
    if(raw > static_cast<std::uint64_t>(static_cast<std::size_t>(-1)))
      v.bad("count is larger than this machine can index");
  }
  return static_cast<std::size_t>(raw);
}

void read_inline_material(const Cursor &cursor, const RawSection &section,
                          data::MaterialComposition &out)
{
  SectionReader r(cursor, section,
                  {"name", "fraction_kind", "elements", "fractions",
                   "density_g_cm3", "thermal_law"});
  out.name = r.require("name").string_value();
  out.kind = r.require("fraction_kind").enumeration(kFractionKinds);
  const ValueReader elements = r.require("elements");
  const ValueReader fractions = r.require("fractions");
  const std::vector<int> z = elements.int_list();
  const std::vector<double> f = fractions.list();
  if(z.size() != f.size())
    fractions.bad("'fractions' has " + std::to_string(f.size()) +
                  " entries but 'elements' has " + std::to_string(z.size()));
  out.fractions.clear();
  for(std::size_t i = 0; i < z.size(); ++i)
    out.fractions.emplace_back(z[i], f[i]);
  out.density_g_cm3 = r.require("density_g_cm3").real();
  out.thermal_law = r.require("thermal_law").enumeration(kThermalLaws);
}

} // namespace

Scenario read_scenario(const std::string &text, const std::string &origin)
{
  const Cursor cursor(origin);
  const std::vector<RawSection> sections = tokenise(text, cursor);

  // Locate the one-shot sections and collect the shells in file order.
  const RawSection *scenario_section = nullptr;
  const RawSection *source_section = nullptr;
  const RawSection *physics_section = nullptr;
  const RawSection *vr_section = nullptr;
  const RawSection *tally_section = nullptr;
  const RawSection *flux_photon = nullptr;
  const RawSection *flux_neutron = nullptr;
  const RawSection *flux_electron = nullptr;
  // OPTIONAL, unlike every other one-shot section (G3-D10). It still goes
  // through once() - a file carrying it twice is as broken as one carrying two
  // [vr] sections - but it is not in the require_section list below, and that
  // is the whole of the additive promise: a version-1 file written before this
  // section existed loads with the mesh at its defaults.
  const RawSection *mesh_section = nullptr;
  // OPTIONAL for the same reason and under the same promise (G4-D12): a
  // version-1 file written before the recorder existed loads with recording
  // off. It is the SECOND such section, which is why the two are named together
  // in docs/scenario_format.md 3 rather than the mesh being called "the
  // optional one".
  const RawSection *tracks_section = nullptr;
  struct RawShell
  {
    const RawSection *shell = nullptr;
    const RawSection *material = nullptr;
  };
  std::vector<RawShell> shells;

  const auto once = [&](const RawSection *&slot, const RawSection &s) {
    if(slot != nullptr)
      cursor.fail(s.line, "section [" + s.name +
                              "] appears more than once (first on line " +
                              std::to_string(slot->line) + ")");
    slot = &s;
  };

  constexpr std::size_t kNoShell = static_cast<std::size_t>(-1);
  std::size_t last_shell_index = kNoShell;
  for(std::size_t i = 0; i < sections.size(); ++i)
  {
    const RawSection &s = sections[i];
    if(s.name == "scenario")
      once(scenario_section, s);
    else if(s.name == "source")
      once(source_section, s);
    else if(s.name == "physics")
      once(physics_section, s);
    else if(s.name == "vr")
      once(vr_section, s);
    else if(s.name == "tally")
      once(tally_section, s);
    else if(s.name == "tally.flux.photon")
      once(flux_photon, s);
    else if(s.name == "tally.flux.neutron")
      once(flux_neutron, s);
    else if(s.name == "tally.flux.electron")
      once(flux_electron, s);
    else if(s.name == "tally.mesh")
      once(mesh_section, s);
    else if(s.name == "tracks")
      once(tracks_section, s);
    else if(s.name == "shell")
    {
      shells.push_back({&s, nullptr});
      last_shell_index = i;
    }
    else // shell.material
    {
      // S12: it must immediately follow its [shell], with nothing between.
      if(last_shell_index == kNoShell || i != last_shell_index + 1)
        cursor.fail(s.line, "[shell.material] must immediately follow a "
                            "[shell] section");
      shells.back().material = &s;
    }
  }

  const auto require_section = [&](const RawSection *s, const char *name) {
    if(s == nullptr)
      cursor.fail(0, "missing required section [" + std::string(name) + "]");
    return s;
  };
  require_section(scenario_section, "scenario");
  require_section(source_section, "source");
  require_section(physics_section, "physics");
  require_section(vr_section, "vr");
  require_section(tally_section, "tally");
  require_section(flux_photon, "tally.flux.photon");
  require_section(flux_neutron, "tally.flux.neutron");
  require_section(flux_electron, "tally.flux.electron");
  if(shells.empty())
    cursor.fail(0, "a scenario needs at least one [shell] section");

  Scenario out;

  {
    SectionReader r(cursor, *scenario_section, {"name", "seed", "histories"});
    out.name = r.require("name").string_value();
    out.seed = r.require("seed").integer();
    out.histories = r.require("histories").integer();
  }

  for(const RawShell &raw : shells)
  {
    ShellSpec shell;
    SectionReader r(cursor, *raw.shell,
                    {"label", "material", "outer_radius_cm", "half_height_cm",
                     "importance"});
    shell.label = r.require("label").string_value();
    // S13: exactly one of the two material forms.
    const bool named = r.has("material");
    if(named && raw.material != nullptr)
      cursor.fail(raw.material->line,
                  "shell names a preset material AND carries an inline "
                  "[shell.material] section; use exactly one");
    if(!named && raw.material == nullptr)
      cursor.fail(raw.shell->line,
                  "shell has neither a 'material' key nor an inline "
                  "[shell.material] section");
    if(named)
    {
      const ValueReader material = r.require("material");
      shell.material.preset = material.string_value();
      // An EMPTY `material` is neither form: the value model spells "inline"
      // as an empty preset name, so without this the shell would silently
      // become an inline material the user never wrote, and validate() would
      // report three problems about a section that is not in the file. Part
      // of S13 - exactly one of the two forms, said where it is typed.
      if(shell.material.preset.empty())
        material.bad("names a preset material, so it cannot be empty; drop "
                     "the key and add an inline [shell.material] section "
                     "instead");
    }
    else
      read_inline_material(cursor, *raw.material, shell.material.inline_spec);
    shell.outer_radius_cm = r.require("outer_radius_cm").real();
    shell.half_height_cm = r.require("half_height_cm").real();
    shell.importance = r.require("importance").real();
    out.shells.push_back(std::move(shell));
  }

  {
    SectionReader r(cursor, *source_section,
                    {"kind", "species", "spectrum", "energy_MeV", "watt_a_MeV",
                     "watt_b_per_MeV", "watt_e_max_MeV", "position_cm",
                     "direction"});
    out.source.kind = r.require("kind").enumeration(kSourceKinds);
    out.source.species = r.require("species").enumeration(kSpecies);
    out.source.spectrum = r.require("spectrum").enumeration(kSpectra);
    out.source.energy_MeV = r.require("energy_MeV").real();
    out.source.watt_a_MeV = r.require("watt_a_MeV").real();
    out.source.watt_b_per_MeV = r.require("watt_b_per_MeV").real();
    out.source.watt_e_max_MeV = r.require("watt_e_max_MeV").real();
    out.source.position = r.require("position_cm").vec3();
    out.source.direction = r.require("direction").vec3();
  }

  {
    SectionReader r(
        cursor, *physics_section,
        {"photon_cascade", "coupling", "neutrons", "energy_cutoff_MeV",
         "production_cutoff_MeV", "electron_w_cut_MeV", "electron_k_cut_MeV",
         "electron_f_max", "electron_ms", "electron_ms_model", "electron_s_max",
         "electron_mu_cut", "electron_exact_boundaries", "electron_straggling",
         "electron_in_flight_annihilation"});
    PhysicsSpec &p = out.physics;
    p.photon_cascade = r.require("photon_cascade").boolean();
    p.coupling = r.require("coupling").enumeration(kCouplings);
    p.neutrons = r.require("neutrons").boolean();
    p.energy_cutoff_MeV = r.require("energy_cutoff_MeV").real();
    p.production_cutoff_MeV = r.require("production_cutoff_MeV").real();
    // The three keys that admit `inf` - it IS their documented "no limit"
    // state: the two Class II thresholds produce no discrete secondary, and
    // s_max caps no step (transport_loop.hpp).
    p.electrons.w_cut_MeV = r.require("electron_w_cut_MeV").real(true);
    p.electrons.k_cut_MeV = r.require("electron_k_cut_MeV").real(true);
    p.electrons.f_max = r.require("electron_f_max").real();
    p.electrons.ms = r.require("electron_ms").boolean();
    p.electrons.ms_model =
        r.require("electron_ms_model").enumeration(kMsModels);
    p.electrons.s_max = r.require("electron_s_max").real(true);
    p.electrons.mu_cut = r.require("electron_mu_cut").real();
    p.electrons.exact_boundaries =
        r.require("electron_exact_boundaries").boolean();
    p.electrons.straggling = r.require("electron_straggling").boolean();
    p.electrons.in_flight_annihilation =
        r.require("electron_in_flight_annihilation").boolean();
  }

  {
    SectionReader r(cursor, *vr_section,
                    {"implicit_capture", "roulette", "roulette_weight",
                     "roulette_survival", "weight_cutoff"});
    out.vr.implicit_capture = r.require("implicit_capture").boolean();
    out.vr.roulette = r.require("roulette").boolean();
    out.vr.roulette_weight = r.require("roulette_weight").real();
    out.vr.roulette_survival = r.require("roulette_survival").real();
    out.vr.weight_cutoff = r.require("weight_cutoff").real();
  }

  {
    SectionReader r(cursor, *tally_section, {"deposition"});
    out.tallies.deposition = r.require("deposition").boolean();
  }

  const auto read_flux = [&](const RawSection &s, FluxTallySpec &spec) {
    SectionReader r(cursor, s, {"enabled", "edges_MeV", "dose_table"});
    spec.enabled = r.require("enabled").boolean();
    spec.edges_MeV = r.require("edges_MeV").list();
    spec.dose_table = r.require("dose_table").string_value();
  };
  read_flux(*flux_photon, out.tallies.photon);
  read_flux(*flux_neutron, out.tallies.neutron);
  read_flux(*flux_electron, out.tallies.electron);

  // OPTIONAL ON READ, COMPLETE WHEN PRESENT (docs/scenario_format.md 3.9): the
  // section may be absent, and then every field keeps the default the struct
  // gives it - but a section that IS there is held to the same "every key
  // required" rule as the rest of the file. A half-specified mesh would be a
  // second, weaker shape of the format for no gain.
  if(mesh_section != nullptr)
  {
    SectionReader r(cursor, *mesh_section,
                    {"enabled", "species", "mode", "lo_cm", "hi_cm", "nx", "ny",
                     "nz", "edges_MeV", "dose_table", "max_accumulators"});
    MeshTallySpec &m = out.tallies.mesh;
    m.enabled = r.require("enabled").boolean();
    m.species = r.require("species").enumeration(kMeshSpecies);
    m.mode = r.require("mode").enumeration(kMeshModes);
    m.lo_cm = r.require("lo_cm").vec3();
    m.hi_cm = r.require("hi_cm").vec3();
    m.nx = count_value(r.require("nx"));
    m.ny = count_value(r.require("ny"));
    m.nz = count_value(r.require("nz"));
    m.edges_MeV = r.require("edges_MeV").list();
    m.dose_table = r.require("dose_table").string_value();
    m.max_accumulators = count_value(r.require("max_accumulators"));
  }

  // OPTIONAL ON READ, COMPLETE WHEN PRESENT (docs/scenario_format.md 3.10),
  // exactly as [tally.mesh] above is - and it carries no enum, no double and no
  // text, so a bool and three counts are the whole of it. The RANGE of those
  // counts is validate()'s R31, not the reader's: a `0` here is a well-formed
  // integer, and "which values mean something" is the other rule set's half of
  // the split this format keeps everywhere else (docs/scenario_format.md 2).
  if(tracks_section != nullptr)
  {
    SectionReader r(
        cursor, *tracks_section,
        {"enabled", "max_histories", "max_vertices_per_track", "max_vertices"});
    TrackSpec &t = out.tracks;
    t.enabled = r.require("enabled").boolean();
    t.caps.max_histories = r.require("max_histories").integer();
    t.caps.max_vertices_per_track =
        count_value(r.require("max_vertices_per_track"));
    t.caps.max_vertices = count_value(r.require("max_vertices"));
  }

  return out;
}

Scenario read_scenario(std::istream &in, const std::string &origin)
{
  std::ostringstream buffer;
  buffer << in.rdbuf();
  return read_scenario(buffer.str(), origin);
}

Scenario read_scenario_file(const std::filesystem::path &path)
{
  // A DIRECTORY opens successfully (POSIX lets it, and libstdc++'s filebuf
  // does) and then reads as nothing, so without this it arrived at the parser
  // as an empty document and came back "no 'format_version' line; this is not
  // a scenario file" - true of a directory, and not what the user needs told.
  std::error_code ec;
  if(std::filesystem::is_directory(path, ec))
    throw ScenarioSyntaxError(path.string(), 0,
                              "is a directory, not a scenario file");
  std::ifstream in(path, std::ios::binary);
  if(!in)
    throw ScenarioSyntaxError(path.string(), 0, "cannot open scenario file");

  std::ostringstream buffer;
  buffer << in.rdbuf();
  // An I/O error part-way through would otherwise be parsed as though the file
  // simply ended there. (failbit alone is not it: inserting ZERO characters
  // sets it, which is just an empty file.)
  if(in.bad())
    throw ScenarioSyntaxError(path.string(), 0, "cannot read scenario file");
  return read_scenario(buffer.str(), path.string());
}

// --- the writer ------------------------------------------------------------

void write_scenario(std::ostream &out, const Scenario &s)
{
  const ImbueClassic classic(out);

  // Sections and keys in the order docs/scenario_format.md section 5 fixes.
  // '\n' rather than std::endl throughout: the writer always emits LF and the
  // caller opened the stream in binary mode.
  //
  // An empty value is written `key =`, with NO trailing space, so that no line
  // of a canonical file ever ends in whitespace. The reader trims, so the two
  // spellings mean the same thing to it; what differs is everything else that
  // touches the file. `git apply --whitespace=fix` (what `git am` does by
  // default) and any editor set to strip trailing whitespace on save silently
  // rewrite `dose_table = ` to `dose_table =`, and the byte-exact guarantee
  // (docs/scenario_format.md 5) is then broken by a tool nobody thought of as
  // editing the file - including on examples/cask.nse, whose two empty values
  // git's own `diff --check` flags as trailing-whitespace errors.
  const auto kv = [&out](const char *key, const std::string &value) {
    out << key << " =";
    if(!value.empty())
      out << ' ' << value;
    out << '\n';
  };
  const auto kd = [&kv](const char *key, double v) {
    kv(key, format_double(v));
  };
  const auto kb = [&kv](const char *key, bool v) {
    kv(key, v ? "true" : "false");
  };
  const auto klist = [&kv](const char *key, const std::vector<double> &v) {
    std::string joined;
    for(std::size_t i = 0; i < v.size(); ++i)
      joined += (i == 0 ? "" : ", ") + format_double(v[i]);
    kv(key, joined);
  };
  const auto kvec = [&kv](const char *key, const core::Vec3 &v) {
    kv(key, format_double(v.x) + ", " + format_double(v.y) + ", " +
                format_double(v.z));
  };

  // std::to_string, not the stream's num_put: a caller-imbued locale must
  // not be able to slip a thousands separator into the version stamp.
  out << "format_version = " << std::to_string(kScenarioFormatVersion)
      << "\n\n";

  out << "[scenario]\n";
  kv("name", s.name);
  kv("seed", std::to_string(s.seed));
  kv("histories", std::to_string(s.histories));

  for(const ShellSpec &shell : s.shells)
  {
    out << "\n[shell]\n";
    kv("label", shell.label);
    if(!shell.material.preset.empty())
      kv("material", shell.material.preset);
    kd("outer_radius_cm", shell.outer_radius_cm);
    kd("half_height_cm", shell.half_height_cm);
    kd("importance", shell.importance);
    if(shell.material.preset.empty())
    {
      const data::MaterialComposition &m = shell.material.inline_spec;
      out << "\n[shell.material]\n";
      kv("name", m.name);
      kv("fraction_kind", name_of("fraction_kind", kFractionKinds, m.kind));
      std::string elements, fractions;
      for(std::size_t i = 0; i < m.fractions.size(); ++i)
      {
        elements += (i == 0 ? "" : ", ") + std::to_string(m.fractions[i].first);
        fractions +=
            (i == 0 ? "" : ", ") + format_double(m.fractions[i].second);
      }
      kv("elements", elements);
      kv("fractions", fractions);
      kd("density_g_cm3", m.density_g_cm3);
      kv("thermal_law", name_of("thermal_law", kThermalLaws, m.thermal_law));
    }
  }

  out << "\n[source]\n";
  kv("kind", name_of("kind", kSourceKinds, s.source.kind));
  kv("species", name_of("species", kSpecies, s.source.species));
  kv("spectrum", name_of("spectrum", kSpectra, s.source.spectrum));
  kd("energy_MeV", s.source.energy_MeV);
  kd("watt_a_MeV", s.source.watt_a_MeV);
  kd("watt_b_per_MeV", s.source.watt_b_per_MeV);
  kd("watt_e_max_MeV", s.source.watt_e_max_MeV);
  kvec("position_cm", s.source.position);
  kvec("direction", s.source.direction);

  out << "\n[physics]\n";
  const PhysicsSpec &p = s.physics;
  kb("photon_cascade", p.photon_cascade);
  kv("coupling", name_of("coupling", kCouplings, p.coupling));
  kb("neutrons", p.neutrons);
  kd("energy_cutoff_MeV", p.energy_cutoff_MeV);
  kd("production_cutoff_MeV", p.production_cutoff_MeV);
  kd("electron_w_cut_MeV", p.electrons.w_cut_MeV);
  kd("electron_k_cut_MeV", p.electrons.k_cut_MeV);
  kd("electron_f_max", p.electrons.f_max);
  kb("electron_ms", p.electrons.ms);
  kv("electron_ms_model",
     name_of("electron_ms_model", kMsModels, p.electrons.ms_model));
  kd("electron_s_max", p.electrons.s_max);
  kd("electron_mu_cut", p.electrons.mu_cut);
  kb("electron_exact_boundaries", p.electrons.exact_boundaries);
  kb("electron_straggling", p.electrons.straggling);
  kb("electron_in_flight_annihilation", p.electrons.in_flight_annihilation);

  out << "\n[vr]\n";
  kb("implicit_capture", s.vr.implicit_capture);
  kb("roulette", s.vr.roulette);
  kd("roulette_weight", s.vr.roulette_weight);
  kd("roulette_survival", s.vr.roulette_survival);
  kd("weight_cutoff", s.vr.weight_cutoff);

  out << "\n[tally]\n";
  kb("deposition", s.tallies.deposition);

  const auto write_flux = [&](const char *section, const FluxTallySpec &spec) {
    out << '\n' << section << '\n';
    kb("enabled", spec.enabled);
    klist("edges_MeV", spec.edges_MeV);
    kv("dose_table", spec.dose_table);
  };
  write_flux("[tally.flux.photon]", s.tallies.photon);
  write_flux("[tally.flux.neutron]", s.tallies.neutron);
  write_flux("[tally.flux.electron]", s.tallies.electron);

  // ALWAYS WRITTEN, and LAST (G3-D10). Always, because the canonical form
  // emits every key of every section - a mesh section that appeared only when
  // the mesh was on would be a file whose SHAPE depends on a switch, which is
  // the thing section 5 exists to rule out. Last, because that makes the
  // writer's change to every file already committed a pure append rather than
  // a rewrite of the tail.
  const MeshTallySpec &mesh = s.tallies.mesh;
  out << "\n[tally.mesh]\n";
  kb("enabled", mesh.enabled);
  kv("species", name_of("species", kMeshSpecies, mesh.species));
  kv("mode", name_of("mode", kMeshModes, mesh.mode));
  kvec("lo_cm", mesh.lo_cm);
  kvec("hi_cm", mesh.hi_cm);
  kv("nx", std::to_string(mesh.nx));
  kv("ny", std::to_string(mesh.ny));
  kv("nz", std::to_string(mesh.nz));
  klist("edges_MeV", mesh.edges_MeV);
  kv("dose_table", mesh.dose_table);
  kv("max_accumulators", std::to_string(mesh.max_accumulators));

  // ALSO ALWAYS, and after the mesh, so `[tracks]` is now the tail of a
  // canonical file (G4-D12). The two reasons are the mesh's unchanged: a
  // section that appeared only when recording was on would be a file whose
  // SHAPE depends on a switch, and appending rather than inserting is what
  // keeps the writer's change to every committed file a pure append.
  //
  // `enabled` FIRST is load-bearing beyond taste, and it is worth saying so
  // where someone would reshuffle the keys: the mesh-off process fixture is
  // derived at configure time by an ASSERTED string(REPLACE) over the literal
  // "[tally.mesh]\nenabled = true" (tests/CMakeLists.txt), and the tracks-ON
  // fixture G4e adds is derived the same way from "[tracks]\nenabled = false".
  // The assertion means a reshuffle FAILS the configure rather than silently
  // building the wrong fixture - but it is still a moved key that has to move
  // a substitution with it.
  const TrackSpec &tracks = s.tracks;
  out << "\n[tracks]\n";
  kb("enabled", tracks.enabled);
  kv("max_histories", std::to_string(tracks.caps.max_histories));
  kv("max_vertices_per_track",
     std::to_string(tracks.caps.max_vertices_per_track));
  kv("max_vertices", std::to_string(tracks.caps.max_vertices));
}

std::string write_scenario(const Scenario &scenario)
{
  // No imbue here: the ostream overload does it for whatever stream it is
  // handed, this one included.
  std::ostringstream out;
  write_scenario(out, scenario);
  return out.str();
}

void write_scenario_file(const std::filesystem::path &path,
                         const Scenario &scenario)
{
  // Serialise BEFORE opening. `ofstream` truncates the target the moment it
  // opens, so writing straight through would empty a user's existing file and
  // only then discover that the scenario cannot be written at all (name_of
  // above) - a refusal that destroys what it refused to replace.
  const std::string text = write_scenario(scenario);
  std::ofstream out(path, std::ios::binary);
  if(!out)
    throw std::runtime_error("cannot write scenario file " + path.string());
  out << text;
  if(!out)
    throw std::runtime_error("failed writing scenario file " + path.string());
}

} // namespace nse::sim
