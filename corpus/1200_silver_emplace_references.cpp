// pork-args: --silver --no-warnings
// std-trust: builtin
// STN-59, SLV-23, SLV-25, SLV-113: emplace of std::optional, std::variant
// and std::expected returns a reference to the new value in the object
// ([optional.assign], [variant.mod], [expected.object.emplace]). A local
// reference to it borrows the object; a later change of the object ends it.
#include <cassert>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

// rules: STN-59, SLV-23
// expect: silver: assuming
int optional_emplaced() {
  std::optional<int> o;
  auto& r = o.emplace(4);
  r = 5;
  assert(*o == 5);
  return *o;
}

// rules: STN-59, SLV-25
// expect: silver: assuming
int variant_emplaced() {
  std::variant<int, long> v;
  auto& r = v.emplace<1>(7L);
  r = 8;
  assert(std::get<1>(v) == 8);
  return 0;
}

// rules: STN-59, SLV-113
// expect: silver: assuming
int expected_emplaced() {
  std::expected<int, int> x = std::unexpected(1);
  auto& r = x.emplace(4);
  r = 6;
  assert(*x == 6);
  return r;
}

// The write through r is a write to o.
// rules: STN-59, SLV-23
// expect: stone: not silver: assertion '*o == 4'
int written_through() {
  std::optional<int> o;
  auto& r = o.emplace(4);
  r = 5;
  assert(*o == 4);
  return 0;
}

// rules: STN-59
// expect: reset_after: not-stone: loans: changes 'o' while 'r' borrows 'o[*]' and is used later
int reset_after() {
  std::optional<int> o;
  auto& r = o.emplace(4);
  o.reset();
  return r;
}

// A second emplace destroys the value r refers to.
// rules: STN-59
// expect: emplaced_again: not-stone: loans: changes 'o' while 'r' borrows 'o[*]' and is used later
int emplaced_again() {
  std::optional<int> o;
  auto& r = o.emplace(4);
  o.emplace(6);
  return r;
}

// rules: STN-59
// expect: assigned_after: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int assigned_after() {
  std::variant<int, long> v;
  auto& r = v.emplace<long>(7L);
  v = 3;
  return int(r);
}

// The view emplaced into o borrows s.
// rules: STN-59
// expect: view_outlived: not-stone: loans: changes 's' while 'o' borrows 's[*]'
std::size_t view_outlived(std::string s) {
  std::optional<std::string_view> o;
  auto& r = o.emplace(s);
  s.clear();
  return r.size();
}
