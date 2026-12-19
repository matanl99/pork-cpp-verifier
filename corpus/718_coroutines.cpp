// STN-13: a coroutine is rejected as a coroutine, whether it yields, returns
// with co_return or flows off its end, and also when the coroutine is a
// lambda in the function.

// std-trust: builtin
#include <generator>

// rules: STN-13
// expect: not-stone: unsupported statement: a coroutine (co_await, co_yield or co_return, STN-13)
std::generator<int> count_up(int n) {
  for (int i = 0; i < n; ++i) co_yield i;
}

// rules: STN-13
// expect: not-stone: unsupported statement: a coroutine (co_await, co_yield or co_return, STN-13)
std::generator<int> maybe_one(int n) {
  if (n < 0) co_return;
  co_yield n;
}

// rules: STN-13
// expect: not-stone: unsupported statement: a coroutine (co_await, co_yield or co_return, STN-13)
int first_of_lambda() {
  auto g = []() -> std::generator<int> { co_yield 7; };
  for (int v : g()) return v;
  return 0;
}

// rules: STN-13
// expect: stone
int not_a_coroutine(int a) {
  return a;
}
