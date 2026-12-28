// std-trust: builtin
// STN-74, [list.ops], [forward.list.ops]: in splice(position, x, i) and
// splice(position, x, first, last), i and [first, last) are iterators into
// x. That they borrow x is the form itself, not an overlap with the
// changed x.
#include <forward_list>
#include <iterator>
#include <list>

// rules: STN-74
// expect: stone: assuming
bool splice_one(void) {
  std::list<int> c{1, 2, 3};
  std::list<int> d{8, 9};
  c.splice(c.begin(), d, std::next(d.begin()));
  return c.front() == 9;
}

// rules: STN-74
// expect: stone: assuming
bool splice_range(void) {
  std::list<int> c{1, 2, 3};
  std::list<int> d{8, 9};
  c.splice(c.end(), d, d.begin(), d.end());
  return c.size() == 5;
}

// rules: STN-74
// expect: stone: assuming
bool splice_after_one(void) {
  std::forward_list<int> c{1, 2};
  std::forward_list<int> d{8, 9};
  c.splice_after(c.begin(), d, d.begin());
  return c.front() == 1;
}

// rules: STN-74
// expect: stone: assuming
bool splice_after_range(void) {
  std::forward_list<int> c{1, 2};
  std::forward_list<int> d{8, 9, 7};
  c.splice_after(c.before_begin(), d, d.begin(), d.end());
  return c.front() == 9;
}

// An iterator into c held across the call stays valid.
// rules: STN-74
// expect: stone: assuming
int held_target_iterator(void) {
  std::list<int> c{1};
  std::list<int> d{8, 9};
  auto it = c.begin();
  c.splice(c.begin(), d, d.begin(), d.end());
  return *it;
}

// The position still has to point into the object of the call.
// rules: STN-74
// expect: position_from_source: not-stone: loans: the iterator argument of 'std::list<int>::splice' must point into 'c', not 'd[*]'
bool position_from_source(void) {
  std::list<int> c{1, 2};
  std::list<int> d{8, 9};
  c.splice(d.begin(), d, d.begin());
  return true;
}
