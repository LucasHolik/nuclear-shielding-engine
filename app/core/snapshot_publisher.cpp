#include "snapshot_publisher.hpp"

#include <utility>

namespace nse::app
{

SnapshotPublisher::SnapshotPublisher(RunInvariants invariants)
    : invariants_(std::move(invariants)),
      scratch_(std::make_unique<RunSnapshot>()),
      published_(std::make_unique<RunSnapshot>()), track_copies_(0),
      callbacks_(0)
{}

SnapshotRequest SnapshotPublisher::request() const
{
  const std::lock_guard<std::mutex> lock(request_mu_);
  return request_;
}

void SnapshotPublisher::set_request(const SnapshotRequest &request)
{
  const std::lock_guard<std::mutex> lock(request_mu_);
  request_ = request;
}

void SnapshotPublisher::request_mesh_slice(sim::MeshAxis axis,
                                           std::size_t index)
{
  // THE PAIR UNDER ONE LOCK, which is what the three atomics could not do: the
  // axis and its index are one statement about which plane is wanted, and a
  // callback landing between two stores of them answered with a plane nobody
  // asked for.
  const std::lock_guard<std::mutex> lock(request_mu_);
  request_.mesh_axis = axis;
  request_.mesh_index = index;
}

void SnapshotPublisher::request_track_budget(std::size_t max_tracks)
{
  const std::lock_guard<std::mutex> lock(request_mu_);
  request_.max_tracks = max_tracks;
}

void SnapshotPublisher::on_progress(const sim::RunProgress &progress,
                                    const transport::Tallies &tallies,
                                    const transport::Instrumentation &instr)
{
  callbacks_.fetch_add(1, std::memory_order_relaxed);
  const SnapshotRequest asked = request();

  // The numbers, into the scratch buffer. This is the per-call cost and it is
  // what G5-O3's measurement (A15) is about.
  fill_snapshot(*scratch_, invariants_, progress, tallies, asked, work_);

  // THE TRACKS, ONCE. `instr.tracks` is null on every run that wired no
  // recorder, which is most of them.
  if(instr.tracks != nullptr)
  {
    // COMPLETE AND UNCHANGING once the freeze chunk has MERGED, and
    // `chunks_done` counts merged chunks - so chunk f has merged when
    // chunks_done > f (G4-D15).
    const bool frozen = progress.chunks_done > invariants_.track_freeze_chunk;
    // A FROZEN SET IS A REASON NOT TO COPY THE SAME PICTURE TWICE; IT IS NOT A
    // REASON TO IGNORE THE UI. The recorder's tracks stop changing at the
    // freeze - what the UI asked to SEE of them does not, and a budget the
    // publisher answered once and then ignored would leave
    // `request_track_budget` a request in name only. So a budget that MOVED
    // since the standing copy is answered by taking the set again; one that
    // did not still costs nothing, which is what keeps an ordinary run at
    // exactly one copy.
    const bool budget_moved =
        tracks_ != nullptr && asked.max_tracks != copied_budget_;
    // A CANCELLED RUN NEVER REACHES THAT CHUNK, and a picture that stayed
    // blank because the user pressed Stop would be the copy-once rule costing
    // exactly the thing it exists to serve. Claiming has stopped by then, so
    // what is left to merge is what was already claimed: the re-copies are a
    // handful, bounded by the chunks in flight, and the last of them is the
    // final picture. The count is reported (track_copies()) rather than
    // claimed, and the case for an ordinary run requires it to be 1.
    if((!frozen_ && (frozen || progress.cancelled)) || budget_moved)
    {
      auto copied = std::make_shared<TracksSnapshot>();
      decimate_tracks(*copied, *instr.tracks, asked.max_tracks);
      copied->complete = frozen;
      tracks_ = std::move(copied);
      copied_budget_ = asked.max_tracks;
      frozen_ = frozen;
      track_copies_.fetch_add(1, std::memory_order_relaxed);
    }
  }
  // Every published snapshot points at the ONE copy, which costs a reference
  // count rather than the vertices.
  scratch_->tracks = tracks_;

  // Publish: the exchange is the only thing the mutex covers, so a frame
  // never waits on a fill and a merge never waits on a frame.
  {
    const std::lock_guard<std::mutex> lock(mu_);
    std::swap(scratch_, published_);
    have_new_ = true;
  }
}

bool SnapshotPublisher::take(std::unique_ptr<RunSnapshot> &frame)
{
  const std::lock_guard<std::mutex> lock(mu_);
  if(!have_new_)
    return false;
  // AN EXCHANGE, NOT A READ. The caller hands back the buffer it owned last
  // frame and gets the newest one, so no buffer is ever owned by two threads:
  // the worker fills `scratch_`, the publisher holds `published_`, and the
  // caller holds the third.
  if(frame == nullptr)
    frame = std::make_unique<RunSnapshot>();
  std::swap(frame, published_);
  have_new_ = false;
  return true;
}

} // namespace nse::app
