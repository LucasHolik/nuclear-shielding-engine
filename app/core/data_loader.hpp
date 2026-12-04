#pragma once

// AsyncDataLoader (D-007): loads and verifies PresetMaterials on a background
// thread so the GUI window and 3D geometry preview can open immediately.
//
// Strictly GUI-free and RAII-safe: the destructor joins the worker thread if
// still running, never detaching. Callers poll non-blockingly per frame via
// poll(), or block deterministically via wait() when --autorun is active.

#include "preset_materials.hpp"

#include <atomic>
#include <filesystem>
#include <memory>
#include <thread>

namespace nse::app
{

enum class DataLoadState
{
  loading,
  ready
};

class AsyncDataLoader
{
public:
  // Start loading and photon-binding PresetMaterials from `data_dir` on a
  // background thread. Never throws from PresetMaterials construction; matches
  // PresetMaterials' non-fatal contract on missing or corrupt data.
  explicit AsyncDataLoader(std::filesystem::path data_dir);
  ~AsyncDataLoader();

  AsyncDataLoader(const AsyncDataLoader &) = delete;
  AsyncDataLoader &operator=(const AsyncDataLoader &) = delete;
  AsyncDataLoader(AsyncDataLoader &&) = delete;
  AsyncDataLoader &operator=(AsyncDataLoader &&) = delete;

  DataLoadState state() const noexcept;
  bool loading() const noexcept;

  // Non-blocking check: returns the finished PresetMaterials once the worker
  // has completed, joining the thread and transferring ownership once. Returns
  // nullptr while still loading or after ownership has already been taken.
  std::unique_ptr<PresetMaterials> poll();

  // Blocking join used for --autorun determinism (D-007): waits for the
  // worker thread to finish and transfers ownership once (or nullptr if
  // already taken).
  std::unique_ptr<PresetMaterials> wait();

private:
  // Declaration order is destruction order, reversed: `thread_` is destroyed
  // (joined in ~AsyncDataLoader()) before `result_` and `done_`.
  std::atomic<bool> done_{false};
  std::unique_ptr<PresetMaterials> result_;
  std::thread thread_;
};

} // namespace nse::app
