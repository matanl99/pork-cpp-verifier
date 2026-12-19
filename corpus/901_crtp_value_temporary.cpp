// std-trust: builtin
//
// A class that names itself through a CRTP base holds what its fields
// hold: a temporary of it borrows only when a field does (STN-109).

#include <optional>
#include <vector>

template <typename D>
struct Printable {
  int twice() const { return 2 * static_cast<const D&>(*this).v; }
};

struct Rate : Printable<Rate> {
  int v = 0;
};

struct Slip {
  Rate rate;
  int lines;
};

// value_or takes the temporary Rate{} by U&&; Rate holds only an int.
// rules: STN-109
// expect: stone: assuming
Slip make_slip(const std::optional<Rate>& r, int lines) { return {.rate = r.value_or(Rate{}), .lines = lines}; }

struct Pusher : Printable<Pusher> {
  std::vector<int>& out;
  // rules: STN-109
  // expect: stone: assuming
  int add(int x) {
    out.push_back(x);
    return x;
  }
};

// The same CRTP shape with a reference field still borrows.
// rules: STN-109
// expect: not-stone: side effect inside expression: call to 'Pusher::add' may write through a reference, pointer or view held by a temporary
int first_plus_added(std::vector<int>& v) {
  if (v.empty()) return 0;
  return v[0] + Pusher{.out = v}.add(1);
}
