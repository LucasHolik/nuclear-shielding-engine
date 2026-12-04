#include "edit_model.hpp"

#include "nse/data/presets.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <ios>
#include <iterator>
#include <limits>
#include <locale>
#include <span>
#include <sstream>
#include <system_error>
#include <utility>

namespace nse::app
{

namespace
{

// The three refusals every reader shares, so a box's message is the same
// sentence whatever type is behind it.
NumberRead refuse(std::string message)
{
  NumberRead out;
  out.message = std::move(message);
  return out;
}

NumberRead accept()
{
  NumberRead out;
  out.ok = true;
  return out;
}

// Leading and trailing spaces are the user's typing, not their intent: a box
// they tabbed through and left as " 12 " reads as 12. Nothing INSIDE is
// trimmed, so "1 2" is still rubbish.
std::string_view trim(std::string_view text)
{
  const auto is_space = [](char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
  };
  while(!text.empty() && is_space(text.front()))
    text.remove_prefix(1);
  while(!text.empty() && is_space(text.back()))
    text.remove_suffix(1);
  return text;
}

} // namespace

NumberRead read_u64(std::string_view text, std::uint64_t &out)
{
  const std::string_view value = trim(text);
  if(value.empty())
    return refuse("is empty - type a number.");
  // BEFORE from_chars, so a negative gets the sentence it deserves rather than
  // "is not a whole number". This is the keystroke the whole reader exists for:
  // an ImGui U64 box turned "-1" into 18446744073709551615 and a threads box
  // turned it into "every core", and both are a value the user did not type.
  if(value.front() == '-')
    return refuse("is negative, and a count cannot be. Refused rather than "
                  "wrapped to 18446744073709551615 or clamped to 0.");
  if(value.front() == '+')
    return refuse("has a leading '+' - type the digits alone.");

  std::uint64_t parsed = 0;
  const char *const first = value.data();
  const char *const last = first + value.size();
  const std::from_chars_result result = std::from_chars(first, last, parsed);
  if(result.ec == std::errc::result_out_of_range)
    return refuse("is larger than this box can hold (the largest value is "
                  "18446744073709551615).");
  if(result.ec != std::errc{})
    return refuse("is not a whole number.");
  if(result.ptr != last)
    return refuse("has trailing characters after the number.");
  out = parsed;
  return accept();
}

NumberRead read_unsigned(std::string_view text, unsigned &out)
{
  std::uint64_t wide = 0;
  NumberRead read = read_u64(text, wide);
  if(!read.ok)
    return read;
  // REFUSED, NOT TRUNCATED, which is the same rule one width down: taking the
  // low bits of a number the user typed is a value substituted.
  if(wide > std::numeric_limits<unsigned>::max())
    return refuse("is larger than this box can hold (the largest value is " +
                  std::to_string(std::numeric_limits<unsigned>::max()) + ").");
  out = static_cast<unsigned>(wide);
  return accept();
}

NumberRead read_size(std::string_view text, std::size_t &out)
{
  std::uint64_t wide = 0;
  NumberRead read = read_u64(text, wide);
  if(!read.ok)
    return read;
  if(wide > std::numeric_limits<std::size_t>::max())
    return refuse("is larger than this box can hold on this machine (the "
                  "largest value is " +
                  std::to_string(std::numeric_limits<std::size_t>::max()) +
                  ").");
  out = static_cast<std::size_t>(wide);
  return accept();
}

NumberRead read_double(std::string_view text, double &out)
{
  const std::string_view value = trim(text);
  if(value.empty())
    return refuse("is empty - type a number.");

  // THROUGH A CLASSIC-LOCALE STREAM rather than strtod, for the reason
  // scenario_io's writer gives one seam over: a GUI process may have imbued a
  // comma-decimal global locale, and a box is where a user types a number
  // beside one this app printed. (std::from_chars for doubles is not available
  // on every standard library this project builds against, which is the other
  // half of why this is a stream.)
  std::istringstream in{std::string(value)};
  in.imbue(std::locale::classic());
  double parsed = 0.0;
  in >> parsed;
  // libc++ forwards strtod's ERANGE on subnormal underflow as failbit while
  // still writing the exact subnormal into `parsed`.
  if(in.fail() && parsed != 0.0 && std::isfinite(parsed) &&
     std::abs(parsed) < std::numeric_limits<double>::min())
  {
    in.clear(in.rdstate() & ~std::ios_base::failbit);
  }
  if(in.fail())
  {
    // The stream cannot say which of the two it was, so the magnitude is
    // tested first: a number too large to hold sets failbit exactly as
    // rubbish does, and they are not the same mistake.
    const bool looks_numeric =
        value.find_first_of("0123456789") != std::string_view::npos;
    return refuse(looks_numeric ? "is larger than a double can hold."
                                : "is not a number.");
  }
  if(!in.eof())
  {
    in >> std::ws;
    if(!in.eof())
      return refuse("has trailing characters after the number.");
  }
  // NOT WRITABLE AND THEREFORE NOT ACCEPTED. validate() refuses a non-finite
  // in every field that carries one (R17, R25, R28) because no scenario file
  // can spell it - the two electron cuts and electron_s_max are the exception
  // and have a switch of their own rather than a typed "inf". A box is the only
  // way to produce one at all, so it is refused where it is typed.
  if(!std::isfinite(parsed))
    return refuse("is not a finite number, which no scenario file can carry.");
  out = parsed;
  return accept();
}

std::string number_text(std::uint64_t value) { return std::to_string(value); }

std::string number_text(double value)
{
  // Shortest round-trip representation, completely locale-independent:
  // e.g. 0.05 renders as "0.05" and 0.3 as "0.3" while preserving exact
  // read_double() round-trip bits and -0.0 sign.
  if(value == 0.0)
    return std::signbit(value) ? "-0" : "0";
  char buf[64] = {};
  const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), value);
  if(ec == std::errc{})
    return std::string(buf, ptr);
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::setprecision(17) << std::defaultfloat << value;
  return out.str();
}

