// pork-args: --silver --vector-growth=0 --silver-timeout=30
// std-trust: builtin
//
// SLV-55, STN-85: the erase-remove idiom as a statement is std::erase and,
// with std::remove_if, std::erase_if. Each accepted function gives 1 when
// the model holds and divides by zero otherwise.

#include <algorithm>
#include <string>
#include <vector>

// rules: SLV-55
// expect: silver: assuming
int drop_zeros(std::vector<int> v) {
  if (v.size() != 3) return 1;
  int a = v[0];
  v.erase(std::remove(v.begin(), v.end(), 0), v.end());
  int z = 0;
  bool gone = (v.empty() || v[0] != 0) && (v.size() < 2 || v[1] != 0) && (v.size() < 3 || v[2] != 0);
  return gone && (a == 0 || v[0] == a) ? 1 : 10 / z;
}

// rules: SLV-55
// expect: silver: assuming
int drop_negative(std::vector<int> v) {
  if (v.size() != 2) return 1;
  v.erase(std::remove_if(v.begin(), v.end(), [](int x) { return x < 0; }), v.end());
  int z = 0;
  return (v.empty() || v[0] >= 0) && (v.size() < 2 || v[1] >= 0) ? 1 : 10 / z;
}

// rules: SLV-55
// expect: silver: assuming
int drop_spaces(std::string s) {
  if (s.size() != 2) return 1;
  s.erase(std::remove(s.begin(), s.end(), ' '), s.end());
  int z = 0;
  return s.size() <= 2 && (s.empty() || s[0] != ' ') ? 1 : 10 / z;
}

// The predicate is proved on each element: 100 / x fails at x == 0.
// rules: SLV-55
// expect: stone: not silver (error): division by zero
void divide_by_each(std::vector<int>& v) {
  v.erase(std::remove_if(v.begin(), v.end(), [](int x) { return 100 / x > 1; }), v.end());
}
