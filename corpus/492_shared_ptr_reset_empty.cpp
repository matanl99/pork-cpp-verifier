// STN-89, STN-88: a std::shared_ptr that reset() empties may be empty
// afterwards, as a std::unique_ptr is. libstdc++ declares reset() and swap()
// in a base class, so the call's object is a conversion to that base.
// std-trust: builtin
#include <memory>
#include <utility>
#include <vector>

struct Meter {
  int level = 0;
};

// rules: STN-89
// expect: not-stone: dereferences 'm', which may be empty
int after_reset(std::shared_ptr<Meter> m) {
  m.reset();
  return m->level;
}

// rules: STN-89
// expect: not-stone: dereferences 'm', which may be empty
int after_checked_reset(std::shared_ptr<Meter> m) {
  if (!m) return 0;
  m.reset();
  return m->level;
}

// rules: STN-89
// expect: not-stone: dereferences 'all[*]', which may be empty
int element_after_reset(std::vector<std::shared_ptr<Meter>>& all) {
  if (all.empty() || !all[0]) return 0;
  all[0].reset();
  return all[0]->level;
}

// rules: STN-89
// expect: not-stone: dereferences 'm', which may be empty
int after_swap_with_empty(std::shared_ptr<Meter> m) {
  std::shared_ptr<Meter> none;
  m.swap(none);
  return m->level;
}

// rules: STN-89
// expect: not-stone: 'm' is used after std::move(m)
int after_move(std::shared_ptr<Meter> m) {
  std::shared_ptr<Meter> other = std::move(m);
  return m->level + other->level;
}

// rules: STN-89
// expect: stone: assuming
int checked_after_reset(std::shared_ptr<Meter> m) {
  m.reset();
  return m ? m->level : 0;
}