void NumberBox::set(std::string_view value)
{
  const std::size_t n = std::min(value.size(), text.size() - 1);
  std::copy_n(value.begin(), n, text.begin());
  text[n] = '\0';
}

std::string_view NumberBox::view() const
{
  const auto end = std::find(text.begin(), text.end(), '\0');
  return std::string_view(text.data(),
                          static_cast<std::size_t>(end - text.begin()));
}

NumberBox &NumberBoxes::box(std::string_view key)
{
  if(const auto it = boxes_.find(key); it != boxes_.end())
    return it->second;
  return boxes_.emplace(std::string(key), NumberBox{}).first->second;
}

void NumberBoxes::sync(std::uint64_t generation)
{
  if(generation_ == generation)
    return;
  generation_ = generation;
  // EVERYTHING, not only the boxes that are refusing (G5e-D3). A box whose
  // text reads re-seeds itself from the model on the next frame anyway, so
  // dropping it costs one lookup; a box that is REFUSING would otherwise keep
  // its characters and its message against a field it was never typed over.
  boxes_.clear();
}

BoxScope::BoxScope(NumberBoxes &boxes, const EditModel &model) : boxes_(boxes)
{
  boxes_.sync(model.generation());
}

void add_shell(sim::Scenario &scenario)
{
  sim::ShellSpec shell;
  if(scenario.shells.empty())
  {
    // A first shell that VALIDATES: R3 wants both dimensions finite and
    // positive, and the catalogue's first entry is a material that resolves.
    shell.label = "shell 1";
    shell.outer_radius_cm = 10.0;
    shell.half_height_cm = 10.0;
    const std::span<const data::MaterialComposition> catalogue =
        data::presets();
    if(!catalogue.empty())
      shell.material.preset = catalogue.front().name;
  }
  else
  {
    // CLEAR OF THE ONE INSIDE IT, because R3 wants both dimensions strictly
    // increasing outward: a new shell at the same radius is a scenario the Run
    // button is greyed on the moment it is added, which is a button that
    // produces an error rather than an edit.
    const sim::ShellSpec &inner = scenario.shells.back();
    shell.label = "shell " + std::to_string(scenario.shells.size() + 1);
    shell.material = inner.material;
    shell.importance = inner.importance;
    shell.outer_radius_cm = inner.outer_radius_cm + 10.0;
    shell.half_height_cm = inner.half_height_cm + 10.0;
  }
  scenario.shells.push_back(std::move(shell));
}

