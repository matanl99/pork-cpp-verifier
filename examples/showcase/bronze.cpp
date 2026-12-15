// Bronze finds an output that depends on more than PORK_DEPENDS allows.
// Run from this directory (--flow also shows what each output depends on):
//   pork --flow bronze.cpp -- -std=c++23 -I../../include

#include <pork/annotations.hpp>

// Checks a login guess and sets how long to wait before answering.
// The wait must depend only on the number of failed attempts: if it also
// depends on the password, timing tells an attacker whether a guess was right.
bool check_login(int failed_attempts, int stored_hash, int guess_hash, int& delay_ms) {
  PORK_DEPENDS(delay_ms, failed_attempts);
  const bool match = guess_hash == stored_hash;
  delay_ms = match ? 0 : failed_attempts * 100;  // answers fast when right
  return match;
}

// Fixed: the same wait whether the guess was right or not.
bool check_login_fixed(int failed_attempts, int stored_hash, int guess_hash, int& delay_ms) {
  PORK_DEPENDS(delay_ms, failed_attempts);
  delay_ms = failed_attempts * 100;
  return guess_hash == stored_hash;
}
