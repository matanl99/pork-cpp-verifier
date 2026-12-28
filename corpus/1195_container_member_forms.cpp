// std-trust: builtin
#include <cassert>
#include <queue>
#include <stack>
#include <string>
#include <string_view>
#include <vector>

// std::vector::emplace_back returns a reference to the new last element
// ([vector.modifiers]): a reference into the vector, not into the
// arguments, so a local reference bound to it refers to one object
// (STN-36). The insertion may reallocate, so other loans into the vector
// end, and what the arguments lend is stored in it (STN-62).
// std::stack::top() returns a reference into the adaptor and changes
// nothing ([stack.defn]), so it may stand inside an assert (STN-21).

// rules: STN-36
// expect: stone: assuming
bool emplace_back_result() {
  std::vector<int> c{1, 2, 3};
  auto& r = c.emplace_back(4);
  return r == 4;
}

// The argument may change afterwards: r refers into c.
// rules: STN-36
// expect: stone: assuming
int emplace_back_argument_changes() {
  std::vector<int> c{1, 2, 3};
  int x = 4;
  int& r = c.emplace_back(x);
  x = 7;
  return r;
}

// A later insertion may move the elements: r may dangle.
// rules: STN-62
// expect: not-stone: loans: changes 'c' while 'r' borrows 'c[*]'
int emplace_back_then_push() {
  std::vector<int> c{1, 2, 3};
  auto& r = c.emplace_back(4);
  c.push_back(5);
  return r;
}

// What the argument lends is still stored in the vector.
// rules: STN-62
// expect: not-stone: loans: 'c' borrows 's[*]', which goes out of scope
std::size_t emplace_back_view_dangles() {
  std::vector<std::string_view> c;
  {
    std::string s = "abc";
    c.emplace_back(s);
  }
  return c[0].size();
}

// rules: STN-21
// expect: stone: assuming
bool stack_top_in_assert() {
  std::stack<int> c;
  c.push(2);
  assert(c.top() == 2);
  return true;
}

// rules: STN-62
// expect: not-stone: loans: changes 'c' while 'r' borrows 'c[*]'
int stack_top_then_pop() {
  std::stack<int> c;
  c.push(2);
  int& r = c.top();
  c.pop();
  return r;
}

// rules: STN-21
// expect: stone: assuming
bool queue_ends_in_assert() {
  std::queue<int> c;
  c.push(2);
  assert(c.front() == 2 && c.back() == 2);
  return true;
}
