// Bronze och portar (BRZ-2): ett anrop genom en port kan skriva allt utanför
// funktionen, eftersom en implementation kan hålla en referens dit. Utdata
// (och det en const&-parameter betecknar) beror efter anropet på porten.
// pork-args: --no-warnings
#include <pork/annotations.hpp>

struct Out {
  int x;
  int y;
};

struct IPoke {
  virtual void poke() = 0;
  // rules: STN-52
  // expect: stone
  virtual ~IPoke() = default;
};

struct Poker final : IPoke {
  Out& o_;
  int secret_;
  // rules: STN-53, STN-66
  // expect: stone
  Poker(Out& o, const int secret) : o_(o), secret_(secret) {}
  // rules: STN-52
  // expect: stone
  void poke() override { o_.x = secret_; }
};

// --- inte bronze --------------------------------------------------------------

// rules: BRZ-2
// expect: stone: not bronze: o depends on p, which PORK_DEPENDS does not allow
// expect-violation
void output_after_port(Out& o, IPoke& p, const int a) {
  PORK_DEPENDS(o, a);
  o = Out{a, a};
  p.poke();
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on p, which PORK_DEPENDS does not allow
// expect-violation
int const_input_after_port(const Out& c, IPoke& p) {
  PORK_DEPENDS_RESULT(c);
  p.poke();
  return c.x;
}

// rules: BRZ-2
// expect: stone: assuming dispatch IPoke::poke
void helper(IPoke& p) { p.poke(); }

// Genom en egen funktion som anropar porten.
// rules: BRZ-2
// expect: stone: not bronze: o depends on p, which PORK_DEPENDS does not allow
// expect-violation
void through_helper(Out& o, IPoke& p, const int a) {
  PORK_DEPENDS(o, a);
  o = Out{a, a};
  helper(p);
}

// --- bronze -------------------------------------------------------------------

// rules: BRZ-2
// expect: bronze: assuming
void port_allowed(Out& o, IPoke& p, const int a) {
  PORK_DEPENDS(o, a, p);
  o = Out{a, a};
  p.poke();
}

// Skrivet efter anropet: porten når inte det nya värdet.
// rules: BRZ-2
// expect: bronze: assuming
void written_after(Out& o, IPoke& p, const int a) {
  PORK_DEPENDS(o, a);
  p.poke();
  o = Out{a, a};
}

// rules: STN-53
// expect: stone: assuming dispatch IPoke::poke
void entry(Poker& i, const int a) { output_after_port(i.o_, i, a); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"entry", [] { Out o{0, 0}; Poker i{o, 7}; entry(i, 1); return o.x == 7 && o.y == 1 ? 0 : 1; }})
#endif
