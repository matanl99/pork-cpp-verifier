// STN-62: a function that calls itself has its loan summary as a fixpoint.
// Its own calls first assume no effects, then what the body gave, until the
// two are the same; so a recursive call in a loop sees what the recursion
// really does (a recursive-descent parser over a std::string_view field),
// and an emptiness or a loan that the recursion makes is still found.
// std-trust: builtin
#include <cstddef>
#include <memory>
#include <string_view>
#include <vector>

struct Tree {
  std::vector<Tree> kids;
};

struct Reader {
  std::string_view text;
  std::size_t pos = 0;

  // rules: STN-62
  // expect: stone: assuming
  bool take(char c) {
    if (pos >= text.size() || text[pos] != c) return false;
    ++pos;
    return true;
  }

  // The recursive call in a loop: the view field is never emptied.
  // rules: STN-62
  // expect: stone: assuming
  Tree tree(unsigned depth) {
    Tree t;
    if (depth < 16 && take('[')) {
      do {
        Tree child = tree(depth + 1);
        t.kids.push_back(std::move(child));
        if (!take(',')) break;
      } while (true);
      static_cast<void>(take(']'));
    }
    return t;
  }
};

// rules: STN-62
// expect: stone: assuming
std::size_t parse_count(std::string_view s) {
  Reader r{s};
  Tree t = r.tree(0);
  return t.kids.size();
}

struct Holder {
  std::unique_ptr<int> p;

  // The deepest call empties p, and the loop reads it after a call.
  // rules: STN-62, STN-89
  // expect: not-stone: which may be empty
  int drain(int d) {
    if (d <= 0) {
      auto q = std::move(p);
      return 0;
    }
    int s = 0;
    for (int i = 0; i < 2; ++i) {
      int r = drain(d - 1);
      s += r + *p;
    }
    return s;
  }

  // Checked after the call: the requirement on entry goes.
  // rules: STN-62, STN-89
  // expect: stone: assuming
  int checked(int d) {
    if (d <= 0) {
      // expect-warning: the initialisation of 'q' has no effect
      auto q = std::move(p);
      return 0;
    }
    int r = checked(d - 1);
    return r + (p ? *p : 0);
  }
};

// A reference returned through the recursion borrows both arguments.
// rules: STN-62, STN-10
// expect: stone
const int& pick(const int& a, const int& b, int d) {
  if (d <= 0) return a;
  return pick(b, a, d - 1);
}

// The second argument comes back through the recursion: a local there is found.
// rules: STN-62, STN-10
// expect: not-stone: loans: returns a loan of 'b', which does not outlive the function
const int& pick_local(const int& a) {
  int b = 0;
  return pick(a, b, 3);
}
