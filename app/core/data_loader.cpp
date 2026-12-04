#include "data_loader.hpp"

#include <utility>

namespace nse::app
{

AsyncDataLoader::AsyncDataLoader(std::filesystem::path data_dir)
{
  thread_ = std::thread([this, dir = std::move(data_dir)]() {
    try
    {
      result_ = std::make_unique<PresetMaterials>(dir);
    }
    catch(...)
    {
      // Prevent std::terminate() if allocation fails (e.g. std::bad_alloc).
      result_.reset();
    }
    done_.store(true, std::memory_order_release);
  });
}

AsyncDataLoader::~AsyncDataLoader()
{
  if(thread_.joinable())
    thread_.join();
}

DataLoadState AsyncDataLoader::state() const noexcept
{
  return done_.load(std::memory_order_acquire) ? DataLoadState::ready
                                               : DataLoadState::loading;
}

bool AsyncDataLoader::loading() const noexcept
{
  return !done_.load(std::memory_order_acquire);
}

std::unique_ptr<PresetMaterials> AsyncDataLoader::poll()
{
  if(!done_.load(std::memory_order_acquire))
    return nullptr;
  if(thread_.joinable())
    thread_.join();
  return std::move(result_);
}

std::unique_ptr<PresetMaterials> AsyncDataLoader::wait()
{
  if(thread_.joinable())
    thread_.join();
  return std::move(result_);
}

} // namespace nse::app
