// pork-args: --silver
//
// SLV-84: std::vector::insert(pos, i, j) och insert(pos, {a, b}): elementen
// från pos flyttas, sedan kopieras källan in. i och j pekar inte in i
// behållaren (STN-137). Funktionerna kontrollerar själva resultatet; en gren
// som inte nås bevisas inte nådd.
#include <cstdint>
#include <vector>

// rules: SLV-84
// expect: silver: assuming
int append_range(std::vector<std::uint8_t> v, const std::vector<std::uint8_t>& more) {
  if (v.size() != 2 || more.size() != 2) return 1;
  std::uint8_t a = v[0], b = v[1], c = more[0], d = more[1];
  auto it = v.insert(v.end(), more.begin(), more.end());
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte behållaren; Silver bevisar att grenen inte nås
  return v.size() == 4 && v[0] == a && v[1] == b && v[2] == c && v[3] == d && it == v.begin() + 2 ? 1 : 10 / z;
}

// rules: SLV-84
// expect: silver: assuming
int insert_front_range(std::vector<int> v, const std::vector<int>& more) {
  if (v.size() != 2 || more.size() != 3) return 1;
  int a = v[0], b = v[1], c = more[1], d = more[2];
  v.insert(v.begin() + 1, more.begin() + 1, more.end());
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte behållaren; Silver bevisar att grenen inte nås
  return v.size() == 4 && v[0] == a && v[1] == c && v[2] == d && v[3] == b ? 1 : 10 / z;
}

// rules: SLV-84
// expect: silver: assuming
int append_list(std::vector<std::uint8_t> v) {
  if (v.size() != 1) return 1;
  std::uint8_t a = v[0];
  v.insert(v.end(), {0x0F, 0x38});
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte behållaren; Silver bevisar att grenen inte nås
  return v.size() == 3 && v[0] == a && v[1] == 0x0F && v[2] == 0x38 ? 1 : 10 / z;
}

// rules: SLV-84
// expect: silver: assuming
int prefix_list(std::vector<std::uint8_t> v) {
  if (v.size() != 1) return 1;
  std::uint8_t a = v[0];
  v.insert(v.begin(), {0x66, 0x0F});
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte behållaren; Silver bevisar att grenen inte nås
  return v.size() == 3 && v[0] == 0x66 && v[1] == 0x0F && v[2] == a ? 1 : 10 / z;
}

// rules: SLV-84
// expect: stone: not silver: precondition of 'std::vector::insert': [i, j) is a valid range
void reversed_range(std::vector<int>& v, const std::vector<int>& more) {
  if (v.size() < 4 && !more.empty()) v.insert(v.end(), more.end(), more.begin());
}

// rules: SLV-84
// expect: stone: not silver: std::vector may grow beyond
void grows(std::vector<int>& v, const std::vector<int>& more) { v.insert(v.end(), more.begin(), more.end()); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"append_range", [] { return append_range({1, 2}, {3, 4}) == 1 ? 0 : 1; }},
    {"insert_front_range", [] { return insert_front_range({1, 2}, {3, 4, 5}) == 1 ? 0 : 1; }},
    {"append_list", [] { return append_list({1}) == 1 ? 0 : 1; }},
    {"prefix_list", [] { return prefix_list({1}) == 1 ? 0 : 1; }},
    {"grows", [] { std::vector<int> v{1}; grows(v, {2, 3}); return v.size() == 3 ? 0 : 1; }})
#endif
