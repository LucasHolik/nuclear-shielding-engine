// nse::data::DataSet (Phase 9 G1-D2): per-file non-fatal open, per-file error
// strings, and the fixed bind order.
//
// The corruption cases follow the DataLibrary precedent: build a scratch
// directory with files missing or truncated and assert that the failure is
// contained to that file - the constructor never throws, the other libraries
// still load, and a bind that needs the broken file fails with a message
// naming it.

#include "nse/data/data_set.hpp"
#include "nse/data/presets.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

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

private:
  fs::path path_;
};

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
  const ScratchDir scratch("partial");
  scratch.copy_from_repo("photon.bin");
  const DataSet data(scratch.path());

  Material m = make_material(*find_preset("Steel"));
  BindRequest req;
  req.photon = true;  // available
  req.neutron = true; // not
  REQUIRE_THROWS_WITH(data.bind(m, req),
                      Catch::Matchers::ContainsSubstring("neutron.bin"));
  CHECK_FALSE(m.is_bound()); // the photon binding was NOT applied
  CHECK_FALSE(m.is_neutron_bound());

  // The same one step further in: photon and neutron are both available, the
  // ELECTRON library is not, and neither of the first two is applied.
  const ScratchDir two("partial2");
  two.copy_from_repo("photon.bin");
  two.copy_from_repo("neutron.bin");
  const DataSet no_electron(two.path());
  Material n = make_material(*find_preset("Steel"));
  BindRequest all;
  all.photon = true;
  all.neutron = true;
  all.electron = true;
  REQUIRE_THROWS_WITH(no_electron.bind(n, all),
                      Catch::Matchers::ContainsSubstring("electron.bin"));
  CHECK_FALSE(n.is_bound());
  CHECK_FALSE(n.is_neutron_bound());
  CHECK_FALSE(n.is_electron_bound());

  // And the indirect requests, which name a second library through an option
  // rather than by asking for it: a declared thermal law, and restricted
  // electron thresholds. Both must also be settled before anything is bound.
  Material resin = make_material(*find_preset("Borated resin"));
  BindRequest thermal;
  thermal.photon = true;
  thermal.neutron = true;
  thermal.thermal_law = neutron::ThermalLaw::h_in_ch2;
  REQUIRE_THROWS_WITH(
      no_electron.bind(resin, thermal),
      Catch::Matchers::ContainsSubstring("neutron_thermal.bin"));
  CHECK_FALSE(resin.is_bound());
  CHECK_FALSE(resin.is_neutron_bound());

  // The second indirect one: restricted electron thresholds reach for
  // relaxation.bin through an OPTION rather than by asking for it. The
  // photon and electron libraries are both here, so the photon binding is
  // the one that must not have happened when the throw arrives.
  const ScratchDir no_relax("partial3");
  no_relax.copy_from_repo("photon.bin");
  no_relax.copy_from_repo("electron.bin");
  const DataSet without_relaxation(no_relax.path());
  Material steel = make_material(*find_preset("Steel"));
  BindRequest restricted;
  restricted.photon = true;
  restricted.electron = true;
  restricted.thresholds = ElectronThresholds{0.05, 0.05};
  REQUIRE_THROWS_WITH(without_relaxation.bind(steel, restricted),
                      Catch::Matchers::ContainsSubstring("relaxation.bin"));
  CHECK_FALSE(steel.is_bound());
  CHECK_FALSE(steel.is_electron_bound());
}

TEST_CASE("DataSet::bind applies photon, neutron and electron in that order",
          "[data][data_set]")
{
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
