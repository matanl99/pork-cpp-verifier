// std-trust: builtin
// An object with static storage of a class with no state (a captureless
// lambda's closure type, std::placeholders::_1) that runs no code at start
// is no use of static storage (STN-22), const or not: reading it reads
// nothing and assigning it changes nothing. Its member functions are
// checked where they are called.
#include <functional>
#include <vector>

auto scale = [](int x) { return 4 * x; };
static auto offset = [](int x) { return x + 7; };
auto sum_all = [](const std::vector<int>& v) {
  int s = 0;
  for (int x : v) s += x;
  return s;
};

struct Empty {
  // rules: STN-22
  // expect: stone
  int twice(int x) const { return 2 * x; }
};
Empty empty_helper;

// rules: STN-22
// expect: stone
int scaled(int v) { return scale(v); }

// rules: STN-22
// expect: stone
int offset_by(int v) { return offset(v); }

// rules: STN-22
// expect: stone: assuming
int summed(const std::vector<int>& v) { return sum_all(v); }

// rules: STN-22
// expect: stone
int reset_scale(int v) {
  scale = decltype(scale){};
  return scale(v);
}

// rules: STN-22
// expect: stone
int doubled(int v) { return empty_helper.twice(v); }

// rules: STN-22
// expect: stone
template <class P> int placeholder_index(P) {
  return std::is_placeholder_v<P>;
}

// rules: STN-22
// expect: stone
int first_placeholder() { return placeholder_index(std::placeholders::_1); }

// --- Rejected ---

int hits = 0;
auto counting = [](int x) {
  ++hits;
  return x;
};

// The body writes a mutable global.
// rules: STN-22
// expect: not-stone: in the lambda: uses variable 'hits' with static storage
int counted(int v) { return counting(v); }

// A static local in the body is state.
auto numbering = [](int x) {
  static int next = 0;
  return x + next++;
};

// rules: STN-22
// expect: not-stone: in the lambda: local variable 'next' has static storage
int numbered(int v) { return numbering(v); }

// An init-capture is a field.
auto stepping = [step = 3](int x) { return x + step; };

// rules: STN-22
// expect: not-stone: uses variable 'stepping' with static storage
int stepped(int v) { return stepping(v); }

// A functor with a field.
struct Counter {
  int n = 0;
  // rules: STN-22
  // expect: stone
  int operator()(int x) const { return x + n; }
};
Counter counter;

// rules: STN-22
// expect: not-stone: uses variable 'counter' with static storage
int through_counter(int v) { return counter(v); }

// A class with only a static data member holds state elsewhere.
struct Shared {
  static int level;
  // rules: STN-22
  // expect: not-stone: uses variable 'Shared::level' with static storage
  int get() const { return level; }
};
int Shared::level = 0;
Shared shared;

// rules: STN-22
// expect: not-stone: uses variable 'shared' with static storage
int shared_level() { return shared.get(); }

// An empty class whose constructor runs code at start.
int made_value();
struct Made {
  // rules: STN-22
  // expect: not-stone: calls 'made_value' with no definition
  Made() { made_value(); }
  // rules: STN-22
  // expect: stone
  int one() const { return 1; }
};
Made made;

// rules: STN-22
// expect: not-stone: uses variable 'made' with static storage
int made_one() { return made.one(); }

// An empty [[no_unique_address]] member is still a field: the class has a
// data member, also when it takes no space.
struct Token {};
struct Tagged {
  [[no_unique_address]] Token token;
  // rules: STN-22
  // expect: stone
  int number() const { return 5; }
};
Tagged tagged;

// rules: STN-22
// expect: not-stone: uses variable 'tagged' with static storage
int read_tagged() { return tagged.number(); }

// The field inherited from a base.
struct TaggedChild : Tagged {};
TaggedChild tagged_child;

// rules: STN-22
// expect: not-stone: uses variable 'tagged_child' with static storage
int read_tagged_child() { return tagged_child.number(); }

// A plain int stays rejected.
int plain = 0;

// rules: STN-22
// expect: not-stone: uses variable 'plain' with static storage
int read_plain() { return plain; }
