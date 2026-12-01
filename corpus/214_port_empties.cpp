// Ett anrop som når en port (STN-54) kan tömma det som ligger utanför
// funktionen: implementationen kan hålla en kontextreferens till samma
// std::unique_ptr och tömma den. En vakt före anropet gäller därför inte
// efter det, precis som ett lån över anropet inte gör det. En ny vakt efter
// anropet gäller.
// pork-args: --no-warnings
#include <memory>
#include <utility>

struct IPort {
  // rules: STN-54
  // expect: stone
  virtual ~IPort() = default;
  virtual void kill() = 0;
};

struct Impl final : IPort {
  std::unique_ptr<int>& u_;
  // rules: STN-54
  // expect: stone: assuming
  explicit Impl(std::unique_ptr<int>& u) : u_(u) {}
  // rules: STN-54
  // expect: stone: assuming
  void kill() override { u_.reset(); }
};

// --- avvisas ------------------------------------------------------------------

// rules: STN-54, STN-89
// expect: not-stone: loans: dereferences 'u', which may be empty
int guard_before(IPort& p, std::unique_ptr<int>& u) {
  if (!u) return 0;
  p.kill();
  return *u;
}

// rules: STN-54, STN-89
// expect: not-stone: calls non-stone 'guard_before'
int entry(Impl& i) { return guard_before(i, i.u_); }

struct Holder {
  std::unique_ptr<int> u_;
  IPort& port_;
  // rules: STN-54, STN-89
  // expect: not-stone: loans: dereferences '*this.u_', which may be empty
  int field() {
    if (!u_) return 0;
    port_.kill();
    return *u_;
  }
};

// --- godtas -------------------------------------------------------------------

// rules: STN-54, STN-89
// expect: stone: assuming
int guard_after(IPort& p, std::unique_ptr<int>& u) {
  if (!u) return 0;
  p.kill();
  if (!u) return 0;
  return *u;
}

// rules: STN-54, STN-89
// expect: stone: assuming
int entry_after(Impl& i) { return guard_after(i, i.u_); }

// En lokal ägare är funktionens: porten når den inte.
// rules: STN-54, STN-89
// expect: stone: assuming
int local_owner(IPort& p) {
  const auto w = std::make_unique<int>(2);
  p.kill();
  return *w;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"entry", [] { auto u = std::make_unique<int>(1); Impl i{u}; return entry(i) == 12345 ? 1 : 0; }},
    {"entry_after", [] { auto u = std::make_unique<int>(1); Impl i{u}; return entry_after(i); }},
    {"local_owner", [] { auto u = std::make_unique<int>(1); Impl i{u}; return local_owner(i) == 2 ? 0 : 1; }})
#endif
