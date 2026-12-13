// pork-args: --silver
//
// SLV-143: a caller's proof fails with a called function's contract
// (PORK_POST) in place of its body. Silver proves it again with the body;
// when that holds, the postcondition says too little for this caller, and
// the reason says so. Only a tip: the verdict stays stone.

// std-trust: builtin
#include <pork/annotations.hpp>

namespace post {

struct Counter {
  int count;
  int limit;
};

// rules: SLV-18
// expect: silver
void reset(Counter& c) {
  PORK_POST(void, c.limit == PORK_OLD(c.limit));
  c.count = 0;
}

// rules: SLV-18
// expect: silver
int room(const Counter& c) {
  PORK_PRE(c.count == 0 && c.limit >= 0);
  return c.limit - c.count;
}

// The postcondition does not say that count is 0.
// rules: SLV-143
// expect: stone: not silver: precondition of 'post::room' at
// expect: stone: (with the body of 'post::reset' in place of its contract the proof holds: its postcondition says too little)
int fresh_room(Counter& c) {
  PORK_PRE(c.limit >= 0);
  reset(c);
  return room(c);
}

// rules: SLV-18
// expect: silver
void reset_all(Counter& c) {
  PORK_POST(void, c.count == 0 && c.limit == PORK_OLD(c.limit));
  c.count = 0;
}

// It says so: silver, no tip.
// rules: SLV-143
// expect: silver
int fresh_room_all(Counter& c) {
  PORK_PRE(c.limit >= 0);
  reset_all(c);
  return room(c);
}

// The finding is real (a negative limit): the body does not prove it
// either, no tip.
// rules: SLV-143
// expect: stone: not silver: precondition of 'post::room' at
int fresh_room_any(Counter& c) {
  reset(c);
  return room(c);
}

// rules: SLV-18
// expect: silver
int clamp(int x) {
  PORK_PRE(x >= 0);
  PORK_POST(int r, r >= 0);
  return x > 100 ? 100 : x;
}

// The contract says only r >= 0; the body keeps r <= 100. Two calls:
// the tip names the function.
// rules: SLV-143
// expect: stone: not silver: arithmetic overflow
// expect: stone: (with the body of 'post::clamp' in place of its contract the proof holds: its postcondition says too little)
int both(int a, int b) {
  PORK_PRE(a >= 0 && b >= 0);
  int x = clamp(a);
  int y = clamp(b);
  return x * 1000000 + y * 1000000;
}

// rules: SLV-18
// expect: silver
int limit_of(const Counter& c) {
  PORK_PRE(c.limit >= 0);
  PORK_POST(int r, r >= 0);
  return c.limit;
}

// rules: SLV-18
// expect: silver
void reset_by(Counter& c) {
  PORK_PRE(c.limit >= 0);
  PORK_POST(void, c.limit >= 0);
  c.limit = limit_of(c);
  c.count = 0;
}

// The body of reset_by calls limit_of, which this proof does not have
// (only reset_by's contract): not tried, no tip.
// rules: SLV-143
// expect: stone: not silver: precondition of 'post::room' at
int fresh_room_by(Counter& c) {
  PORK_PRE(c.limit >= 0);
  reset_by(c);
  return room(c);
}

// rules: SLV-18
// expect: silver
void raise_limit(Counter& c) {
  PORK_PRE(c.limit >= 0 && c.limit < 1000);
  PORK_UNCHANGED(c.count);
  c.limit = c.limit + 1;
}

// PORK_UNCHANGED is a postcondition too: it says nothing about limit.
// rules: SLV-143
// expect: stone: not silver: precondition of 'post::room' at
// expect: stone: (with the body of 'post::raise_limit' in place of its contract the proof holds: its postcondition says too little)
int room_after_raise(Counter& c) {
  PORK_PRE(c.count == 0 && c.limit >= 0 && c.limit < 1000);
  raise_limit(c);
  return room(c);
}

}  // namespace post
