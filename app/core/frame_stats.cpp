#include "frame_stats.hpp"

#include <algorithm>

namespace nse::app
{

void FrameStats::add(double seconds)
{
  ++count_;
  sum_ += seconds;
  max_ = std::max(max_, seconds);
  ring_[next_] = seconds;
  next_ = (next_ + 1) % kWindow;
}

double FrameStats::mean_seconds() const
{
  return count_ == 0 ? 0.0 : sum_ / static_cast<double>(count_);
}

std::size_t FrameStats::last_window_count() const
{
  return std::min(count_, kWindow);
}

double FrameStats::last_window_mean_seconds() const
{
  const std::size_t n = last_window_count();
  if(n == 0)
    return 0.0;
  // Summed from the ring rather than kept as a running total, so there is no
  // subtraction of a value that left the window and nothing to drift: a
  // hundred additions once per report is nothing, and a running window sum
  // is exactly the arithmetic a case would otherwise have to pin.
  double sum = 0.0;
  for(std::size_t i = 0; i < n; ++i)
    sum += ring_[i];
  return sum / static_cast<double>(n);
}

} // namespace nse::app
