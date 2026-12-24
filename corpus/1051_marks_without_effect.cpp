// STN-259: a pork mark stands where a rule reads it. An unknown pork
// annotation, or a mark on a declaration, statement or type no rule reads
// it on, is an analysis error at the mark; the run ends with 2. The marks
// that stand right (a trusted function and field, a queue class) are no
// error.

#include <pork/annotations.hpp>

// rules: STN-259
// expect-error: PORK_TRUSTED on a variable has no effect: it marks a function or a field
PORK_TRUSTED int global_mark = 0;

// rules: STN-259
// expect-error: PORK_STONE on a variable has no effect: it marks a function
PORK_STONE int stone_variable = 1;

// rules: STN-259
// expect-error: PORK_TRUSTED on a class has no effect: it marks a function or a field
struct PORK_TRUSTED TrustedClass {
  int x;
};

// rules: STN-259
// expect-error: PORK_QUEUE on a function has no effect: it marks a class
PORK_QUEUE void queue_function();

// rules: STN-259
// expect-error: PORK_TRUSTED on a parameter has no effect: it marks a function or a field
void trusted_parameter(PORK_TRUSTED int p);

// rules: STN-259
// expect-error: 'pork::trustd' is no pork mark
[[clang::annotate("pork::trustd")]] int misspelled();

// rules: STN-259
// expect-error: PORK_STONE on a type alias has no effect: it marks a function
using Alias PORK_STONE = int;

// rules: STN-259
// expect-error: PORK_TRUSTED on an enumeration has no effect: it marks a function or a field
enum PORK_TRUSTED Colour { red };

int marked_statement(int x) {
  // rules: STN-259
  // expect-error: a pork mark on a statement has no effect
  [[clang::annotate("pork::trusted")]] return x;
}

// A lambda's body is analysed as part of the function that writes it: no
// rule reads a mark on its call operator.
int lambdas(int x) {
  // rules: STN-259
  // expect-error: PORK_TRUSTED on a lambda has no effect: it marks a function or a field
  auto trusted = [] PORK_TRUSTED (int a) { return a; };
  // rules: STN-259
  // expect-error: PORK_STONE on a lambda has no effect: it marks a function
  auto stone = [] PORK_STONE (int a) { return a; };
  // rules: STN-259
  // expect-error: PORK_EFFECT on a lambda has no effect: it marks a function
  auto effect = [] PORK_EFFECT(reads) (auto a) { return a; };
  return trusted(x) + stone(x) + effect(x);
}

// rules: STN-259
// expect-error: a pork mark on a type has no effect
int marked_type(int* [[clang::annotate_type("pork::trusted")]] p);

// Where the marks stand right: no error.
class PORK_QUEUE Queue {
 public:
  virtual ~Queue() = default;
  virtual void put(int value) = 0;
};

PORK_TRUSTED int trusted_function(int x);

class Handle {
 public:
  PORK_TRUSTED Handle();
  PORK_TRUSTED ~Handle();
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;

 private:
  PORK_TRUSTED void* handle_ = nullptr;
};

[[clang::annotate("another::tool")]] int other_annotation();
