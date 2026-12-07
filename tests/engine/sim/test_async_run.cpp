// AsyncRun (Phase 9 G2b-C6, G2-D12): a run on a thread of its own.
//
// This is the engine half of a GUI's Run button, and its failure modes are
// LIFETIME failures rather than wrong numbers - a detached worker still
// writing through a destroyed setup, a result read before the join, a second
// run started over a first. So the cases here are about the state machine and
// the destructor, and the one number they do check is the one that says the
// facade changed nothing: an async run of N histories produces bit-identical
// tallies to a synchronous run of N histories.
//
// Headless and offline, like everything in tests/. The destruction-while-
// running case is the one the sanitiser leg is for: under ASan its failure is
// a use-after-free, and ordinarily it would simply pass.

#include "nse/sim/async_run.hpp"

#include "nse/data/data_set.hpp"
#include "nse/sim/run_setup.hpp"
#include "nse/sim/scenario.hpp"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

using nse::data::DataSet;
using nse::sim::AsyncRun;
using nse::sim::compile;
using nse::sim::RunOptions;
using nse::sim::RunResult;
using nse::sim::RunSetup;
using nse::sim::Scenario;
using nse::transport::ParticleType;

#ifdef NSE_TEST_DATA_DIR
namespace
{

const DataSet &repo_data()
{
  static const DataSet data{std::filesystem::path(NSE_TEST_DATA_DIR)};
  return data;
}

// A small water shell with a point photon source: cheap per history, so a run
// long enough to cancel in the middle is still a fraction of a second.
Scenario water_shell(std::uint64_t histories)
{
  Scenario s;
  s.name = "async water shell";
  s.seed = 0x5EED0A5;
  s.histories = histories;
  s.shells.push_back({"water", {"Water", {}}, 5.0, 5.0, 1.0});
  s.source.kind = nse::sim::SourceKind::point_isotropic;
  s.source.species = ParticleType::photon;
  s.source.spectrum = nse::sim::SpectrumKind::mono;
  s.source.energy_MeV = 1.0;
  s.tallies.deposition = true;
  return s;
}

std::unique_ptr<RunSetup> setup_for(std::uint64_t histories)
{
  return compile(water_shell(histories), repo_data());
}

// A failure that arrives MID-RUN rather than at compile time, which is the
// shape G2-D9 is about. An observer is the honest way to get one through the
// public interface: a throwing observer is a run failure by the same rule
// (swallowing it while holding the merge lock is the alternative), and it
// needs no broken scenario - validate() refuses those long before a thread is
// started, which is a different story with a different test.
struct ThrowingObserver : nse::sim::RunObserver
{
  void on_progress(const nse::sim::RunProgress &,
                   const nse::transport::Tallies &,
                   const nse::transport::Instrumentation &) override
  {
    throw std::runtime_error("observer said no");
  }
};

} // namespace

TEST_CASE("an async run produces exactly what a synchronous one does",
          "[sim][async][threads][committed]")
{
  constexpr std::uint64_t kHistories = 512;
  const std::unique_ptr<RunSetup> sync_setup = setup_for(kHistories);
  const RunResult sync = nse::sim::make_simulation(*sync_setup).run(kHistories);

  const std::unique_ptr<RunSetup> async_setup = setup_for(kHistories);
  AsyncRun async;
  async.start(*async_setup, kHistories, RunOptions{});
  const RunResult result = async.wait();

  REQUIRE(result.histories == sync.histories);
  REQUIRE(result.cancelled == false);
  REQUIRE(result.chunk == sync.chunk);
  REQUIRE(result.threads == sync.threads);
  REQUIRE(result.mean_source_energy == sync.mean_source_energy);
  REQUIRE(result.mean_deposited_energy == sync.mean_deposited_energy);
  REQUIRE(result.mean_escaped_energy == sync.mean_escaped_energy);

  // The tallies themselves, stored state and all - the facade must not have
  // moved a bit of them.
  const nse::tally::EnergyDepositionTally *a =
      async_setup->tallies().deposition();
  const nse::tally::EnergyDepositionTally *b =
      sync_setup->tallies().deposition();
  REQUIRE(a != nullptr);
  REQUIRE(b != nullptr);
  for(std::size_t cell = 0; cell < async_setup->cell_volumes().size(); ++cell)
  {
    INFO("cell " << cell);
    REQUIRE(a->results(cell).count() == b->results(cell).count());
    REQUIRE(a->results(cell).mean() == b->results(cell).mean());
    REQUIRE(a->results(cell).m2() == b->results(cell).m2());
    REQUIRE(a->results(cell).max_score() == b->results(cell).max_score());
  }
}

