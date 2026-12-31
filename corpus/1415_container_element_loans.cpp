// STN-62 (G3 inside one argument): a std container given by value holds
// its elements, so an element that holds a container and a position in it
// is checked as the same struct alone is. A plain copy of such a container
// is no such call; the insert iterators keep their container in step.
// std-trust: builtin
#include <algorithm>
#include <functional>
#include <iterator>
#include <list>
#include <utility>
#include <vector>

struct Edit {
  std::vector<int>* target;
  int* slot;
};

// rules: STN-62
// expect: stone: assuming std::vector
inline int apply_edit(Edit& e) {
  if (e.target && e.slot) {
    e.target->push_back(4);
    *e.slot = 3;
  }
  return 0;
}

// rules: STN-62
// expect: stone: assuming std::vector
inline int apply_first(std::vector<Edit> edits) { return edits.empty() ? 0 : apply_edit(edits[0]); }

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call to 'apply_first' holds 'v' and 'v[*]'
int same_vector(std::vector<int>& v) {
    if (v.empty()) return 0;
    std::vector<Edit> edits(1);
    edits[0].target = &v;
    edits[0].slot = &v[0];
    return apply_first(edits);
}

// rules: STN-62
// expect: stone: assuming std::list::empty, std::list::front, std::vector::push_back, type std::allocator, type std::list, type std::vector
inline int apply_front(std::list<Edit> edits) { return edits.empty() ? 0 : apply_edit(edits.front()); }

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call to 'apply_front' holds 'v' and 'v[*]'
int same_list(std::vector<int>& v) {
    if (v.empty()) return 0;
    std::list<Edit> edits(1);
    edits.front().target = &v;
    edits.front().slot = &v[0];
    return apply_front(edits);
}

// rules: STN-62
// expect: stone: assuming std::vector::empty, std::vector::operator[], std::vector::push_back, type std::allocator, type std::pair, type std::vector
inline int apply_second(std::vector<std::pair<int, Edit>> edits) {
    return edits.empty() ? 0 : apply_edit(edits[0].second);
}

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call to 'apply_second' holds 'v' and 'v[*]'
int same_pair(std::vector<int>& v) {
    if (v.empty()) return 0;
    std::vector<std::pair<int, Edit>> edits(1);
    edits[0].second.target = &v;
    edits[0].second.slot = &v[0];
    return apply_second(edits);
}

// A std::reference_wrapper holds a pointer to the container.
struct Wrapped {
    std::reference_wrapper<std::vector<int>> target;
    int* slot;
};

// rules: STN-62
// expect: stone: assuming std::vector::push_back, type std::allocator, type std::reference_wrapper, type std::vector
inline int apply_wrapped(Wrapped w) {
    w.target.get().push_back(4);
    if (w.slot) *w.slot = 3;
    return 0;
}

// rules: STN-62
// expect: stone: assuming std::vector::empty, std::vector::operator[], std::vector::push_back, type std::allocator, type std::reference_wrapper, type std::vector
inline int apply_wrapped_first(std::vector<Wrapped> ws) { return ws.empty() ? 0 : apply_wrapped(ws[0]); }

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call to 'apply_wrapped_first' holds 'v' and 'v[*]'
int same_wrapped(std::vector<int>& v) {
    if (v.empty()) return 0;
    int* slot = &v[0];
    Wrapped w{std::ref(v), slot};
    std::vector<Wrapped> ws;
    ws.push_back(w);
    return apply_wrapped_first(ws);
}

// Copying the container writes through nothing it holds.
// rules: STN-62
// expect: stone: assuming std::allocator::allocator, std::vector::empty, std::vector::operator[], std::vector::size, std::vector::vector, type std::allocator, type std::vector
int copy_only(std::vector<int>& v) {
    if (v.empty()) return 0;
    std::vector<Edit> edits(1);
    edits[0].target = &v;
    edits[0].slot = &v[0];
    std::vector<Edit> copy = edits;
    return copy.size() == 1 ? 1 : 0;
}

struct Count {
    int n;
};

// rules: STN-62
// expect: stone: assuming type std::allocator, type std::vector
inline int odd_counts(std::vector<Count> counts) {
    int s = 0;
    for (const Count& c : counts) s += c.n & 1;
    return s;
}

// rules: STN-62
// expect: stone: assuming std::allocator::allocator, std::vector::vector, type std::allocator, type std::vector
int counted() {
    std::vector<Count> counts(3);
    return odd_counts(counts);
}

// rules: STN-62
// expect: stone: assuming std::back_inserter, std::copy, std::vector::begin, std::vector::end, type std::allocator, type std::back_insert_iterator, type std::vector
int append_all(std::vector<int>& out, const std::vector<int>& in) {
    std::copy(in.begin(), in.end(), std::back_inserter(out));
    return 0;
}
