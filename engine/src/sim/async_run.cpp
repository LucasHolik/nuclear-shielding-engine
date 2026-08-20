#include "nse/sim/async_run.hpp"

#include "nse/sim/run_setup.hpp"

#include <stdexcept>
#include <utility>

namespace nse::sim
{

AsyncRun::~AsyncRun()
{
  // Never throws and never detaches (G2-D12). The cancel is what keeps this
  // from blocking for the rest of a long run: the worker stops at the next
  // chunk boundary and joins.
  request_cancel();
  if(thread_.joinable())
    thread_.join();
}

void AsyncRun::start(RunSetup &setup, std::uint64_t n_histories,
                     RunOptions opts)
{
  if(opts.cancel != nullptr)
    throw std::invalid_argument(
        "AsyncRun::start: RunOptions::cancel must be null - AsyncRun supplies "
        "its own flag and request_cancel() raises it. Two cancel sources "
        "behind one method is a lie about who can stop the run.");
  if(thread_.joinable())
    throw std::logic_error(
        "AsyncRun::start: a run is already in flight, or a finished one has "
        "not been collected - call wait() first. A result nobody waited for is "
        "not something to overwrite silently.");

  // A cancel belongs to the run it was asked of, so a request made while idle
  // does not silently stop the next one.
  cancel_.store(false, std::memory_order_relaxed);
  error_ = nullptr;
  result_ = RunResult{};
  opts.cancel = &cancel_;
  running_.store(true, std::memory_order_release);

  try
  {
    thread_ = std::thread([this, &setup, n_histories, opts] {
      try
      {
        result_ = make_simulation(setup).run(n_histories, opts);
      }
      catch(...)
      {
        // Including whatever make_simulation() throws: from out here the
        // distinction between "the run failed" and "the run could not be
        // built" is one the caller reads off the exception, not off which call
        // it came from.
        error_ = std::current_exception();
      }
      // Published before the join rather than after it, so a caller polling
      // running() sees the end of the run without having to wait() for it. The
      // join in wait() is what makes `result_` and `error_` safe to read.
      running_.store(false, std::memory_order_release);
    });
  }
  catch(...)
  {
    // A THREAD THAT COULD NOT BE CREATED STARTED NO RUN, and the flag has to
    // say so. It is raised before the thread exists because the thread itself
    // lowers it - setting it afterwards would race the end of a short run -
    // which leaves this the one path that has to put it back. Otherwise a
    // failed start would leave running() answering "yes" for the rest of the
    // object's life, over a run nobody ever started, while wait() refused to
    // collect it.
    running_.store(false, std::memory_order_release);
    throw;
  }
}

void AsyncRun::request_cancel()
{
  cancel_.store(true, std::memory_order_relaxed);
}

RunResult AsyncRun::wait()
{
  if(!thread_.joinable())
    throw std::logic_error(
        "AsyncRun::wait: there is no run to wait for - none was started, or "
        "one has already been collected.");
  thread_.join();
  if(error_)
  {
    // Cleared as it is thrown: a second wait() would otherwise be refused for
    // the wrong reason, and the run is over either way.
    const std::exception_ptr error = std::exchange(error_, nullptr);
    std::rethrow_exception(error);
  }
  return result_;
}

} // namespace nse::sim
