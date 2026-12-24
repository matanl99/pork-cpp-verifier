// A call that runs exactly one analysed body, whatever the object's
// dynamic type (a qualified call, [class.virtual]/16, or a member that is
// not virtual), uses that body's summary, also on a polymorphic object.
// When the body itself dispatches (a virtual call on *this), or the call is
// virtual, any override may run: it still reaches a polymorphic object.

#include <vector>

struct Base {
  // rules: STN-62
  // expect: stone: assuming
  virtual int size_of(std::vector<int>& v) { return static_cast<int>(v.size()); }
  // rules: STN-62
  // expect: stone: assuming
  virtual int ask(std::vector<int>& v) { return size_of(v); }
  // rules: STN-62
  // expect: stone: assuming
  int count(std::vector<int>& v) { return static_cast<int>(v.size()); }
  // rules: STN-62
  // expect: stone: assuming
  int count_by_size_of(std::vector<int>& v) { return size_of(v); }
  // rules: STN-62
  // expect: stone
  virtual ~Base() = default;
};
struct Clearing : Base {
  // rules: STN-62
  // expect: stone: assuming
  int size_of(std::vector<int>& v) override {
    v.clear();
    return 0;
  }
};

// rules: STN-62
// expect: stone: assuming
int qualified(Base& b, std::vector<int>& v) {
  if (v.empty()) return 0;
  int& r = v[0];
  b.Base::size_of(v);
  return r;
}
// rules: STN-62
// expect: stone: assuming
int qualified_on_derived(Clearing& c, std::vector<int>& v) {
  if (v.empty()) return 0;
  int& r = v[0];
  c.Base::size_of(v);
  return r;
}
// rules: STN-62
// expect: stone: assuming
int not_virtual(Base& b, std::vector<int>& v) {
  if (v.empty()) return 0;
  int& r = v[0];
  b.count(v);
  return r;
}

// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]'
int virtual_call(Base& b, std::vector<int>& v) {
  if (v.empty()) return 0;
  int& r = v[0];
  b.size_of(v);
  return r;
}
// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]'
int qualified_but_dispatching(Base& b, std::vector<int>& v) {
  if (v.empty()) return 0;
  int& r = v[0];
  b.Base::ask(v);
  return r;
}
// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]'
int not_virtual_but_dispatching(Base& b, std::vector<int>& v) {
  if (v.empty()) return 0;
  int& r = v[0];
  b.count_by_size_of(v);
  return r;
}
