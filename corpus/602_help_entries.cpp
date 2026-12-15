// The help entries (docs/help/HLP-*.md): a reason that only one case gives
// names its entry last on the line, ` [HLP-SPAN-1]` (--hints=no leaves it
// out). The functions here are the entries' "before" examples; a line
// `// help: HLP-X` above one says that its verdict names that entry
// (`// help: none`: no entry), and tests/check_help.py checks that each
// entry's quotes are on such a line.
// No namespace: the quotes name the functions as they are written here.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <pork/annotations.hpp>
#include <string>
#include <vector>

// help: HLP-SPAN-1
// rules: STN-3
// expect: not-stone: unsupported expression: ArraySubscriptExpr on a pointer [HLP-SPAN-1]
int sum(const int* p, std::size_t n) {
  int s = 0;
  for (std::size_t i = 0; i < n; ++i) s += p[i];
  return s;
}

// help: HLP-SPAN-1
// rules: STN-39
// expect: not-stone: pointer arithmetic or ordering: ++ [HLP-SPAN-1]
int sum_walk(const int* b, const int* e) {
  int s = 0;
  for (; b != e; ++b) s += *b;
  return s;
}

std::string moods[] = {"calm", "busy"};

// An element of an array with static storage is not a pointer's: no entry
// rather than the wrong one.
// help: none
// rules: STN-22
// expect: not-stone: unsupported expression: ArraySubscriptExpr
std::string mood(int i) { return moods[i]; }

int counter = 0;

// help: HLP-GLOBAL-1
// rules: STN-20
// expect: not-stone: side effect inside expression: ++ (only a local variable or value parameter of arithmetic type may change inside an expression; 'counter' is not a local variable) [HLP-GLOBAL-1]
int next_id() { return ++counter; }

// help: HLP-GLOBAL-1
// rules: STN-22
// expect: not-stone: uses variable 'counter' with static storage [HLP-GLOBAL-1]
int last_id() { return counter; }

// help: HLP-EFFECT-1
// rules: STN-20
// expect: not-stone: side effect inside expression: ++ ('i' also occurs elsewhere in the expression) [HLP-EFFECT-1]
void fill(std::vector<std::size_t>& v, std::size_t i) { v[i] = i++; }

// help: HLP-EFFECT-1
// rules: STN-20
// expect: not-stone: side effect inside expression: ++ (only a local variable or value parameter of arithmetic type may change inside an expression; 'r' is a reference) [HLP-EFFECT-1]
int bump(int& r) { return ++r + 1; }

struct Item {
  int v;
};
struct Store {
  std::vector<Item> items;
};

// rules: STN-62
// expect: stone: assuming
void update(Store& s, const Item& x) { s.items.push_back(x); }

// help: HLP-ALIAS-1
// rules: STN-62
// expect: not-stone: loans: operands 's' and 's.items[*]' of the call to 'update' may be the same object and one is changed
void update_first(Store& s) {
  if (!s.items.empty()) update(s, s.items[0]);
}

struct Logger {
  std::vector<std::string>& out;
  // rules: STN-7
  // expect: stone: assuming
  void log(const std::string& s) { out.push_back(s); }
};

// help: HLP-REFFIELD-1
// rules: STN-14
// expect: not-stone: local variable 'l' has type Logger (field 'out' of Logger has type std::vector<std::string> &) [HLP-REFFIELD-1]
void log_one(std::vector<std::string>& lines) {
  Logger l{lines};
  l.log("x");
}

struct Node {
  int v;
};

// help: HLP-OWN-1
// rules: STN-106
// expect: not-stone: new-expression outside the initializer of an owning field (STN-106) [HLP-OWN-1]
int node_value() {
  Node* n = new Node{};
  int v = n->v;
  delete n;
  return v;
}

// help: HLP-DEPENDS-1
// rules: BRZ-6
// expect: stone: not bronze: the result depends on log_level, which PORK_DEPENDS does not allow [HLP-DEPENDS-1]
// expect-violation
int ratio(int x, int log_level) {
  PORK_PRE(x > 0);
  PORK_DEPENDS_RESULT(x);
  return 100 / x + log_level;
}

// help: HLP-MEMCPY-1
// rules: STN-17
// expect: not-stone: memcpy other than between whole objects
std::uint64_t load_at(std::span<const std::uint8_t> in, std::size_t i) {
  std::uint64_t w = 0;
  std::memcpy(&w, in.data() + i, sizeof w);
  return w;
}

// A callee's reason passed on names no entry: the callee's line has it.
// help: none
// rules: STN-17
// expect: not-stone: calls non-stone 'sum_walk'
int sum_two(const int* b) { return sum_walk(b, b); }
