#include "clear.hpp"

namespace clear {

int clear_and_read(std::vector<int>& v, const int& keep) {
  v.clear();
  return keep;
}

}  // namespace clear
