// pork-args: --silver
// std-trust: builtin
#include <memory>
#include <utility>

// A failing destructor unrelated to the object owned by a known local.
struct Other {
  int size = 0;
  // rules: SLV-74
  // expect: stone: not silver (error): division by zero
  ~Other() { int ratio = 12 / size; (void)ratio; }
};

struct Source {
  // rules: SLV-190
  // expect: silver
  virtual ~Source() = default;
  virtual int value() const = 0;
  virtual void clear() = 0;
};

struct Plain : Source {
  // rules: SLV-190
  // expect: silver
  int value() const override { return 7; }
  // rules: SLV-190
  // expect: silver
  void clear() override {}
};

struct Meter : Source {
  int count = 2;
  // rules: SLV-190
  // expect: silver
  int value() const override { return count; }
  // rules: SLV-190
  // expect: silver
  void clear() override { count = 0; }
  // rules: SLV-74
  // expect: stone: not silver (error): division by zero
  ~Meter() override { int ratio = 12 / count; (void)ratio; }
};

// rules: SLV-190
// expect: silver: assuming
int exact_plain() {
  std::unique_ptr<Source> src = std::make_unique<Plain>();
  return src->value();
}

// The destructor sees the initial value on return.
// rules: SLV-190
// expect: silver: assuming
int exact_meter() {
  std::unique_ptr<Source> src = std::make_unique<Meter>();
  return src->value();
}

// The destructor sees the mutation on return.
// rules: SLV-190
// expect: stone: not silver (error): division by zero
int cleared() {
  std::unique_ptr<Source> src = std::make_unique<Meter>();
  src->clear();
  return src->value();
}

// rules: SLV-190
// expect: stone: not silver (error): destroys an object
bool parameter(std::unique_ptr<Source> src) { return src != nullptr; }

// rules: SLV-190
// expect: stone: not silver (error): destroys an object
bool moved() {
  std::unique_ptr<Source> src = std::make_unique<Plain>();
  std::unique_ptr<Source> dst = std::move(src);
  return dst != nullptr;
}

// A known owner cannot clear the requirement for another of the same type.
// rules: SLV-190
// expect: stone: not silver (error): destroys an object
int mixed(std::unique_ptr<Source> unknown) {
  std::unique_ptr<Source> src = std::make_unique<Plain>();
  return unknown ? src->value() : 0;
}

// A block exit must run the same destructor as a return.
// rules: SLV-190
// expect: stone: not silver (error): division by zero
void block_exit() {
  std::unique_ptr<Source> src = std::make_unique<Meter>();
  (*src).clear();
}

// A defaulted virtual destructor can destroy a field.
struct Container : Source {
  Other member;
  // rules: SLV-190
  // expect: silver
  int value() const override { return member.size; }
  // rules: SLV-190
  // expect: silver
  void clear() override { member.size = 0; }
};

// rules: SLV-190
// expect: stone: not silver (error): division by zero
int field_failure() {
  std::unique_ptr<Source> src = std::make_unique<Container>();
  return src->value();
}

// The first declaration already emitted the owner layout.
// rules: SLV-190
// expect: stone: not silver (error): destroys an object
int moved_after_known() {
  std::unique_ptr<Source> kept = std::make_unique<Plain>();
  std::unique_ptr<Source> original = std::make_unique<Plain>();
  std::unique_ptr<Source> next = std::move(original);
  return next ? kept->value() : 0;
}

// Testing ownership must not lose the exact type.
// rules: SLV-190
// expect: silver: assuming
bool present() {
  std::unique_ptr<Source> src = std::make_unique<Plain>();
  return src != nullptr;
}

// Leaving the scope with break still destroys the changed object.
// rules: SLV-190
// expect: stone: not silver (error): division by zero
void on_break() {
  for (int i = 0; i < 1; ++i) {
    std::unique_ptr<Source> src = std::make_unique<Meter>();
    src->clear();
    break;
  }
}
