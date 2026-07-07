#pragma once

// Accessor over the generated atomic_weights.hpp table. Standard atomic
// weights A_i (amu) for Z = 1..100 — the exact values the Phase 0 gate
// used (docs plan.txt step 4). Converting barns/atom to macroscopic
// quantities (Material) needs A_i.

#include "nse/data/atomic_weights.hpp"
#include "nse/data/errors.hpp"

#include <string>

namespace nse::data {

// Standard atomic weight of element Z (amu); RangeError outside 1..100.
inline double atomic_weight_amu(int z) {
    if (z < atomic_weight_min_z || z > atomic_weight_max_z) {
        throw RangeError("atomic_weight_amu: Z=" + std::to_string(z) +
                         " outside 1.." +
                         std::to_string(atomic_weight_max_z));
    }
    return atomic_weight_amu_table[static_cast<std::size_t>(z - 1)];
}

}  // namespace nse::data
