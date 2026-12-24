// An insertion into std::set, std::multiset or std::map ends no loan into
// it ([associative.reqmts.general]): no element moves and every iterator
// stays valid. It still writes the container: a task that inserts writes
// what it borrows (STN-206), and a function that inserts writes its
// parameter, as its callers see. Since no loan ends, only the check of
// loans that end is skipped: an insertion while a task may read the set
// races (STN-192), and a lambda does not insert through shared ownership
// (STN-236).
// std-trust: builtin
#include <future>
#include <map>
#include <memory>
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

// The same through a lambda that captures the set by reference.
// rules: STN-95
// expect: stone: assuming
int reference_kept_lambda(std::set<int>& v) {
  const int& r = *v.begin();
  auto it = v.begin();
  auto add = [&v] { v.insert(1); };
  add();
  return r + *it;
}

// A lambda that erases ends them.
// rules: STN-95
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int reference_lost_lambda(std::set<int>& v) {
  const int& r = *v.begin();
  auto drop = [&v] { v.insert(1); v.erase(2); };
  drop();
  return r;
}

// A task reads the set while it is inserted into: a data race, directly,
// through a function that inserts, and through a lambda that does.
// rules: STN-95
// expect: stone: assuming
int count(const std::set<int>& s) { return static_cast<int>(s.size()); }

// rules: STN-192
// expect: not-stone: loans: changes 'v' while the task of 'f' may read 'v' (STN-192)
int insert_while_read(std::set<int>& v) {
  auto f = std::async(std::launch::async, [&v] { return count(v); });
  v.insert(1);
  return f.get();
}

// rules: STN-192
// expect: not-stone: loans: changes 'v' while the task of 'f' may read 'v' (STN-192)
int insert_call_while_read(std::set<int>& v) {
  auto f = std::async(std::launch::async, [&v] { return count(v); });
  add_one_set(v);
  return f.get();
}

// rules: STN-192
// expect: not-stone: loans: changes 'v' while the task of 'f' may read 'v' (STN-192)
int insert_lambda_while_read(std::set<int>& v) {
  auto f = std::async(std::launch::async, [&v] { return count(v); });
  auto add = [&v] { v.insert(1); };
  add();
  return f.get();
}

// The task is done before the insertion.
// rules: STN-192
// expect: stone: assuming
int insert_after_get(std::set<int>& v) {
  auto f = std::async(std::launch::async, [&v] { return count(v); });
  int n = f.get();
  v.insert(1);
  return n;
}

// rules: STN-236
// expect: not-stone: loans: lambda at line 123: changes '(the object behind a std::shared_ptr<std::set<int>>)' in a lambda
void insert_shared_in_lambda(std::shared_ptr<std::set<int>>& p) {
  auto add = [&p] { p->insert(1); };
  add();
}
