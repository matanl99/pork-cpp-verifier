// std-trust: builtin
//
// STN-145: a call that is a path to what it changes (STN-10, STN-73,
// STN-76) may be the argument for a writable reference parameter of
// another call with a side effect: it runs to its end before the outer
// call's body starts, so the changes happen one after the other. The
// other arguments shall reach nothing the inner call names.

#include <cstddef>
#include <string>
#include <vector>

struct Counter {
  int n = 0;
  std::vector<int> v;
  // rules: STN-73
  // expect: stone: assuming
  Counter& add(int k) {
    n += k;
    return *this;
  }
  // rules: STN-76
  // expect: stone: assuming
  int& at(std::size_t i) { return v[i]; }
};

// rules: STN-10
// expect: stone: assuming
std::string& rtrim(std::string& s) {
  while (!s.empty() && s.back() == ' ') s.pop_back();
  return s;
}

// rules: STN-10
// expect: stone: assuming
std::string& ltrim(std::string& s, const std::string& chars = " ") {
  while (!s.empty() && chars.find(s.front()) != std::string::npos) s.erase(0, 1);
  return s;
}

// rules: STN-10
// expect: stone: assuming
int& first(std::vector<int>& v) { return v[0]; }

// rules: STN-10
// expect: stone: assuming
int& pushed(std::vector<int>& v) {
  v.push_back(0);
  return v.back();
}

// rules: STN-21
// expect: stone
void inc(int& x) { ++x; }

// rules: STN-21
// expect: stone
void set(int& x, int y) { x = y; }

// rules: STN-21
// expect: stone
void add_to(int& x, const int& y) { x += y; }

// rules: STN-21
// expect: stone
void both(int& x, int& y) { x = y; }

// rules: STN-21
// expect: stone: assuming
void bump(Counter& c) { c.n += 1; }

// --- Allowed ----------------------------------------------------------------

// rules: STN-145, STN-10
// expect: stone: assuming
std::string& trim(std::string& s) { return ltrim(rtrim(s)); }

// A variable bound to a reference parameter is not read at evaluation.
// rules: STN-145, STN-10
// expect: stone: assuming
std::string& trim_chars(std::string& s, const std::string& chars) { return ltrim(rtrim(s), chars); }

// rules: STN-145, STN-10
// expect: stone: assuming
void add_param(std::vector<int>& v, const int& y) { add_to(pushed(v), y); }

// rules: STN-145, STN-10
// expect: stone: assuming
void inc_first(std::vector<int>& v) { inc(first(v)); }

// rules: STN-145, STN-10
// expect: stone: assuming
void inc_pushed(std::vector<int>& v) { inc(pushed(v)); }

// rules: STN-145, STN-10
// expect: stone: assuming
void set_first(std::vector<int>& v, int k) { set(first(v), k); }

// rules: STN-145, STN-10
// expect: stone: assuming
void set_first_constant(std::vector<int>& v) {
  const int k = 3;
  set(first(v), k);
}

// rules: STN-145, STN-76
// expect: stone: assuming
void inc_at(Counter& c) { inc(c.at(0)); }

// rules: STN-145, STN-73
// expect: stone: assuming
void bump_added(Counter& c) { bump(c.add(2)); }

// --- Rejected ---------------------------------------------------------------

// v[1] may be read before or after first(v) runs.
// rules: STN-145, STN-21
// expect: not-stone: side effect inside expression: call to 'first' modifies its arguments (two calls with side effects in one expression: 'set' and 'first')
void set_from_element(std::vector<int>& v) { set(first(v), v[1]); }

// A reference to an element of v while pushed(v) may move the elements.
// rules: STN-145, STN-21
// expect: not-stone: side effect inside expression: call to 'pushed' modifies its arguments (two calls with side effects in one expression: 'add_to' and 'pushed')
void add_element(std::vector<int>& v) { add_to(pushed(v), v[0]); }

// rules: STN-145, STN-21
// expect: not-stone: side effect inside expression: call to 'first' modifies its arguments (two calls with side effects in one expression: 'both' and 'first')
void both_first(std::vector<int>& v) { both(first(v), first(v)); }

// rules: STN-145, STN-21
// expect: not-stone: side effect inside expression: call to 'first' modifies its arguments (two calls with side effects in one expression: 'set' and 'first')
void set_from_size(std::vector<int>& v) { set(first(v), static_cast<int>(v.size())); }

// The loan model sees the reference into v.
// rules: STN-145, STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
void add_borrowed(std::vector<int>& v) {
  const int& r = v[0];
  add_to(pushed(v), r);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"trim", [] { std::string s = "  ab  "; return trim(s) == "ab" ? 0 : 1; }},
               {"inc_first", [] { std::vector<int> v{1}; inc_first(v); return v[0] == 2 ? 0 : 1; }},
               {"inc_pushed", [] { std::vector<int> v{1}; inc_pushed(v); return v.size() == 2 && v[1] == 1 ? 0 : 1; }},
               {"set_first", [] { std::vector<int> v{1}; set_first(v, 7); return v[0] == 7 ? 0 : 1; }},
               {"inc_at", [] { Counter c{0, {4}}; inc_at(c); return c.v[0] == 5 ? 0 : 1; }},
               {"bump_added", [] { Counter c; bump_added(c); return c.n == 3 ? 0 : 1; }},
               {"add_borrowed", [] {
                  std::vector<int> v{1};
                  v.shrink_to_fit();
                  add_borrowed(v);
                  return v.size() == 2 ? 0 : 1;
                }},
               {"add_element", [] {
                  std::vector<int> v{1};
                  v.shrink_to_fit();
                  add_element(v);
                  return v.size() == 2 ? 0 : 1;
                }});
#endif

struct Point { int x; };
struct Points {
  Point point;
  // rules: STN-10
  // expect: stone
  const Point& at(int) const { return point; }
  // rules: STN-10
  // expect: stone
  const int& coordinate(int i) const { return at(i).x; }
};

// rules: STN-10
// expect: not-stone: does not outlive the call
const int& local_coordinate(int i) {
  Points local{};
  return local.at(i).x;
}
