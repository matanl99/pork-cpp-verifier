// Stone finds a dangling reference that the compiler does not warn about.
// Run from this directory:
//   pork stone.cpp -- -std=c++23

#include <vector>

// Adds a new reading and returns how far it is from the first one.
int add_reading(std::vector<int>& readings, int value) {
  const int& first = readings.front();
  readings.push_back(value);  // may move every element to new storage
  return value - first;       // 'first' may now refer to freed memory
}

// Fixed: copy the value before the vector can move. This is Stone; Silver
// (pork --silver) also asks for a non-empty vector at front() and checks
// value - first for overflow.
int add_reading_fixed(std::vector<int>& readings, int value) {
  const int first = readings.front();
  readings.push_back(value);
  return value - first;
}
