#include "data_loader.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <memory>
#include <thread>

using nse::app::AsyncDataLoader;
using nse::app::DataLoadState;
using nse::app::PresetMaterials;

TEST_CASE("data loader: valid data reaches ready and transfers presets once",
          "[app][data][threads][committed]")
{
  AsyncDataLoader loader(std::filesystem::path(NSE_TEST_DATA_DIR));

  std::unique_ptr<PresetMaterials> materials;
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(60);
  while(std::chrono::steady_clock::now() < deadline)
  {
    materials = loader.poll();
    if(materials != nullptr)
      break;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }

  REQUIRE(materials != nullptr);
  CHECK(loader.state() == DataLoadState::ready);
  CHECK_FALSE(loader.loading());
  INFO("preset error: " << materials->error());
  CHECK(materials->ok());
  CHECK_FALSE(materials->materials().empty());
  REQUIRE(materials->data_handle() != nullptr);
  CHECK(materials->data_handle()->has_photon());

  // Ownership transfers once only.
  CHECK(loader.poll() == nullptr);
  CHECK(loader.wait() == nullptr);
}

TEST_CASE("data loader: wait blocks deterministically and missing data is "
          "non-fatal",
          "[app][data][threads]")
{
  const std::filesystem::path absent =
      std::filesystem::path(NSE_TEST_DATA_DIR) / "nse-no-such-data-dir";
  REQUIRE_FALSE(std::filesystem::exists(absent));

  AsyncDataLoader loader(absent);
  std::unique_ptr<PresetMaterials> materials = loader.wait();

  REQUIRE(materials != nullptr);
  CHECK(loader.state() == DataLoadState::ready);
  CHECK_FALSE(loader.loading());
  CHECK_FALSE(materials->ok());
  CHECK_FALSE(materials->error().empty());
  CHECK(materials->materials().empty());
  REQUIRE(materials->data_handle() != nullptr);
  CHECK_FALSE(materials->data_handle()->has_photon());

  CHECK(loader.wait() == nullptr);
  CHECK(loader.poll() == nullptr);
}

TEST_CASE("data loader: destroying mid-load joins cleanly",
          "[app][data][threads][committed]")
{
  bool saw_loading_or_ready = false;
  {
    AsyncDataLoader loader(std::filesystem::path(NSE_TEST_DATA_DIR));
    const DataLoadState state = loader.state();
    saw_loading_or_ready =
        (state == DataLoadState::loading || state == DataLoadState::ready);
    // Immediately go out of scope without polling or waiting.
  }
  CHECK(saw_loading_or_ready);
}
