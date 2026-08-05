// nse::data::DataSet (Phase 9 G1-D2): per-file non-fatal open, per-file error
// strings, and the fixed bind order.
//
// The corruption cases follow the DataLibrary precedent: build a scratch
// directory with files missing or truncated and assert that the failure is
// contained to that file - the constructor never throws, the other libraries
// still load, and a bind that needs the broken file fails with a message
// naming it. The matrix runs over all five libraries in all three failure
// modes (absent / garbage / truncated), plus the fourth mode only a hand-built
// NSDB file reaches: a library that opens cleanly and is rejected by the
// derived VIEW that reads it.

#include "nsdb_builder.hpp"

#include "nse/data/data_set.hpp"
#include "nse/data/neutron_tables.hpp"
#include "nse/data/nsdb.hpp"
#include "nse/data/presets.hpp"
#include "nse/data/relaxation_tables.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using nse::data::BindRequest;
using nse::data::DataSet;
using nse::data::ElectronThresholds;
using nse::data::find_preset;
using nse::data::make_material;
using nse::data::Material;
namespace fs = std::filesystem;
namespace neutron = nse::data::neutron;

namespace
{

fs::path repo_data_dir() { return fs::path(NSE_TEST_DATA_DIR); }

// A scratch directory removed when the guard dies, so a failing REQUIRE never
// leaves litter behind for the next run.
class ScratchDir
{
public:
  explicit ScratchDir(const char *tag)
  {
    path_ = fs::temp_directory_path() / ("nse_data_set_" + std::string(tag) +
                                         "_" + std::to_string(::rand()));
    fs::create_directories(path_ / "processed");
  }
  ~ScratchDir()
  {
    std::error_code ec;
    fs::remove_all(path_, ec);
  }
  ScratchDir(const ScratchDir &) = delete;
  ScratchDir &operator=(const ScratchDir &) = delete;

  const fs::path &path() const { return path_; }
  fs::path processed(const char *name) const
  {
    return path_ / "processed" / name;
  }

