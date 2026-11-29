// pork-args: --silver
//
// PORK_OLD(e) i PORK_POST (SLV-51): värdet e hade vid ingången, så att
// eftervillkoret kan säga hur slutvärdet förhåller sig till det.
// PORK_UNCHANGED(e) är specialfallet e == PORK_OLD(e).

#include <pork/annotations.hpp>

#include <vector>

struct Node {
  int value;
};

// rules: SLV-51
// expect: silver
void bump(Node& n) {
  PORK_PRE(n.value < 100);
  PORK_POST(void, n.value == PORK_OLD(n.value) + 1);
  n.value = n.value + 1;
}

// Eftervillkoret stämmer inte med koden.
// rules: SLV-51
// expect: stone: not silver: postcondition of 'bump_by_two'
void bump_by_two(Node& n) {
  PORK_PRE(n.value < 100);
  PORK_POST(void, n.value == PORK_OLD(n.value) + 1);
  n.value = n.value + 2;
}

// Anroparen vet exakt värdet efter två anrop: förvillkoret för det andra
// håller, och resultatet ryms.
// rules: SLV-51, SLV-18
// expect: silver
int bump_twice(Node& n) {
  PORK_PRE(n.value < 50);
  bump(n);
  bump(n);
  return n.value;
}

// Växte med högst ett: det som inspelningen i ett spel behöver.
// rules: SLV-51
// expect: silver: assuming
void record(std::vector<int>& path, int x) {
  PORK_POST(void, path.size() <= PORK_OLD(path.size()) + 1);
  if (path.size() < 8) path.push_back(x);
}

// rules: SLV-51, SLV-18
// expect: silver: assuming
int record_three(std::vector<int>& path) {
  PORK_PRE(path.empty());
  record(path, 1);
  record(path, 2);
  record(path, 3);
  return 10 / (4 - static_cast<int>(path.size()));
}

// Fyra anrop kan ge storleken 4.
// rules: SLV-51, SLV-18
// expect: stone: not silver: division by zero
int record_four(std::vector<int>& path) {
  PORK_PRE(path.empty());
  record(path, 1);
  record(path, 2);
  record(path, 3);
  record(path, 4);
  return 10 / (4 - static_cast<int>(path.size()));
}

// *this vid ingången.
struct Counter {
  int count;

  // rules: SLV-51
  // expect: silver
  void increment() {
    PORK_PRE(count < 1000);
    PORK_POST(void, count > PORK_OLD(count));
    ++count;
  }
};

// En värdeparameter är redan ingångsvärdet; PORK_OLD gör ingen skillnad.
// rules: SLV-51
// expect: silver
int add(int a, int b) {
  PORK_PRE(a < 1000 && b < 1000 && a > -1000 && b > -1000);
  PORK_POST(int r, r == PORK_OLD(a) + b);
  return a + b;
}

// rules: SLV-51
// expect: not-stone: PORK_OLD of the result
int of_result(int a) {
  PORK_POST(int r, r == PORK_OLD(r));
  return a;
}

// rules: SLV-51
// expect: not-stone: PORK_OLD outside PORK_POST
void outside(Node& n) { n.value = PORK_OLD(n.value); }

// rules: SLV-51
// expect: not-stone: PORK_OLD inside PORK_OLD
void nested(Node& n) {
  PORK_PRE(n.value < 100);
  PORK_POST(void, n.value == PORK_OLD(PORK_OLD(n.value)) + 1);
  n.value = n.value + 1;
}

// rules: SLV-51
// expect: not-stone: PORK_OLD needs an integer, bool or enum value
void scaled(float& x) {
  PORK_PRE(x > 0.0f && x < 10.0f);
  PORK_POST(void, x >= PORK_OLD(x));
  x = x * 2.0f;
}

struct Box {
  int size;

  // rules: SLV-51
  // expect: not-stone: PORK_OLD in a constructor or destructor
  explicit Box(int s) : size(s) { PORK_POST(void, size == PORK_OLD(size)); }
};
