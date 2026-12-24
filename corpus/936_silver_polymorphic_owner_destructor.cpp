// pork-args: --silver
//
// SLV-190: destroying what a std::unique_ptr to a polymorphic class owns
// runs a destructor the proof does not see: of a derived class, or an
// implicit one that runs the destructors of its members. Every
// user-provided destructor of the program must then be Silver.

// std-trust: builtin
#include <memory>
#include <pork/annotations.hpp>

struct Task {
  // rules: STN-50
  // expect: silver
  virtual ~Task() = default;
  virtual int run(int n) const = 0;
};

#pragma clang diagnostic ignored "-Wreturn-type"
// rules: STN-56
// expect: stone
PORK_INTERFACE_CONTRACT int run(const Task& self, int n) {
  PORK_PRE(n >= 0 && n < 1000);
  PORK_POST(int r, r >= 0);
}

struct Buffer {
  int parts = 0;
  // rules: SLV-2
  // expect: stone: not silver: division by zero
  ~Buffer() { int each = 100 / parts; (void)each; }
};

// Its implicit destructor runs ~Buffer.
struct Copy final : Task {
  Buffer buffer;
  // rules: SLV-38
  // expect: silver
  int run(int n) const override { return n; }
};

struct Echo final : Task {
  // rules: SLV-38
  // expect: silver
  int run(int n) const override { return n; }
};

// The owner may hold a Copy.
// rules: SLV-190
// expect: stone: not silver: destroys an object of a class derived from a polymorphic type, and the destructor 'Buffer::~Buffer' is not silver
int any_task(std::unique_ptr<Task> t) { return t ? t->run(1) : 0; }

// Even an Echo: the rule does not follow which class it is.
// rules: SLV-190
// expect: stone: not silver: destroys an object of a class derived from a polymorphic type, and the destructor 'Buffer::~Buffer' is not silver
int an_echo() {
  std::unique_ptr<Task> t = std::make_unique<Echo>();
  return t->run(1);
}
