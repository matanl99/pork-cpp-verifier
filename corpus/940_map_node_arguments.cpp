// STN-168: emplace and try_emplace in a std map build the node from the
// arguments before it is linked in, and no reference to an element is
// invalidated, so an argument that is only read may point into the map.
// The key of try_emplace is its first argument, whatever follows.
// std-trust: builtin
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

struct Holder {
  const int* p = nullptr;
};

// rules: STN-168
// expect: stone: assuming
int view_key(std::map<std::string, Holder>& m, std::string_view k) {
  auto [it, ok] = m.emplace(k, Holder{});
  return ok ? 1 : 0;
}

// rules: STN-168
// expect: stone: assuming
int view_key_unordered(std::unordered_map<std::string, Holder>& m, std::string_view k) {
  auto [it, ok] = m.emplace(k, Holder{});
  return ok ? 1 : 0;
}

// rules: STN-168
// expect: stone: assuming
int key_of_own_element(std::map<std::string, Holder>& m) {
  if (m.empty()) return 0;
  std::string_view k = m.begin()->first;
  m.emplace(k, Holder{});
  return static_cast<int>(m.size());
}

// rules: STN-168
// expect: stone: assuming
int try_emplace_key_only(std::unordered_map<std::string, Holder>& m, std::string_view k) {
  auto [it, ok] = m.try_emplace(std::string(k));
  return ok ? 1 : 0;
}

// rules: STN-168
// expect: not-stone: loans: may store a loan of 'local', which does not outlive the function
int value_from_local(std::map<std::string, Holder>& m) {
  int local = 3;
  auto [it, ok] = m.try_emplace("k", Holder{&local});
  return ok ? 1 : 0;
}

// A value moved out of the map while the node is built.
// rules: STN-168
// expect: not-stone: 'm' is used in the same call as std::move(m->second)
int moved_from_map(std::map<std::string, std::vector<int>>& m) {
  if (m.empty()) return 0;
  auto [it, ok] = m.emplace("x", std::move(m.begin()->second));
  return ok ? 1 : 0;
}

// rules: STN-168
// expect: stone: assuming
int copy_of_own_value(std::map<std::string, Holder>& m) {
  if (m.empty()) return 0;
  const Holder& h = m.begin()->second;
  m.emplace("x", h);
  return 0;
}

// A non-const lvalue may be changed while the node is built: still checked.
// rules: STN-168
// expect: not-stone: loans: operands 'm' and 'm[*].second' of the call to
int writable_own_value(std::map<std::string, Holder>& m) {
  if (m.empty()) return 0;
  Holder& h = m.begin()->second;
  m.emplace("x", h);
  return 0;
}
