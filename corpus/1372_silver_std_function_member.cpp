// pork-args: --silver
//
// SLV-118: a std::function member is a placeholder, as a std::shared_ptr
// member is. The class's other members are proved; every use of the
// member, and every function that creates, copies, assigns or destroys
// an object of the class, stays untranslated: copying a std::function may
// allocate and throw, and destroying one runs its target's destructor.
// A call through the member is never given a result.

// std-trust: builtin
#include <functional>
#include <utility>

struct State {
  int x;
};

class Log {
public:
  using Hook = std::function<void(const State&, const State&)>;
  // rules: SLV-118
  // expect: stone: not silver: cannot translate to C: constructor of type holding a std::function member (not translated yet)
  explicit Log(Hook hook = {}) : hook_{std::move(hook)} {}
  // rules: SLV-118
  // expect: silver: assuming type std::function
  [[nodiscard]] const State& state() const { return state_; }
  // rules: SLV-118
  // expect: silver: assuming type std::function
  [[nodiscard]] int count() const { return n_; }
  // The member read as a placeholder leaves nothing else unchecked.
  // rules: SLV-118
  // expect: stone: not silver (error): arithmetic overflow on signed +
  [[nodiscard]] int next() const { return n_ + 1; }
  // rules: SLV-118
  // expect: stone: not silver: cannot translate to C: call to trusted member function 'std::function<void (const State &, const State &)>::operator bool'
  [[nodiscard]] bool hooked() const { return static_cast<bool>(hook_); }
  // rules: SLV-118
  // expect: stone: not silver: cannot translate to C: type std::function
  void tick(const State& before) const { hook_(before, state_); }
  // rules: SLV-118
  // expect: stone: not silver: cannot translate to C: std::function member 'hook_' used (not translated yet)
  int touch() const {
    (void)hook_;
    return 1;
  }

private:
  State state_{1};
  int n_ = 0;
  Hook hook_;
};

// rules: SLV-118
// expect: silver: assuming type std::function
int state_of(const Log& log) { return log.state().x % 2 + log.count() % 2; }

// rules: SLV-118
// expect: stone: not silver: cannot translate to C: local variable 'log' of type holding a std::function member (not translated yet)
int fresh() {
  Log log;
  return log.count();
}

// rules: SLV-118
// expect: stone: not silver: cannot translate to C: return value of type holding a std::function member (not translated yet)
Log copy_of(const Log& log) { return log; }

// A local std::function stays SLV-174's.
// rules: SLV-174
// expect: silver: assuming dispatch std::function::operator()
int local_hook(int v) {
  std::function<int(int)> f = [](int a) { return a % 7; };
  return f(v);
}
