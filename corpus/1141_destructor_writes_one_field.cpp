// A destructor whose summary is known changes only the places it writes
// through what the object holds: a null test of another field stays.

// std-trust: builtin

#include <optional>
#include <span>
#include <vector>

struct Slot {
  const int* p;
  int n;
};

struct Count {
  Slot& s;
  // rules: STN-172
  // expect: stone
  ~Count() { s.n = s.n + 1; }
};

struct Clear {
  Slot& s;
  // rules: STN-172
  // expect: stone
  ~Clear() { s.p = nullptr; }
};

struct CountThrough {
  Slot* s;
  // rules: STN-172
  // expect: stone
  ~CountThrough() {
    if (s != nullptr) s->n = s->n + 1;
  }
};

struct ClearThrough {
  std::span<Slot> s;
  // rules: STN-172
  // expect: stone: assuming
  ~ClearThrough() {
    if (!s.empty()) s[0].p = nullptr;
  }
};

struct Holder {
  Count c;
  int k;
};

struct Both : Count {
  // rules: STN-172
  // expect: stone
  ~Both() { s.p = nullptr; }
};

// rules: STN-172
// expect: stone
int counted_at_block_end(Slot& slot) {
  if (slot.p == nullptr) return 0;
  { Count w{slot}; }
  return *slot.p;
}

// rules: STN-172
// expect: stone
int counted_as_temporary(Slot& slot) {
  if (slot.p == nullptr) return 0;
  Count{slot};
  return *slot.p;
}

// rules: STN-172
// expect: stone
int counted_through_pointer(Slot& slot) {
  if (slot.p == nullptr) return 0;
  { CountThrough w{&slot}; }
  return *slot.p;
}

// rules: STN-172
// expect: stone
int counted_as_member(Slot& slot) {
  if (slot.p == nullptr) return 0;
  { Holder h{{slot}, 1}; }
  return *slot.p;
}

// rules: STN-172
// expect: stone: assuming
int counted_in_vector(Slot& slot) {
  if (slot.p == nullptr) return 0;
  {
    std::vector<Count> v;
    v.push_back(Count{slot});
  }
  return *slot.p;
}

// rules: STN-172
// expect: not-stone: may be null
int cleared_at_block_end(Slot& slot) {
  if (slot.p == nullptr) return 0;
  { Clear w{slot}; }
  return *slot.p;
}

// rules: STN-172
// expect: not-stone: may be null
int cleared_through_span(Slot& slot) {
  if (slot.p == nullptr) return 0;
  { ClearThrough w{std::span<Slot>(&slot, 1)}; }
  return *slot.p;
}

// The base counts, the derived class clears: both run.
// rules: STN-172
// expect: not-stone: may be null
int cleared_by_derived(Slot& slot) {
  if (slot.p == nullptr) return 0;
  { Both w{{slot}}; }
  return *slot.p;
}
