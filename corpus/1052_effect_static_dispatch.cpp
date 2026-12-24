// STN-258, STN-216: a member call by qualified name (`b.Base::f(v)`) runs
// that function, not an override: its declared effect, or its summary,
// applies. A call through the object may run any override and keeps the
// cautious rule. A declared effect is all the function does, also on a
// polymorphic object.

// std-trust: builtin

#include <pork/annotations.hpp>

#include <vector>

struct Reader {
  PORK_TRUSTED PORK_EFFECT(reads) virtual int count(const std::vector<int>& v);
  virtual ~Reader() = default;
};

// rules: STN-258, STN-216
// expect: stone: assuming Reader::count (reads its arguments, keeps no loan)
int by_name(Reader& r, std::vector<int>& v) {
  const int& first = v[0];
  int n = r.Reader::count(v);
  return n + first;
}

// rules: STN-258
// expect: not-stone: loans: calls 'Reader::count', which reaches a polymorphic object
int by_object(Reader& r, std::vector<int>& v) {
  const int& first = v[0];
  int n = r.count(v);
  return n + first;
}

struct Clearer {
  // rules: STN-52
  // expect: stone: assuming std::vector::clear
  virtual void run(std::vector<int>& v) { v.clear(); }
  // rules: STN-52
  // expect: stone
  virtual ~Clearer() = default;
};

struct Appender : Clearer {
  // rules: STN-52
  // expect: stone: assuming std::vector::push_back
  void run(std::vector<int>& v) override { v.push_back(1); }
};

// The base's own function clears the vector: rejected by its summary.
// rules: STN-216
// expect: not-stone: loans: changes 'v' while 'first' borrows 'v[*]'
int base_clears(Appender& a, std::vector<int>& v) {
  const int& first = v[0];
  a.Clearer::run(v);
  return first;
}

struct Peeker {
  PORK_TRUSTED PORK_EFFECT(reads) int peek(const std::vector<int>& v) const;
  virtual void other();
  virtual ~Peeker() = default;
};

// rules: STN-258
// expect: stone: assuming Peeker::peek (reads its arguments, keeps no loan)
int peek_polymorphic(Peeker& p, std::vector<int>& v) {
  const int& first = v[0];
  int n = p.peek(v);
  return n + first;
}

struct Holder {
  std::vector<int> items;
  PORK_TRUSTED PORK_EFFECT(self) virtual int put(int x);
  virtual ~Holder() = default;
};

// self changes the object: a loan into it does not survive.
// rules: STN-258
// expect: not-stone: loans: changes 'h' while 'first' borrows 'h.items[*]'
int put_by_name(Holder& h) {
  const int& first = h.items[0];
  h.Holder::put(1);
  return first;
}
