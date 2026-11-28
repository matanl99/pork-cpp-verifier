// Anrop till funktioner i en annan TU: anropet antas kunna ändra allt det kan
// nå och kräva allt icke-tomt (STN-62, STN-89). Sunt men försiktigt.
#include "lib.hpp"

// Läsning genom const& ändrar inget.
// rules: STN-62
// expect: stone: assuming
int read_while_borrowed(std::vector<int>& v) {
  int& r = v[0];
  int s = sum(v);
  return r + s;
}

// rules: STN-62
// expect: stone: assuming
int at0_then_sum(const std::vector<int>& v) {
  const int& r = at0(v);
  return r + sum(v);
}

// rules: STN-62
// expect: not-stone: changes 'v' while 'r' borrows 'v[*]' and is used later
int at0_then_push(std::vector<int>& v) {
  const int& r = at0(v);
  v.push_back(1);
  return r;
}

// grow omallokerar.
// rules: STN-62
// expect: not-stone: changes 'v' while 'r' borrows 'v[*]' and is used later
int grow_while_borrowed(std::vector<int>& v) {
  int& r = v[0];
  grow(v);
  return r;
}

// touch skriver bara element, men utan sammanfattning antas den kunna
// omallokera (sunt, för försiktigt; i defs.cpp godtas samma sak).
// rules: STN-62
// expect: not-stone: changes 'v' while 'r' borrows 'v[*]' and is used later
int touch_while_borrowed(std::vector<int>& v) {
  int& r = v[0];
  touch(v);
  return r;
}

// rules: STN-89
// expect: not-stone: passes 'b', which may be empty, to 'Box::get'
int after_drop(Box& b) {
  b.drop();
  return b.get();
}

// fill fyller, men utan sammanfattning antas den kräva allt icke-tomt.
// rules: STN-89
// expect: not-stone: passes 'b', which may be empty, to 'Box::fill'
int after_fill(Box& b) {
  b.drop();
  b.fill();
  return b.get();
}

// rules: STN-89
// expect: not-stone: passes 'b', which may be empty, to 'Box::get'
int fresh() {
  Box b;
  return b.get();
}
