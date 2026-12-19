// pork-args: --silver
// std-trust: builtin
//
// The bucket interface of the unordered containers, without a hash function
// or a growth policy.

#include <cassert>
#include <unordered_map>
#include <unordered_set>

// rules: SLV-182
// expect: silver: assuming
bool bucket_of_a_key() {
  std::unordered_map<int, int> m{{1, 10}, {2, 20}};
  const bool ok = m.bucket(2) < m.bucket_count() && m.load_factor() > 0;
  assert(ok);
  return ok;
}

// rules: SLV-182
// expect: silver: assuming
bool rehash_gives_at_least_n() {
  std::unordered_multiset<int> s{1, 1, 2};
  s.rehash(5);
  const bool ok = s.bucket_count() >= 5 && s.max_bucket_count() >= s.bucket_count();
  assert(ok);
  return ok;
}

// rules: SLV-182
// expect: stone: not silver: assertion 'ok'
bool count_kept_over_insert() {
  std::unordered_set<int> s{1};
  unsigned long b = s.bucket_count();
  s.insert(9);
  const bool ok = s.bucket_count() == b;
  assert(ok);
  return ok;
}

// rules: SLV-182
// expect: stone: not silver: precondition of 'std::unordered_set::bucket': bucket_count() > 0
bool bucket_of_an_empty_set() {
  std::unordered_set<int> s;
  return s.bucket(1) == 0;
}
