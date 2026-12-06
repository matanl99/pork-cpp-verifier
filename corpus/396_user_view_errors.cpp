// STN-173 (P-58): en trust-rad `view U S` som U bryter mot är ett fel som
// namnger kravet; körningen slutar med 2.

#include <cstddef>
#include <string>

namespace bad {

// rules: STN-173
// expect-error: the trust file line 'view bad::Dtor std::basic_string_view' does not hold: bad::Dtor has a user-provided destructor
struct Dtor {
  ~Dtor() {}
  const char* p;
  std::size_t n;
};

// rules: STN-173
// expect-error: bad::Owner has field 's' of type std::string (only pointers to the element type and integers)
struct Owner {
  std::string s;
};

// rules: STN-173
// expect-error: bad::Allocates has a new-expression in 'make'
struct Allocates {
  const char* p;
  std::size_t n;
  void make() { p = new char[4]; }
};

// rules: STN-173
// expect-error: bad::Poly is polymorphic
struct Poly {
  virtual ~Poly() = default;
  const char* p;
};

struct Base {
  int k;
};
// rules: STN-173
// expect-error: bad::Derived has base classes
struct Derived : Base {
  const char* p;
};

// rules: STN-173
// expect-error: bad::Ints points to int, not a character type (std::basic_string_view)
struct Ints {
  const int* p;
  std::size_t n;
};

// rules: STN-173
// expect-error: bad::Mutable points to non-const char (std::basic_string_view is a read view)
struct Mutable {
  char* p;
  std::size_t n;
};

}  // namespace bad

int use(const bad::Dtor& d) { return d.n > 0 ? 1 : 0; }
