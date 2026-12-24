// size() and empty() of a span whose elements a task writes read no element
// (STN-205): the function may call them while the task runs. A container
// that the task changes is another matter: its size changes with it, and
// reading it races with the task (STN-206).
// std-trust: builtin
#include <array>
#include <future>
#include <span>
#include <thread>
#include <vector>

// rules: STN-205
// expect: stone: assuming
void fill(std::span<int> s, int k) {
  for (int& x : s) x = k;
}

// rules: STN-205
// expect: stone: assuming
int span_size_while_running(std::array<int, 8>& a) {
  std::span<int> s(a);
  auto f = std::async(std::launch::async, fill, s.first(4), 1);
  const std::size_t n = s.size();
  f.get();
  return static_cast<int>(n);
}

// rules: STN-206
// expect: not-stone: loans: uses 'v' while the task of 't' may write 'v' (STN-206)
int vector_size_while_running() {
  std::vector<int> v;
  std::jthread t([&v] { v.push_back(1); });
  return static_cast<int>(v.size());
}

// rules: STN-206
// expect: not-stone: loans: uses 'v' while the task of 't' may write 'v' (STN-206)
bool vector_empty_while_running(std::vector<int>& v) {
  std::jthread t([&v] { v.push_back(1); });
  return v.empty();
}

// After the thread is joined (its scope ends) the size may be read.
// rules: STN-206
// expect: stone: assuming
int vector_size_after(std::vector<int>& v) {
  {
    std::jthread t([&v] { v.push_back(1); });
  }
  return static_cast<int>(v.size());
}
