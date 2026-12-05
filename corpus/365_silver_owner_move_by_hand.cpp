// pork-args: --silver
//
// P-35 (SLV-76): `r_(o.r_)` med `o.r_ = nullptr;` först i kroppen översätts
// som std::exchange(o.r_, nullptr): r_ får o.r_:s värde, och o.r_ blir tomt.
#include <cassert>
#include <utility>

struct Resource {
  int value;
};

class Hand {
 public:
  // rules: STN-106
  // expect: silver: assuming
  explicit Hand(int v) : r_(new Resource{v}) {}
  // rules: STN-106
  // expect: silver: assuming
  ~Hand() { delete r_; }
  Hand(const Hand&) = delete;
  Hand& operator=(const Hand&) = delete;
  // rules: STN-106
  // expect: silver: requires non-empty 'o.r_'
  Hand(Hand&& o) noexcept : r_(o.r_) { o.r_ = nullptr; }
  Hand& operator=(Hand&&) = delete;
  // rules: STN-106
  // expect: silver
  int read() const { return r_ ? r_->value : 0; }
  // rules: STN-106
  // expect: silver
  bool has() const { return r_ != nullptr; }

 private:
  Resource* r_;
};

// Källan är tom efter flytten, målet har värdet.
// rules: SLV-76
// expect: silver: assuming
void moved_states(int v) {
  Hand a{v};
  const Hand b{std::move(a)};
  // analyzer: cplusplus.Move: the move constructor sets the owning field to null (STN-108)
  assert(!a.has());
  assert(b.has() && b.read() == v);
}

// rules: SLV-76
// expect: stone: not silver: assertion 'a.has()'
void source_still_full(int v) {
  Hand a{v};
  const Hand b{std::move(a)};
  // analyzer: cplusplus.Move: the move constructor sets the owning field to null (STN-108)
  assert(a.has());
}
