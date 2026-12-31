// pork-args: --silver
// std-trust: builtin
//
// Översättningsmeddelanden: en anropare nämner bara den anropade som inte
// kan översättas och var den anropas, inte dess hinder.
#include <utility>

// rules: SLV-106
// expect: stone: not silver: Silver does not handle ordering of double
bool before(std::pair<double, int> a, std::pair<double, int> b) {
  return a < b;
}

// Anroparen: namnet och var den anropar, inte hindret i before.
// rules: SLV-106
// expect: stone: not silver: Silver does not handle 'before' yet (called at 419_silver_messages.cpp:18)
int one(double x) {
  return before({x, 1}, {x, 2}) ? 1 : 0;
}

// Genom en annan funktion: anropet i den här funktionen som leder dit.
// rules: SLV-106
// expect: stone: not silver: Silver does not handle 'before' yet (called at 419_silver_messages.cpp:26 through 'one')
int two(double x) {
  int k = 1;
  return one(x) + k;
}
