// An insertion into std::set, std::multiset or std::map ends no loan into
// it ([associative.reqmts.general]): no element moves and every iterator
// stays valid. It still writes the container: a task that inserts writes
// what it borrows (STN-206), and a function that inserts writes its
// parameter, as its callers see.
// std-trust: builtin
#include <map>
#include <set>
#include <thread>

// rules: STN-206
// expect: not-stone: loans: uses 'v' while the task of 't' may write 'v' (STN-206)
int set_size_while_inserting() {
  std::set<int> v;
  std::jthread t([&v] { v.insert(1); });
  return static_cast<int>(v.size());
}

// rules: STN-206
// expect: not-stone: loans: uses 'm' while the task of 't' may write 'm' (STN-206)
bool map_lookup_while_emplacing(std::map<int, int>& m) {
  std::jthread t([&m] { m.emplace(1, 2); });
  return m.contains(1);
}

// rules: STN-206
// expect: stone: assuming
void add_one(std::multiset<int>& s) { s.insert(1); }
// rules: STN-95
// expect: stone: assuming
void add_one_set(std::set<int>& s) { s.insert(1); }

// A function that inserts writes its parameter too.
// rules: STN-206
// expect: not-stone: loans: uses 's' while the task of 't' may write 's' (STN-206)
int count_while_adding(std::multiset<int>& s) {
  std::jthread t([&s] { add_one(s); });
  return static_cast<int>(s.count(1));
}

// The insertion keeps references and iterators, directly and through a
// call.
// rules: STN-95
// expect: stone: assuming
int reference_kept(std::set<int>& v) {
  const int& r = *v.begin();
  v.insert(1);
  auto it = v.begin();
  add_one_set(v);
  return r + *it;
}