  void copy_from_repo(const char *name) const
  {
    fs::copy_file(repo_data_dir() / "processed" / name, processed(name),
                  fs::copy_options::overwrite_existing);
  }
  void write_garbage(const char *name) const
  {
    std::ofstream out(processed(name), std::ios::binary);
    out << "not an NSDB file at all";
  }
  // Copy a real library, then chop its tail off: a valid header pointing past
  // the end of the file - the classic truncation.
  void write_truncated(const char *name) const
  {
    copy_from_repo(name);
    const auto size = fs::file_size(processed(name));
    fs::resize_file(processed(name), size / 2);
  }
  // Write a STRUCTURALLY VALID NSDB file (magic, TOC and payload SHA-256 all
  // correct, so DataLibrary::open succeeds) whose contents the derived view
  // rejects. This is the only way to reach the derived views' own error
  // messages, which - unlike the library reader's - carry no path.
  void write_library(const char *name,
                     const std::vector<std::byte> &bytes) const
  {
    std::ofstream out(processed(name), std::ios::binary);
    out.write(reinterpret_cast<const char *>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
  }

private:
  fs::path path_;
};

// Everything a Material answers that a binding could disturb: the composition
// it was built from and every is_*_bound flag. Comparing this catches a bind
// that wrote into the caller's Material without setting the flag, which the
// flags alone do not.
std::string observable(const Material &m)
{
  std::string s = m.name() + "|" + std::to_string(m.density()) + "|";
  for(const int z : m.elements())
  {
    char buf[128];
    std::snprintf(buf, sizeof buf, "Z%d:%.17g:%.17g|", z, m.mass_fraction(z),
                  m.number_density(z));
    s += buf;
  }
  s += std::to_string(static_cast<int>(m.is_bound()));
  s += std::to_string(static_cast<int>(m.is_electron_bound()));
  s += std::to_string(static_cast<int>(m.is_neutron_bound()));
  s += std::to_string(static_cast<int>(m.is_scattering_bound()));
  s += std::to_string(static_cast<int>(m.is_mixed_elastic_bound()));
  s += std::to_string(static_cast<int>(m.neutron_thermal_law()));
  s += ":" + std::to_string(m.neutron_thermal_cutoff());
  return s;
}

} // namespace

TEST_CASE("DataSet opens the committed libraries", "[data][data_set]")
{
  const DataSet data(repo_data_dir());
  CHECK(data.directory() == repo_data_dir());
  CHECK(data.has_photon());
  CHECK(data.has_electron());
  CHECK(data.has_relaxation());
  CHECK(data.has_neutron());
  CHECK(data.has_neutron_thermal());
  CHECK(data.photon_error().empty());
  CHECK(data.electron_error().empty());
  CHECK(data.relaxation_error().empty());
  CHECK(data.neutron_error().empty());
  CHECK(data.neutron_thermal_error().empty());
  CHECK(data.photon() != nullptr);
  CHECK(data.relaxation() != nullptr);
  CHECK(data.neutron() != nullptr);
  CHECK(data.neutron_thermal() != nullptr);
}

TEST_CASE("DataSet: an empty directory is non-fatal and fully reported",
          "[data][data_set]")
{
  const ScratchDir scratch("empty");
  const DataSet data(scratch.path());
  CHECK_FALSE(data.has_photon());
  CHECK_FALSE(data.has_electron());
  CHECK_FALSE(data.has_relaxation());
  CHECK_FALSE(data.has_neutron());
  CHECK_FALSE(data.has_neutron_thermal());
  // Every failure is explained, and the message names the path it tried.
  CHECK_FALSE(data.photon_error().empty());
  CHECK(data.photon_error().find("photon.bin") != std::string::npos);
  CHECK_FALSE(data.neutron_error().empty());
  CHECK(data.neutron_error().find("neutron.bin") != std::string::npos);
  CHECK(data.photon() == nullptr);
  CHECK(data.relaxation() == nullptr);
  CHECK(data.neutron() == nullptr);
}

TEST_CASE("DataSet: one broken file does not take the others down",
          "[data][data_set]")
{
  const ScratchDir scratch("partial");
  scratch.copy_from_repo("photon.bin");
  scratch.write_garbage("neutron.bin");
  scratch.write_truncated("relaxation.bin");
  // electron.bin and neutron_thermal.bin simply absent.

  const DataSet data(scratch.path());
  CHECK(data.has_photon());
  CHECK(data.photon_error().empty());
  CHECK_FALSE(data.has_neutron());
  CHECK_FALSE(data.neutron_error().empty());
  CHECK_FALSE(data.has_relaxation());
  CHECK_FALSE(data.relaxation_error().empty());
  CHECK_FALSE(data.has_electron());
  CHECK_FALSE(data.has_neutron_thermal());

  // A photon-only bind still works against the one good file.
  Material air = make_material(*find_preset("Air"));
  REQUIRE_NOTHROW(data.bind(air, BindRequest{}));
  CHECK(air.is_bound());
}

TEST_CASE("DataSet: the whole corruption matrix is contained per file",
          "[data][data_set]")
{
  // The independence claim, driven over every file rather than the one pair
  // the case above happens to poison: for each of the five libraries, in each
  // of the three failure modes, THAT library must be null with an error naming
  // it and the other four must be untouched. Absence is covered by the empty
  // directory case; this covers a file that is present and unusable.
  static constexpr const char *kFiles[] = {"photon.bin", "electron.bin",
                                           "relaxation.bin", "neutron.bin",
                                           "neutron_thermal.bin"};

  for(const bool truncate : {false, true})
  {
    for(const char *broken : kFiles)
    {
      INFO((truncate ? "truncated " : "garbage ") << broken);
      const ScratchDir scratch("matrix");
      for(const char *name : kFiles)
      {
        if(std::string(name) == broken)
          truncate ? scratch.write_truncated(name) : scratch.write_garbage(name);
        else
          scratch.copy_from_repo(name);
      }

      const DataSet data(scratch.path());
      struct Row
      {
        const char *file;
        bool has;
        const std::string &error;
      };
      const Row rows[] = {
          {"photon.bin", data.has_photon(), data.photon_error()},
          {"electron.bin", data.has_electron(), data.electron_error()},
          {"relaxation.bin", data.has_relaxation(), data.relaxation_error()},
          {"neutron.bin", data.has_neutron(), data.neutron_error()},
          {"neutron_thermal.bin", data.has_neutron_thermal(),
           data.neutron_thermal_error()},
      };
      for(const Row &row : rows)
      {
        INFO("library " << row.file);
        if(std::string(row.file) == broken)
        {
          CHECK_FALSE(row.has);
          CHECK_FALSE(row.error.empty());
          // D-H: the message says which file to replace.
          CHECK(row.error.find(row.file) != std::string::npos);
        }
        else
        {
          CHECK(row.has);
          CHECK(row.error.empty());
        }
      }
    }
  }
}

TEST_CASE("DataSet::bind reports the missing library by name",
          "[data][data_set]")
{
  const ScratchDir scratch("missing");
  scratch.copy_from_repo("photon.bin");
  const DataSet data(scratch.path());

  SECTION("neutron")
  {
    Material m = make_material(*find_preset("Steel"));
    BindRequest req;
    req.neutron = true;
    REQUIRE_THROWS_WITH(data.bind(m, req),
                        Catch::Matchers::ContainsSubstring("neutron"));
  }
  SECTION("electron")
  {
    Material m = make_material(*find_preset("Steel"));
    BindRequest req;
    req.electron = true;
    REQUIRE_THROWS_WITH(data.bind(m, req),
                        Catch::Matchers::ContainsSubstring("electron"));
  }
  SECTION("photon")
  {
    const ScratchDir bare("bare");
    const DataSet none(bare.path());
    Material m = make_material(*find_preset("Steel"));
    REQUIRE_THROWS_WITH(none.bind(m, BindRequest{}),
                        Catch::Matchers::ContainsSubstring("photon"));
  }
}

TEST_CASE("DataSet::bind leaves the Material untouched when a library is "
          "missing",
          "[data][data_set]")
{
  // The header promises a request either binds everything it asked for or
  // throws. That was true of the CALL and false of the ARGUMENT: the checks
  // ran one at a time between the bindings, so a photon+neutron request
  // against a DataSet with no neutron.bin threw only AFTER writing the photon
  // binding into the caller's Material. Every availability question is now
  // asked before the first binding is applied.
  //
  // "Untouched" is asserted twice over, because the is_*_bound flags alone are
  // too weak to catch it: a bind that wrote per-element tables into the
  // caller's Material and threw before setting `bound_` would leave every flag
  // false and still have mutated the argument. So each arm compares the full
  // observable state AND the Material's own object representation, byte for
  // byte, against a snapshot taken before the call.
  const auto untouched = [](const DataSet &data, const char *preset,
                            const BindRequest &req, const char *names_file) {
    INFO("preset " << preset << ", expecting a message naming " << names_file);
    Material m = make_material(*find_preset(preset));
    const std::string before = observable(m);
    std::array<std::byte, sizeof(Material)> bytes{};
    std::memcpy(bytes.data(), &m, sizeof(Material));

    REQUIRE_THROWS_WITH(data.bind(m, req),
                        Catch::Matchers::ContainsSubstring(names_file));
    CHECK(observable(m) == before);
    CHECK(std::memcmp(bytes.data(), &m, sizeof(Material)) == 0);
  };

  // Q1: photon, the first question of all - nothing can precede it, but the
  // arm is here so the enumeration below is the complete one.
  const ScratchDir bare("bare");
  const DataSet nothing(bare.path());
  BindRequest photon_only;
  untouched(nothing, "Steel", photon_only, "photon.bin");

  // Q2: neutron, with photon AVAILABLE - so the photon binding is the one
  // that must not have been applied when the throw arrives.
  const ScratchDir scratch("partial");
  scratch.copy_from_repo("photon.bin");
  const DataSet data(scratch.path());
  BindRequest neutron_req;
  neutron_req.photon = true;  // available
  neutron_req.neutron = true; // not
  untouched(data, "Steel", neutron_req, "neutron.bin");

  const ScratchDir two("partial2");
  two.copy_from_repo("photon.bin");
  two.copy_from_repo("neutron.bin");
  const DataSet no_electron(two.path());

  // Q3: the first INDIRECT question - a declared thermal law names a second
  // library through an option rather than by asking for it. Photon and neutron
  // are both here, so both are bindings that must not have run.
  BindRequest thermal;
  thermal.photon = true;
  thermal.neutron = true;
  thermal.thermal_law = neutron::ThermalLaw::h_in_ch2;
  untouched(no_electron, "Borated resin", thermal, "neutron_thermal.bin");

  // Q4: electron, one step further in - photon and neutron both available.
  BindRequest all;
  all.photon = true;
  all.neutron = true;
  all.electron = true;
  untouched(no_electron, "Steel", all, "electron.bin");

  // Q5: the second indirect one - restricted electron thresholds reach for
  // relaxation.bin through an OPTION. The photon and electron libraries are
  // both here, so the photon binding is the one that must not have happened.
  const ScratchDir no_relax("partial3");
  no_relax.copy_from_repo("photon.bin");
  no_relax.copy_from_repo("electron.bin");
  const DataSet without_relaxation(no_relax.path());
  BindRequest restricted;
  restricted.photon = true;
  restricted.electron = true;
  restricted.thresholds = ElectronThresholds{0.05, 0.05};
  untouched(without_relaxation, "Steel", restricted, "relaxation.bin");
}

TEST_CASE("DataSet::bind refuses a request carrying data it would not read",
          "[data][data_set]")
{
  // D-D, the stage's own rule: accepted-and-refused beats ignored. Each of
  // these three fields is read ONLY inside its own binding, so asking for one
  // without that binding used to succeed and silently drop it - handing back a
  // material quietly different from the one the caller described. The refusal
  // sits with the availability questions, so nothing is bound when it fires.
  const DataSet data(repo_data_dir());

  SECTION("a thermal law without the neutron binding")
  {
    Material m = make_material(*find_preset("Borated resin"));
    const std::string before = observable(m);
    BindRequest req;
    req.photon = true;
    req.neutron = false;
    req.thermal_law = neutron::ThermalLaw::h_in_ch2;
    REQUIRE_THROWS_WITH(data.bind(m, req),
                        Catch::Matchers::ContainsSubstring("thermal"));
    CHECK(observable(m) == before);
    // ... and the same request WITH the neutron binding is fine, so the rule
    // rejects the pairing and not the field.
    req.neutron = true;
    REQUIRE_NOTHROW(data.bind(m, req));
    CHECK(m.neutron_thermal_law() == neutron::ThermalLaw::h_in_ch2);
  }
  SECTION("restricted thresholds without the electron binding")
  {
    Material m = make_material(*find_preset("Iron"));
    const std::string before = observable(m);
    BindRequest req;
    req.photon = true;
    req.electron = false;
    req.thresholds = ElectronThresholds{0.05, 0.05};
    REQUIRE_THROWS_WITH(data.bind(m, req),
                        Catch::Matchers::ContainsSubstring("threshold"));
    CHECK(observable(m) == before);
    // Unrestricted (+inf) thresholds are the DEFAULT and mean "no Class II
    // channel", so they are not data the request carries - never refused.
    req.thresholds = ElectronThresholds{};
    REQUIRE_NOTHROW(data.bind(m, req));
  }
  SECTION("a scattering config without the electron binding")
  {
    Material m = make_material(*find_preset("Iron"));
    const std::string before = observable(m);
    const nse::data::MsConfig ms{};
    BindRequest req;
    req.photon = true;
    req.electron = false;
    req.ms = &ms;
    REQUIRE_THROWS_WITH(data.bind(m, req), Catch::Matchers::ContainsSubstring(
                                               "multiple-scattering"));
    CHECK(observable(m) == before);
  }
}

TEST_CASE("DataSet: a derived view's failure still names its file",
          "[data][data_set]")
{
  // The three libraries with a derived view (relaxation, neutron, thermal) can
  // open cleanly as NSDB files and be rejected by the view that reads them.
  // Those views are handed an already-open DataLibrary and have no path to
  // name, so their messages carry none - "neutron directory: ZA not
  // ascending/unique" and nothing else. DataSet is the object that knows the
  // path and the header promises every error string carries it, so DataSet
  // supplies one. Without that, the app's preset panel (which reports
  // neutron_error() verbatim) tells a user a directory is wrong but not which
  // of five binaries holds it.
  using nse::test::NsdbBuilder;
  namespace nsdb = nse::data::nsdb;

  const ScratchDir scratch("derived");
  {
    // ZA present, ascending/unique violated.
    NsdbBuilder b;
    b.u64(0, neutron::dir_za, nsdb::comp_value, {1001ull, 1001ull});
    b.f64(0, neutron::dir_awr, nsdb::comp_value, {0.999, 0.999});
    b.f64(0, neutron::dir_abundance, nsdb::comp_value, {0.5, 0.5});
    scratch.write_library("neutron.bin", b.build());
  }
  {
    // Law ids and AWR of different lengths.
    NsdbBuilder b;
    b.u64(0, neutron::dir_thermal_laws, nsdb::comp_value, {1ull, 2ull});
    b.f64(0, neutron::dir_awr, nsdb::comp_value, {0.999});
    scratch.write_library("neutron_thermal.bin", b.build());
  }
  {
    // One element whose designator / binding / occupancy vectors disagree.
    NsdbBuilder b;
    b.u64(1, nse::data::relaxation_designators_table, nsdb::comp_value,
          {1ull, 2ull});
    b.f64(1, nse::data::relaxation_binding_table, nsdb::comp_value, {1.0e-5});
    b.f64(1, nse::data::relaxation_occupancy_table, nsdb::comp_value,
          {2.0, 1.0});
    scratch.write_library("relaxation.bin", b.build());
  }

  // Each file really IS a valid library - otherwise this test would be
  // re-testing the reader's own path-naming and would pass for the wrong
  // reason.
  for(const char *name : {"neutron.bin", "neutron_thermal.bin",
                          "relaxation.bin"})
  {
    INFO("library " << name);
    REQUIRE_NOTHROW(nse::data::DataLibrary::open(scratch.processed(name)));
  }

  const DataSet data(scratch.path());
  CHECK_FALSE(data.has_neutron());
  CHECK_FALSE(data.has_neutron_thermal());
  CHECK_FALSE(data.has_relaxation());
  // Both null, never a live library with a dead view.
  CHECK(data.neutron() == nullptr);
  CHECK(data.neutron_thermal() == nullptr);
  CHECK(data.relaxation() == nullptr);
  // The view's own reason survives...
  CHECK_THAT(data.neutron_error(),
             Catch::Matchers::ContainsSubstring("ZA not ascending"));
  // ... and so does the file it came from.
  CHECK_THAT(data.neutron_error(),
             Catch::Matchers::ContainsSubstring("neutron.bin"));
  CHECK_THAT(data.neutron_thermal_error(),
             Catch::Matchers::ContainsSubstring("neutron_thermal.bin"));
  CHECK_THAT(data.relaxation_error(),
             Catch::Matchers::ContainsSubstring("relaxation.bin"));
  // The path is supplied once, not twice: a reader-sourced message already
  // carries it and must not be prefixed again.
  const ScratchDir absent("absent");
  const DataSet none(absent.path());
  const std::string &err = none.neutron_error();
  const std::string prefix = absent.processed("neutron.bin").string();
  CHECK(err.find(prefix) == 0);
  CHECK(err.find(prefix, 1) == std::string::npos);
}

TEST_CASE("DataSet::bind applies photon, neutron and electron in one call",
          "[data][data_set]")
{
  // NOT an ordering test, despite what this case used to be called: the three
  // bindings write disjoint state, so photon -> neutron -> electron is not
  // observable from outside a bound Material and no assertion here can pin it.
  // The order is the Phase 8 cask harness's, kept verbatim so a material that
  // used to be assembled by hand is assembled the same way here (git
  // 7c8c425:tests/engine/transport/cask_harness.hpp). The case below pins the
  // "not observable" half; what THIS case asserts is that one call satisfies
  // all three requests, including both indirect ones.
  const DataSet data(repo_data_dir());

  // The cask's resin: triple-bound with its declared thermal law and the
  // restricted electron thresholds - the exact request the coupled cask arm
  // makes, in one call.
  Material resin = make_material(*find_preset("Borated resin"));
  BindRequest req;
  req.photon = true;
  req.neutron = true;
  req.electron = true;
  req.thresholds = ElectronThresholds{0.05, 0.05};
  req.thermal_law = neutron::ThermalLaw::h_in_ch2;
  REQUIRE_NOTHROW(data.bind(resin, req));
  CHECK(resin.is_bound());
  CHECK(resin.is_neutron_bound());
  CHECK(resin.is_electron_bound());
  CHECK(resin.neutron_thermal_law() == neutron::ThermalLaw::h_in_ch2);

  // A material that declares no law binds neutron without touching the
  // thermal library.
  Material lead = make_material(*find_preset("Lead"));
  BindRequest plain;
  plain.neutron = true;
  REQUIRE_NOTHROW(data.bind(lead, plain));
  CHECK(lead.is_neutron_bound());
  CHECK(lead.neutron_thermal_law() == neutron::ThermalLaw::none);
}

TEST_CASE("DataSet::bind's order is not observable from outside the Material",
          "[data][data_set]")
{
  // The other half of the case above, and the reason DataSet::bind's comment
  // may call its order provenance rather than a data dependency: bind the same
  // composition through the seam's fixed order and by hand in the REVERSED
  // one, and require every number the three halves expose to agree bit for
  // bit. A binding that starts reading state another binding wrote turns this
  // red, which is the point at which that comment stops being true.
  //
  // The resin is the material that exercises all three: multi-element, a
  // declared S(alpha,beta) law, restricted thresholds so the electron binding
  // reads relaxation data too, and an MsConfig so it builds scattering tables
  // as well - the largest piece of state any of the three writes.
  const DataSet data(repo_data_dir());
  const auto &resin_comp = *find_preset("Borated resin");
  const ElectronThresholds cuts{0.05, 0.05};
  const nse::data::MsConfig ms{};

  // Every scalar a bound Material answers, flattened. Kept small enough to
  // stay cheap and wide enough to span the three bindings' state.
  const auto fingerprint = [](const Material &m) {
    std::vector<double> f;
    for(double e : {1e-3, 0.1, 1.0, 6.0, 20.0})
    {
      f.push_back(m.mu_rho_total(e));
      f.push_back(m.mu_rho_total_without_coherent(e));
      for(nse::data::PhotonProcess p : nse::data::all_photon_processes)
        f.push_back(m.mu_rho(p, e));
      f.push_back(m.neutron_sigma_total(e));
      f.push_back(m.electron_stopping_power(e));
      f.push_back(m.electron_csda_range(e));
      f.push_back(m.electron_restricted_range(e));
      f.push_back(m.electron_sigma_hard_ionisation(e));
      f.push_back(m.electron_sigma_hard_bremsstrahlung(e));
      f.push_back(m.electron_soft_loss_variance(e));
    }
    for(double e : {1e-8, 1e-6, 0.1, 14.0})
      f.push_back(m.neutron_sigma_total(e));
    f.push_back(m.neutron_thermal_cutoff());
    f.push_back(m.neutron_thermal_debye_waller());
    f.push_back(m.radiation_length());
    f.push_back(m.electron_sigma_transport(1.0));
    f.push_back(m.electron_transport_mfp(1.0));
    for(std::size_t i = 0; i < m.hard_ion_channel_count(); ++i)
    {
      f.push_back(m.hard_ion_channel_binding(i));
      f.push_back(m.hard_ion_channel_xs(i, 1.0));
    }
    for(std::size_t i = 0; i < m.hard_brems_channel_count(); ++i)
      f.push_back(m.hard_brems_channel_xs(i, 1.0));
    return f;
  };

  Material through_seam = make_material(resin_comp);
  BindRequest req;
  req.neutron = true;
  req.electron = true;
  req.thresholds = cuts;
  req.ms = &ms;
  req.thermal_law = resin_comp.thermal_law;
  REQUIRE_NOTHROW(data.bind(through_seam, req));

  Material reversed = make_material(resin_comp);
  nse::data::NeutronBindOptions options;
  options.thermal_law = resin_comp.thermal_law;
  options.thermal = data.neutron_thermal();
  reversed.bind_electron(*data.electron(), cuts, data.relaxation(), &ms);
  reversed.bind_neutron(*data.neutron(), options);
  reversed.bind(*data.photon());

  const std::vector<double> want = fingerprint(through_seam);
  const std::vector<double> got = fingerprint(reversed);
  REQUIRE(got.size() == want.size());
  REQUIRE(want.size() > 60); // a fingerprint that shrank would compare equal
  std::size_t differing = 0;
  for(std::size_t i = 0; i < want.size(); ++i)
    if(std::memcmp(&want[i], &got[i], sizeof(double)) != 0)
      ++differing;
  CHECK(differing == 0);

  // NEGATIVE CONTROL: the comparison has to be able to fail. Change something
  // the bindings genuinely read - the Class II cut, then the declared law -
  // and require the same fingerprint to move.
  Material other_cuts = make_material(resin_comp);
  BindRequest wider = req;
  wider.thresholds = ElectronThresholds{0.2, 0.2};
  REQUIRE_NOTHROW(data.bind(other_cuts, wider));
  CHECK(fingerprint(other_cuts) != want);

  Material no_law = make_material(resin_comp);
  BindRequest lawless = req;
  lawless.thermal_law = neutron::ThermalLaw::none;
  REQUIRE_NOTHROW(data.bind(no_law, lawless));
  CHECK(fingerprint(no_law) != want);
}

TEST_CASE("DataSet: a declared thermal law needs the thermal library",
          "[data][data_set]")
{
  const ScratchDir scratch("nothermal");
  scratch.copy_from_repo("photon.bin");
  scratch.copy_from_repo("neutron.bin");
  const DataSet data(scratch.path());

  Material resin = make_material(*find_preset("Borated resin"));
  BindRequest req;
  req.neutron = true;
  req.thermal_law = neutron::ThermalLaw::h_in_ch2;
  REQUIRE_THROWS_WITH(data.bind(resin, req),
                      Catch::Matchers::ContainsSubstring("thermal"));
  // ... and the same material binds fine once the law is not declared.
  Material plain_resin = make_material(*find_preset("Borated resin"));
  BindRequest plain;
  plain.neutron = true;
  REQUIRE_NOTHROW(data.bind(plain_resin, plain));
}

TEST_CASE("DataSet: restricted electron thresholds need relaxation data",
          "[data][data_set]")
{
  const ScratchDir scratch("norelax");
  scratch.copy_from_repo("photon.bin");
  scratch.copy_from_repo("electron.bin");
  const DataSet data(scratch.path());

  Material iron = make_material(*find_preset("Iron"));
  BindRequest req;
  req.electron = true;
  req.thresholds = ElectronThresholds{0.05, 0.05};
  REQUIRE_THROWS_WITH(data.bind(iron, req),
                      Catch::Matchers::ContainsSubstring("relaxation"));

  // Unrestricted (+inf) thresholds ignore relaxation entirely - the E1 mode.
  Material iron2 = make_material(*find_preset("Iron"));
  BindRequest total;
  total.electron = true;
  REQUIRE_NOTHROW(data.bind(iron2, total));
  CHECK(iron2.is_electron_bound());
}

TEST_CASE("DataSet is neither copyable nor movable", "[data][data_set]")
{
  // Materials hold views into its libraries, so a move would dangle. The
  // rule is enforced by the type, not by a comment (G1-D2).
  STATIC_REQUIRE_FALSE(std::is_copy_constructible_v<DataSet>);
  STATIC_REQUIRE_FALSE(std::is_move_constructible_v<DataSet>);
  STATIC_REQUIRE_FALSE(std::is_copy_assignable_v<DataSet>);
  STATIC_REQUIRE_FALSE(std::is_move_assignable_v<DataSet>);
}
