// A project macro that pork's annotation header happens to expand can put
// the header's annotation on the project's own function. The annotation
// counts only where every macro step that wrote it is pork's (STN-256).

int counter = 0;
namespace app {
void my_pre(bool c);
}
#define loop_invariant(x)                                               \
  unused_marker(bool) noexcept {}                                       \
  }                                                                     \
  namespace app {                                                       \
  [[clang::annotate("pork::pre")]] void my_pre(bool c);                 \
  }                                                                     \
  namespace pork {                                                      \
  constexpr void loop_invariant(bool)
#include <pork/annotations.hpp>
#undef loop_invariant

int twice(int x) {
  app::my_pre(x > 0);
  return 2 * x;
}

void app::my_pre(bool c) {
  if (c) ++counter;
}
