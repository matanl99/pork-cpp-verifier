// std-trust: builtin
//
// insert_range, insert_range_after and splice_after take a position in
// their own container; the range or list that goes in is another object.

#include <forward_list>
#include <list>
#include <vector>

// rules: STN-62, STN-74
// expect: stone: assuming
int vector_insert_range() {
  std::vector<int> v{1, 2, 3};
  std::vector<int> src{7, 8};
  v.insert_range(v.begin(), src);
  return v.front();
}

// rules: STN-62, STN-74
// expect: stone: assuming
int lists() {
  std::list<int> l{1, 2};
  std::list<int> src{7};
  auto kept = l.begin();
  l.insert_range(l.begin(), src);
  std::forward_list<int> f{1};
  std::forward_list<int> a{7, 8};
  std::forward_list<int> b{9};
  f.insert_range_after(f.before_begin(), a);
  f.splice_after(f.before_begin(), b);
  return *kept + f.front();
}

// rules: STN-62
// expect: not-stone: loans: operands 'v' and 'v' of the call to 'std::vector<int>::insert_range' may be the same object
int range_into_itself() {
  std::vector<int> v{1, 2};
  v.insert_range(v.begin(), v);
  return v[0];
}

// rules: STN-62, STN-74
// expect: not-stone: loans: the iterator argument of 'std::vector<int>::insert_range' must point into 'v'
int position_in_another() {
  std::vector<int> v{1};
  std::vector<int> s{3};
  v.insert_range(s.begin(), s);
  return v[0];
}

// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]'
int reference_kept_over_vector_insert() {
  std::vector<int> v{1, 2};
  std::vector<int> s{3};
  int& r = v[0];
  v.insert_range(v.begin(), s);
  return r;
}

// rules: STN-62
// expect: not-stone: loans: operands 'f' and 'f' of the call to 'std::forward_list<int>::splice_after' may be the same object
int splice_after_itself() {
  std::forward_list<int> f{1, 2};
  f.splice_after(f.before_begin(), f);
  return f.front();
}
