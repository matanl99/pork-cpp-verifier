// STN-15, STN-63, STN-190, STN-250: a type is judged once per class,
// also when it holds many copies of one class. The answer does not
// change with the order the classes are met in, or with how often they
// are met.

// std-trust: builtin
#include <future>
#include <vector>

struct Ticket {
  std::future<int> result;
};

// rules: STN-190
// expect: stone
int compute() { return 7; }

// The future alone first, then inside Ticket: two answers for one class.
// rules: STN-190
// expect: not-stone: local variable 't' has type Ticket (field 'result' of Ticket has type std::future<int> (std::future<int> inside another type, where it may hold no shared state (STN-190)))
int future_then_ticket() {
  std::future<int> f = std::async(std::launch::async, compute);
  Ticket t;
  return f.get() + (t.result.valid() ? 1 : 0);
}

// rules: STN-190
// expect: stone: assuming std::async, std::future::get, type std::future
int future_alone() {
  std::future<int> f = std::async(std::launch::async, compute);
  return f.get();
}

// A value type through a trusted container (STN-63), twice in one struct.
struct Node {
  std::vector<Node> kids;
  int value = 0;
};

struct Pair {
  Node left;
  Node right;
};

// rules: STN-63
// expect: stone: assuming type std::allocator, type std::vector
int sum(const Node& n) {
  int s = n.value;
  for (const Node& k : n.kids) s += sum(k);
  return s;
}

// rules: STN-63
// expect: stone: assuming type std::allocator, type std::vector
int pair_of_trees(Pair p) { return sum(p.left) + sum(p.right); }

// A pointer in a class met four times still borrows.
struct Leaf {
  const int* at = nullptr;
};
struct Twig {
  Leaf a;
  Leaf b;
};
struct Branch {
  Twig a;
  Twig b;
};

// rules: STN-250
// expect: stone
int count_branch(Branch b) { return b.a.a.at != nullptr ? 1 : 0; }

// rules: STN-190, STN-250
// expect: not-stone: calls std::async with the argument b of type Branch, which may not change thread: it borrows
int branch_to_task() {
  Branch b;
  auto f = std::async(std::launch::async, count_branch, b);
  return f.get();
}

// Default initialisation: one class twice, uninitialised or not.
struct Raw {
  int v;
};
struct Cooked {
  int v = 0;
};
struct TwoRaw {
  Cooked c;
  Raw a;
  Raw b;
};
struct TwoCooked {
  Cooked a;
  Cooked b;
};

// rules: STN-15
// expect: not-stone: field 'a' of TwoRaw is not initialized
int raw_pair() {
  TwoRaw r;
  return r.c.v;
}

// rules: STN-15
// expect: stone
int cooked_pair() {
  TwoCooked c;
  return c.a.v + c.b.v;
}

// 2^12 copies of Seed: looked at once per class.
struct Seed {
  int v = 0;
};
struct Level1 {
  Seed a;
  Seed b;
};
struct Level2 {
  Level1 a;
  Level1 b;
};
struct Level3 {
  Level2 a;
  Level2 b;
};
struct Level4 {
  Level3 a;
  Level3 b;
};
struct Level5 {
  Level4 a;
  Level4 b;
};
struct Level6 {
  Level5 a;
  Level5 b;
};
struct Level7 {
  Level6 a;
  Level6 b;
};
struct Level8 {
  Level7 a;
  Level7 b;
};
struct Level9 {
  Level8 a;
  Level8 b;
};
struct Level10 {
  Level9 a;
  Level9 b;
};
struct Level11 {
  Level10 a;
  Level10 b;
};
struct Level12 {
  Level11 a;
  Level11 b;
};

// rules: STN-250
// expect: stone
int first_seed(Level12 l) { return l.a.a.a.a.a.a.a.a.a.a.a.a.v; }

// rules: STN-190, STN-250
// expect: stone: assuming std::async
int tree_to_task() {
  Level12 l;
  auto f = std::async(std::launch::async, first_seed, l);
  return f.get();
}
