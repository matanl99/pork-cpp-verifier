// STN-88 across translation units: the callees (b.cpp) take, keep, read and
// reset shared owners; the callers here see only their declarations.
// std-trust: builtin
#include "shared.hpp"

// The callee reads through a full owner.
// rules: STN-88, STN-89
// expect: stone: assuming
int read_fresh() {
  auto g = std::make_shared<Gauge>();
  return peek(g);
}

// The callee reads through an owner that may be empty.
// rules: STN-88, STN-89
// expect: not-stone: empty
int read_empty() {
  std::shared_ptr<Gauge> g;
  return peek(g);
}

// The callee in the other unit resets the owner the reference was read through.
// rules: STN-88, STN-62
// expect: not-stone: loans
int reset_under_reference() {
  auto g = std::make_shared<Gauge>();
  const int& level = g->level;
  drop(g);
  return level;
}

// The callee resets another owner: the one read through keeps the object.
// rules: STN-88, STN-62
// expect: stone: assuming
int reset_other_owner() {
  auto g = std::make_shared<Gauge>();
  auto other = g;
  const int& level = g->level;
  drop(other);
  return level;
}

// A copy kept by the callee; the caller still reads its own owner.
// rules: STN-88
// expect: stone: assuming
int keep_and_read() {
  std::vector<std::shared_ptr<Gauge>> store;
  auto g = std::make_shared<Gauge>();
  remember(store, g);
  return g->level + static_cast<int>(store.size());
}

// An owner from the other unit is read after a check.
// rules: STN-88, STN-89
// expect: stone: assuming
int read_returned() {
  std::shared_ptr<Gauge> g = fresh_gauge();
  return g ? g->level : -1;
}

// The callee writes through a const shared owner: its verdict reaches the caller.
// rules: STN-88
// expect: not-stone: raise
void raise_twice(const std::shared_ptr<Gauge>& g) {
  raise(g);
  raise(g);
}
