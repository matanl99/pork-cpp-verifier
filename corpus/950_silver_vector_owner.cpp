// pork-args: --silver
//
// A std::vector over an owner (SLV-74, SLV-75) whose move constructor only
// takes the source's value and whose destructor only deletes it: moved
// elements are added by the owner's move constructor, each element is
// destroyed by its destructor.

#include <pork/annotations.hpp>
#include <utility>
#include <vector>

class Owner {
 public:
  // rules: SLV-75
  // expect: silver: assuming operator delete, operator new
  explicit Owner(int v) : p_(new int(v)) {}
  // rules: SLV-74, SLV-75
  // expect: silver: assuming operator delete
  ~Owner() { delete p_; }
  Owner(const Owner&) = delete;
  Owner& operator=(const Owner&) = delete;
  // rules: SLV-75
  // expect: silver: assuming std::exchange
  Owner(Owner&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  // rules: SLV-75
  // expect: silver
  bool has_value() const { return p_ != nullptr; }
  // rules: SLV-75
  // expect: silver
  int value_or(int d) const { return p_ != nullptr ? *p_ : d; }

 private:
  int* p_;
};

// A move constructor that checks: a reallocation would run it.
class Checked {
 public:
  // rules: SLV-75
  // expect: silver: assuming operator delete, operator new
  explicit Checked(int v) : p_(new int(v)) {}
  // rules: SLV-74, SLV-75
  // expect: silver: assuming operator delete
  ~Checked() { delete p_; }
  Checked(const Checked&) = delete;
  Checked& operator=(const Checked&) = delete;
  // rules: SLV-75
  // expect: silver: assuming std::exchange; requires non-empty 'o.p_'
  Checked(Checked&& o) noexcept : p_(std::exchange(o.p_, nullptr)) { PORK_PRE(p_ != nullptr); }

 private:
  int* p_;
};

// rules: SLV-74
// expect: silver: assuming operator delete, operator new, std::exchange, std::vector
int added(int x, int y) {
  PORK_PRE(x > -1000 && x < 1000 && y > -1000 && y < 1000);
  PORK_POST(int r, r == x - y);
  Owner a(x);
  Owner b(y);
  std::vector<Owner> v;
  v.push_back(std::move(a));
  v.emplace_back(std::move(b));
  return v[0].value_or(0) - v.back().value_or(0);
}

// rules: SLV-74
// expect: stone: not silver: postcondition of 'added_wrong'
int added_wrong(int x) {
  PORK_POST(int r, r == 0);
  Owner a(x);
  std::vector<Owner> v;
  v.push_back(std::move(a));
  return v[0].value_or(-1);
}

// rules: SLV-74
// expect: silver: assuming operator delete, operator new, std::exchange, std::vector
bool source_empty(int x) {
  PORK_POST(bool r, !r);
  Owner a(x);
  std::vector<Owner> v;
  v.push_back(std::move(a));
  return a.has_value() || v.size() != 1;
}

// rules: SLV-74
// expect: stone: not silver: cannot translate to C: std::clear on std::vector<Owner>
void cleared(int x) {
  Owner a(x);
  std::vector<Owner> v;
  v.push_back(std::move(a));
  v.clear();
}

// rules: SLV-74
// expect: stone: not silver: cannot translate to C: type std::vector<Checked> over class Checked
int checked(int x) {
  Checked a(x);
  std::vector<Checked> v;
  v.push_back(std::move(a));
  return static_cast<int>(v.size());
}
