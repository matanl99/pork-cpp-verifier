// std-trust: builtin
// STN-109: an argument passed by value that gives write access to what it
// borrows (a std::span<int>, a class with a reference or a span field) lets
// the callee write there. A write through it (`s[1] = 9`) is not a write
// to the callee's own copy, so it is hidden from the caller. Inside an
// expression, a call of a function that writes through such an argument
// is a side effect, as for a reference field (STN-109).
#include <span>
#include <vector>

// rules: STN-109
// expect: stone: assuming
int put(std::span<int> s) {
  s[1] = 9;
  return 0;
}
// rules: STN-109
// expect: stone: assuming
int peek(std::span<int> s) { return s[1]; }
// rules: STN-109
// expect: stone: assuming
int peek_const(std::span<const int> s) { return s[1]; }

struct Lens {
  std::vector<int>& data;
};
// rules: STN-109
// expect: stone: assuming
int put_lens(Lens l) {
  l.data[0] = 9;
  return 0;
}

struct Window {
  std::span<int> part;
};
// rules: STN-109
// expect: stone: assuming
int put_window(Window w) {
  w.part[0] = 9;
  return 0;
}

// --- Rejected ---

// rules: STN-109, STN-20
// expect: not-stone: side effect inside expression: call to 'put' may write through what a std::span argument passed by value borrows
int put_span_and_read(std::vector<int>& v) { return v[1] + put(std::span<int>(v)); }

// The implicit conversion to std::span<int>.
// rules: STN-109, STN-20
// expect: not-stone: side effect inside expression: call to 'put' may write through what a std::span argument passed by value borrows
int put_converted_and_read(std::vector<int>& v) { return v[1] + put(v); }

// rules: STN-109, STN-20
// expect: not-stone: side effect inside expression: call to 'put' may write through what a std::span argument passed by value borrows
int put_named_span_and_read(std::vector<int>& v) {
  std::span<int> s(v);
  return v[1] + put(s);
}

// rules: STN-109, STN-20
// expect: not-stone: side effect inside expression: call to 'put_lens' may write through what a Lens argument passed by value borrows
int put_lens_and_read(std::vector<int>& v) { return v[0] + put_lens(Lens{v}); }

// rules: STN-109, STN-20
// expect: not-stone: side effect inside expression: call to 'put_window' may write through what a Window argument passed by value borrows
int put_window_and_read(std::vector<int>& v) { return v[0] + put_window(Window{v}); }

// --- Still stone ---

// rules: STN-109, STN-112
// expect: stone: assuming
int peek_and_read(std::vector<int>& v) { return v[1] + peek(v); }

// rules: STN-109
// expect: stone: assuming
int peek_const_and_read(std::vector<int>& v) { return v[1] + peek_const(v); }

// The write as the whole statement.
// rules: STN-109
// expect: stone: assuming
void put_statement(std::vector<int>& v) { put(v); }

// rules: STN-109
// expect: stone: assuming
int put_returned(std::vector<int>& v) { return put(v); }

// The one call with an effect in the expression.
// rules: STN-109, STN-20
// expect: stone: assuming
int put_plus_one(std::vector<int>& v) { return put(v) + 1; }

// rules: STN-109, STN-20
// expect: stone: assuming
bool put_tested(std::vector<int>& v) {
  if (put(v) != 0) return false;
  return true;
}

// rules: STN-109
// expect: stone: assuming
int total(std::span<int> s) {
  int t = 0;
  for (int x : s) t += x;
  return t;
}

// Two calls that only read through their views.
// rules: STN-109
// expect: stone: assuming
int totals(std::vector<int>& a, std::vector<int>& b) { return total(a) + total(b); }
