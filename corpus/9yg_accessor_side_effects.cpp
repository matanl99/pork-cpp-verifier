// STN-21: a std accessor (std.txt `reads`/`access`) on a non-const object is
// no call that modifies its arguments: two of them may stand in one
// expression, and next to a real change only what STN-21 allows may be used.
// std-trust: builtin

#include <algorithm>
#include <map>
#include <string>
#include <vector>

// rules: STN-21
// expect: stone: assuming std::find
bool has(std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }

// rules: STN-21
// expect: stone: assuming
int ends_and_middle(std::vector<int>& v) { return v.front() + v.back() + v.at(1); }

// rules: STN-21
// expect: stone: assuming
bool in_map(std::map<int, int>& m, int k) { return m.find(k) != m.end(); }

// rules: STN-21
// expect: stone: assuming
long length(std::string& s) { return s.end() - s.begin(); }

// rules: STN-21
// expect: stone: assuming
int pair_sum(std::vector<int>& v) { return v.size() > 1 ? v[0] + v[1] : 0; }

// rules: STN-21
// expect: stone
int sum2(int a, int b) { return a + b; }

// emplace_back may reallocate before or after v[0] is read.
// rules: STN-21
// expect: not-stone: the expression also reads 'v', which 'std::vector<int>::emplace_back<int>' may change
int read_and_grow(std::vector<int>& v) { return sum2(v[0], v.emplace_back(2)); }

// map::operator[] inserts: it is no accessor.
// rules: STN-21
// expect: not-stone: two calls with side effects in one expression
int two_inserts(std::map<int, int>& m) { return m[1] + m[2]; }

// std::remove writes through v.begin(), and v[0] reads an element it may move.
// rules: STN-21
// expect: not-stone: two calls with side effects in one expression
int read_and_remove(std::vector<int>& v) { return sum2(v[0], *std::remove(v.begin(), v.end(), 1)); }

// max_element only reads its range.
// rules: STN-21
// expect: stone: assuming std::max_element
int last_and_max(std::vector<int>& v) { return v.empty() ? 0 : sum2(v.back(), *std::max_element(v.begin(), v.end())); }

// A write through the accessor is a write of its own.
// rules: STN-20
// expect: not-stone: side effect inside expression: ++
int increment_element(std::vector<int>& v) { return ++v[0] + v[1]; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"has", [] {
       std::vector<int> v{1, 2, 3};
       return has(v, 2) && !has(v, 5) ? 0 : 1;
     }},
    {"ends_and_middle", [] {
       std::vector<int> v{1, 2, 3};
       return ends_and_middle(v) == 6 ? 0 : 1;
     }},
    {"in_map", [] {
       std::map<int, int> m{{1, 2}};
       return in_map(m, 1) && !in_map(m, 3) ? 0 : 1;
     }},
    {"length", [] {
       std::string s = "abc";
       return length(s) == 3 ? 0 : 1;
     }},
    {"pair_sum", [] {
       std::vector<int> v{4, 5};
       return pair_sum(v) == 9 ? 0 : 1;
     }},
    {"last_and_max", [] {
       std::vector<int> v{3, 9, 2};
       return last_and_max(v) == 11 ? 0 : 1;
     }},
    {"read_and_grow", [] {
       std::vector<int> v{1};
       v.shrink_to_fit();
       return read_and_grow(v) >= 0 ? 0 : 1;
     }})
#endif
