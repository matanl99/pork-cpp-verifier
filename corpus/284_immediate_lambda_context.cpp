// STN-147: en omedelbart anropad lambda granskas var den än körs: i en
// funktionskropp, i en konstruktors initieringslista, i en
// standardmedlemsinitierare (där objektet byggs) och i ett standardargument
// (där funktionen anropas).
#include <vector>

#define UAF_BODY                     \
  std::vector<unsigned> t{1, 2, 3};  \
  const unsigned& r = t[0];          \
  t.clear();                         \
  t.shrink_to_fit();

struct Aggregate {
  unsigned k = []() { UAF_BODY return r; }();
};

// rules: STN-147
// expect: not-stone: loans: lambda at line 14: changes 't' while 'r' borrows 't[*]'
unsigned aggregate() {
  const Aggregate x{};
  return x.k;
}

struct Defaulted {
  // rules: STN-147
  // expect: not-stone: loans: lambda at line 28: changes 't' while 'r' borrows 't[*]'
  Defaulted() = default;
  unsigned k = []() { UAF_BODY return r; }();
};

// rules: STN-147
// expect: not-stone: loans: lambda at line 28: changes 't' while 'r' borrows 't[*]'
unsigned defaulted() {
  const Defaulted x;
  return x.k;
}

// Implicit standardkonstruktor; fältet byggs med Defaulted:s.
struct Outer {
  Defaulted d;
  unsigned extra = 1;
};

// rules: STN-147
// expect: not-stone: loans: lambda at line 28: changes 't' while 'r' borrows 't[*]'
unsigned outer() {
  const Outer o;
  return o.d.k + o.extra;
}

// En egen konstruktor kör standardinitieraren.
struct Provided {
  // rules: STN-147
  // expect: not-stone: loans: lambda at line 56: changes 't' while 'r' borrows 't[*]'
  Provided() {}
  unsigned k = []() { UAF_BODY return r; }();
};

// rules: STN-147
// expect: not-stone: calls non-stone 'Provided::Provided'
unsigned provided() {
  const Provided x;
  return x.k;
}

struct Init {
  unsigned k;
  // rules: STN-147
  // expect: not-stone: loans: lambda at line 70: changes 't' while 'r' borrows 't[*]'
  Init() : k([]() { UAF_BODY return r; }()) {}
};

// rules: STN-147
// expect: stone
unsigned with_default(unsigned k = []() { UAF_BODY return r; }()) { return k; }

// rules: STN-147
// expect: not-stone: loans: lambda at line 75: changes 't' while 'r' borrows 't[*]'
unsigned default_arg() { return with_default(); }

// rules: STN-147
// expect: stone
unsigned explicit_arg() { return with_default(1); }

struct Safe {
  unsigned k = []() {
    const std::vector<unsigned> t{1, 2, 3};
    return t[0];
  }();
};

// rules: STN-147
// expect: stone: assuming
unsigned safe() {
  const Safe x{};
  return x.k;
}
