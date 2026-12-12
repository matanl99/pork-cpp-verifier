// STN-189: a predicate, transform's operation and the operation of the
// numeric algorithms shall not modify the elements they are given
// ([algorithms.requirements], [alg.transform]/2, [accumulate]). As for a
// comparator (STN-177), one that takes an element as a non-const
// reference is rejected, also when its body only reads; by value or const&
// is fine. std::for_each is not affected.
// std-trust: builtin
#include <algorithm>
#include <list>
#include <numeric>
#include <vector>

struct Drain {
  // rules: STN-189
  // expect: stone
  bool operator()(int& level) const {
    level = 0;
    return true;
  }
};
// rules: STN-189
// expect: stone
static bool reset_and_match(int& level) {
  level = 0;
  return true;
}
// rules: STN-189
// expect: stone
static bool is_full(const int& level) { return level > 9; }

// The operation writes the element it reads ([alg.transform]/2).
// rules: STN-189
// expect: not-stone: calls std::transform with 'lambda at line 35' (takes 'level' as a non-const reference), which may change the elements it is given (STN-189, [algorithms.requirements])
void raise_all(std::vector<int>& levels, std::vector<int>& next) {
  std::transform(levels.begin(), levels.end(), next.begin(), [](int& level) {
    level = level + 1;
    return level;
  });
}
// A non-const reference that is only read is rejected too, as for a comparator.
// rules: STN-189
// expect: not-stone: which may change the elements it is given
void copy_raised(std::vector<int>& levels, std::vector<int>& next) {
  std::transform(levels.begin(), levels.end(), next.begin(), [](int& level) { return level + 1; });
}
// rules: STN-189
// expect: stone: assuming std::transform, std::vector
void copy_raised_const(const std::vector<int>& levels, std::vector<int>& next) {
  if (next.size() < levels.size()) return;
  std::transform(levels.begin(), levels.end(), next.begin(), [](const int& level) { return level + 1; });
}
// rules: STN-189
// expect: stone: assuming std::transform, std::vector
void copy_raised_value(const std::vector<int>& levels, std::vector<int>& next) {
  if (next.size() < levels.size()) return;
  std::transform(levels.begin(), levels.end(), next.begin(), [](int level) { return level + 1; });
}
// In place: the operation may not write its argument here either.
// rules: STN-189
// expect: stone: assuming std::transform, std::vector
void raise_in_place(std::vector<int>& levels) {
  std::transform(levels.begin(), levels.end(), levels.begin(), [](int level) { return level + 1; });
}
// A predicate ([algorithms.requirements]).
// rules: STN-189
// expect: not-stone: calls std::count_if with 'lambda at line 68'
long count_and_drain(std::vector<int>& levels) {
  return std::count_if(levels.begin(), levels.end(), [](int& level) {
    level = level - 1;
    return level > 3;
  });
}
// rules: STN-189
// expect: not-stone: calls std::find_if with 'reset_and_match'
bool find_reset(std::vector<int>& levels) {
  return std::find_if(levels.begin(), levels.end(), reset_and_match) != levels.end();
}
// rules: STN-189
// expect: stone: assuming std::find_if, std::vector
bool find_full(const std::vector<int>& levels) {
  return std::find_if(levels.begin(), levels.end(), is_full) != levels.end();
}
// A generic lambda with auto&& is instantiated with int&.
// rules: STN-189
// expect: not-stone: calls std::any_of with
bool any_forwarding(std::vector<int>& levels) {
  return std::any_of(levels.begin(), levels.end(), [](auto&& level) { return level > 9; });
}
// A function object of the program.
// rules: STN-189
// expect: not-stone: calls std::remove_if with 'Drain::operator()'
void drop_drained(std::vector<int>& levels) {
  levels.erase(std::remove_if(levels.begin(), levels.end(), Drain{}), levels.end());
}
// rules: STN-189
// expect: not-stone: calls std::erase_if with
void erase_drained(std::vector<int>& levels) { std::erase_if(levels, Drain{}); }
// rules: STN-189
// expect: not-stone: calls std::list::remove_if with
void list_drained(std::list<int>& levels) { levels.remove_if(Drain{}); }
// The numeric algorithms ([accumulate]).
// rules: STN-189
// expect: not-stone: calls std::accumulate with 'lambda at line 105'
long sum_and_clear(std::vector<int>& levels) {
  return std::accumulate(levels.begin(), levels.end(), 0L, [](long total, int& level) {
    long sum = total + level;
    level = 0;
    return sum;
  });
}
// rules: STN-189
// expect: stone: assuming std::accumulate, std::vector
long sum_levels(const std::vector<int>& levels) {
  return std::accumulate(levels.begin(), levels.end(), 0L, [](long total, int level) { return total + level; });
}
// The std::ranges form.
// rules: STN-189
// expect: not-stone: calls std::ranges::count_if with
long ranges_count_drain(std::vector<int>& levels) {
  return std::ranges::count_if(levels, [](int& level) {
    level = 0;
    return true;
  });
}
// for_each may modify through the iterator ([alg.foreach]).
// rules: STN-189
// expect: stone: assuming std::for_each, std::vector
void drain_all(std::vector<int>& levels) {
  std::for_each(levels.begin(), levels.end(), [](int& level) { level = 0; });
}
