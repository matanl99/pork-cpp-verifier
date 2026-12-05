// P-31 (STN-89): ett `std::unique_ptr<T>&`-argument till en egen funktion som
// inte tömmer ägaren. Sammanfattningen säger vad funktionen kan ha tömt; en
// kontroll (`if (p)`, `if (!p) return;`) säger bara att platsen redan var tom
// på grenen och gör inte att ägaren räknas som tömd efter anropet. Anroparen
// behåller då sitt eget tillstånd: en full ägare är full efteråt, en som kan
// vara tom kan fortfarande vara det. Gäller funktioner i samma
// översättningsenhet; lånemodellen har inga sammanfattningar mellan enheter.

#include <memory>
#include <utility>

// rules: STN-89
// expect: stone: assuming
// loans: ok
void touch(std::unique_ptr<int>& p) {
  if (p) *p = 2;
}

// rules: STN-89
// expect: stone: assuming
// loans: ok
void bump(std::unique_ptr<int>& p) {
  if (!p) return;
  *p += 1;
}

// rules: STN-89
// expect: stone: assuming
// loans: ok
void drop(std::unique_ptr<int>& p) { p.reset(); }

// rules: STN-89
// expect: stone: assuming
// loans: ok
void check_then_drop(std::unique_ptr<int>& p) {
  if (!p) return;
  p.reset();
}

// rules: STN-89
// expect: stone: assuming
// loans: ok
void maybe_drop(std::unique_ptr<int>& p, bool c) {
  if (c) p.reset();
}

// rules: STN-89
// expect: stone: assuming
// loans: ok
int steal(std::unique_ptr<int>& p) {
  std::unique_ptr<int> q = std::move(p);
  return q ? *q : 0;
}

struct Node {
  std::unique_ptr<int> child;
};

// rules: STN-89
// expect: stone: assuming
// loans: ok
void touch_child(Node& n) {
  if (n.child) *n.child = 1;
}

// rules: STN-89
// expect: stone: assuming
// loans: ok
void drop_child(Node& n) {
  if (n.child) n.child.reset();
}

// rules: STN-89
// expect: stone: assuming
// loans: ok
int touched() {
  auto p = std::make_unique<int>(1);
  touch(p);
  return *p;
}

// rules: STN-89
// expect: stone: assuming
// loans: ok
int bumped() {
  auto p = std::make_unique<int>(1);
  bump(p);
  return *p;
}

// rules: STN-89
// expect: stone: assuming
// loans: ok
int child_touched() {
  Node n{std::make_unique<int>(1)};
  touch_child(n);
  return *n.child;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'p', which may be empty
// loans: rejected: dereferences 'p', which may be empty
int dropped() {
  auto p = std::make_unique<int>(1);
  drop(p);
  return *p;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'p', which may be empty
// loans: rejected: dereferences 'p', which may be empty
int checked_then_dropped() {
  auto p = std::make_unique<int>(1);
  check_then_drop(p);
  return *p;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'p', which may be empty
// loans: rejected: dereferences 'p', which may be empty
int maybe_dropped(bool c) {
  auto p = std::make_unique<int>(1);
  maybe_drop(p, c);
  return *p;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'p', which may be empty
// loans: rejected: dereferences 'p', which may be empty
int stolen() {
  auto p = std::make_unique<int>(1);
  steal(p);
  return *p;
}

// En tom ägare är fortfarande tom efter touch.
// rules: STN-89
// expect: not-stone: loans: dereferences 'p', which may be empty
// loans: rejected: dereferences 'p', which may be empty
int still_empty() {
  std::unique_ptr<int> p;
  touch(p);
  return *p;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'n.child', which may be empty
// loans: rejected: dereferences 'n.child', which may be empty
int child_dropped() {
  Node n{std::make_unique<int>(1)};
  drop_child(n);
  return *n.child;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"touched", [] { return touched() == 2 ? 0 : 1; }},
    {"bumped", [] { return bumped() == 2 ? 0 : 1; }},
    {"child_touched", [] { return child_touched() == 1 ? 0 : 1; }},
    {"dropped", [] { return dropped(); }},
    {"checked_then_dropped", [] { return checked_then_dropped(); }},
    {"maybe_dropped", [] { return maybe_dropped(true); }},
    {"stolen", [] { return stolen(); }},
    {"still_empty", [] { return still_empty(); }},
    {"child_dropped", [] { return child_dropped(); }})
#endif
