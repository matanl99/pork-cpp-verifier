// A temporary is a fresh object, but what it borrows is not: a call on a
// temporary that borrows (a reference, pointer or view field) and may write
// is a side effect inside an expression, as for a variable (STN-109).

#include <span>
#include <vector>

struct Appender {
  std::vector<int>& v;
  // rules: STN-109
  // expect: stone: assuming std::vector::push_back, type std::allocator, type std::vector
  int add(int x) {
    v.push_back(x);
    return x;
  }
};

struct Reader {
  const std::vector<int>& v;
  // rules: STN-109
  // expect: stone: assuming std::vector::size, type std::allocator, type std::vector
  int count() const { return static_cast<int>(v.size()); }
};

// The order is not fixed: v[0] may be read after add has grown v.
// rules: STN-109
// expect: not-stone: side effect inside expression: call to 'Appender::add' may write through a reference, pointer or view held by a temporary
int first_plus_added(std::vector<int>& v) {
  if (v.empty()) return 0;
  return v[0] + Appender{v}.add(1);
}

// The same with a variable.
// rules: STN-109
// expect: not-stone: side effect inside expression: call to 'Appender::add' modifies its arguments
int first_plus_added_named(std::vector<int>& v) {
  if (v.empty()) return 0;
  Appender a{v};
  return v[0] + a.add(1);
}

// As a statement the call is the only effect.
// rules: STN-109
// expect: stone: assuming std::vector::push_back, type std::allocator, type std::vector
void append(std::vector<int>& v) { Appender{v}.add(1); }

// The loan model still sees the write to v.
// rules: STN-109, STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int append_while_borrowed(std::vector<int>& v) {
  if (v.empty()) return 0;
  int& r = v[0];
  Appender{v}.add(1);
  return r;
}

// A const context reference only reads.
// rules: STN-109
// expect: stone: assuming std::vector::size, type std::allocator, type std::vector
int count_twice(const std::vector<int>& v) { return Reader{v}.count() + static_cast<int>(v.size()); }

// A pointer field: the same.
struct PointerAppender {
  std::vector<int>* v;
  // rules: STN-109
  // expect: stone: assuming std::vector::push_back, type std::allocator, type std::vector
  int add(int x) {
    if (v != nullptr) v->push_back(x);
    return x;
  }
};

// rules: STN-109
// expect: not-stone: side effect inside expression: call to 'PointerAppender::add' may write through a reference, pointer or view held by a temporary
int first_plus_added_through_pointer(std::vector<int>& v) {
  if (v.empty()) return 0;
  return v[0] + PointerAppender{&v}.add(1);
}

// A view field: the write is to an element, and the read of v[0] may come
// before or after it.
struct Setter {
  std::span<int> s;
  // rules: STN-109
  // expect: stone: assuming type std::span
  int set(int x) {
    if (!s.empty()) s[0] = x;
    return x;
  }
};

// rules: STN-109
// expect: not-stone: side effect inside expression: call to 'Setter::set' may write through a reference, pointer or view held by a temporary
int first_plus_set(std::vector<int>& v) {
  if (v.empty()) return 0;
  return v[0] + Setter{v}.set(5);
}
