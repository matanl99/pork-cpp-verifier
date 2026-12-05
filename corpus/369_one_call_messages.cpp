// STN-21 (P-40): skälet när ett anrop med sidoeffekt står i ett större
// uttryck säger vad operanden är. "may change" bara där anropet kan nå det
// uttrycket också läser; annars en andra sidoeffekt eller en operand som
// regeln inte tillåter. Alla underkänns.
#include <print>

// rules: STN-21
// expect: stone
int bump(int& n) {
  n = n + 1;
  return n;
}
struct S {
  int f;
  int g();
};

// rules: STN-21
// expect: not-stone: (the expression also reads 'n', which 'bump' may change)
int reach(int start) {
  int n = start;
  return bump(n) + n;
}

// rules: STN-21
// expect: not-stone: (the expression has a second side effect ('++' on 'm'))
int inc(int start, int m) {
  int n = start;
  return bump(n) + ++m;
}

// rules: STN-21
// expect: not-stone: (the expression has a second side effect ('--' on 'm'))
int dec(int start, int m) {
  int n = start;
  return bump(n) * m--;
}

// rules: STN-21
// expect: not-stone: (the expression has a second side effect (assignment to 'q'))
int addr(int start) {
  int n = start;
  int k = 1;
  const int* q = nullptr;
  return bump(n) + ((q = &k) != nullptr ? 1 : 0);
}

// rules: STN-21
// expect: not-stone: only locals and value parameters may be used; '*p' reads through a pointer
int deref(int start, const int* p) {
  int n = start;
  if (p == nullptr) return 0;
  return bump(n) + *p;
}

// rules: STN-21
// expect: not-stone: only locals and value parameters may be used; 's.f' is a field of a reference parameter
int field(S& s, int start) {
  int n = start;
  return bump(n) + s.f;
}

// rules: STN-21
// expect: not-stone: only locals and value parameters may be used; 'S{}' is a temporary object
int obj(int start) {
  int n = start;
  return bump(n) + S{}.f;
}

// Här når anropet verkligen fältet.
// rules: STN-21
// expect: not-stone: (the expression also reads 's.f', which 'S::g' may change)
int self_field(S& s) { return s.g() + s.f; }

// STN-170: utan trust (korpusen kör med --no-std-trust) föreslår tipset
// funktionens namn, inte antagandets `output std::println`.
// rules: STN-170
// expect: not-stone: (trust it with 'std::println' in a trust file)
void hint() { std::println("hello"); }
