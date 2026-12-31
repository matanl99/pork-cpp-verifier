// pork-args: --silver
// std-trust: builtin
//
// A forwarding reference can supply a value for a wider integer.
// The entire source range must fit, including the sign.

#include <memory>
#include <pork/annotations.hpp>

// rules: STN-70, STN-25, SLV-57
// expect: silver: assuming
bool widen(const std::unique_ptr<int>& a) {
  PORK_PRE(a != nullptr);
  PORK_POST(bool r, r);
  const int old = *a;
  auto b = std::make_unique<long>(*a);
  const long copied = *b;
  *b = old == 0 ? 1L : 0L;
  return copied == static_cast<long>(old) && *a == old && *b != copied;
}

// rules: STN-70, STN-25, SLV-57
// expect: silver: assuming
bool unsigned_to_signed(const std::unique_ptr<unsigned>& a) {
  PORK_POST(bool r, r);
  if (!a) return true;
  auto b = std::make_unique<long long>(*a);
  return *b == static_cast<long long>(*a);
}

// rules: STN-70, STN-25, SLV-57
// expect: silver: assuming
bool widen_unsigned(const std::unique_ptr<unsigned short>& a) {
  PORK_PRE(a != nullptr);
  PORK_POST(bool r, r);
  auto b = std::make_unique<unsigned long>(*a);
  return *b == static_cast<unsigned long>(*a);
}

// rules: STN-70
// expect: not-stone: writable access through a const std::unique_ptr<int>
void loses_sign(const std::unique_ptr<int>& a) {
  if (a) {
    auto b = std::make_unique<unsigned long>(*a);
  }
}

// rules: STN-70
// expect: not-stone: writable access through a const std::unique_ptr<unsigned int>
void loses_high_bit(const std::unique_ptr<unsigned>& a) {
  if (a) {
    auto b = std::make_unique<int>(*a);
  }
}

// rules: STN-70
// expect: not-stone: writable access through a const std::unique_ptr<int>
void narrows(const std::unique_ptr<int>& a) {
  if (a) {
    auto b = std::make_unique<short>(*a);
  }
}

// rules: STN-70
// expect: not-stone: writable access through a const std::unique_ptr<int>
void floating_target(const std::unique_ptr<int>& a) {
  if (a) {
    auto b = std::make_unique<double>(*a);
  }
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'a', which may be empty
long empty() {
  const std::unique_ptr<int> a(nullptr);
  auto b = std::make_unique<long>(*a);
  return *b;
}

// rules: SLV-57
// expect: stone: not silver: precondition of 'std::unique_ptr::operator*': get() != nullptr
long unchecked(const std::unique_ptr<int>& a) {
  auto b = std::make_unique<long>(*a);
  return *b;
}
