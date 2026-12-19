// Shared ownership (STN-88) with an explicit trust file: std::shared_ptr<T>
// and std::weak_ptr<T> are shared owners when T is a value type. Two copies
// may be the same object: keep(a, b) with b = a would write through a while
// r borrows through b, and the loan model sees both as the object behind a
// std::shared_ptr<std::vector<int>> (STN-236). A loan value as T is not a
// value type.
#include <memory>
#include <vector>

struct Box {
  std::shared_ptr<std::vector<int>> v;
};

struct Plain {
  std::unique_ptr<int> p;
};

// Gränsfall: unique_ptr (STN-69) är fortfarande en värdetyp.
// rules: STN-88, STN-69
// expect: stone: assuming
int unique_owner(const Plain& x) { return x.p ? *x.p : 0; }

// rules: STN-88, STN-236
// expect: not-stone: loans: changes 'a.v[*]' while 'r' borrows 'b.v[*][*]'
int keep(Box& a, Box& b) {
  const int& r = (*b.v)[0];
  a.v->push_back(1);
  return r;
}

// rules: STN-88
// expect: stone: assuming
int read_only(const std::shared_ptr<const int>& p) { return p ? *p : 0; }

// rules: STN-88
// expect: stone: assuming
int local_copy() {
  auto p = std::make_shared<int>(3);
  auto q = p;
  return *q;
}

// Ett lånevärde som typargument gör den inte till ett lånevärde.
// rules: STN-88
// expect: not-stone: shares ownership
int shared_pointer_to_loan(const std::shared_ptr<int*>& p) { return **p; }

// rules: STN-88
// expect: stone: assuming
bool expired(const std::weak_ptr<int>& w) { return w.expired(); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"unique_owner", [] { Plain x{std::make_unique<int>(2)}; return unique_owner(x) == 2 ? 0 : 1; }})
#endif
