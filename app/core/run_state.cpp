#include "run_state.hpp"

namespace nse::app
{

const char *run_state_name(RunState state)
{
  switch(state)
  {
  case RunState::idle:
    return "idle";
  case RunState::compiling:
    return "compiling";
  case RunState::running:
    return "running";
  case RunState::cancelling:
    return "stopping";
  case RunState::finished:
    return "finished";
  case RunState::failed:
    return "failed";
  }
  return "unknown";
}

} // namespace nse::app
