// Stone finds a dangling reference that the compiler does not warn about.
// Run from this directory:
//   pork stone.cpp -- -std=c++23
// Stone does not look for an empty vector or overflow. Add --silver (needs
// cbmc) to see that the fixed version is free of those too.

#include <vector>

// Adds a new reading and returns how far it is from the first one.
int add_reading(std::vector<int>& readings, int value) {
  const int& first = readings.front();
  readings.push_back(value);  // may move every element to new storage
  return value - first;       // 'first' may now refer to freed memory
}

// Fixed: copy the value before the vector can move. An empty vector and a
// difference too large for int are handled too, so Silver proves it.
long long add_reading_fixed(std::vector<int>& readings, int value) {
  if (readings.empty()) {
    readings.push_back(value);
    return 0;
  }
  const int first = readings.front();
  readings.push_back(value);
  return static_cast<long long>(value) - first;
}
