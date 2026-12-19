// pork-args: --silver
// std-trust: builtin
//
// SLV-159: a task with std::launch::deferred runs at the first get() or
// wait() and never without one; with no policy it may run or be deferred.
// When such a task writes through std::ref, a std::span or a lambda's
// capture by reference, whether it ran is unknown until get() or wait(),
// and a deferred one ran exactly when it was fetched before its future's
// end. With std::launch::async it has run by then.

#include <array>
#include <cassert>
#include <functional>
#include <future>
#include <span>

// rules: SLV-159
// expect: silver
void mark(int& flag) { flag = 1; }

// rules: SLV-159
// expect: silver: assuming
void fill_all(std::span<int> cells) {
  for (int& c : cells) c = 7;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'flag == 1'
int dropped_written() {
  int flag = 0;
  {
    auto later = std::async(std::launch::deferred, mark, std::ref(flag));
  }
  assert(flag == 1);
  return flag;
}

// rules: SLV-159
// expect: silver: assuming std::async
int dropped_unchanged() {
  int flag = 0;
  {
    auto later = std::async(std::launch::deferred, mark, std::ref(flag));
  }
  assert(flag == 0);
  return flag;
}

// rules: SLV-159
// expect: silver: assuming std::async
int fetched_written() {
  int flag = 0;
  {
    auto later = std::async(std::launch::deferred, mark, std::ref(flag));
    later.get();
  }
  assert(flag == 1);
  return flag;
}

// rules: SLV-159
// expect: silver: assuming std::async
int waited_written() {
  int flag = 0;
  {
    auto later = std::async(std::launch::deferred, mark, std::ref(flag));
    later.wait();
    later.wait();
  }
  assert(flag == 1);
  return flag;
}

// rules: SLV-159
// expect: silver: assuming std::async
int waited_when_asked(bool asked) {
  int flag = 0;
  {
    auto later = std::async(std::launch::deferred, mark, std::ref(flag));
    if (asked) later.wait();
  }
  assert(flag == (asked ? 1 : 0));
  return flag;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'flag == 1'
int waited_when_asked_wrong(bool asked) {
  int flag = 0;
  {
    auto later = std::async(std::launch::deferred, mark, std::ref(flag));
    if (asked) later.wait();
  }
  assert(flag == 1);
  return flag;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'flag == 0'
int either_dropped_unchanged() {
  int flag = 0;
  {
    auto either = std::async(mark, std::ref(flag));
  }
  assert(flag == 0);
  return flag;
}

// rules: SLV-159
// expect: silver: assuming std::async
int either_dropped_maybe() {
  int flag = 0;
  {
    auto either = std::async(mark, std::ref(flag));
  }
  assert(flag == 0 || flag == 1);
  return flag;
}

// rules: SLV-159
// expect: silver: assuming std::async
int started_dropped_written() {
  int flag = 0;
  {
    auto started = std::async(std::launch::async, mark, std::ref(flag));
  }
  assert(flag == 1);
  return flag;
}

// rules: SLV-159
// expect: silver: assuming std::array::operator[], std::async
int span_dropped_unchanged() {
  std::array<int, 4> cells{};
  std::span<int> all(cells);
  {
    auto later = std::async(std::launch::deferred, fill_all, all.first(2));
  }
  assert(cells[1] == 0);
  return cells[1];
}

// rules: SLV-159
// expect: silver: assuming std::async
int lambda_fetched_written() {
  int flag = 0;
  {
    auto later = std::async(std::launch::deferred, [&flag] { flag = 3; });
    later.get();
  }
  assert(flag == 3);
  return flag;
}

// A lambda's body is translated inside the declaration of its future; the
// end of the future's block still sees the declaration.
// rules: SLV-159
// expect: silver: assuming std::async
int lambda_dropped_unchanged() {
  int flag = 0;
  {
    // expect-warning: the initialisation of 'later' has no effect
    auto later = std::async(std::launch::deferred, [&flag] { flag = 3; });
  }
  assert(flag == 0);
  return flag;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'flag == 3'
int lambda_dropped_written() {
  int flag = 0;
  {
    // expect-warning: the initialisation of 'later' has no effect
    auto later = std::async(std::launch::deferred, [&flag] { flag = 3; });
  }
  assert(flag == 3);
  return flag;
}

// rules: SLV-159
// expect: silver: assuming std::async
int lambda_waited_when_asked(bool asked) {
  int flag = 0;
  {
    auto later = std::async(std::launch::deferred, [&flag] {
      if (flag == 0) {
        flag = 3;
      }
    });
    if (asked) later.wait();
  }
  assert(flag == (asked ? 3 : 0));
  return flag;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'flag == 3'
int lambda_waited_when_asked_wrong(bool asked) {
  int flag = 0;
  {
    auto later = std::async(std::launch::deferred, [&flag] { flag = 3; });
    if (asked) later.wait();
  }
  assert(flag == 3);
  return flag;
}
