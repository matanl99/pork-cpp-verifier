// STN-186: a std::unique_ptr<T, Del> with a deleter of its own is
// another type than std::unique_ptr<T>, and only the first constructor
// argument is the object: such an owner made elsewhere is no origin for the
// receivers of std::unique_ptr<T>. A function that ends the object of the
// other type runs Del, which is checked as a callee.
// std-trust: builtin
#include <memory>

struct Coil {
  int turns = 2;
};

// rules: STN-106
// expect: not-stone: delete-expression
static void unwind(Coil* c) { delete c; }

struct Unwinder {
  // rules: STN-106
  // expect: not-stone: delete-expression
  void operator()(Coil* c) const { delete c; }
};

// rules: STN-186
// expect: stone: assuming
int coil_turns(std::unique_ptr<Coil> c) { return c ? c->turns : 0; }

// rules: STN-186
// expect: not-stone
int with_function_deleter() {
  std::unique_ptr<Coil, void (*)(Coil*)> c(new Coil, unwind);
  return c->turns;
}

// rules: STN-186
// expect: not-stone: calls non-stone 'Unwinder::operator()'
int unwound_turns(std::unique_ptr<Coil, Unwinder>& c) {
  int t = c ? c->turns : 0;
  c.reset();
  return t;
}
