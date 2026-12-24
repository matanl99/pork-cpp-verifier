#pragma once

#include <cstddef>

namespace pork {
// Set once by the driver before launching any translation workers.
inline bool positionIntervals = false;
// STN-191: the nodes the range check walks per bound before it gives up
// and rejects the range (--range-bound-nodes, hidden: a test hook, so a
// corpus case shows the budget with a few arms).
inline std::size_t rangeBoundNodes = 4096;
}
