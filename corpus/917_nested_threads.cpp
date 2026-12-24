// STN-206, STN-190, STN-57: a std::jthread or a std::future may be a local of
// a lambda's body, which is checked as a function of its own: a thread
// started in the task of another ends within it, and what it borrows is part
// of what the outer task borrows. A local of the lambda is not used after
// std::move or get(); a variable it captures is not moved there.
// std-trust: builtin
#include <functional>
#include <future>
#include <thread>
#include <utility>
#include <vector>

// rules: STN-206
// expect: stone
void write_value(int& x) {
  x = 7;
}

// rules: STN-190
// expect: stone
int add(int a, int b) {
  return a + b;
}

// rules: STN-206
// expect: stone: assuming type std::jthread
int nested() {
  int x = 0;
  {
    std::jthread outer([&x] { std::jthread inner(write_value, std::ref(x)); });
  }
  return x;
}

// rules: STN-206
// expect: stone: assuming std::jthread::join
int inner_joined_then_used() {
  int x = 0;
  {
    std::jthread outer([&x] {
      std::jthread inner(write_value, std::ref(x));
      inner.join();
      x = x + 1;
    });
  }
  return x;
}

// rules: STN-190, STN-206
// expect: stone: assuming std::async, std::future::get
int async_in_thread() {
  int r = 0;
  {
    std::jthread outer([&r] {
      auto f = std::async(std::launch::async, add, 3, 4);
      r = f.get();
    });
  }
  return r;
}

// rules: STN-190
// expect: stone: assuming std::async, std::future::get
int futures_two_levels() {
  auto f = std::async(std::launch::async, [] {
    auto g = std::async(std::launch::async, add, 3, 4);
    return g.get();
  });
  return f.get();
}

// rules: STN-206
// expect: stone: assuming type std::jthread
int thread_on_lambda_local() {
  int r = 0;
  auto h = [&r] {
    int y = 0;
    {
      std::jthread t(write_value, std::ref(y));
    }
    r = r + y;
  };
  h();
  return r;
}

// rules: STN-57
// expect: stone: assuming std::allocator::allocator, std::vector::size, std::vector::vector
int lambda_local_moved() {
  int r = 0;
  auto h = [&r] {
    std::vector<int> v{1, 2};
    std::vector<int> w = std::move(v);
    r = static_cast<int>(w.size());
  };
  h();
  return r;
}

// The lambda reads x while its inner thread may write it.
// rules: STN-206
// expect: not-stone: uses 'x' while the task of 'inner' may write 'x' (STN-206)
int read_while_inner_writes() {
  int x = 0;
  int seen = 0;
  {
    std::jthread outer([&x, &seen] {
      std::jthread inner(write_value, std::ref(x));
      seen = x;
    });
  }
  return seen;
}

// Two inner threads write the same place.
// rules: STN-206
// expect: not-stone: uses 'x' while the task of 'a' may write 'x' (STN-206)
int two_writers() {
  int x = 0;
  {
    std::jthread outer([&x] {
      std::jthread a(write_value, std::ref(x));
      std::jthread b(write_value, std::ref(x));
    });
  }
  return x;
}

// The function reads x while the outer thread, and the one it starts, live.
// rules: STN-206
// expect: not-stone: uses 'x' while the task of 'outer' may write 'x' (STN-206)
int outer_reads() {
  int x = 0;
  std::jthread outer([&x] { std::jthread inner(write_value, std::ref(x)); });
  return x;
}

// A move would let the inner thread outlive the lambda.
// rules: STN-206
// expect: not-stone: local variable 'inner' of type std::jthread is used other than by join(), joinable() or request_stop()
int inner_moved() {
  int x = 0;
  {
    std::jthread outer([&x] {
      std::jthread inner(write_value, std::ref(x));
      std::jthread other = std::move(inner);
    });
  }
  return x;
}

// rules: STN-190
// expect: not-stone: 'g' is used after g.get() (STN-190)
int get_twice() {
  auto f = std::async(std::launch::async, [] {
    auto g = std::async(std::launch::async, add, 3, 4);
    int a = g.get();
    return a + g.get();
  });
  return f.get();
}

// rules: STN-57
// expect: not-stone: 'v' is used after std::move(v)
int lambda_local_used_after_move() {
  int r = 0;
  auto h = [&r] {
    std::vector<int> v{1, 2};
    std::vector<int> w = std::move(v);
    r = static_cast<int>(v.size() + w.size());
  };
  h();
  return r;
}

// A local lambda that captures v by reference reads it after the move.
// rules: STN-57, STN-96
// expect: not-stone: 'peek' is used after std::move(v)
int lambda_local_captured_then_moved() {
  int r = 0;
  auto h = [&r] {
    std::vector<int> v{1, 2};
    auto peek = [&v] { return v.size(); };
    std::vector<int> w = std::move(v);
    r = static_cast<int>(peek() + w.size());
  };
  h();
  return r;
}

// The captured x lives on after the lambda: not moved there.
// rules: STN-57
// expect: not-stone: cannot tell whether 'x' is used after std::move
int captured_moved() {
  int x = 1;
  int y = 0;
  auto h = [&x, &y] { y = std::move(x); };
  h();
  return x + y;
}
