#include <pork/annotations.hpp>
struct Flag {
  bool value;
  explicit operator bool() const { return value; }
};
int explicit_test(Flag f) {
  PORK_PRE(static_cast<bool>(f));
  return 1;
}
int plain_test(int x) {
  PORK_PRE(x);
  return 1;
}
