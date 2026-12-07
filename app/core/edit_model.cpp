#include "edit_model.hpp"

#include "nse/data/presets.hpp"
#include "nse/tally/dose_tables.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <ios>
#include <iterator>
#include <limits>
#include <locale>
#include <numeric>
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

bool is_decimal_float_syntax(std::string_view v)
{
  std::size_t i = 0;
  if(i < v.size() && (v[i] == '+' || v[i] == '-'))
    ++i;
  std::size_t mantissa_digits = 0;
  while(i < v.size() && v[i] >= '0' && v[i] <= '9')
  {
    ++mantissa_digits;
    ++i;
  }
  if(i < v.size() && v[i] == '.')
  {
    ++i;
    while(i < v.size() && v[i] >= '0' && v[i] <= '9')
    {
      ++mantissa_digits;
      ++i;
    }
  }
  if(mantissa_digits == 0)
    return false;
  if(i < v.size() && (v[i] == 'e' || v[i] == 'E'))
  {
    ++i;
    if(i < v.size() && (v[i] == '+' || v[i] == '-'))
      ++i;
    std::size_t exp_digits = 0;
    while(i < v.size() && v[i] >= '0' && v[i] <= '9')
    {
      ++exp_digits;
      ++i;
    }
    if(exp_digits == 0)
      return false;
  }
  return i == v.size();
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
    // The stream cannot say which of the two it was, so syntax is checked
    // first: an overflowing decimal literal sets failbit just as non-numeric
    // rubbish does, and they are not the same mistake.
    return refuse(is_decimal_float_syntax(value)
                      ? "is larger than a double can hold."
                      : "is not a number.");
  }
  if(!in.eof())
  {
    const int next = in.peek();
    if(next == 'e' || next == 'E' || next == '.' || next == '+' || next == '-')
      return refuse("is not a number.");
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

StringBox &NumberBoxes::string_box(std::string_view key)
{
  if(const auto it = strings_.find(key); it != strings_.end())
    return it->second;
  return strings_.emplace(std::string(key), StringBox{}).first->second;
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
  strings_.clear();
}

bool NumberBoxes::any_error() const
{
  return std::any_of(boxes_.begin(), boxes_.end(), [](const auto &entry) {
    return !entry.second.message.empty();
  });
}

void NumberBoxes::erase_prefix(std::string_view prefix)
{
  std::erase_if(boxes_, [prefix](const auto &entry) {
    return entry.first.starts_with(prefix);
  });
  std::erase_if(strings_, [prefix](const auto &entry) {
    return entry.first.starts_with(prefix);
  });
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

namespace
{
double shell_dimension_thickness(const sim::Scenario &scenario,
                                 std::size_t index,
                                 double sim::ShellSpec::*field)
{
  if(index >= scenario.shells.size())
    return 0.0;
  const double current = scenario.shells[index].*field;
  if(index == 0)
    return current;
  return current - scenario.shells[index - 1].*field;
}
} // namespace

double shell_radial_thickness_cm(const sim::Scenario &scenario,
                                 std::size_t index)
{
  return shell_dimension_thickness(scenario, index,
                                   &sim::ShellSpec::outer_radius_cm);
}

double shell_axial_thickness_cm(const sim::Scenario &scenario,
                                std::size_t index)
{
  return shell_dimension_thickness(scenario, index,
                                   &sim::ShellSpec::half_height_cm);
}

void insert_shell_after(sim::Scenario &scenario, std::size_t index)
{
  if(scenario.shells.empty() || index >= scenario.shells.size() - 1)
  {
    add_shell(scenario);
    return;
  }
  const sim::ShellSpec &before = scenario.shells[index];
  const sim::ShellSpec &after = scenario.shells[index + 1];
  sim::ShellSpec inserted;
  inserted.label = "shell " + std::to_string(scenario.shells.size() + 1);
  inserted.material = before.material;
  inserted.importance = before.importance;
  inserted.outer_radius_cm =
      std::midpoint(before.outer_radius_cm, after.outer_radius_cm);
  inserted.half_height_cm =
      std::midpoint(before.half_height_cm, after.half_height_cm);
  scenario.shells.insert(scenario.shells.begin() +
                             static_cast<std::ptrdiff_t>(index + 1),
                         std::move(inserted));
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

bool fit_mesh_to_geometry(sim::Scenario &scenario)
{
  if(scenario.shells.empty())
    return false;
  double r_max = 0.0;
  double h_max = 0.0;
  for(const sim::ShellSpec &shell : scenario.shells)
  {
    if(!std::isfinite(shell.outer_radius_cm) || shell.outer_radius_cm <= 0.0 ||
       !std::isfinite(shell.half_height_cm) || shell.half_height_cm <= 0.0)
      return false;
    r_max = std::max(r_max, shell.outer_radius_cm);
    h_max = std::max(h_max, shell.half_height_cm);
  }
  scenario.tallies.mesh.lo_cm = {-r_max, -r_max, -h_max};
  scenario.tallies.mesh.hi_cm = {r_max, r_max, h_max};
  return true;
}

std::vector<double> generate_energy_edges(double low_MeV, double high_MeV,
                                          std::size_t bins, bool log_spaced)
{
  constexpr std::size_t kMaxGeneratedBins = 4096;
  if(!std::isfinite(low_MeV) || !std::isfinite(high_MeV) || low_MeV <= 0.0 ||
     high_MeV <= low_MeV || bins == 0 || bins > kMaxGeneratedBins)
    return {};

  std::vector<double> edges(bins + 1);
  edges.front() = low_MeV;
  edges.back() = high_MeV;
  const double log_lo = log_spaced ? std::log(low_MeV) : 0.0;
  const double log_hi = log_spaced ? std::log(high_MeV) : 0.0;
  for(std::size_t i = 1; i < bins; ++i)
  {
    const double t = static_cast<double>(i) / static_cast<double>(bins);
    edges[i] = log_spaced ? std::exp(log_lo + t * (log_hi - log_lo))
                          : low_MeV + t * (high_MeV - low_MeV);
  }
  for(std::size_t i = 0; i < edges.size(); ++i)
  {
    if(!std::isfinite(edges[i]))
      return {};
    if(i > 0 && !(edges[i] > edges[i - 1]))
      return {};
  }
  return edges;
}

std::optional<std::pair<double, double>>
dose_table_energy_range(std::string_view table_name)
{
  const tally::FluxToDoseTable *table = tally::find_dose_table(table_name);
  if(table == nullptr)
    return std::nullopt;
  return std::pair<double, double>{table->e_min(), table->e_max()};
}

bool dose_table_matches_species(std::string_view table_name,
                                transport::ParticleType species)
{
  if(table_name.empty())
    return true;
  if(table_name == "icru95_photon")
    return species == transport::ParticleType::photon;
  if(table_name == "icrp74_neutron")
    return species == transport::ParticleType::neutron;
  return false;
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

namespace
{
template <class Pred>
std::vector<std::string> filter_problems(const std::vector<std::string> &list,
                                         Pred pred)
{
  std::vector<std::string> out;
  for(const std::string &problem : list)
  {
    if(pred(problem))
      out.push_back(problem);
  }
  return out;
}
} // namespace

std::vector<std::string>
EditModel::section_problems(ScenarioSection section) const
{
  return filter_problems(problems_, [section](std::string_view problem) {
    return problem_section(problem) == section;
  });
}

std::vector<std::string> EditModel::mesh_problems() const
{
  return filter_problems(problems_, [](std::string_view problem) {
    return problem.starts_with("mesh tally:");
  });
}

std::vector<std::string> EditModel::tracks_problems() const
{
  return filter_problems(problems_, [](std::string_view problem) {
    return problem.starts_with("track recorder:");
  });
}

std::vector<std::string> EditModel::cell_tally_problems() const
{
  return filter_problems(problems_, [](std::string_view problem) {
    return problem_section(problem) == ScenarioSection::tallies &&
           !problem.starts_with("mesh tally:") &&
           !problem.starts_with("track recorder:");
  });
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
