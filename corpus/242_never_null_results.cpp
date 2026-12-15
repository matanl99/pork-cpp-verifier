// STN-140: en egen funktion vars alla returer är kända icke-null (`&x`,
// resultatet av en annan sådan funktion) ger en pekare som inte är null; resultatet får avrefereras direkt. En retur som kan
// vara null, eller en pekarparameter som returneras, ger STN-112 som förut.

struct Node {
  int value;
};

// rules: STN-140, STN-11
// expect: stone
const Node* pick(const Node& a, const Node& b, bool first) { return first ? &a : &b; }

// rules: STN-140
// expect: stone
int use_pick(const Node& a, const Node& b) { return pick(a, b, true)->value + pick(a, b, false)->value; }

// Resultatet av en annan funktion som aldrig ger null.
// rules: STN-140, STN-11
// expect: stone
const Node* pick_again(const Node& a, const Node& b) { return pick(b, a, true); }

// rules: STN-140
// expect: stone
int use_pick_again(const Node& a, const Node& b) { return pick_again(a, b)->value; }

// En gren kan ge null: som förut.
// rules: STN-140, STN-11
// expect: stone
const Node* maybe(const Node& a, bool give) {
  if (!give) return nullptr;
  return &a;
}

// rules: STN-140, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int use_maybe(const Node& a) { return maybe(a, true)->value; }

// En returnerad pekarparameter är inte känd icke-null.
// rules: STN-140, STN-11
// expect: stone
const Node* pass(const Node* n) { return n; }

// rules: STN-140, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int use_pass(const Node& a) { return pass(&a)->value; }

// Recursion: the summary is a fixpoint (STN-62); every return is non-null.
// rules: STN-140, STN-11
// expect: stone
const Node* deep(const Node& a, int n) { return n <= 0 ? &a : deep(a, n - 1); }

// rules: STN-140, STN-62
// expect: stone
int use_deep(const Node& a) { return deep(a, 2)->value; }

// En funktion utan definition här kan ge null.
const Node* elsewhere(const Node& a);

// rules: STN-140, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int use_elsewhere(const Node& a) { return elsewhere(a)->value; }

// En virtuell funktion: en annan implementation kan ge null.
struct Base {
  virtual ~Base() = default;
  // rules: STN-140, STN-11
  // expect: stone
  virtual const Node* node(const Node& a) const { return &a; }
};

// rules: STN-140, STN-112
// expect: not-stone: loans: dereferences 'n', which may be null
int use_virtual(const Base& b, const Node& a) {
  const Node* n = b.node(a);
  return n->value;
}

// The deepest call returns null: the result may be null.
// rules: STN-140, STN-11
// expect: stone
const Node* deep_null(const Node& a, int n) { return n <= 0 ? nullptr : n == 1 ? &a : deep_null(a, n - 1); }

// rules: STN-140, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int use_deep_null(const Node& a) { return deep_null(a, 2)->value; }

#ifdef PORK_RUN
#include <pork/run.hpp>
const Node* elsewhere(const Node& a) { return &a; }
PORK_RUN_CASES(
    {"use_pick", [] { Node a{1}, b{2}; return use_pick(a, b) == 3 ? 0 : 1; }},
    {"use_pick_again", [] { Node a{1}, b{2}; return use_pick_again(a, b) == 2 ? 0 : 1; }},
    {"use_maybe", [] { Node a{1}; return use_maybe(a) == 1 ? 0 : 1; }},
    {"use_pass", [] { Node a{1}; return use_pass(a) == 1 ? 0 : 1; }},
    {"use_deep", [] { Node a{1}; return use_deep(a) == 1 ? 0 : 1; }},
    {"deep_null", [] { Node a{1}; return deep_null(a, 3) == &a && deep_null(a, 0) == nullptr ? 0 : 1; }},
    {"use_elsewhere", [] { Node a{1}; return use_elsewhere(a) == 1 ? 0 : 1; }},
    {"use_virtual", [] { Base b; Node a{1}; return use_virtual(b, a) == 1 ? 0 : 1; }})
#endif
