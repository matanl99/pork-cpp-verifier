// STN-162: lånen i en lokal ligger i fältet de lagrades i.
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct Two {
  std::span<const int> a;
  std::span<const int> b;
};
struct Outer {
  Two t;
  int n;
};
struct Views {
  std::string_view a;
  std::string_view b;
};

// --- godtas ------------------------------------------------------------------

// rules: STN-162
// expect: stone: assuming
int other_field(std::vector<int>& x, std::vector<int>& y) {
  Two p{x, y};
  y.push_back(1);
  return p.a[0];
}

// rules: STN-162
// expect: stone: assuming
char other_view(std::string& x, std::string& y) {
  Views p{x, y};
  y.push_back('1');
  return p.a[0];
}

// rules: STN-162
// expect: stone: assuming
int designated_other(std::vector<int>& x, std::vector<int>& y) {
  Two p{.a = y, .b = x};
  y.push_back(1);
  return p.b[0];
}

// rules: STN-162, STN-93
// expect: stone: assuming
int stored_other(std::vector<int>& x, std::vector<int>& y) {
  Two p{x, x};
  p.b = y;
  y.push_back(1);
  return p.a[0];
}

// rules: STN-162, STN-93
// expect: stone: assuming
int scope_other(std::vector<int>& x) {
  Two p{x, x};
  {
    std::vector<int> t{1};
    p.b = t;
  }
  return p.a[0];
}

// rules: STN-162
// expect: stone: assuming
int range_other(std::vector<int>& x, std::vector<int>& y) {
  Two p{x, y};
  y.push_back(1);
  int r = 0;
  for (int v : p.a) r += v;
  return r;
}

// --- avvisas -----------------------------------------------------------------

// rules: STN-162
// expect: not-stone: loans: changes 'x' while 'p' borrows 'x[*]' and is used later
int same_field(std::vector<int>& x, std::vector<int>& y) {
  Two p{x, y};
  x.push_back(1);
  return p.a[0];
}

// Kopian håller lånen som helhet.
// rules: STN-162
// expect: not-stone: loans: changes 'y' while 'p' borrows 'y[*]' and is used later
int copy_whole(std::vector<int>& x, std::vector<int>& y) {
  Two p{x, y};
  y.push_back(1);
  Two q = p;
  return q.a[0];
}

// rules: STN-162
// expect: not-stone: loans: changes 'y' while 'p' borrows 'y[*]' and is used later
int reference_to_object(std::vector<int>& x, std::vector<int>& y) {
  Two p{x, y};
  const Two& r = p;
  y.push_back(1);
  return r.b[0];
}

// rules: STN-162
// expect: not-stone: loans: changes 'y' while 'p' borrows 'y[*]' and is used later
int pointer_into_field(std::vector<int>& x, std::vector<int>& y) {
  Two p{x, y};
  const std::span<const int>* q = &p.b;
  y.push_back(1);
  return (*q)[0];
}

// rules: STN-162
// expect: not-stone: loans: changes 'y' while 'p' borrows 'y[*]' and is used later
int used_in_next_round(std::vector<int>& x, std::vector<int>& y, int n) {
  Two p{x, y};
  int r = 0;
  for (int i = 0; i < n; ++i) {
    r += p.b[0];
    y.push_back(1);
  }
  return r + p.a[0];
}

// rules: STN-162
// expect: not-stone: loans: changes 'y' while 'l' borrows 'y[*]' and is used later
int captured(std::vector<int>& x, std::vector<int>& y) {
  Two p{x, y};
  auto l = [&] { return p.b[0]; };
  y.push_back(1);
  return l();
}

// rules: STN-162
// expect: not-stone: loans: changes 'y' while 'p' borrows 'y[*]' and is used later
int stored_same(std::vector<int>& x, std::vector<int>& y) {
  Two p{x, x};
  p.b = y;
  y.push_back(1);
  return p.b[0];
}

// rules: STN-162
// expect: not-stone: loans: 'p' borrows 't[*]', which goes out of scope at line 151 while 'p' is used at line 152
int scope_same(std::vector<int>& x) {
  Two p{x, x};
  {
    std::vector<int> t{1};
    p.b = t;
  }
  return p.b[0];
}

// Liveness per första fält: o.t används, så båda lånen i o.t lever.
// rules: STN-162
// expect: not-stone: loans: changes 'y' while 'o' borrows 'y[*]' and is used later
int nested_same_first(std::vector<int>& x, std::vector<int>& y) {
  Outer o{Two{x, y}, 1};
  y.push_back(1);
  return o.t.a[0];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"other_field", [] { std::vector<int> x{7}, y{1}; return other_field(x, y) == 7 ? 0 : 1; }},
    {"other_view", [] { std::string x = "a long string that lives on the heap, not inline", y = "b long string that lives on the heap, not inline"; return other_view(x, y) == 'a' ? 0 : 1; }},
    {"designated_other", [] { std::vector<int> x{7}, y{1}; return designated_other(x, y) == 7 ? 0 : 1; }},
    {"stored_other", [] { std::vector<int> x{7}, y{1}; return stored_other(x, y) == 7 ? 0 : 1; }},
    {"scope_other", [] { std::vector<int> x{7}; return scope_other(x) == 7 ? 0 : 1; }},
    {"range_other", [] { std::vector<int> x{7}, y{1}; return range_other(x, y) == 7 ? 0 : 1; }})
#endif
