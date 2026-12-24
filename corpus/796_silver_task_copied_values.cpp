// pork-args: --silver
// std-trust: builtin
//
// SLV-159: std::async and std::jthread copy their arguments where the task
// starts ([futures.async]/3.1, [thread.jthread.cons]). A copy of a class of
// the program that holds only values (no pointer, reference or view) is
// passed as it was there: a later change of the original does not reach
// the task, also when the task is deferred or takes a const& to its copy.
// A class that holds a loan or an owner stays not translated.

#include <cassert>
#include <pork/annotations.hpp>
#include <functional>
#include <future>
#include <stop_token>
#include <thread>
#include <vector>

struct Step {
  int delta;
  int times;
};

struct Board {
  int cells[2][3];
};

struct Holder {
  std::vector<int> items;
};

// rules: SLV-159
// expect: silver
int apply_step(Step s) {
  PORK_PRE(s.delta >= -1000 && s.delta <= 1000 && s.times >= 0 && s.times <= 1000);
  return s.delta * s.times;
}

// rules: SLV-159
// expect: silver
int apply_seen(const Step& s) { return s.delta; }

// rules: SLV-159
// expect: silver
int cell_at(Board b, int row, int col) {
  PORK_PRE(row >= 0 && row < 2 && col >= 0 && col < 3);
  return b.cells[row][col];
}

// rules: SLV-159
// expect: silver
void store_step(Step s, int& out) {
  PORK_PRE(s.delta >= -1000 && s.delta <= 1000 && s.times >= 0 && s.times <= 1000);
  out = s.delta + s.times;
}

// rules: SLV-159
// expect: silver: assuming std::stop_token::stop_requested
void stepped(std::stop_token token, Step s, int& out) { out = token.stop_requested() ? 0 : s.delta; }

// rules: SLV-159
// expect: silver: assuming std::vector size <= 16
long count_items(Holder h) { return static_cast<long>(h.items.size()); }

// rules: SLV-159
// expect: silver: assuming std::async
int copied_at_start() {
  Step s{17, 2};
  auto task = std::async(std::launch::deferred, apply_step, s);
  // expect-warning: the assignment to 's.delta' has no effect
  s.delta = 9;
  int r = task.get();
  assert(r == 34);
  return r;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'r == 18'
int later_change_not_seen() {
  Step s{17, 2};
  auto task = std::async(std::launch::deferred, apply_step, s);
  // expect-warning: the assignment to 's.delta' has no effect
  s.delta = 9;
  int r = task.get();
  assert(r == 18);
  return r;
}

// rules: SLV-159
// expect: silver: assuming std::async
int const_ref_to_copy() {
  Step s{17, 1};
  auto task = std::async(apply_seen, s);
  s.delta = 4;
  int r = task.get();
  assert(r == 17);
  return r + s.delta;
}

// rules: SLV-159
// expect: silver: assuming std::async
int two_indexes() {
  Board b{{{1, 2, 3}, {4, 5, 6}}};
  int row = 1;
  int col = 2;
  auto task = std::async(cell_at, b, row, col);
  // expect-warning: the assignment to 'b.cells[*][*]' has no effect
  b.cells[1][2] = 0;
  row = 0;
  int r = task.get();
  assert(r == 6);
  return r + row;
}

// rules: SLV-159
// expect: stone: not silver: precondition of 'apply_step'
int step_too_long() {
  Step s{5, 2000};
  auto task = std::async(std::launch::deferred, apply_step, s);
  // expect-warning: the assignment to 's.times' has no effect
  s.times = 1;
  return task.get();
}

// rules: SLV-159
// expect: stone: not silver: precondition of 'cell_at'
int index_out_of_board() {
  Board b{{{1, 2, 3}, {4, 5, 6}}};
  auto task = std::async(cell_at, b, 2, 0);
  return task.get();
}

// rules: SLV-159
// expect: silver: assuming std::jthread
int copy_and_output() {
  Step s{3, 4};
  // expect-warning: the initialisation of 'out' has no effect
  int out = 0;
  {
    std::jthread worker(store_step, s, std::ref(out));
    s.times = 100;
    worker.join();
  }
  assert(out == 7);
  return out + s.times;
}

// rules: SLV-159
// expect: silver: assuming std::jthread
int copy_with_token() {
  Step s{5, 1};
  int out = -1;
  {
    std::jthread worker(stepped, s, std::ref(out));
    s.delta = 50;
    worker.join();
  }
  assert(out == 5);
  return out;
}

// rules: SLV-159
// expect: stone: not silver: cannot translate to C: std::async with a copied argument for parameter 'h' is not translated yet (SLV-159)
long owner_copied() {
  Holder h{{1, 2, 3}};
  auto task = std::async(count_items, h);
  return task.get();
}
