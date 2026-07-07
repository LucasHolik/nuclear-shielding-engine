#include "nse/version.hpp"

namespace nse {

// Bump together with the VERSION in the top-level CMakeLists.txt —
// tests/engine/test_version.cpp fails if the two disagree.
std::string_view version() { return "0.1.0"; }

int version_major() { return 0; }
int version_minor() { return 1; }
int version_patch() { return 0; }

} // namespace nse
