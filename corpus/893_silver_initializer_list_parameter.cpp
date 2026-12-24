// pork-args: --silver
// std-trust: builtin
//
// SLV-187: a std::initializer_list parameter is any list of at most the
// vector bound elements, its backing array an object of exactly them; a
// braced list at the call builds one.

#include <initializer_list>

// rules: SLV-187
// expect: silver: assuming
int halves(std::initializer_list<int> l) {
  long s = 0;
  for (int x : l) s += x / 2;
  return static_cast<int>(s / 16);
}

// begin() of a list that may be empty may be null: Stone rejects the read
// (STN-89), so the callers of first() below are not Stone either.
// rules: SLV-187, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int first(std::initializer_list<int> l) { return *l.begin(); }

// rules: SLV-187
// expect: silver: assuming
int last_or_zero(std::initializer_list<int> l) { return l.size() > 0 ? *(l.end() - 1) : 0; }

// rules: SLV-187
// expect: silver: assuming
int at_the_call() { return halves({1, 2, 3}) + last_or_zero({5}) + last_or_zero({}) + last_or_zero({4, 6}); }

// rules: SLV-187, STN-89
// expect: not-stone: calls non-stone 'first'
int empty_at_the_call() { return first({}); }

// rules: SLV-187, SLV-6
// expect: stone: not silver: division by zero
int counted_at_the_call() { return 10 / (last_or_zero({1, 0}) + last_or_zero({})); }

// rules: SLV-187, STN-89
// expect: not-stone: calls non-stone 'first'
int passed_on(std::initializer_list<int> l) { return l.size() > 0 ? first(l) : 0; }

// rules: SLV-187, SLV-6
// expect: stone: not silver: division by zero
int per_element(std::initializer_list<int> l) { return 100 / static_cast<int>(l.size()); }
