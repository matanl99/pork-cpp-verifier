#include <pork/annotations.hpp>
struct Flag {
  bool value;
  explicit operator bool() const { return value; }
};
int implicit_test(Flag f) {
  PORK_PRE(f);
  return 1;
}
