#pragma once

// ImbueClassic: put a stream into the classic locale for a scope and give the
// caller back whatever they had.
//
// An implementation-detail header (the flight_loop.hpp precedent): it lives
// beside its users under src/ and is on no consumer's include path.
//
// WHY IT EXISTS AS A TYPE. Two modules — the scenario writer and the report
// writer — promise in their headers that the bytes they emit do not depend on
// the process locale. A GUI process may have imbued a comma-decimal, digit-
// grouping locale globally, and a `.nse` file or a CSV whose decimal point or
// thousands separator moves between machines is not an interchange format.
//
// Routing every value through a locale-proof helper enforces that only for as
// long as everyone remembers to; a single `out << count` written later is
// enough to lose it, silently, in whichever field happened to be an integer.
// (That is exactly how report.cpp lost it: its doubles went through classic-
// locale stringstreams, its history count and cell indices did not, and
// `histories,1234567` became `histories,1.234.567`.) Guarding the FUNCTION
// makes the promise a property of the stream rather than of the discipline of
// every future line.

#include <locale>
#include <ostream>

namespace nse::sim::detail
{

class ImbueClassic
{
public:
  explicit ImbueClassic(std::ostream &out)
      : out_(out), saved_(out.imbue(std::locale::classic()))
  {}
  ~ImbueClassic() { out_.imbue(saved_); }
  ImbueClassic(const ImbueClassic &) = delete;
  ImbueClassic &operator=(const ImbueClassic &) = delete;

private:
  std::ostream &out_;
  std::locale saved_;
};

} // namespace nse::sim::detail
