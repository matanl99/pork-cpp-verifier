// An owner (STN-106) hands out neither its pointer nor a comparison of two
// owners' pointers; the reason names the form to write instead: a const
// reference into the owned value or a copy, a presence test or a
// comparison of the owned values.

#include <utility>

class PointerOut {
 public:
  // rules: STN-106
  // expect: not-stone: PointerOut::get: untracked return from possibly owned; a pointer out of an owner is not followed: return a const reference into the owned value
  explicit PointerOut(int v) : p_(new int(v)) {}
  // rules: STN-106
  // expect: not-stone: PointerOut::get: untracked return from possibly owned; a pointer out of an owner is not followed: return a const reference into the owned value
  ~PointerOut() { delete p_; }
  PointerOut(const PointerOut&) = delete;
  PointerOut& operator=(const PointerOut&) = delete;
  // rules: STN-106
  // expect: not-stone: PointerOut::get: untracked return from possibly owned; a pointer out of an owner is not followed: return a const reference into the owned value
  int* get() { return p_; }

 private:
  int* p_;
};

class ConstPointerOut {
 public:
  // rules: STN-106
  // expect: not-stone: ConstPointerOut::get: unsupported operation on possibly owned; a pointer out of an owner is not followed
  explicit ConstPointerOut(int v) : p_(new int(v)) {}
  // rules: STN-106
  // expect: not-stone: ConstPointerOut::get: unsupported operation on possibly owned; a pointer out of an owner is not followed
  ~ConstPointerOut() { delete p_; }
  ConstPointerOut(const ConstPointerOut&) = delete;
  ConstPointerOut& operator=(const ConstPointerOut&) = delete;
  // rules: STN-106
  // expect: not-stone: ConstPointerOut::get: unsupported operation on possibly owned; a pointer out of an owner is not followed
  const int* get() const {
    const int* q = p_;
    return q;
  }

 private:
  int* p_;
};

class SameOwner {
 public:
  // rules: STN-106
  // expect: not-stone: SameOwner::same: untracked return from possibly owned; two owners' pointers are equal only for the same owner or two empty ones: test their presence for the empty case; comparing the owned values asks another question (equal contents, not the same owner)
  explicit SameOwner(int v) : p_(new int(v)) {}
  // rules: STN-106
  // expect: not-stone: SameOwner::same: untracked return from possibly owned; two owners' pointers are equal only for the same owner or two empty ones: test their presence for the empty case; comparing the owned values asks another question (equal contents, not the same owner)
  ~SameOwner() { delete p_; }
  SameOwner(const SameOwner&) = delete;
  SameOwner& operator=(const SameOwner&) = delete;
  // rules: STN-106
  // expect: not-stone: SameOwner::same: untracked return from possibly owned; two owners' pointers are equal only for the same owner or two empty ones: test their presence for the empty case; comparing the owned values asks another question (equal contents, not the same owner)
  bool same(const SameOwner& o) const { return p_ == o.p_; }

 private:
  int* p_;
};

class TestedOwner {
 public:
  // rules: STN-106
  // expect: not-stone: TestedOwner::same: unsupported ownership condition; two owners' pointers are equal only for the same owner or two empty ones
  explicit TestedOwner(int v) : p_(new int(v)) {}
  // rules: STN-106
  // expect: not-stone: TestedOwner::same: unsupported ownership condition; two owners' pointers are equal only for the same owner or two empty ones
  ~TestedOwner() { delete p_; }
  TestedOwner(const TestedOwner&) = delete;
  TestedOwner& operator=(const TestedOwner&) = delete;
  // rules: STN-106
  // expect: not-stone: TestedOwner::same: unsupported ownership condition; two owners' pointers are equal only for the same owner or two empty ones
  bool same(const TestedOwner& o) const {
    if (p_ == o.p_) return true;
    return false;
  }

 private:
  int* p_;
};

// The forms the reasons name.
class Written {
 public:
  // rules: STN-106
  // expect: stone: assuming
  explicit Written(int v) : p_(new int(v)) {}
  // rules: STN-106
  // expect: stone: assuming
  ~Written() { delete p_; }
  Written(const Written&) = delete;
  Written& operator=(const Written&) = delete;
  // rules: STN-106
  // expect: stone: requires non-empty 'this->p_'
  const int& operator*() const { return *p_; }
  // rules: STN-106
  // expect: stone
  int value_or(int d) const { return p_ != nullptr ? *p_ : d; }
  // rules: STN-106
  // expect: stone
  bool same_value(const Written& o) const { return has_value() == o.has_value() && value_or(0) == o.value_or(0); }
  // rules: STN-106
  // expect: stone
  bool has_value() const { return p_ != nullptr; }

 private:
  int* p_;
};
