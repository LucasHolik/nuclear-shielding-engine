#pragma once

#include <string_view>

namespace nse {

// Engine version, maintained by hand in version.cpp. The unit tests
// cross-check it against the CMake project() version so the two cannot
// drift apart.
std::string_view version();

int version_major();
int version_minor();
int version_patch();

} // namespace nse
