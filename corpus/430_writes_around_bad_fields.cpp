// STN-180: with `fields C` in the trust file, a method of C that does not
// touch C's bad fields may write its other fields, assuming that the users of
// the bad fields do not rely on them. The trust file has `fields` for every
// class here except NoLine.

#include <cstddef>
#include <mutex>
#include <vector>

// A tagged union: the tag may be written, the union still not touched.
class Tagged {
 public:
  // rules: STN-180
  // expect: stone: assuming fields Tagged
  void set_kind(int k) { kind_ = k; }
  // rules: STN-180
  // expect: not-stone: member of non-object type Tagged
  int as_int() const { return kind_ == 0 ? u_.i : 0; }

 private:
  int kind_ = 0;
  union {
    int i;
    double d;
  } u_{};
};

// A size next to a pointer to an array (set_len). grow may break what at
// relies on; at is not Stone, and the run shows the error there.
class Buf2 {
 public:
  // rules: STN-180
  // expect: not-stone
  Buf2() : data_(new int[1]{}) {}
  // rules: STN-180
  // expect: not-stone
  ~Buf2() { delete[] data_; }
  Buf2(const Buf2&) = delete;
  Buf2& operator=(const Buf2&) = delete;
  // rules: STN-180
  // expect: stone: assuming fields Buf2
  void grow() { ++n_; }
  // rules: STN-180
  // expect: not-stone
  int last() const { return data_[n_ - 1]; }

 private:
  int* data_;
  std::size_t n_ = 1;
};

// Writes through a call.
class Pusher {
 public:
  // rules: STN-180
  // expect: stone: assuming fields Pusher, std::vector::push_back, type std::allocator, type std::vector
  void push(int x) { v_.push_back(x); }

 private:
  std::vector<int> v_;
  Pusher* up_ = nullptr;
};

// Without the trust line: as STN-179.
class NoLine {
 public:
  // rules: STN-180
  // expect: not-stone: member of non-object type NoLine
  void set(int n) { n_ = n; }

 private:
  int n_ = 0;
  NoLine* up_ = nullptr;
};

// Hands out a way to write (condition 3).
class Leak {
 public:
  // rules: STN-180
  // expect: not-stone: member of non-object type Leak
  int& at() { return n_; }
  // rules: STN-180
  // expect: not-stone: member of non-object type Leak
  void give(int*& out) { out = &n_; }

 private:
  int n_ = 0;
  Leak* up_ = nullptr;
};

// The whole object, assignment, construction.
class Whole {
 public:
  // rules: STN-180
  // expect: not-stone: member of non-object type Whole
  void reset() { *this = Whole(); }
  // rules: STN-180
  // expect: not-stone: member of non-object type Whole
  Whole& operator=(const Whole& o) {
    v_ = o.v_;
    return *this;
  }
  // rules: STN-180
  // expect: not-stone
  Whole() = default;
  // rules: STN-180
  // expect: not-stone
  Whole(const Whole& o) : v_(o.v_) {}

 private:
  int v_ = 0;
  Whole* self_ = nullptr;
};

// A bad field that is not private (condition 4).
class Prot {
 public:
  // rules: STN-180
  // expect: not-stone: member of non-object type Prot
  void set(int n) { n_ = n; }

 protected:
  Prot* up_ = nullptr;

 private:
  int n_ = 0;
};

// A trusted member (condition 5): it may rely on n_ and be reached from Stone.
class TrustedMember {
 public:
  // rules: STN-180
  // expect: not-stone: member of non-object type TrustedMember
  void set(int n) { n_ = n; }
  // rules: STN-180
  // expect: trusted
  [[clang::annotate("pork::trusted")]] int raw() const { return up_ != nullptr ? n_ : 0; }

 private:
  int n_ = 0;
  TrustedMember* up_ = nullptr;
};

// A member trusted in the trust file, defined in another unit (condition 5).
class TrustedDecl {
 public:
  // rules: STN-180
  // expect: not-stone: member of non-object type TrustedDecl
  void set(int n) { n_ = n; }
  int raw() const;

 private:
  int n_ = 0;
  TrustedDecl* up_ = nullptr;
};

// The same in a class template: the trust line names the member without the
// template's arguments, as for any call to it.
template <class T>
class TrustedInTemplate {
 public:
  // rules: STN-180
  // expect: not-stone: member of non-object type TrustedInTemplate<int>
  void set(int n) { n_ = n; }
  T raw() const;

