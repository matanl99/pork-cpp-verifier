// Anrop i ett uttryck på objekt med kontextreferens (STN-109): ingen
// sidoeffekt om den anropade (transitivt) inte skriver genom en dold referens.

#include <algorithm>
#include <vector>

struct Ctx {
  int n;
  std::vector<int> v;
  // rules: STN-109
  // expect: stone: assuming
  void inc() { n = n + 1; }
};

struct M {
  Ctx& c;
  // rules: STN-109
  // expect: stone: assuming
  int peek() const { return c.n; }
  // rules: STN-109
  // expect: stone: assuming
  int peek_more() const { return std::max(c.n, 0) + peek(); }
  // rules: STN-109
  // expect: stone: assuming
  int count() const {
    int s = 0;
    for (const auto& x : c.v) s += x > 0 ? 1 : 0;
    return s;
  }
  // rules: STN-109
  // expect: stone: assuming
  int poke() const {
    c.n = c.n + 1;
    return c.n;
  }
  // rules: STN-109
  // expect: stone: assuming
  int poke_vector() const {
    c.v.push_back(1);
    return 0;
  }
  // rules: STN-109
  // expect: stone: assuming
  int poke_local_ref() const {
    Ctx& r = c;
    r.n = 2;
    return 0;
  }
  // rules: STN-109
  // expect: stone: assuming
  int poke_through() const { return poke(); }
  // rules: STN-109
  // expect: stone: assuming
  int poke_iterator() const {
    auto it = c.v.begin();
    if (it != c.v.end()) *it = 3;
    return 0;
  }
  // rules: STN-109
  // expect: stone: assuming
  int poke_method() const {
    c.inc();
    return 0;
  }
  // rules: STN-109
  // expect: stone: assuming
  int local_copy() const {
    std::vector<int> w = c.v;
    for (auto& x : w) x = 0;
    return w.empty() ? 0 : 1;
  }
  int even(int k) const;
  // rules: STN-109
  // expect: stone: assuming
  int odd(int k) const { return k <= 0 ? 0 : even(k - 1); }
};

// Ömsesidig rekursion utan skrivning skriver inte.
// rules: STN-109
// expect: stone: assuming
int M::even(int k) const { return k <= 0 ? c.n : odd(k - 1); }

// rules: STN-109
// expect: stone: assuming
int read_free(const M& m) { return m.c.n; }

// rules: STN-109
// expect: stone: assuming
int write_free(const M& m) {
  m.c.n = 5;
  return 0;
}

// rules: STN-109
// expect: stone: assuming
int peek_plus(const M& m) { return m.peek() + 1; }

// rules: STN-109
// expect: stone: assuming
int peek_more_plus(const M& m) { return m.peek_more() + m.count(); }

// rules: STN-109
// expect: stone: assuming
int recursion_plus(const M& m) { return m.even(3) + 1; }

// rules: STN-109
// expect: stone: assuming
int free_plus(const M& m) { return read_free(m) + 1; }

// rules: STN-109
// expect: stone: assuming
int local_copy_plus(const M& m) { return m.local_copy() + m.c.n; }

// rules: STN-109
// expect: not-stone: side effect inside expression: call to 'M::poke' may modify through reference field 'M::c' of 'm'
int poke_plus(const M& m) { return m.poke() + m.c.n; }

// rules: STN-109
// expect: not-stone: side effect inside expression: call to 'M::poke_vector' may modify through
int poke_vector_plus(const M& m) { return m.poke_vector() + 1; }

// rules: STN-109
// expect: not-stone: side effect inside expression: call to 'M::poke_local_ref' may modify through
int poke_local_ref_plus(const M& m) { return m.poke_local_ref() + 1; }

// rules: STN-109
// expect: not-stone: side effect inside expression: call to 'M::poke_through' may modify through
int poke_through_plus(const M& m) { return m.poke_through() + 1; }

// rules: STN-109
// expect: not-stone: side effect inside expression: call to 'M::poke_iterator' may modify through
int poke_iterator_plus(const M& m) { return m.poke_iterator() + 1; }

// rules: STN-109
// expect: not-stone: side effect inside expression: call to 'M::poke_method' may modify through
int poke_method_plus(const M& m) { return m.poke_method() + 1; }

// rules: STN-109
// expect: not-stone: side effect inside expression: call to 'write_free' may modify through
int write_free_plus(const M& m) { return write_free(m) + 1; }

// Som en sats är skrivningen tillåten (en sidoeffekt där den syns).
// rules: STN-109
// expect: stone: assuming
int poke_statement(const M& m) {
  int r = m.poke();
  return r + 1;
}