TEST_CASE("an async run can be cancelled, and reports what it did",
          "[sim][async][threads][cancel]")
{
  constexpr std::uint64_t kHistories = 100000; // far more than will be run
  const std::unique_ptr<RunSetup> setup = setup_for(kHistories);

  RunOptions opts;
  opts.chunk = 64;

  AsyncRun async;
  async.start(*setup, kHistories, opts);
  async.request_cancel();
  const RunResult result = async.wait();

  // WHICH prefix it stopped on is a race (G2-D8) - what is not is that it
  // stopped on a chunk boundary, said so, and reported both counts.
  REQUIRE(result.histories_requested == kHistories);
  REQUIRE(result.histories < kHistories);
  REQUIRE(result.histories % opts.chunk == 0);
  REQUIRE(result.cancelled == true);
  REQUIRE(async.running() == false);
}

TEST_CASE("a cancel asked of no run does not stop the next one",
          "[sim][async][threads][cancel]")
{
  constexpr std::uint64_t kHistories = 128;
  const std::unique_ptr<RunSetup> setup = setup_for(kHistories);

  AsyncRun async;
  async.request_cancel(); // while idle: belongs to no run
  async.start(*setup, kHistories, RunOptions{});
  const RunResult result = async.wait();
  REQUIRE(result.histories == kHistories);
  REQUIRE(result.cancelled == false);
}

TEST_CASE("AsyncRun refuses a cancel flag of the caller's",
          "[sim][async][threads]")
{
  const std::unique_ptr<RunSetup> setup = setup_for(16);
  std::atomic<bool> mine{false};
  RunOptions opts;
  opts.cancel = &mine;

  AsyncRun async;
  // Accepted-and-refused beats ignored: a caller holding a flag AsyncRun does
  // not watch would have a Stop button that works only sometimes.
  REQUIRE_THROWS_AS(async.start(*setup, 16, opts), std::invalid_argument);
  REQUIRE(async.running() == false);
}

TEST_CASE("starting a second run over a first is refused",
          "[sim][async][threads]")
{
  constexpr std::uint64_t kHistories = 20000;
  const std::unique_ptr<RunSetup> setup = setup_for(kHistories);
  const std::unique_ptr<RunSetup> other = setup_for(kHistories);

  AsyncRun async;
  async.start(*setup, kHistories, RunOptions{});
  REQUIRE_THROWS_AS(async.start(*other, kHistories, RunOptions{}),
                    std::logic_error);
  async.request_cancel();
  async.wait();

  // And a FINISHED run that was collected leaves the object startable again.
  async.start(*other, 64, RunOptions{});
  REQUIRE(async.wait().histories == 64);
}

TEST_CASE("waiting on a run that was never started is refused",
          "[sim][async][threads]")
{
  AsyncRun async;
  REQUIRE_THROWS_AS(async.wait(), std::logic_error);

  // And so is waiting twice: the second call has nothing to collect.
  const std::unique_ptr<RunSetup> setup = setup_for(32);
  async.start(*setup, 32, RunOptions{});
  async.wait();
  REQUIRE_THROWS_AS(async.wait(), std::logic_error);
}