void remove_shell(sim::Scenario &scenario, std::size_t index)
{
  // OUT OF RANGE IS A NO-OP. A panel's buttons and the model can be a frame
  // apart (a row removed while another row's button was already pressed), and
  // that is a mis-click rather than a defect to crash on.
  if(index >= scenario.shells.size())
    return;
  scenario.shells.erase(scenario.shells.begin() +
                        static_cast<std::ptrdiff_t>(index));
}

void swap_shell_contents(sim::Scenario &scenario, std::size_t a, std::size_t b)
{
  if(a >= scenario.shells.size() || b >= scenario.shells.size() || a == b)
    return;
  sim::ShellSpec &first = scenario.shells[a];
  sim::ShellSpec &second = scenario.shells[b];
  // THE RADII STAY WHERE THEY ARE - they are the nesting, and carrying them
  // along would turn the stack inside out (see the header). What moves is what
  // a shell is MADE OF, which is what "put the lead inside the concrete" means.
  //
  // AND THE IMPORTANCE STAYS TOO, for the same reason one register quieter: it
  // is a splitting schedule over DEPTH (1, 1, 2, 4, 8, 16 outward on the
  // committed cask), so a rung that travelled with its material would leave a
  // ladder that steps down on the way out - and R4 does not refuse that, where
  // R3 refuses an inverted radius. See the header.
  std::swap(first.label, second.label);
  std::swap(first.material, second.material);
}

void apply_recommended_electron_switches(sim::Scenario &scenario)
{
  sim::ElectronSwitches &e = scenario.physics.electrons;
  e.w_cut_MeV = 0.01;
  e.k_cut_MeV = 0.01;
  e.ms = true;
  e.ms_model = transport::MsModel::goudsmit_saunderson;
  e.mu_cut = 0.9;
  e.exact_boundaries = true;
  e.straggling = true;
  e.in_flight_annihilation = true;
  // f_max AND s_max ARE LEFT AS THEY ARE, deliberately: D13 names six switches
  // and two thresholds, and those two are step-size controls a user tunes for
  // their own geometry. A preset that quietly reset them would be a preset
  // that undoes an unrelated decision.
}

bool has_recommended_electron_switches(const sim::Scenario &scenario)
{
  // COMPARED THROUGH THE SETTER rather than against a second list of the same
  // eight values: a preset that grew a switch would otherwise report itself
  // applied while one field was still the engine's default.
  //
  // OVER A COPY OF THIS SCENARIO'S OWN SWITCHES, and that is the whole of what
  // makes the answer mean what the label says. The setter deliberately leaves
  // `f_max` and `s_max` alone - they are step-size controls a user tunes for
  // their own geometry - and the panel puts a box on both, right under the
  // button. Probing a DEFAULT scenario made those two part of the question, so
  // a user who applied the preset and then touched f_max was told "(not in
  // force)" about switches that were all exactly what the button sets - and
  // pressing the button again did not change the label, because the button does
  // not touch f_max either. Seeded from the scenario, the fields the setter
  // does not write are equal by construction and the comparison asks only about
  // the ones it does.
  sim::Scenario probe;
  probe.physics.electrons = scenario.physics.electrons;
  apply_recommended_electron_switches(probe);
  return probe.physics.electrons == scenario.physics.electrons;
}

