// SLV-52: varje sats ska nås i beviset. Kod som bara nås med fler element än
// --vector-bound (16) prövas aldrig, och död kod är inte heller bevisad.
// pork-args: --silver --no-warnings
#include <vector>

// rules: SLV-52
// expect: stone: not silver: line 10 is never reached in the proof
int beyond_bound(const std::vector<int>& v) {
  if (v.size() <= 16) return 0;
  return v[100];
}

// Död kod som inte kan ge ett fel: en varning (SLV-70, avstängd här).
// rules: SLV-52, SLV-70
// expect: silver
int dead_branch(int x) {
  const int y = x * 0;
  if (y != 0) return 1;
  return 0;
}

// Död kod som kunde ge ett fel.
// rules: SLV-52, SLV-70
// expect: stone: not silver: line 27 is never reached in the proof
int dead_failing_branch(int x, int z) {
  const int y = x * 0;
  if (y != 0) return x / z;
  return 0;
}

// Felet nås inom gränsen: det vanliga fyndet.
// rules: SLV-52
// expect: stone: not silver: precondition of 'std::vector::operator[]'
int within_bound(const std::vector<int>& v) {
  if (v.size() > 2) return v[100];
  return 0;
}

// rules: SLV-52
// expect: silver: assuming
int all_reached(const std::vector<int>& v) {
  if (v.size() > 2) return v[2];
  return 0;
}
