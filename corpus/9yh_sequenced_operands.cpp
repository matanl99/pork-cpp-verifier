// STN-21: &&, ||, ?: and the comma operator sequence their operands, so at
// the outermost node of a number or bool each operand may hold one call
// with a side effect. Operands of + are not sequenced.
// std-trust: builtin

#include <vector>

class Stack {
  std::vector<int> d_;

 public:
  // rules: STN-21
  // expect: stone: assuming
  void push(int x) { d_.push_back(x); }
  // rules: STN-21
  // expect: stone: assuming
  int pop() {
    const int t = d_.back();
    d_.pop_back();
    return t;
  }
  // rules: STN-21
  // expect: stone: assuming
  bool empty() const { return d_.empty(); }
};

// rules: STN-21
// expect: stone: assuming
int pop_or_zero(Stack& s) { return s.empty() ? 0 : s.pop(); }

// rules: STN-21
// expect: stone: assuming
bool pop_positive(Stack& s) { return !s.empty() && s.pop() > 0; }

// rules: STN-21
// expect: stone: assuming
bool both_positive(Stack& a, Stack& b) { return a.pop() > 0 && b.pop() > 0; }

// rules: STN-21
// expect: stone: assuming
int shrink(std::vector<int>& v) { return v.empty() ? -1 : (v.pop_back(), static_cast<int>(v.size())); }

// rules: STN-21
// expect: stone: assuming
int drain(std::vector<int>& v) {
  int n = 0;
  while (!v.empty() && (v.pop_back(), true)) ++n;
  return n;
}

// The operands of + are not sequenced.
// rules: STN-21
// expect: not-stone: next to a call with a side effect only locals and value parameters may be used
int unsequenced(Stack& s) { return s.pop() + (s.empty() ? 0 : 1); }

// The comma gives the element (an lvalue): no number, one place.
// rules: STN-21
// expect: not-stone: side effect inside expression
int grow_then_read(std::vector<int>& v) {
  auto it = v.begin();
  return (v.push_back(1), *it);
}

// Sequenced, but the loan of v[*] is used after v changes.
// rules: STN-21, STN-62
// expect: not-stone: loans: changes 'v' while 'it' borrows
bool grow_then_compare(std::vector<int>& v) {
  auto it = v.begin();
  return v.empty() || (v.push_back(2), it != v.end());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"pop_or_zero", [] {
       Stack s;
       if (pop_or_zero(s) != 0) return 1;
       s.push(4);
       return pop_or_zero(s) == 4 && s.empty() ? 0 : 1;
     }},
    {"pop_positive", [] {
       Stack s;
       s.push(-1);
       return !pop_positive(s) && s.empty() && !pop_positive(s) ? 0 : 1;
     }},
    {"both_positive", [] {
       Stack a, b;
       a.push(1);
       b.push(2);
       return both_positive(a, b) ? 0 : 1;
     }},
    {"shrink", [] {
       std::vector<int> v{1, 2};
       return shrink(v) == 1 && shrink(v) == 0 && shrink(v) == -1 ? 0 : 1;
     }},
    {"drain", [] {
       std::vector<int> v{1, 2, 3};
       return drain(v) == 3 && v.empty() ? 0 : 1;
     }},
    {"grow_then_read", [] {
       std::vector<int> v{1};
       v.shrink_to_fit();
       return grow_then_read(v) == 1 ? 0 : 1;
     }},
    {"grow_then_compare", [] {
       std::vector<int> v{1};
       v.shrink_to_fit();
       return grow_then_compare(v) ? 0 : 1;
     }})
#endif