bool is_availability_message(std::string_view message)
{
  // THE MARKER IS THE ENGINE'S OWN SENTENCE. Every rule in validate() that
  // consults the DataSet reports a library that "did not load" - photon.bin
  // unconditionally, neutron.bin for a neutron source or neutron transport,
  // electron.bin and relaxation.bin for electron transport, relaxation.bin for
  // the photon cascade, neutron_thermal.bin for a thermal law - and no rule
  // about the SCENARIO uses the phrase, because a scenario cannot fail to
  // load. Pinned by a case that validates the committed cask against a data
  // directory that does not exist and requires every message to land here.
  return message.find("did not load") != std::string_view::npos;
}

ScenarioSection problem_section(std::string_view message)
{
  // Route by the stable subject prefixes emitted by sim::validate()
  // (engine/src/sim/scenario_validate.cpp) and check_watt_parameters().
  // Check source before geometry because source-position errors mention
  // "outermost shell" later in the sentence.
  if(message.starts_with("the geometry ") || message.starts_with("shell "))
    return ScenarioSection::geometry;
  if(message.starts_with("source ") || message.starts_with("the source ") ||
     message.starts_with("Watt"))
    return ScenarioSection::source;
  if(message.starts_with("photon flux tally:") ||
     message.starts_with("neutron flux tally:") ||
     message.starts_with("electron flux tally:") ||
     message.starts_with("mesh tally:") ||
     message.starts_with("track recorder:"))
    return ScenarioSection::tallies;
  if(message.starts_with("physics ") || message.starts_with("electron ") ||
     message.starts_with("energy cutoff ") ||
     message.starts_with("production cutoff ") ||
     message.starts_with("roulette ") ||
     message.starts_with("weight cutoff ") ||
     message.starts_with("photon data ") ||
     message.starts_with("neutron transport ") ||
     message.starts_with("restricted electron ") ||
     message.starts_with("the photon cascade "))
    return ScenarioSection::physics;
  if(message.starts_with("a neutron source "))
    return ScenarioSection::source;
  return ScenarioSection::general;
}

namespace
{
bool is_data_complete(const data::DataSet *data)
{
  return data != nullptr && data->has_photon() && data->has_electron() &&
         data->has_relaxation() && data->has_neutron() &&
         data->has_neutron_thermal();
}
} // namespace

EditModel::EditModel(std::shared_ptr<const data::DataSet> data,
                     sim::Scenario scenario)
    : data_(std::move(data)), scenario_(std::move(scenario)), saved_(scenario_),
      data_complete_(is_data_complete(data_.get()))
{
  refresh();
}

void EditModel::set_data(std::shared_ptr<const data::DataSet> data)
{
  data_ = std::move(data);
  data_complete_ = is_data_complete(data_.get());
  refresh();
}

std::vector<std::string>
EditModel::section_problems(ScenarioSection section) const
{
  std::vector<std::string> out;
  for(const std::string &problem : problems_)
  {
    if(problem_section(problem) == section)
      out.push_back(problem);
  }
  return out;
}

void EditModel::refresh()
{
  problems_.clear();
  unavailable_.clear();
  if(data_ == nullptr)
    return;
  // EVERY FRAME, WITH NO CACHE (G5d-D4). What it costs is A15's to measure;
  // what a cache would cost is a rule about when to invalidate it, which is a
  // second thing to get wrong in the object whose whole job is to be the
  // current answer.
  for(std::string &message : sim::validate(scenario_, *data_))
  {
    // ON A COMPLETE DataSet NOTHING IS AN AVAILABILITY MESSAGE, by
    // construction rather than by reading: the seven rules that produce one
    // all ask whether a library loaded, and here they all did.
    if(!data_complete_ && is_availability_message(message))
      unavailable_.push_back(std::move(message));
    else
      problems_.push_back(std::move(message));
  }
}

void EditModel::mark_saved() { saved_ = scenario_; }

void EditModel::revert()
{
  scenario_ = saved_;
  // EVERY FIELD AT ONCE, so every box forgets what was typed into it (G5e-D3).
  ++generation_;
  refresh();
}

void EditModel::replace(sim::Scenario scenario)
{
  scenario_ = std::move(scenario);
  saved_ = scenario_;
  // The other of the two calls that change every field at once - Open and New
  // both arrive here.
  ++generation_;
  refresh();
}

} // namespace nse::app
