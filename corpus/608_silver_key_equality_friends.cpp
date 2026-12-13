// pork-args: --silver
// std-trust: builtin
//
// SLV-139: the operator== that std::equal_to<K> calls for a class key may
// be a member, a friend declared in the class (a hidden friend, found by
// argument-dependent lookup) or a function in the class's namespace.
// Each lookup calls it as the program would; a run-time error in it is a
// finding of the function that looks up.

#include <cstddef>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace geo {

class Code {
 public:
  // rules: SLV-139
  // expect: silver
  explicit Code(int value) : value_(value) {}
  // rules: SLV-139
  // expect: silver
  int value() const { return value_; }
  // rules: SLV-139
  // expect: silver
  friend bool operator==(const Code& a, const Code& b) { return a.value_ == b.value_; }

 private:
  int value_;
};

struct Place {
  std::string name;
  // rules: SLV-139
  // expect: silver: assuming
  friend bool operator==(const Place&, const Place&) = default;
};

struct Ratio {
  int num;
  int den;
};
// A key equality that divides: the lookup's divisor may be zero.
// rules: SLV-139
// expect: stone: not silver: division by zero in a.num / a.den
// expect[esbmc]: stone: not silver: arithmetic overflow on signed / at 608_silver_key_equality_friends.cpp:49
bool operator==(Ratio a, Ratio b) { return a.num / a.den == b.num / b.den; }

}  // namespace geo

template <>
struct std::hash<geo::Code> {
  // rules: SLV-139
  // expect: silver
  std::size_t operator()(const geo::Code& c) const noexcept { return static_cast<std::size_t>(c.value()); }
};
template <>
struct std::hash<geo::Place> {
  // rules: SLV-139
  // expect: silver: assuming
  std::size_t operator()(const geo::Place& p) const noexcept { return p.name.size(); }
};
template <>
struct std::hash<geo::Ratio> {
  // rules: SLV-139
  // expect: silver
  std::size_t operator()(const geo::Ratio&) const noexcept { return 0; }
};

// rules: SLV-139
// expect: silver: assuming
bool known(const std::unordered_set<geo::Code>& codes, const geo::Code& c) { return codes.contains(c); }

// rules: SLV-139
// expect: silver: assuming
int height_of(const std::unordered_map<geo::Place, int>& heights, const geo::Place& p) {
  auto it = heights.find(p);
  return it == heights.end() ? 0 : it->second;
}

// rules: SLV-139
// expect: stone: not silver: division by zero in a.num / a.den
// expect[esbmc]: stone: not silver: arithmetic overflow on signed / at 608_silver_key_equality_friends.cpp:49
bool has_ratio(const std::unordered_set<geo::Ratio>& ratios, geo::Ratio r) { return ratios.contains(r); }
