// pork-args: --silver --silver-eva=false --silver-hunt=0 --silver-fuzz-reach=false
// std-trust: builtin
#include <iostream>
#include <pork/annotations.hpp>

// rules: STN-20, STN-170, SLV-138
// expect: silver: assuming output std::cout
bool emit_pair(bool start) {
  PORK_POST(bool r, !r);
  bool fresh = start;
  std::cout << 7 << (fresh ? (fresh = false, "start") : "|") << 8;
  return fresh;
}

// Equal array bounds leave the conditional an lvalue.
// rules: STN-20, STN-170, SLV-138
// expect: silver: assuming output std::ostream&
bool mark(std::ostream& sink, bool skip) {
  PORK_POST(bool r, r == !skip);
  bool seen = false;
  sink << (skip ? "-" : (seen = true, "+"));
  return seen;
}

// rules: STN-20, STN-170, SLV-138
// expect: silver: assuming output std::cerr
bool repeated() {
  PORK_POST(bool r, !r);
  bool pending = true;
  for (int i = 0; i < 2; ++i)
    std::cerr << (pending ? pending = false, ">" : "..") << i;
  return pending;
}

// rules: STN-20, STN-170, BRZ-3, BRZ-6
// expect: stone: not bronze: the result depends on pick
// expect-violation
bool selection(bool pick, bool seed) {
  PORK_DEPENDS_RESULT(seed);
  bool marked = seed;
  std::cout << (pick ? (marked = true, "tag") : "");
  return marked;
}

// rules: STN-20, STN-170, SLV-138
// expect: silver: assuming output std::cout
bool numbered(bool on) {
  PORK_POST(bool r, r);
  std::cout << (on ? "yes" : (on = 1, "!"));
  return on;
}

// A store on a skipped arm would make the division unsafe.
// rules: STN-20, STN-170, SLV-138
// expect: silver: assuming output std::cout
int skipped(bool emit) {
  bool tagged = false;
  std::cout << (emit ? (tagged = true, "tag") : "");
  return 6 / (tagged == emit ? 2 : 0);
}

bool unknown();

// rules: STN-20, STN-170
// expect: not-stone: side effect in a literal separator
void unknown_update(bool b) {
  std::cout << (b ? (b = unknown(), "a") : "bb");
}

// rules: STN-20, STN-170
// expect: not-stone: side effect in a literal separator
void borrowed(bool& b) {
  std::cout << (b ? (b = false, "a") : "bb");
}

// rules: STN-20, STN-170
// expect: not-stone: side effect in a literal separator
void aliased(bool b) {
  bool& ref = b;
  std::cout << (b ? (b = false, "a") : "bb") << ref;
}

// rules: STN-20, STN-170
// expect: not-stone: inserts a value of type
void unterminated(bool b) {
  const char raw[1] = {'x'};
  std::cout << (b ? (b = false, raw) : "end");
}

// rules: STN-20, STN-170
// expect: not-stone
void different_context(bool b) {
  const char* text = b ? (b = false, "a") : "bb";
  std::cout << text;
}
