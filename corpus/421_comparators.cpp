// std-trust: builtin
//
// STN-177: en ordnad behållare eller en sorterande algoritm kräver en strikt
// svag ordning ([alg.sorting]). std::less_equal, std::greater_equal,
// std::equal_to och std::not_equal_to är aldrig det (a <= a är sant), så
// koden är odefinierad oavsett värden: std::sort kan läsa utanför vektorn.
#include <algorithm>
#include <functional>
#include <map>
#include <queue>
#include <set>
#include <unordered_set>
#include <vector>

// ---- Ordnade behållare
// rules: STN-177
// expect: not-stone: local variable 's' has type std::set<int, std::less_equal<int>> (std::set<int, std::less_equal<int>> orders by std::less_equal<int>, which is not a strict weak ordering
int set_less_equal() {
  std::set<int, std::less_equal<int>> s;
  s.insert(1);
  return static_cast<int>(s.size());
}
// rules: STN-177
// expect: not-stone: local variable 'm' has type std::map<int, int, std::equal_to<int>> (std::map<int, int, std::equal_to<int>> orders by std::equal_to<int>, which is not a strict weak ordering
int map_equal_to() {
  std::map<int, int, std::equal_to<int>> m;
  return m[1];
}
// rules: STN-177
// expect: not-stone: local variable 'q' has type std::priority_queue<int, std::vector<int>, std::greater_equal<>> (std::priority_queue<int, std::vector<int>, std::greater_equal<void>> orders by std::greater_equal<void>, which is not a strict weak ordering
int queue_greater_equal() {
  std::priority_queue<int, std::vector<int>, std::greater_equal<>> q;
  q.push(1);
  return q.top();
}
// rules: STN-177
// expect: not-stone: parameter 's'
int param_not_equal_to(const std::set<int, std::not_equal_to<int>>& s) {
  return static_cast<int>(s.size());
}
// rules: STN-177
// expect: stone: assuming
int set_greater() {
  std::set<int, std::greater<int>> s;
  s.insert(1);
  return static_cast<int>(s.size());
}
// rules: STN-177
// expect: stone: assuming
int queue_less() {
  std::priority_queue<int, std::vector<int>, std::less<>> q;
  q.push(1);
  return q.top();
}

// ---- Sorterande algoritmer
// rules: STN-177
// expect: not-stone: calls std::sort with the comparator std::greater_equal<int>, which is not a strict weak ordering
void sort_greater_equal(std::vector<int>& v) { std::sort(v.begin(), v.end(), std::greater_equal<int>()); }
// rules: STN-177
// expect: not-stone: calls std::ranges::sort with the comparator std::ranges::less_equal, which is not a strict weak ordering
void ranges_sort_less_equal(std::vector<int>& v) { std::ranges::sort(v, std::ranges::less_equal{}); }
// rules: STN-177
// expect: not-stone: calls std::max with the comparator std::less_equal<int>, which is not a strict weak ordering
int max_less_equal(int a, int b) { return std::max(a, b, std::less_equal<int>()); }
// rules: STN-177
// expect: stone: assuming
void sort_greater(std::vector<int>& v) { std::sort(v.begin(), v.end(), std::greater<>()); }
// rules: STN-177
// expect: stone: assuming
void ranges_sort_greater(std::vector<int>& v) { std::ranges::sort(v, std::ranges::greater{}); }

// ---- equal_to där likhet krävs, inte ordning
// rules: STN-177
// expect: stone: assuming
bool equal_with_equal_to(const std::vector<int>& a, const std::vector<int>& b) {
  return std::equal(a.begin(), a.end(), b.begin(), std::equal_to<int>());
}
// rules: STN-177
// expect: stone: assuming
int unordered_with_equal_to() {
  std::unordered_set<int, std::hash<int>, std::equal_to<int>> s;
  s.insert(1);
  return static_cast<int>(s.size());
}
