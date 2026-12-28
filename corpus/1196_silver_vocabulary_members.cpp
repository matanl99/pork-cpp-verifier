// pork-args: --silver --no-warnings
// std-trust: builtin
//
// SLV-48 family: members of the vocabulary types that Silver translates as
// the free functions they mirror.
#include <cassert>
#include <optional>
#include <variant>

// [optional.swap]: o.swap(p) exchanges the two, as std::swap(o, p).
// rules: SLV-177
// expect: silver: assuming
int optional_member_swap() {
  std::optional<int> o{1};
  std::optional<int> p;
  o.swap(p);
  assert(!o.has_value() && *p == 1);
  return *p;
}

// rules: SLV-177
// expect: stone: not silver: assertion '*o == 1'
int optional_member_swap_wrong() {
  std::optional<int> o{1};
  std::optional<int> p{2};
  o.swap(p);
  assert(*o == 1);
  return *o;
}

// [variant.swap]: v.swap(w), as std::swap(v, w).
// rules: SLV-177
// expect: silver: assuming
int variant_member_swap() {
  std::variant<int, long> v{1};
  std::variant<int, long> w{2L};
  v.swap(w);
  assert(v.index() == 1 && std::get<0>(w) == 1);
  return std::get<0>(w);
}

// rules: SLV-177
// expect: stone: not silver: assertion 'v.index() == 0'
int variant_member_swap_wrong() {
  std::variant<int, long> v{1};
  std::variant<int, long> w{2L};
  v.swap(w);
  assert(v.index() == 0);
  return 0;
}
