// STN-25: std::make_unique<V>(V{slot}), std::make_shared, std::make_tuple
// and std::make_pair, and a std::variant's `h = t` and `h.emplace<T>(t)`,
// copy or move an argument of the made element's own type into the new
// object. When that class's copies are the compiler's, the new object holds
// what the argument holds, not the temporary argument. A user move
// constructor keeps the old rule.

// std-trust: builtin

#include <memory>
#include <span>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

struct Slot {
  int n;
};

struct V {
  Slot& s;
};

struct R {
  const int& r;
};

// rules: STN-25
// expect: stone: assuming
int unique_from_temporary(Slot& slot) {
  auto u = std::make_unique<V>(V{slot});
  return u->s.n;
}

// rules: STN-25
// expect: stone: assuming
int shared_from_temporary(Slot& slot) {
  auto u = std::make_shared<V>(V{slot});
  return u->s.n;
}

// rules: STN-25
// expect: stone: assuming
int tuple_from_temporary(const std::vector<int>& v) {
  auto h = std::make_tuple(R{v[0]}, 2);
  return std::get<0>(h).r;
}

// rules: STN-25
// expect: stone: assuming
int pair_from_variable(const std::vector<int>& v) {
  R r{v[0]};
  auto h = std::make_pair(r, 2);
  return h.first.r;
}

// rules: STN-25
// expect: stone: assuming
int variant_emplace(const std::vector<int>& v) {
  std::variant<std::monostate, R> h;
  h.emplace<R>(R{v[0]});
  return std::get<R>(h).r;
}

// The loans of the argument go into the result and are checked.
// rules: STN-25
// expect: not-stone: loans: returns a loan of 'local', which does not outlive the function
std::unique_ptr<V> escapes() {
  Slot local{0};
  return std::make_unique<V>(V{local});
}

// rules: STN-25
// expect: not-stone: loans: changes 'v' while 'h' borrows 'v[*]' and is used later
int invalidated(std::vector<int>& v) {
  const std::vector<int>& cv = v;
  auto h = std::make_tuple(R{cv[0]});
  v.push_back(1);
  return std::get<0>(h).r;
}

// rules: STN-25
// expect: not-stone: loans: 'h' borrows 'v[*]', which goes out of scope
int variant_out_of_scope() {
  std::variant<std::monostate, R> h;
  {
    std::vector<int> v(3);
    const std::vector<int>& cv = v;
    h.emplace<R>(R{cv[0]});
  }
  return std::get<R>(h).r;
}

// A move constructor of its own: the old rule, the result borrows the
// temporary.
struct Moved {
  std::span<const int> s;
  // rules: STN-25
  // expect: stone: assuming
  explicit Moved(std::span<const int> a) : s(a) {}
  // rules: STN-25
  // expect: stone: assuming
  Moved(Moved&& o) noexcept : s(o.s) {}
};

// rules: STN-25
// expect: not-stone: loans: 'u' borrows a temporary that is destroyed at the end of the full-expression
int user_move(const std::vector<int>& v) {
  auto u = std::make_unique<Moved>(Moved{std::span<const int>(v)});
  return static_cast<int>(u->s.size());
}
