#include "layout.hpp"

#include <algorithm>

namespace nse::app
{

LayoutDecision layout_decision(bool dock_root_empty, int stored_version,
                               bool forced)
{
  // FORCED FIRST, because Reset layout must work whatever the stored version
  // says - it is the door out of an arrangement a user has broken, and a reset
  // that did nothing on a current ini would be a menu item that lies.
  if(forced)
    return {true, "the layout was reset"};
  if(dock_root_empty)
    return {true, "there is no saved layout to keep"};
  if(stored_version > kLayoutVersion)
    return {false, "the saved layout was written by a later build and is left "
                   "as it is"};
  if(stored_version < kLayoutVersion)
    return {true, "the saved layout predates a panel this build has, so it is "
                  "rebuilt once"};
  return {false, "the saved layout is this build's"};
}

int layout_version_to_store(int stored_version)
{
  return std::max(stored_version, kLayoutVersion);
}

} // namespace nse::app
