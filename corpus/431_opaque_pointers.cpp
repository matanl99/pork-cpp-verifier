// STN-181: `const T*` to a class the unit only declares is a loan value. Code
// here can copy, compare, test and pass it on, not read through it.

class Sprite;
struct Color;
template <class T>
struct Later;

// rules: STN-181
// expect: stone
int same_sprite(const Sprite* a, const Sprite* b) { return a == b ? 1 : 0; }

class Icon {
 public:
  // rules: STN-181
  // expect: stone
  bool has() const { return s_ != nullptr; }
  // rules: STN-181
  // expect: stone
  bool same(const Icon& o) const { return s_ == o.s_; }
  // rules: STN-181
  // expect: stone
  void clear() { s_ = nullptr; }
  // rules: STN-181
  // expect: stone
  const Sprite* get() const { return s_; }
  // rules: STN-181
  // expect: stone
  void set(const Sprite* s) { s_ = s; }
  // rules: STN-181
  // expect: stone
  int size() const { return n_; }

 private:
  const Sprite* s_ = nullptr;
  int n_ = 0;
};

// The class is a value type: it may be copied and passed by reference.
// rules: STN-181
// expect: stone
Icon copy(const Icon& i) { return i; }
// rules: STN-181
// expect: stone
int use(const Icon& i) { return i.size() + (i.has() ? 1 : 0); }

// Not const: judged as before.
// rules: STN-181
// expect: not-stone: parameter 'p' has type Sprite *
int mutable_pointer(Sprite* p) { return p != nullptr ? 1 : 0; }

// A class template specialization may be instantiated where it is used.
// rules: STN-181
// expect: not-stone: parameter 'p' has type const Later<int> *
int template_pointer(const Later<int>* p) { return p != nullptr ? 1 : 0; }

// A class that deletes the field (delete of an incomplete type).
class Owner {
 public:
  ~Owner();
  friend int peek(const Owner& o);

 private:
  const Color* c_ = nullptr;
};
#pragma clang diagnostic ignored "-Wdelete-incomplete"
// rules: STN-181
// expect: not-stone: member of non-object type Owner (field 'c_' of Owner has type const Color * (the class deletes it))
Owner::~Owner() { delete c_; }
// rules: STN-181
// expect: not-stone: parameter 'o' has type const Owner & (field 'c_' of Owner has type const Color * (the class deletes it); STN-267: reads field 'c_')
int peek(const Owner& o) { return o.c_ != nullptr ? 1 : 0; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"same_sprite", [] { return same_sprite(nullptr, nullptr) == 1 ? 0 : 1; }},
    {"Icon::has", [] { return Icon().has() ? 1 : 0; }},
    {"Icon::same", [] {
       Icon a, b;
       return a.same(b) ? 0 : 1;
     }},
    {"Icon::clear", [] {
       Icon a;
       a.clear();
       return 0;
     }},
    {"Icon::get", [] { return Icon().get() == nullptr ? 0 : 1; }},
    {"Icon::set", [] {
       Icon a;
       a.set(nullptr);
       return 0;
     }},
    {"copy", [] { return copy(Icon()).size(); }},
    {"use", [] { return use(Icon()); }})
#endif
