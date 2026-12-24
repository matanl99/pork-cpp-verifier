#pragma once

#include <string_view>

namespace pork {
// Accept only a complete scalar entry and harness with no other obligations.
bool intervalProof(std::string_view program);
}
