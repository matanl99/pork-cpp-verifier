// pork-args: --silver
//
// SLV-117: a pointer member that does not own is a placeholder in the C
// struct: the class's other members can be proved. The model knows only
// whether the pointer is null; every other use of it is not translated.

// std-trust: builtin
#include <cstddef>

class Span {
 public:
  // Initializing from a pointer: not translated.
  // rules: SLV-117
  // expect: stone: not silver: cannot translate to C: pointer member 'data_' of type const char * (not translated yet)
  Span(const char* d, std::size_t n) : data_(d), size_(n) {}

  // rules: SLV-117
  // expect: silver
  std::size_t size() const { return size_; }

  // rules: SLV-117
  // expect: silver
  void clear() { size_ = 0; }

  // rules: SLV-117
  // expect: stone: not silver: division by zero
  std::size_t per(std::size_t total) const { return total / size_; }

 private:
  const char* data_;
  std::size_t size_;
};

// Copies carry the pointer along unchanged.
// rules: SLV-117
// expect: silver
Span copied(const Span& s) { return s; }

struct Shape {
  int edges;
};

struct Body {
  const Shape* shape = nullptr;
  int frames = 1;

  // rules: SLV-117
  // expect: silver
  bool has_shape() const { return shape != nullptr; }

  // rules: SLV-117
  // expect: silver
  bool bare() const { return !shape; }

  // A non-null pointer does not say anything about frames.
  // rules: SLV-117
  // expect: stone: not silver: division by zero
  int rate() const { return shape != nullptr ? 60 / frames : 0; }

  // Reading through the pointer: not translated.
  // rules: SLV-117
  // expect: stone: not silver: cannot translate to C: member access through pointer
  int edges() const { return shape != nullptr ? shape->edges : 0; }

  // Two pointers compared: not translated.
  // rules: SLV-117
  // expect: stone: not silver: cannot translate to C: pointer member 'shape' of type const Shape * (not translated yet)
  bool same_shape(const Body& o) const { return shape == o.shape; }
};

// The default member initializer makes the pointer null.
// rules: SLV-117
// expect: silver
int fresh_rate() {
  Body b;
  int zero = 0;
  return b.shape == nullptr ? 1 : 1 / zero;
}

// rules: SLV-117
// expect: silver
int listed_rate() {
  Body b{nullptr, 2};
  return b.shape != nullptr ? 0 : 60 / b.frames;
}

// The input's pointer may be null or not: both branches are checked.
// rules: SLV-117
// expect: stone: not silver: division by zero
int input_rate(const Body& b) {
  int zero = 0;
  return b.shape == nullptr ? 1 : 1 / zero;
}