TEST_CASE("an exception from the run comes out of wait()",
          "[sim][async][threads]")
{
  constexpr std::uint64_t kHistories = 64;
  const std::unique_ptr<RunSetup> setup = setup_for(kHistories);
  ThrowingObserver thrower;
  RunOptions opts;
  opts.chunk = 8; // eight chunks, so the failure lands after the first merge
  opts.observer = &thrower;
  opts.observer_interval_seconds = 0.0;

  AsyncRun async;
  async.start(*setup, kHistories, opts);
  REQUIRE_THROWS_AS(async.wait(), std::runtime_error);
  REQUIRE(async.running() == false);

  // A throwing run has NO result and the master holds however many chunks had
  // merged (G2-D9) - the trap for a GUI that catches and then draws.
  REQUIRE(setup->tallies().deposition()->results(0).count() < kHistories);

  // The failure was consumed, so the object is idle rather than stuck: a
  // second wait() is refused for having nothing to collect, not for still
  // holding the old exception.
  REQUIRE_THROWS_AS(async.wait(), std::logic_error);
}

TEST_CASE("destroying a running AsyncRun cancels and joins it",
          "[sim][async][threads]")
{
  constexpr std::uint64_t kHistories = 1000000; // it will not get near this
  const std::unique_ptr<RunSetup> setup = setup_for(kHistories);
  {
    RunOptions opts;
    opts.chunk = 64;
    AsyncRun async;
    async.start(*setup, kHistories, opts);
    // Falls off the end while the worker is mid-run. The destructor must
    // cancel and JOIN - a detached worker would go on writing through `setup`
    // and through the AsyncRun's own members after both had gone. Under ASan
    // that is what this case is asking about; ordinarily it just returns.
  }
  // The run stopped where it was told to, and the setup is intact afterwards.
  REQUIRE(setup->tallies().deposition() != nullptr);
  REQUIRE(setup->tallies().deposition()->results(0).count() < kHistories);
}

TEST_CASE("AsyncRun refuses caller-supplied live counters or abort flag",
          "[sim][async][threads]")
{
  const std::unique_ptr<RunSetup> setup = setup_for(16);
  AsyncRun async;

  {
    nse::sim::LiveCounters live;
    RunOptions opts;
    opts.live = &live;
    REQUIRE_THROWS_AS(async.start(*setup, 16, opts), std::invalid_argument);
    REQUIRE(async.running() == false);
  }

  {
    std::atomic<bool> abort_flag{false};
    RunOptions opts;
    opts.abort = &abort_flag;
    REQUIRE_THROWS_AS(async.start(*setup, 16, opts), std::invalid_argument);
    REQUIRE(async.running() == false);
  }
}