 private:
  int n_ = 0;
  TrustedInTemplate* up_ = nullptr;
};
template class TrustedInTemplate<int>;

// A trusted friend (condition 5).
class TrustedFriend {
 public:
  // rules: STN-180
  // expect: not-stone: member of non-object type TrustedFriend
  void set(int n) { n_ = n; }
  friend int peek(const TrustedFriend& t);

 private:
  int n_ = 0;
  TrustedFriend* up_ = nullptr;
};
// rules: STN-180
// expect: trusted
[[clang::annotate("pork::trusted")]] int peek(const TrustedFriend& t) { return t.up_ != nullptr ? t.n_ : 0; }

// A nested class reaches the private fields as a friend does: its trusted
// function counts (condition 5), also at depth.
class NestedTrust {
 public:
  // rules: STN-180
  // expect: not-stone: member of non-object type NestedTrust
  void set_kind(int k) { kind_ = k; }
  struct Outer {
    struct Reader {
      // rules: STN-180
      // expect: trusted
      [[clang::annotate("pork::trusted")]] static int read(const NestedTrust& o) {
        return o.kind_ == 0 ? o.u_.i : 0;
      }
    };
  };

 private:
  int kind_ = 0;
  union {
    int i;
    float f;
  } u_{};
};

// A friend of a nested class reaches the nested class only: it does not count.
class NestedFriend {
 public:
  // rules: STN-180
  // expect: stone: assuming fields NestedFriend
  void set_width(int w) { width_ = w; }

 private:
  class Word {
    int x_ = 0;
    friend class NestedFriend;
  };
  int width_ = 0;
  const NestedFriend* up_ = nullptr;
  NestedFriend* other_ = nullptr;
};

// So does a local class in a member function defined outside the class.
class LocalTrust {
 public:
  // rules: STN-180
  // expect: not-stone: member of non-object type LocalTrust
  void set_kind(int k) { kind_ = k; }
  int read() const;

 private:
  int kind_ = 0;
  union {
    int i;
    float f;
  } u_{};
};
// rules: STN-180
// expect: not-stone
int LocalTrust::read() const {
  struct Reader {
    // rules: STN-180
    // expect: trusted
    [[clang::annotate("pork::trusted")]] static int get(const LocalTrust& o) { return o.kind_ == 0 ? o.u_.i : 0; }
  };
  return Reader::get(*this);
}

// Any friend class (condition 5).
class Other;
class FriendClass {
 public:
  // rules: STN-180
  // expect: not-stone: member of non-object type FriendClass
  void set(int n) { n_ = n; }
  friend class Other;

 private:
  int n_ = 0;
  FriendClass* up_ = nullptr;
};

// A lock type: as in STN-179.
class Locked {
 public:
  // A mutex with private fields is a self-locking class (STN-238): the
  // function shall take the lock first.
  // rules: STN-180, STN-238
  // expect: not-stone: member function of the self-locking class Locked does not take its lock first
  void set(int n) { n_ = n; }

 private:
  std::mutex m_;
  int n_ = 0;
};

// A private bad field in a base: the assumption is the base's.
class Base {
 public:
  // rules: STN-180
  // expect: stone
  int depth() const { return depth_; }

 private:
  Base* link_ = nullptr;
  int depth_ = 0;
};
class Derived : public Base {
 public:
  // rules: STN-180
  // expect: stone: assuming fields Base
  void set_extra(int e) { extra_ = e; }

 private:
  int extra_ = 0;
};

// Callers still see the class as before (F3).
// rules: STN-180
// expect: not-stone: parameter 't' has type Tagged &
void retag(Tagged& t) { t.set_kind(1); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"Tagged::set_kind", [] {
       Tagged t;
       t.set_kind(2);
       return 0;
     }},
    {"Buf2::grow", [] {
       Buf2 b;
       b.grow();
       return 0;
     }},
    // The error after grow is in last, which is not Stone (STN-178).
    {"Buf2::last", [] {
       Buf2 b;
       b.grow();
       return b.last();
     }},
    {"Pusher::push", [] {
       Pusher p;
       p.push(1);
       return 0;
     }},
    {"Derived::set_extra", [] {
       Derived d;
       d.set_extra(1);
       return d.depth();
     }})
#endif
