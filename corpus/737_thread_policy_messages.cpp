// STN-204 and STN-206 with the execution policies: the message for seq and
// unseq says that their calls run in the calling thread and are checked as
// under par; a std::jthread in a lambda is rejected with a reason of its own;
// a function of the program given to a parallel algorithm may start a
// std::jthread on its own element (as it may start a std::async task).
// No runs: the parallel algorithms need a backend library to link.
// std-trust: builtin
#include <algorithm>
#include <execution>
#include <functional>
#include <thread>
#include <vector>

// rules: STN-206
// expect: stone
void bump(int& n) {
  n = n > 1000 ? 0 : n + 1;
}

// rules: STN-204
// expect: not-stone: captured by reference: the calls, which STN-204 checks under seq as under par, write it too (STN-204)
int seq_writes(std::vector<int>& v) {
  int n = 0;
  std::for_each(std::execution::seq, v.begin(), v.end(), [&n](int& e) {
    e = 1;
    n = 1;
  });
  return n;
}

// rules: STN-204
// expect: not-stone: captured by reference: the calls, interleaved in the calling thread, write it too (STN-204)
int unseq_writes(std::vector<int>& v) {
  int n = 0;
  std::for_each(std::execution::unseq, v.begin(), v.end(), [&n](int& e) {
    e = 1;
    n = 1;
  });
  return n;
}

// rules: STN-206
// expect: not-stone: a std::jthread is allowed as a local of a function, not of a lambda (STN-206)
int thread_in_lambda() {
  int a = 0;
  auto go = [&a] { std::jthread t(bump, std::ref(a)); };
  go();
  return a;
}

// Each call starts a thread on its own element and joins it.
// rules: STN-206
// expect: stone: assuming type std::jthread
void element_thread(int& e) {
  std::jthread t(bump, std::ref(e));
}

// rules: STN-204, STN-206
// expect: stone: assuming std::for_each
void parallel_threads(std::vector<int>& v) {
  std::for_each(std::execution::par, v.begin(), v.end(), element_thread);
}
