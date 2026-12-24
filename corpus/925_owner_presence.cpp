// A direct null test in a conversion guards exactly the field it reads.
#include <utility>

class Owner {
  int* p;
public:
  // rules: STN-106
  // expect: stone
  Owner() : p(nullptr) {}
  // rules: STN-106
  // expect: stone: assuming operator delete, operator new
  explicit Owner(int v) : p(new int(v)) {}
  // rules: STN-106
  // expect: stone: assuming operator delete
  ~Owner() { delete p; }
  Owner(const Owner&) = delete;
  Owner& operator=(const Owner&) = delete;
  // rules: STN-108
  // expect: stone: assuming std::exchange
  Owner(Owner&& o) noexcept : p(std::exchange(o.p, nullptr)) {}
  // rules: STN-108
  // expect: stone: assuming operator delete, std::exchange
  Owner& operator=(Owner&& o) noexcept {
    if (this != &o) {
      delete p;
      p = std::exchange(o.p, nullptr);
    }
    return *this;
  }
  // rules: STN-89
  // expect: stone
  explicit operator bool() const noexcept { return p != nullptr; }
  // rules: STN-89
  // expect: stone: requires non-empty 'this->p'
  int operator*() const { return *p; }
  // rules: STN-106
  // expect: stone: assuming operator delete
  void clear() { delete p; p = nullptr; }
};

// rules: STN-89
// expect: stone
int sum(const Owner& u) { return u ? *u : 0; }
// rules: STN-89
// expect: stone: assuming operator delete
int sum_of_empty() { Owner u; return sum(u); }
// rules: STN-89
// expect: stone: assuming operator delete
int guarded_local() { Owner u; return u ? *u : 0; }
// rules: STN-108
// expect: stone: assuming operator delete, std::exchange
int move_empty_if() {
  Owner a;
  Owner b(std::move(a));
  if (!b) return 0;
  return *b;
}
// rules: STN-108
// expect: stone: assuming operator delete, operator new, std::exchange
int assign_empty_if(int v) {
  Owner a;
  Owner b(v);
  b = std::move(a);
  if (!b) return 0;
  return *b;
}
// rules: STN-89
// expect: not-stone: 'a.p', which may be empty
int read_after_move(int v) {
  Owner a(v);
  Owner b(std::move(a));
  return *a;
}
// rules: STN-89
// expect: not-stone: 'b.p', which may be empty
int unguarded() { Owner a; Owner b(std::move(a)); return *b; }
// rules: STN-89
// expect: not-stone: 'a.p', which may be empty
int wrong_branch() { Owner a; return a ? 0 : *a; }
// rules: STN-89
// expect: not-stone: 'a.p', which may be empty
int invalidated(Owner& a) { if (!a) return 0; a.clear(); return *a; }

class Liar {
  int* p;
public:
  // rules: STN-106
  // expect: stone
  Liar() : p(nullptr) {}
  Liar(const Liar&) = delete;
  Liar& operator=(const Liar&) = delete;
  // rules: STN-106
  // expect: stone: assuming operator delete
  ~Liar() { delete p; }
  // rules: STN-89
  // expect: stone
  explicit operator bool() const { return true; }
  // rules: STN-89
  // expect: stone: requires non-empty 'this->p'
  int read() const { return *p; }
};
// rules: STN-89
// expect: not-stone: 'a.p', which may be empty
int unrelated_test() { Liar a; return a ? a.read() : 0; }

class Escape {
  int* p;
public:
  // rules: STN-106
  // expect: not-stone: untracked return
  Escape() : p(new int(1)) {}
  Escape(const Escape&) = delete;
  Escape& operator=(const Escape&) = delete;
  // rules: STN-106
  // expect: not-stone: untracked return
  ~Escape() { delete p; }
  // rules: STN-106
  // expect: not-stone: untracked return
  int* get() const { return p; }
};
// rules: STN-106
// expect: not-stone: untracked return
int* dangling_get() { Escape a; return a.get(); }

class Pair {
  int* p;
  int* q;
public:
  // rules: STN-106
  // expect: stone: assuming operator delete, operator new
  Pair() : p(new int(1)), q(nullptr) {}
  Pair(const Pair&) = delete;
  Pair& operator=(const Pair&) = delete;
  // rules: STN-106
  // expect: stone: assuming operator delete
  ~Pair() { delete p; delete q; }
  // rules: STN-89
  // expect: stone
  explicit operator bool() const { return nullptr != p; }
  // rules: STN-89
  // expect: stone: requires non-empty 'this->q'
  int second() const { return *q; }
};
// rules: STN-89
// expect: not-stone: 'a.q', which may be empty
int other_field() { Pair a; return a ? a.second() : 0; }
