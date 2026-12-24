// Gold finds a postcondition that promises nothing. Silver proves that the
// function keeps its PORK_POST; Gold also proves that the PORK_POST rules
// out a result the function could otherwise return.
// Run from this directory (needs cbmc):
//   pork --gold gold.cpp -- -std=c++23 -I../../include

#include <pork/annotations.hpp>

// Meant to promise a result from 0 to 100, but || makes the condition true
// for every int: Silver proves it, and Gold reports that it excludes nothing.
int percent(int part, int whole) {
  PORK_PRE(whole > 0 && part >= 0 && part <= whole);
  PORK_POST(int r, r >= 0 || r <= 100);
  return static_cast<int>(static_cast<long long>(part) * 100 / whole);
}

// Fixed: with && the contract says what callers rely on, and Gold proves
// that it rules out results such as -1 and 101.
int percent_fixed(int part, int whole) {
  PORK_PRE(whole > 0 && part >= 0 && part <= whole);
  PORK_POST(int r, r >= 0 && r <= 100);
  return static_cast<int>(static_cast<long long>(part) * 100 / whole);
}
