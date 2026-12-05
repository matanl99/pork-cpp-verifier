// P-35 (STN-106 c): flyttkonstruktorns handskrivna form, `f(o.f)` i
// initieringslistan och `o.f = nullptr;` som kroppens första sats, är samma
// sak som std::exchange(o.f, nullptr). Mellan stegen körs bara de andra
// fältens initierare, som inte når o.f.
#include <utility>

struct Resource {
  int value;
};

class Hand {
 public:
  // rules: STN-106
  // expect: stone: assuming
  explicit Hand(int v) : r_(new Resource{v}) {}
  // rules: STN-106
  // expect: stone: assuming
  ~Hand() { delete r_; }
  Hand(const Hand&) = delete;
  Hand& operator=(const Hand&) = delete;
  // rules: STN-106
  // expect: stone: requires non-empty 'o.r_'
  Hand(Hand&& o) noexcept : r_(o.r_) { o.r_ = nullptr; }
  Hand& operator=(Hand&&) = delete;
  // rules: STN-106
  // expect: stone: requires non-empty 'this->r_'
  int unchecked() const { return r_->value; }
  // rules: STN-106
  // expect: stone
  int read() const { return r_ ? r_->value : 0; }

 private:
  Resource* r_;
};

// Ett annat fält initieras mellan stegen, och kroppen fortsätter efter nollningen.
class Counted {
 public:
  // rules: STN-106
  // expect: stone: assuming
  explicit Counted(int v) : r_(new Resource{v}) {}
  // rules: STN-106
  // expect: stone: assuming
  ~Counted() { delete r_; }
  Counted(const Counted&) = delete;
  Counted& operator=(const Counted&) = delete;
  // rules: STN-106
  // expect: stone: requires non-empty 'o.r_'
  Counted(Counted&& o) noexcept : r_(o.r_), n_(o.n_ + 1) {
    o.r_ = nullptr;
    n_ = n_ * 2;
  }
  Counted& operator=(Counted&&) = delete;
  // rules: STN-106
  // expect: stone
  int read() const { return r_ ? r_->value + n_ : 0; }

 private:
  Resource* r_;
  int n_ = 0;
};

// rules: STN-106, STN-108
// expect: stone: assuming
int read_after_move(int v) {
  Hand a{v};
  const Hand b{std::move(a)};
  // analyzer: cplusplus.Move: the move constructor sets the owning field to null (STN-108)
  return a.read() + b.unchecked();
}

// rules: STN-106, STN-89
// expect: not-stone: passes 'a.r_', which may be empty, to 'Hand::unchecked'
int unchecked_after_move(int v) {
  Hand a{v};
  const Hand b{std::move(a)};
  return a.unchecked() + b.read();
}

// --- inte den formen: fältet är inget ägande fält ---

// Nollningen är inte första satsen.
class Late {
 public:
  // rules: STN-106
  // expect: not-stone: member of non-object type Late (field 'r_' of Late has type Resource * (not an owning field, STN-106: constructor 'Late::Late' initializes 'r_' with something other than
  explicit Late(int v) : r_(new Resource{v}) {}
  // rules: STN-106
  // expect: not-stone: member of non-object type Late (field 'r_' of Late has type Resource * (not an owning field, STN-106: constructor 'Late::Late' initializes 'r_' with something other than
  ~Late() { delete r_; }
  Late(const Late&) = delete;
  Late& operator=(const Late&) = delete;
  // rules: STN-106
  // expect: not-stone: member of non-object type Late (field 'r_' of Late has type Resource * (not an owning field, STN-106: constructor 'Late::Late' initializes 'r_' with something other than
  Late(Late&& o) noexcept : r_(o.r_) {
    int x = 1;
    static_cast<void>(x);
    o.r_ = nullptr;
  }
  Late& operator=(Late&&) = delete;

 private:
  Resource* r_;
};

// Ingen nollning: två ägare.
class Never {
 public:
  // rules: STN-106
  // expect: not-stone: member of non-object type Never (field 'r_' of Never has type Resource * (not an owning field, STN-106: constructor 'Never::Never' initializes 'r_' with something other than
  explicit Never(int v) : r_(new Resource{v}) {}
  // rules: STN-106
  // expect: not-stone: member of non-object type Never (field 'r_' of Never has type Resource * (not an owning field, STN-106: constructor 'Never::Never' initializes 'r_' with something other than
  ~Never() { delete r_; }
  Never(const Never&) = delete;
  Never& operator=(const Never&) = delete;
  // rules: STN-106
  // expect: not-stone: member of non-object type Never (field 'r_' of Never has type Resource * (not an owning field, STN-106: constructor 'Never::Never' initializes 'r_' with something other than
  Never(Never&& o) noexcept : r_(o.r_) {}
  Never& operator=(Never&&) = delete;

 private:
  Resource* r_;
};

// o.r_ används efter nollningen.
class Reread {
 public:
  // rules: STN-106
  // expect: not-stone: member of non-object type Reread (field 'r_' of Reread has type Resource * (not an owning field, STN-106: 'r_' is used through another object than this in 'Reread::Reread'
  explicit Reread(int v) : r_(new Resource{v}) {}
  // rules: STN-106
  // expect: not-stone: member of non-object type Reread (field 'r_' of Reread has type Resource * (not an owning field, STN-106: 'r_' is used through another object than this in 'Reread::Reread'
  ~Reread() { delete r_; }
  Reread(const Reread&) = delete;
  Reread& operator=(const Reread&) = delete;
  // rules: STN-106
  // expect: not-stone: member of non-object type Reread (field 'r_' of Reread has type Resource * (not an owning field, STN-106: 'r_' is used through another object than this in 'Reread::Reread'
  Reread(Reread&& o) noexcept : r_(o.r_) {
    o.r_ = nullptr;
    if (o.r_ != nullptr) return;
  }
  Reread& operator=(Reread&&) = delete;

 private:
  Resource* r_;
};

// o.r_ får ett nytt objekt i stället för null.
class Refill {
 public:
  // rules: STN-106
  // expect: not-stone: member of non-object type Refill (field 'r_' of Refill has type Resource * (not an owning field, STN-106: constructor 'Refill::Refill' initializes 'r_' with something other than
  explicit Refill(int v) : r_(new Resource{v}) {}
  // rules: STN-106
  // expect: not-stone: member of non-object type Refill (field 'r_' of Refill has type Resource * (not an owning field, STN-106: constructor 'Refill::Refill' initializes 'r_' with something other than
  ~Refill() { delete r_; }
  Refill(const Refill&) = delete;
  Refill& operator=(const Refill&) = delete;
  // rules: STN-106
  // expect: not-stone: member of non-object type Refill (field 'r_' of Refill has type Resource * (not an owning field, STN-106: constructor 'Refill::Refill' initializes 'r_' with something other than
  Refill(Refill&& o) noexcept : r_(o.r_) { o.r_ = new Resource{1}; }
  Refill& operator=(Refill&&) = delete;

 private:
  Resource* r_;
};