TEST_CASE("AsyncRun exposes live_progress and request_abort stops mid-chunk",
          "[sim][async][threads]")
{
  constexpr std::uint64_t kHistories = 1000000;
  const std::unique_ptr<RunSetup> setup = setup_for(kHistories);

  RunOptions opts;
  opts.chunk = 10000;
  opts.threads = 2;

  AsyncRun async;
  async.start(*setup, kHistories, opts);
  while(async.live_progress().histories_simulated == 0 && async.running())
    std::this_thread::yield();

  const nse::sim::LiveProgress mid = async.live_progress();
  REQUIRE(mid.histories_requested == kHistories);
  REQUIRE(mid.chunks_total == 100);

  async.request_abort();
  const RunResult r = async.wait();
  REQUIRE(r.cancelled == true);
  REQUIRE(r.histories < kHistories);
  REQUIRE(r.histories % opts.chunk == 0);
  REQUIRE(async.running() == false);

  const nse::sim::LiveProgress done = async.live_progress();
  REQUIRE(done.active_workers == 0);
  REQUIRE(done.histories_merged == r.histories);
  REQUIRE(done.histories_simulated >= r.histories);

  // Starting a subsequent run resets abort_ and live_ counters cleanly, and
  // a concurrent polling thread sees monotone non-decreasing counters.
  constexpr std::uint64_t kSecondHistories = 512;
  const std::unique_ptr<RunSetup> setup2 = setup_for(kSecondHistories);
  RunOptions opts2;
  opts2.chunk = 64;
  opts2.threads = 4;
  async.start(*setup2, kSecondHistories, opts2);

  std::atomic<bool> stop_polling{false};
  std::string poll_failure;
  std::thread poller([&] {
    nse::sim::LiveProgress prev{};
    bool has_prev = false;
    while(!stop_polling.load(std::memory_order_acquire))
    {
      const nse::sim::LiveProgress snap = async.live_progress();
      if(snap.histories_simulated > kSecondHistories ||
         snap.histories_merged > kSecondHistories || snap.chunks_claimed > 8 ||
         snap.chunks_merged > 8 || snap.active_workers > 4 ||
         snap.histories_requested != kSecondHistories ||
         snap.chunks_total != 8 ||
         snap.histories_simulated < snap.histories_merged ||
         snap.chunks_claimed < snap.chunks_merged)
      {
        poll_failure = "live_progress violated invariants during run";
        break;
      }
      if(has_prev && (snap.histories_simulated < prev.histories_simulated ||
                      snap.histories_merged < prev.histories_merged ||
                      snap.chunks_claimed < prev.chunks_claimed ||
                      snap.chunks_merged < prev.chunks_merged))
      {
        poll_failure = "live_progress moved backwards during run";
        break;
      }
      prev = snap;
      has_prev = true;
      std::this_thread::yield();
    }
  });

  const RunResult r2 = async.wait();
  stop_polling.store(true, std::memory_order_release);
  poller.join();
  INFO(poll_failure);
  REQUIRE(poll_failure.empty());

  REQUIRE(r2.histories == kSecondHistories);
  REQUIRE(r2.cancelled == false);
  const nse::sim::LiveProgress done2 = async.live_progress();
  REQUIRE(done2.histories_simulated == kSecondHistories);
  REQUIRE(done2.histories_merged == kSecondHistories);
  REQUIRE(done2.histories_requested == kSecondHistories);
  REQUIRE(done2.chunks_claimed == 8);
  REQUIRE(done2.chunks_merged == 8);
  REQUIRE(done2.chunks_total == 8);
  REQUIRE(done2.active_workers == 0);
}

TEST_CASE("an abort asked while idle does not stop the next run",
          "[sim][async][threads][abort]")
{
  constexpr std::uint64_t kHistories = 128;
  const std::unique_ptr<RunSetup> setup = setup_for(kHistories);

  AsyncRun async;
  async.request_abort(); // while idle before any run
  async.start(*setup, kHistories, RunOptions{});
  const RunResult first = async.wait();
  REQUIRE(first.histories == kHistories);
  REQUIRE(first.cancelled == false);

  // Also while idle between two collected runs.
  const std::unique_ptr<RunSetup> setup2 = setup_for(kHistories);
  async.request_abort();
  async.start(*setup2, kHistories, RunOptions{});
  const RunResult second = async.wait();
  REQUIRE(second.histories == kHistories);
  REQUIRE(second.cancelled == false);
}

TEST_CASE("destroying a running AsyncRun aborts a large-chunk run cleanly",
          "[sim][async][threads][abort]")
{
  constexpr std::uint64_t kHistories = 1000000;
  const std::unique_ptr<RunSetup> setup = setup_for(kHistories);
  {
    RunOptions opts;
    opts.chunk = 10000;
    opts.threads = 2;
    AsyncRun async;
    async.start(*setup, kHistories, opts);
    while(async.live_progress().histories_simulated == 0 && async.running())
      std::this_thread::yield();
  }
  REQUIRE(setup->tallies().deposition() != nullptr);
  REQUIRE(setup->tallies().deposition()->results(0).count() < kHistories);
}

#endif // NSE_TEST_DATA_DIR
