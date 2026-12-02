// pork-args: --silver
//
// SLV-57: std::unique_ptr som {has, v}. Funktionerna ger 1 om modellen
// stämmer och delar annars med noll.

#include <memory>
#include <utility>
#include <vector>

struct Node {
  int v;
};

// rules: SLV-57
// expect: silver: assuming
int checked(const std::unique_ptr<int>& p) { return p ? *p % 7 : 0; }

// rules: SLV-57
// expect: stone: not silver: precondition of 'std::unique_ptr::operator*': get() != nullptr
int unchecked(const std::unique_ptr<int>& p) { return *p; }

// rules: SLV-57
// expect: silver: assuming
int made() {
  auto p = std::make_unique<Node>(Node{3});
  auto q = std::make_unique<int>();
  return 10 / (p->v + *q);
}

// rules: SLV-57
// expect: silver: assuming
int write_through(std::unique_ptr<Node> p) {
  if (!p) return 1;
  p->v = 4;
  return 10 / (*p).v;
}

// rules: SLV-57
// expect: silver: assuming
int reset_empties(std::unique_ptr<int> p) {
  p.reset();
  int z = 0;
  return p == nullptr ? 1 : 10 / z;
}

// rules: SLV-57
// expect: silver: assuming
int move_empties(std::unique_ptr<int> p, std::unique_ptr<int> q) {
  if (!p) return 1;
  q = std::move(p);
  auto r = std::move(q);
  int z = 0;
  return r && !q && !p ? 1 : 10 / z;
}

// rules: SLV-57
// expect: silver: assuming
void take(std::unique_ptr<int> p) {
  if (p) *p = 1;
}

// rules: SLV-57
// expect: silver: assuming
int passed_by_value(std::unique_ptr<int> p) {
  take(std::move(p));
  int z = 0;
  return !p ? 1 : 10 / z;
}

// rules: SLV-57
// expect: silver: assuming
int observed(std::unique_ptr<int> p) {
  p = nullptr;
  const int* g = p.get();
  int z = 0;
  return g == nullptr ? 1 : 10 / z;
}

// rules: SLV-57
// expect: silver: assuming
void push_through(std::unique_ptr<std::vector<int>>& p) {
  if (p && p->size() < 4) p->push_back(1);
}

struct Logged {
  int v;
  // rules: SLV-57
  // expect: stone: not silver: cannot translate to C: destructor (not translated yet)
  ~Logged() {}
};

// rules: SLV-57
// expect: stone: not silver: cannot translate to C: std::unique_ptr to struct Logged, whose destruction runs a user-provided destructor
bool owns_logged(const std::unique_ptr<Logged>& p) { return p != nullptr; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"checked", [] { return checked(std::make_unique<int>(8)) == 1 ? 0 : 1; }},
    {"unchecked", [] { return unchecked(nullptr); }},
    {"made", [] { return made() == 3 ? 0 : 1; }},
    {"write_through", [] { return write_through(std::make_unique<Node>(Node{1})) == 2 ? 0 : 1; }},
    {"reset_empties", [] { return reset_empties(std::make_unique<int>(1)) == 1 ? 0 : 1; }},
    {"move_empties", [] { return move_empties(std::make_unique<int>(1), nullptr) == 1 ? 0 : 1; }},
    {"take", [] { take(std::make_unique<int>(0)); return 0; }},
    {"passed_by_value", [] { return passed_by_value(std::make_unique<int>(1)) == 1 ? 0 : 1; }},
    {"observed", [] { return observed(std::make_unique<int>(1)) == 1 ? 0 : 1; }},
    {"push_through", [] {
       auto p = std::make_unique<std::vector<int>>();
       push_through(p);
       return p->size() == 1 ? 0 : 1;
     }},
    {"owns_logged", [] { return owns_logged(std::make_unique<Logged>()) ? 0 : 1; }})
#endif
