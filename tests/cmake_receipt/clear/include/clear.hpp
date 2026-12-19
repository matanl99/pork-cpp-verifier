#pragma once
#include <vector>

namespace clear {

// Empties v, then reads keep: keep must not be an element of v.
int clear_and_read(std::vector<int>& v, const int& keep);

}  // namespace clear
