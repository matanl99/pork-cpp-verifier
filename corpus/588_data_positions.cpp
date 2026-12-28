// STN-191: c.data() of a container whose size is not in its type has two
// known positions, the start and c.data() + c.size(). They may be the
// range given to a std function and the start and end of the loop that
// reads through the pointer; that c stays valid while the pointer is used
// is the loan model's. Of a std::array, data() is a position as an
// owned array's decay is.
// std-trust: builtin
#include <algorithm>
#include <array>
#include <span>
#include <string>
#include <vector>

// rules: STN-191
// expect: stone: assuming std::vector
int weight(const std::vector<int>& loads) {
  int w = 0;
  for (const int* p = loads.data(); p != loads.data() + loads.size(); ++p) w += *p;
  return w;
}

// rules: STN-191
// expect: stone: assuming std::vector
void halve(std::vector<int>& loads) {
  for (int* p = loads.data(); p != loads.data() + loads.size(); ++p) *p /= 2;
}

// rules: STN-191
// expect: stone: assuming
int weight_view(std::span<const int> loads) {
  int w = 0;
  for (const int* p = loads.data(); p != loads.data() + loads.size(); p++) w += *p;
  return w;
}

// rules: STN-191
// expect: stone: assuming
int vowels(const std::string& word) {
  int n = 0;
  for (const char* p = word.data(); p != word.data() + word.size(); ++p) n += (*p == 'a' || *p == 'o') ? 1 : 0;
  return n;
}

// rules: STN-191
// expect: stone: assuming std::sort, std::vector
void order(std::vector<int>& loads) { std::sort(loads.data(), loads.data() + loads.size()); }

// rules: STN-191
// expect: stone: assuming std::array
int third_load(const std::array<int, 4>& loads) { return *(loads.data() + 2); }

struct Crate {
  std::vector<int> loads;
  // rules: STN-191
  // expect: stone: assuming
  int heaviest() const {
    int top = 0;
    for (const int* p = loads.data(); p != loads.data() + loads.size(); ++p) top = std::max(top, *p);
    return top;
  }
};

// Counter-cases.
// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: + (into an array
int any_load(const std::vector<int>& loads) { return *(loads.data() + 2); }

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: - (into an array
int final_load(const std::vector<int>& loads) { return *(loads.data() + loads.size() - 1); }

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: + (into an array
void order_front(std::vector<int>& loads) { std::sort(loads.data(), loads.data() + 2); }

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: ++ (into an array
int weight_across(const std::vector<int>& a, const std::vector<int>& b) {
  int w = 0;
  for (const int* p = a.data(); p != b.data() + b.size(); ++p) w += *p;
  return w;
}

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: + (into an array
int weight_mixed(const std::vector<int>& a, const std::vector<int>& b) {
  int w = 0;
  for (const int* p = a.data(); p != a.data() + b.size(); ++p) w += *p;
  return w;
}

// The container changes while the pointer is used: no longer valid.
// rules: STN-191, STN-62
// expect: not-stone: loans: changes 'loads' while 'p' borrows 'loads[*]'
void echo(std::vector<int>& loads) {
  for (int* p = loads.data(); p != loads.data() + loads.size(); ++p) loads.push_back(*p);
}

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: ++ (into an array
int every_other(const std::string& word) {
  int n = 0;
  for (const char* p = word.data(); p != word.data() + word.size(); ++p) {
    n += *p;
    ++p;
  }
  return n;
}

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: + (into an array
int past_loads(const std::array<int, 4>& loads) { return *(loads.data() + 4); }

// data() of a std::array that is not const reads it, also as the start
// of a step to a constant end: the call changes nothing.
// rules: STN-191
// expect: stone: assuming std::array::data, std::sort, type std::array
void sort_loads(std::array<int, 4>& loads) { std::sort(loads.data(), loads.data() + 4); }
// rules: STN-191
// expect: stone: assuming std::array::data, std::sort, type std::array
void sort_middle(std::array<int, 4>& loads) { std::sort(loads.data() + 1, loads.data() + 4 - 1); }
// rules: STN-191
// expect: stone: assuming std::array
int sum_loads(std::array<int, 4>& loads) {
  int s = 0;
  for (int* p = loads.data(); p != loads.data() + 4; ++p) s += *p % 1000;
  return s;
}
// rules: STN-191
// expect: not-stone: steps a std::array iterator to position 5 of an array of 4
void sort_past(std::array<int, 4>& loads) { std::sort(loads.data(), loads.data() + 5); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"weight", [] { return weight({1, 2, 3}) == 6 && weight({}) == 0 ? 0 : 1; }},
               {"halve", [] {
                  std::vector<int> v{4, 8};
                  halve(v);
                  std::vector<int> none;
                  halve(none);
                  return v[0] == 2 && v[1] == 4 ? 0 : 1;
                }},
               {"weight_view", [] {
                  const std::vector<int> v{5, 6};
                  return weight_view(v) == 11 && weight_view({}) == 0 ? 0 : 1;
                }},
               {"vowels", [] { return vowels("logo") == 2 && vowels("") == 0 ? 0 : 1; }},
               {"order", [] {
                  std::vector<int> v{3, 1, 2};
                  order(v);
                  return v[0] == 1 && v[2] == 3 ? 0 : 1;
                }},
               {"third_load", [] { return third_load({1, 2, 3, 4}) == 3 ? 0 : 1; }},
               {"sort_loads", [] {
                  std::array<int, 4> a{4, 3, 2, 1};
                  sort_loads(a);
                  return a[0] == 1 && a[3] == 4 ? 0 : 1;
                }},
               {"sort_middle", [] {
                  std::array<int, 4> a{9, 3, 2, 0};
                  sort_middle(a);
                  return a[0] == 9 && a[1] == 2 && a[2] == 3 && a[3] == 0 ? 0 : 1;
                }},
               {"sum_loads", [] {
                  std::array<int, 4> a{1, 2, 3, 4};
                  return sum_loads(a) == 10 ? 0 : 1;
                }},
               {"Crate::heaviest", [] {
                  Crate c{{4, 9, 2}};
                  return c.heaviest() == 9 && Crate{}.heaviest() == 0 ? 0 : 1;
                }})
#endif
