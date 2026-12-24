// pork-args: --silver
//
// A std::optional over an owner (SLV-74, SLV-75): the value is moved in by
// the owner's move constructor and destroyed by its destructor when the
// optional holds one.

#include <optional>
#include <pork/annotations.hpp>
#include <utility>

class Owner {
 public:
  // rules: SLV-75
  // expect: silver: assuming operator delete, operator new
  explicit Owner(int v) : p_(new int(v)) {}
  // rules: SLV-74, SLV-75
  // expect: silver: assuming operator delete
  ~Owner() { delete p_; }
  Owner(const Owner&) = delete;
  Owner& operator=(const Owner&) = delete;
  // rules: SLV-75
  // expect: silver: assuming std::exchange
  Owner(Owner&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  // rules: SLV-75
  // expect: silver
  bool has_value() const { return p_ != nullptr; }
  // rules: SLV-75
  // expect: silver
  int value_or(int d) const { return p_ != nullptr ? *p_ : d; }

 private:
  int* p_;
};

// rules: SLV-74
// expect: silver: assuming operator delete, operator new, std::exchange, std::optional
int held(int x) {
  PORK_POST(int r, r == x);
  Owner a(x);
  const std::optional<Owner> o(std::move(a));
  return (*o).value_or(-1);
}

// rules: SLV-74
// expect: stone: not silver: postcondition of 'held_wrong'
int held_wrong(int x) {
  PORK_POST(int r, r == 0);
  Owner a(x);
  const std::optional<Owner> o(std::move(a));
  return (*o).value_or(-1);
}

// rules: SLV-74
// expect: silver: assuming operator delete, operator new, std::exchange, std::optional
bool source_empty(int x) {
  PORK_POST(bool r, !r);
  Owner a(x);
  std::optional<Owner> o(std::move(a));
  return a.has_value() || !o.has_value();
}

// rules: SLV-74
// expect: silver: assuming operator delete, std::optional
bool empty_optional() {
  PORK_POST(bool r, !r);
  std::optional<Owner> o;
  return o.has_value();
}

// rules: SLV-74
// expect: stone: not silver: cannot translate to C: temporary of type Owner
bool from_prvalue(int x) {
  std::optional<Owner> o{Owner(x)};
  return o.has_value();
}
