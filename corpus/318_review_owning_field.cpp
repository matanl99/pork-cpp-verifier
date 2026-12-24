// Ägande fält (STN-106), granskning 2026-12-04: formkontrollen (fynd 5–8)
// och giltiga RAII-klasser (fynd 3, 4).
struct R {
  int value;
};

// 3: delete med parentes är fortfarande en sats på toppnivå.
class Par {
 public:
  // rules: STN-106
  // expect: stone: assuming
  Par() : f_(new R{1}) {}
  // rules: STN-106
  // expect: stone: assuming
  ~Par() { delete (f_); }
  Par(Par&&) = delete;
  // rules: STN-106
  // expect: stone
  int read() const { return f_ ? f_->value : 0; }

 private:
  R* f_;
};

// 4: en lokal enum är ingen lokal klass (klassen förblir ägande:
// enumen är bara namn även i funktionen själv).
class Enm {
 public:
  // rules: STN-106
  // expect: stone: assuming
  Enm() : f_(new R{1}) {}
  // rules: STN-106
  // expect: stone: assuming
  ~Enm() { delete f_; }
  Enm(Enm&&) = delete;
  // rules: STN-106
  // expect: stone
  int w() const {
    enum E { a, b };
    return f_ ? f_->value + b : 0;
  }

 private:
  R* f_;
};

// 5: en referens in i det ägda lämnas ut genom ?:.
class Pick {
 public:
  // rules: STN-106
  // expect: not-stone: Pick::pick: untracked return from possibly owned
  Pick() : f_(new R{1}) {}
  // rules: STN-106
  // expect: not-stone: Pick::pick: untracked return from possibly owned
  ~Pick() { delete f_; }
  Pick(Pick&&) = delete;
  // rules: STN-106
  // expect: not-stone
  const R& pick(bool c) const { return c ? *f_ : other_; }

 private:
  R* f_;
  R other_{0};
};

// 6: en uppdelning av *this namnger fältet.
class Bind {
 public:
  // rules: STN-106
  // expect: not-stone: Bind::drop: unsupported operation on possibly owned
  Bind() : f_(new R{1}) {}
  // rules: STN-106
  // expect: not-stone: Bind::drop: unsupported operation on possibly owned
  ~Bind() { delete f_; }
  Bind(Bind&&) = delete;
  // rules: STN-106
  // expect: not-stone
  void drop() {
    auto& [p] = *this;
    p = nullptr;
  }

 private:
  R* f_;
};

// 8: en skrivning i en lambda får lambdans skäl.
class LamW {
 public:
  // rules: STN-106
  // expect: not-stone: LamW::w: unsupported operation on possibly owned
  LamW() : f_(new R{1}) {}
  // rules: STN-106
  // expect: not-stone: LamW::w: unsupported operation on possibly owned
  ~LamW() { delete f_; }
  LamW(LamW&&) = delete;
  // rules: STN-106
  // expect: not-stone
  void w() const {
    auto g = [this] { f_->value = 1; };
    g();
  }

 private:
  R* f_;
};

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"Par::read", [] { Par p; return p.read() == 1 ? 0 : 1; }})
#endif
