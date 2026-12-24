// pork-args: --silver
//
// SLV-75: an owner's release() hands over its value; the result is
// translated where it is taken over at once: destroyed by delete or owned
// by a std::unique_ptr.

#include <memory>
#include <pork/annotations.hpp>
#include <utility>

class Owner {
 public:
  // rules: SLV-75
  // expect: silver: assuming operator delete, operator new
  explicit Owner(int v) : p_(new int(v)) {}
  // rules: SLV-75
  // expect: silver
  Owner() : p_(nullptr) {}
  // rules: SLV-75
  // expect: silver: assuming operator delete
  ~Owner() { delete p_; }
  Owner(const Owner&) = delete;
  Owner& operator=(const Owner&) = delete;
  // rules: SLV-75
  // expect: silver
  bool has_value() const { return p_ != nullptr; }
  // rules: SLV-75
  // expect: silver: assuming std::exchange
  int* release() { return std::exchange(p_, nullptr); }

 private:
  int* p_;
};

// rules: SLV-75
// expect: silver: assuming operator delete, operator new, std::exchange
bool deleted(int x) {
  PORK_POST(bool r, !r);
  Owner a(x);
  delete a.release();
  return a.has_value();
}

// rules: SLV-75
// expect: silver: assuming operator delete, std::exchange
void deleted_when_empty() {
  Owner a;
  delete a.release();
}

// rules: SLV-75
// expect: silver: assuming operator delete, operator new, std::exchange, std::unique_ptr
int adopted(int x) {
  PORK_POST(int r, r == x);
  Owner a(x);
  std::unique_ptr<int> u{a.release()};
  return u ? *u : -1;
}

// rules: SLV-75
// expect: stone: not silver: postcondition of 'adopted_wrong'
int adopted_wrong(int x) {
  PORK_POST(int r, r == 0);
  Owner a(x);
  std::unique_ptr<int> u{a.release()};
  return u ? *u : -1;
}

// rules: SLV-75
// expect: silver: assuming operator delete, std::exchange, std::unique_ptr
int adopted_when_empty() {
  PORK_POST(int r, r == -1);
  Owner a;
  std::unique_ptr<int> u{a.release()};
  return u ? *u : -1;
}

// Other takers are not translated yet.
// rules: SLV-75
// expect: stone: not silver: cannot translate to C: std::unique_ptr::reset (not translated yet)
bool reset_from(int x) {
  Owner a(x);
  std::unique_ptr<int> u;
  u.reset(a.release());
  return a.has_value() || !u;
}
