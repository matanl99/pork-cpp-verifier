// ctest corpus_runtime_tsan: the TSan mode of the runtime oracle sees a data
// race. 'raced' writes 'a' while its task writes it too; pork rejects it, and
// its run under TSan warns (caught). 'waited' is the same after get().
// std-trust: builtin
#include <functional>
#include <future>

void bump(int& x) {
  for (int i = 0; i < 1000; ++i) x = x + 1 > 100000 ? 0 : x + 1;
}

int waited() {
  int a = 0;
  auto f = std::async(std::launch::async, bump, std::ref(a));
  f.get();
  a = a + 1;
  return a;
}

int raced() {
  int a = 0;
  auto f = std::async(std::launch::async, bump, std::ref(a));
  a = 2;
  f.get();
  return a;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"waited", [] { return waited() == 1001 ? 0 : 1; }}, {"raced", [] { return raced() >= 0 ? 0 : 1; }})
#endif
