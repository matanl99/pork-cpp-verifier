// STN-182: a macro that is `[[no_unique_address]]` under a condition on the
// compiler and empty otherwise changes only the layout: sizeof, alignof,
// offsetof, and whether two members share an address. A function that uses
// a declaration with it is not rejected for that, unless it or the
// program's own functions it calls observe the layout.
#if defined(__has_cpp_attribute) && __has_cpp_attribute(no_unique_address)
#define SLIM_MEMBER [[no_unique_address]]
#else
#define SLIM_MEMBER
#endif

struct Unit {};

struct Meter {
  SLIM_MEMBER Unit unit;
  double amount = 0.0;
};

// rules: STN-182
// expect: stone
double amount_of(const Meter& m) { return m.amount; }

// rules: STN-182
// expect: stone
Meter doubled(const Meter& m) {
  Meter out;
  out.amount = m.amount * 2.0;
  return out;
}

// rules: STN-182
// expect: not-stone: uses 'Meter::unit', whose declaration uses macro 'SLIM_MEMBER'
unsigned long meter_bytes() { return sizeof(Meter); }

// rules: STN-182
// expect: not-stone: uses 'Meter::unit', whose declaration uses macro 'SLIM_MEMBER'
bool shares_address(const Meter& m) {
  return static_cast<const void*>(&m.unit) == static_cast<const void*>(&m.amount);
}

// Through a call of the program's own function.
// rules: STN-182
// expect: not-stone: uses 'Meter::unit', whose declaration uses macro 'SLIM_MEMBER'
double scaled(const Meter& m) { return meter_bytes() > 8 ? amount_of(m) : 0.0; }
