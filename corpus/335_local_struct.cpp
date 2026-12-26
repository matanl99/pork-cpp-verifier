// pork-args: --silver
//
// STN-14: en lokal klassdefinition som bara är data (ett rent dataaggregat,
// STN-158, utan union, standardinitierare, metoder eller baser) är bara en
// typ. Lokaler av typen granskas som andra lokaler, och lånen genom dess
// referensfält som för en struct i en namnrymd. Andra lokala klasser avvisas.

#include <vector>

struct P {
  int x;
  int y;
};

// rules: STN-14
// expect: silver
int local_struct() {
  struct Q {
    P p;
    int z;
  };
  Q q{{1, 2}, 3};
  Q r = q;
  r.p.x = 5;
  return q.p.x + r.p.x + r.z;
}

// Samma namn i två block är två typer.
// rules: STN-14
// expect: silver
int two_local_structs(bool c) {
  if (c) {
    struct Q {
      int a;
    };
    Q q{1};
    return q.a;
  }
  struct Q {
    long a;
  };
  Q q{2};
  return static_cast<int>(q.a);
}

// rules: STN-14
// expect: stone: not silver: arithmetic overflow on signed +
int local_struct_overflow(int a) {
  struct Q {
    int z;
  };
  Q q{a};
  return q.z + 1;
}

// Typen kan lämna funktionen genom auto.
// rules: STN-14
// expect: silver
auto make_local(int a) {
  struct Q {
    int z;
  };
  return Q{a};
}
// rules: STN-14
// expect: silver
int use_local(int a) { return make_local(a).z; }

// rules: STN-14, STN-15
// expect: not-stone: local variable 'q' is not initialized
int local_struct_uninitialized() {
  struct Q {
    int a;
    int b;
  };
  Q q;
  return q.a;
}

// The pointer field is allowed (STN-172), and the braced initializer
// makes q.p non-null. A field to a non-const target is not translated.
// rules: STN-14, STN-172, SLV-117
// expect: stone: not silver (not supported): cannot translate to C: pointer member 'p' of type int * (not translated yet)
int local_struct_pointer(int v) {
  struct Q {
    int* p;
  };
  Q q{&v};
  return *q.p;
}

// Lån genom ett referensfält, som för en struct i en namnrymd (STN-158).
// rules: STN-14, STN-158
// expect: not-stone: loans: changes 'v' while 'q' borrows 'v[*]'
int local_struct_dangling(std::vector<int>& v) {
  const int& e = v[0];
  struct Q {
    const int& r;
  };
  Q q{e};
  v.push_back(2);
  return q.r;
}

// rules: STN-14, STN-158
// expect: stone: not silver: cannot translate to C: initializer list of a class with a reference field
int local_struct_loan_ended(std::vector<int>& v) {
  const int& e = v[0];
  struct Q {
    const int& r;
  };
  Q q{e};
  const int x = q.r;
  v.push_back(2);
  return x;
}

// A local class is allowed (STN-14); Silver translates it as any class (SLV-161).
// rules: STN-14, SLV-161
// expect: silver
int local_struct_method() {
  struct Q {
    int a;
    // Metoden granskas som vilken metod som helst.
    // rules: STN-14
    // expect: silver
    int get() const { return a; }
  };
  Q q{1};
  return q.get();
}

// A local class is allowed (STN-14); Silver translates it as any class (SLV-161).
// rules: STN-14, SLV-161
// expect: silver
int local_struct_default_member() {
  struct Q {
    int a = 4;
  };
  Q q{};
  return q.a;
}

// A local class is allowed (STN-14); Silver translates it as any class
// (SLV-161), but not yet its initialization with a base.
// rules: STN-14, SLV-161
// expect: stone: not silver: cannot translate to C: initializer list of a class with base classes
int local_struct_base() {
  struct Q : P {
    int z;
  };
  Q q{{1, 2}, 3};
  return q.z;
}

// rules: STN-14
// expect: not-stone: unsupported local declaration: CXXRecord
int local_union() {
  union U {
    int a;
    float f;
  };
  U u{1};
  return u.a;
}

// rules: STN-14
// expect: not-stone: unsupported local declaration: CXXRecord
int local_forward_declaration() {
  struct Q;
  return 0;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"local_struct", [] { return local_struct() == 9 ? 0 : 1; }},
    {"two_local_structs", [] { return two_local_structs(true) == 1 && two_local_structs(false) == 2 ? 0 : 1; }},
    {"use_local", [] { return use_local(7) == 7 ? 0 : 1; }})
#endif
