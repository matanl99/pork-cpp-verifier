// STN-212: typeid where the std::type_info is only asked: name(),
// hash_code(), before(), == and !=. Kept, returned or passed on it stays
// rejected.
// std-trust: builtin

#include <cstddef>
#include <typeinfo>

struct Shape {
  // rules: STN-212
  // expect: stone
  virtual ~Shape() = default;
  // rules: STN-212
  // expect: stone
  virtual int corners() const { return 0; }
};
struct Square : Shape {
  // rules: STN-212
  // expect: stone
  int corners() const override { return 4; }
};
struct Circle final : Shape {};

// rules: STN-212
// expect: stone: assuming std::type_info
bool is_square(const Shape& s) { return typeid(s) == typeid(Square); }

// rules: STN-212
// expect: stone: assuming std::type_info
bool same_kind(const Shape& a, const Shape& b) { return typeid(a) == typeid(b); }

// rules: STN-212
// expect: stone: assuming std::type_info
bool other_kind(const Shape& a, const Shape& b) { return typeid(a) != typeid(b); }

// rules: STN-212
// expect: stone: assuming std::type_info
bool ordered(const Shape& a, const Shape& b) { return typeid(a).before(typeid(b)); }

// rules: STN-212
// expect: stone: assuming std::type_info
bool is_int(long x) { return typeid(x) == typeid(int); }

// The operand of polymorphic type is evaluated: *p is read.
// rules: STN-212
// expect: stone: assuming std::type_info
bool points_to_circle(const Shape* p) { return p != nullptr && typeid(*p) == typeid(Circle); }

// rules: STN-212
// expect: stone: assuming std::type_info
std::size_t kind_hash(const Shape& s) { return typeid(s).hash_code(); }

// rules: STN-212
// expect: not-stone: return type const std::type_info & (std::type_info is polymorphic)
const std::type_info& kind_of(const Shape& s) { return typeid(s); }

// rules: STN-212
// expect: not-stone: local variable 't' has type const std::type_info & (std::type_info is polymorphic)
bool kept(const Shape& s) {
  const std::type_info& t = typeid(s);
  return t == typeid(Square);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"is_square", [] { Square q; Circle c; return is_square(q) && !is_square(c) ? 0 : 1; }},
               {"same_kind", [] { Square a, b; Circle c; return same_kind(a, b) && other_kind(a, c) ? 0 : 1; }},
               {"ordered", [] { Square a; Circle c; return ordered(a, c) != ordered(c, a) ? 0 : 1; }},
               {"is_int", [] { return !is_int(1) ? 0 : 1; }},
               {"points_to_circle", [] { Circle c; return points_to_circle(&c) && !points_to_circle(nullptr) ? 0 : 1; }},
               {"kind_hash", [] { Square a, b; return kind_hash(a) == kind_hash(b) ? 0 : 1; }})
#endif
