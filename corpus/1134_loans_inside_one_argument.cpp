// One argument that holds a loan of a container and a loan into its
// elements, given to a call that can change the container through it:
// the callee has two names for parts of one object, as two arguments would
// (STN-62, G3).
// std-trust: builtin
#include <span>
#include <vector>

struct Holder {
  std::vector<int>& items;
  int& item;
};

// rules: STN-62
// expect: stone: assuming
inline int append_then_write(Holder h) {
  h.items.push_back(1);
  h.item = 2;
  return 0;
}

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call to 'append_then_write' holds 'w' and 'w[*]'
int element_of_same(std::vector<int>& w) {
  auto& e = w[0];
  return append_then_write(Holder{w, e});
}

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call to 'append_then_write' holds 'w' and 'w[*]'
int through_local(std::vector<int>& w) {
  auto& e = w[0];
  Holder h{w, e};
  return append_then_write(h);
}

struct ByPointer {
  std::vector<int>* items;
  int& item;
};

// rules: STN-62
// expect: not-stone: loans: dereferences a pointer, which may be null
inline int append_by_pointer(ByPointer h) {
  h.items->push_back(1);
  h.item = 2;
  return 0;
}

struct WithView {
  std::vector<int>& items;
  std::span<int> view;
};

// rules: STN-62
// expect: stone: assuming
inline int append_then_read(WithView h) {
  h.items.push_back(1);
  return h.view.empty() ? 0 : h.view[0];
}

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call to 'append_then_read' holds 'w' and 'w[*]'
int view_of_same(std::vector<int>& w) { return append_then_read(WithView{w, std::span<int>(w)}); }

// --- Still Stone ---

// rules: STN-62
// expect: stone: assuming
int element_of_other(std::vector<int>& w, std::vector<int>& u) {
  auto& e = u[0];
  return append_then_write(Holder{w, e});
}

struct ReadOnly {
  const std::vector<int>& items;
  int& item;
};

// rules: STN-62
// expect: stone: assuming
inline int count_into(ReadOnly h) {
  h.item = static_cast<int>(h.items.size());
  return 0;
}

// The container is reached only through a const reference: nothing can
// change it during the call.
// rules: STN-62
// expect: stone: assuming
int const_container(std::vector<int>& w) {
  auto& e = w[0];
  return count_into(ReadOnly{w, e});
}

// rules: STN-62
// expect: stone: assuming
inline int read_both(Holder h) { return h.items.empty() ? 0 : h.item; }

// A callee that writes nothing through the loans.
// rules: STN-62
// expect: stone: assuming
int only_reads(std::vector<int>& w) {
  auto& e = w[0];
  return read_both(Holder{w, e});
}
