// STN-40: `[*this]` captures a copy of the current object, as
// `[c = *this]` does.

// std-trust: builtin

#include <functional>
#include <string>
#include <string_view>
#include <vector>

struct Store {
  std::vector<int> v = std::vector<int>(4, 3);
  int n = 1;

  // rules: STN-40
  // expect: stone: assuming
  int at_once() const { return [*this] { return v[0] + n; }(); }

  // rules: STN-40
  // expect: stone: assuming
  int named() const {
    auto f = [*this] { return n; };
    return f();
  }

  // The copy is taken where the lambda is made.
  // rules: STN-40
  // expect: stone: assuming
  int copy_before_change() {
    auto f = [*this] { return n; };
    n = 5;
    return f();
  }

  // rules: STN-199
  // expect: stone: assuming
  std::function<int()> kept() const { return [*this] { return v[1]; }; }
};

// rules: STN-199
// expect: stone: assuming
int use_kept() {
  Store s;
  auto f = s.kept();
  return f();
}

// rules: STN-199
// expect: stone: assuming
int use_kept_of_temporary() { return Store().kept()(); }

struct Named {
  std::string name = "abc";

  // A view into the copy dies with the closure.
  // rules: STN-40
  // expect: not-stone: returns a loan of 'f.name[*]'
  std::string_view dangling() const {
    auto f = [*this] { return std::string_view(name); };
    return f();
  }

  // rules: STN-40
  // expect: stone: assuming
  std::size_t length() const {
    auto f = [*this] { return std::string_view(name).size(); };
    return f();
  }

  // rules: STN-40
  // expect: not-stone: lambda captures 'this'
  std::size_t by_pointer() const {
    auto f = [this] { return name.size(); };
    return f();
  }
};

struct Base {
  int k = 1;
  // rules: STN-40
  // expect: stone
  virtual ~Base() = default;
  // rules: STN-40
  // expect: not-stone: is polymorphic
  int copied() const { return [*this] { return k; }(); }
};
