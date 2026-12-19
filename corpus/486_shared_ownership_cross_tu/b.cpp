// std-trust: builtin
#include "shared.hpp"

#include <utility>

// rules: STN-88, STN-89
// expect: stone: assuming
int peek(const std::shared_ptr<Gauge>& g) { return g->level; }

// rules: STN-88, STN-89
// expect: stone: assuming
void drop(std::shared_ptr<Gauge>& g) { g.reset(); }

// rules: STN-88
// expect: stone: assuming
void remember(std::vector<std::shared_ptr<Gauge>>& store, std::shared_ptr<Gauge> g) {
  store.push_back(std::move(g));
}

// rules: STN-88
// expect: stone: assuming
std::shared_ptr<Gauge> fresh_gauge() { return std::make_shared<Gauge>(); }

// Through a const std::shared_ptr only reads (STN-70).
// rules: STN-88, STN-70
// expect: not-stone: writable access through a const std::shared_ptr<Gauge>
void raise(const std::shared_ptr<Gauge>& g) { ++g->level; }
