// STN-4: `void` som typargument i en betrodd mall räknas som en värdetyp,
// eftersom en instans aldrig lagrar ett objekt av typen void:
// `std::expected<void, E>` håller bara E, och de genomskinliga
// jämförelseobjekten (`std::less<>`, `std::greater<>`) håller ingenting.
// `void*` är en pekare och prövas som en sådan. De andra typargumenten
// prövas som förut.
// std-trust: builtin
#include <algorithm>
#include <expected>
#include <functional>
#include <map>
#include <queue>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// --- godtas

// rules: STN-4
// expect: stone: assuming
std::expected<void, std::string> check(const int x) {
  if (x < 0) return std::unexpected(std::string("negative"));
  return {};
}
// rules: STN-4
// expect: stone: assuming
int use_check(const int x) {
  const std::expected<void, std::string> r = check(x);
  if (!r) return 1;
  *r;
  return 0;
}
// rules: STN-4
// expect: stone: assuming
std::size_t error_length(const int x) {
  const std::expected<void, std::string> r = check(x);
  return r ? 0 : r.error().size();
}
// rules: STN-4
// expect: stone: assuming
int lookup_view(const std::map<std::string, int, std::less<>>& m, const std::string_view key) {
  const auto it = m.find(key);
  return it == m.end() ? 0 : it->second;
}
// rules: STN-4
// expect: stone: assuming
bool has(const std::set<int, std::less<>>& s, const int x) {
  return s.contains(x);
}
// rules: STN-4
// expect: stone: assuming
int smallest(const std::vector<int>& xs) {
  std::priority_queue<int, std::vector<int>, std::greater<>> q;
  for (const int x : xs) q.push(x);
  return q.empty() ? 0 : q.top();
}
// rules: STN-4
// expect: stone: assuming
void sort_down(std::vector<int>& v) {
  std::ranges::sort(v, std::greater<>{});
}

// --- underkänns

// rules: STN-4, STN-62
// expect: not-stone: loans: changes 'm' while 'it' borrows
int erase_then_read(std::map<std::string, int, std::less<>>& m, const std::string_view key) {
  const auto it = m.find(key);
  if (it == m.end()) return 0;
  m.erase(std::string(key));
  return it->second;
}
// rules: STN-4
// expect: not-stone: parameter 'v' has type const std::vector<void *> &
std::size_t count_pointers(const std::vector<void*>& v) {
  return v.size();
}
struct Raw {
  void* p;
};
// rules: STN-4
// expect: not-stone: return type std::expected<void, Raw> (template argument Raw of std::expected<void, Raw> is not a value type
std::expected<void, Raw> raw_error(int* p) {
  return std::unexpected(Raw{p});
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"check", [] { return check(1).has_value() && !check(-1).has_value() ? 0 : 1; }},
    {"use_check", [] { return use_check(1) == 0 && use_check(-1) == 1 ? 0 : 1; }},
    {"error_length", [] { return error_length(-1) == 8 && error_length(1) == 0 ? 0 : 1; }},
    {"lookup_view", [] {
       const std::map<std::string, int, std::less<>> m{{"a string that is long enough to live on the heap", 3}};
       return lookup_view(m, "a string that is long enough to live on the heap") == 3 && lookup_view(m, "b") == 0 ? 0 : 1;
     }},
    {"has", [] { return has({1, 2}, 2) && !has({1, 2}, 3) ? 0 : 1; }},
    {"smallest", [] { return smallest({5, 2, 9}) == 2 ? 0 : 1; }},
    {"sort_down", [] {
       std::vector<int> v{1, 3, 2};
       sort_down(v);
       return v[0] == 3 && v[2] == 1 ? 0 : 1;
     }},
    {"erase_then_read", [] {
       std::map<std::string, int, std::less<>> m{{"a string that is long enough to live on the heap", 3}};
       return erase_then_read(m, "a string that is long enough to live on the heap") == 3 ? 0 : 1;
     }})
#endif
