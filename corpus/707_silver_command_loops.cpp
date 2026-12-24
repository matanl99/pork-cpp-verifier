// pork-args: --silver
// std-trust: builtin
// SLV-156: a loop that reads commands until the input ends, with a round
// of several branches, is proved by induction. The invariant is the
// conjunction of the preconditions of the steps the state is given to.
#include <pork/annotations.hpp>

#include <iostream>

struct Door {
  int level;    // 0 to 10
  bool open;
  bool locked;  // never open while locked
};

#define DOOR_OK(d) ((d).level >= 0 && (d).level <= 10 && !((d).open && (d).locked))

// rules: SLV-156
// expect: silver
Door raise(Door d, int by) {
  PORK_PRE(DOOR_OK(d));
  PORK_POST(Door r, DOOR_OK(r));
  if (by > 0 && by <= 10 - d.level) d.level += by;
  return d;
}

// rules: SLV-156
// expect: silver
Door toggle(Door d) {
  PORK_PRE(DOOR_OK(d));
  PORK_POST(Door r, DOOR_OK(r));
  if (!d.locked) d.open = !d.open;
  return d;
}

// rules: SLV-156
// expect: silver
void lock(Door& d, bool on) {
  PORK_PRE(DOOR_OK(d));
  PORK_POST(void, DOOR_OK(d));
  if (on) d.open = false;
  d.locked = on;
}

// rules: SLV-156
// expect: silver
int shown(Door d) { return d.open ? 0 : d.level; }

// Branches by command, a second read, an early return, and output; the
// state also goes to a function without a contract, which is no step.
// rules: SLV-156
// expect: silver: assuming input std::cin, output std::cout
int run_door() {
  Door d{0, false, false};
  char c = ' ';
  while (std::cin >> c) {
    if (c == 'r') {
      int by = 0;
      if (!(std::cin >> by)) return 2;
      d = raise(d, by);
    } else if (c == 't') {
      d = toggle(d);
    } else if (c == 'l') {
      lock(d, true);
    } else if (c == 'u') {
      lock(d, false);
    } else if (c == 'q') {
      break;
    } else {
      return 2;
    }
    std::cout << shown(d) << '\n';
  }
  return d.level;
}

// A branch that changes the state itself breaks the invariant: after
// "t x r" the door is open and locked when raise is called.
// rules: SLV-156
// expect: stone: not silver: precondition of 'raise'
int run_door_forced(std::istream& in) {
  Door d{0, false, false};
  char c = ' ';
  while (in >> c) {
    if (c == 'r') {
      d = raise(d, 1);
    } else if (c == 't') {
      d = toggle(d);
    } else if (c == 'x') {
      d.locked = true;  // the door may be open
    }
  }
  return d.level;
}

// rules: SLV-156
// expect: silver
int bump(int n) {
  PORK_PRE(n >= 0 && n < 100);
  PORK_POST(int r, r == n + 1);
  return n + 1;
}

// The count breaks the invariant only after 100 rounds. The proof by
// induction fails, and the retry with the loop unrolled stops before it
// can confirm the error.
// rules: SLV-156, SLV-125
// expect: stone: not silver (model limit): loop proof reached the unrolling limit of 64 steps
int count_plus(std::istream& in) {
  int n = 0;
  char c = ' ';
  while (in >> c) {
    if (c == '+') n = bump(n);
    std::cout << n << '\n';
  }
  return n;
}

// rules: SLV-156
// expect: silver: assuming input std::istream&, output std::cout
int count_plus_capped(std::istream& in) {
  int n = 0;
  char c = ' ';
  while (in >> c) {
    if (c == '+' && n < 99) n = bump(n);
    std::cout << n << '\n';
  }
  return n;
}

// rules: SLV-156
// expect: silver
int advance(int n) { return n < 1000 ? n + 1 : n; }

// No step: the state goes only to a function without a contract, and the
// loop is unrolled.
// rules: SLV-156
// expect: stone: not silver: loop proof reached the unrolling limit of
int count_without_contract(std::istream& in) {
  int n = 0;
  char c = ' ';
  while (in >> c) {
    if (c == '+') n = advance(n);
    std::cout << n << '\n';
  }
  return n;
}

// rules: SLV-156
// expect: silver
int add_at_most(int n, int limit) {
  PORK_PRE(n >= 0 && n <= limit);
  PORK_POST(int r, r >= 0 && r <= limit);
  return n < limit ? n + 1 : n;
}

// A precondition that reads a variable of the round: the loop is unrolled.
// rules: SLV-156
// expect: stone: not silver: loop proof reached the unrolling limit of
int count_to_read_limit(std::istream& in) {
  int n = 0;
  char c = ' ';
  while (in >> c) {
    int limit = 0;
    if (!(in >> limit) || limit < n) return n;
    n = add_at_most(n, limit);
    std::cout << n << '\n';
  }
  return n;
}

// A limit fixed before the loop may be read.
// rules: SLV-156
// expect: silver: assuming input std::istream&, output std::cout
int count_to_limit(std::istream& in, int limit) {
  PORK_PRE(limit >= 0);
  int n = 0;
  char c = ' ';
  while (in >> c) {
    if (c == '+') n = add_at_most(n, limit);
    std::cout << n << '\n';
  }
  return n;
}
