// std-trust: builtin
//
// STN-158: a class with member functions and a reference field to a value
// type is a value type that bears loans. A local object or a temporary of
// it holds the loan its constructor took, and a call on it changes,
// returns and requires what that object holds. Inside the member functions
// the field is a context reference (STN-53, STN-161).

#include <cstddef>
#include <utility>
#include <vector>

class Recorder {
 public:
  // rules: STN-158, STN-93
  // expect: stone: assuming
  explicit Recorder(std::vector<int>& out) : out_(out) {}
  // rules: STN-53
  // expect: stone: assuming
  void add(int x) { out_.push_back(x); }
  // The other vector is distinct from the field's target: a caller may not
  // pass the same vector together with the recorder (STN-53, STN-161).
  // rules: STN-53, STN-161
  // expect: stone: assuming
  void append(const std::vector<int>& other) {
    for (int x : other) out_.push_back(x);
  }
  // rules: STN-53, STN-62
  // expect: stone: assuming
  const int& first() const { return out_[0]; }
  // rules: STN-53
  // expect: stone: assuming
  std::size_t size() const { return out_.size(); }
  // rules: STN-53
  // expect: not-stone: argument 'out_' may refer to the same object as reference field 'Recorder::out_' of '*this'
  void twice() { append(out_); }

 private:
  std::vector<int>& out_;
};

class Reader {
 public:
  // rules: STN-158, STN-93
  // expect: stone: assuming
  explicit Reader(const std::vector<int>& in) : in_(in) {}
  // rules: STN-53
  // expect: stone: assuming
  int at(std::size_t i) const { return i < in_.size() ? in_[i] : 0; }

 private:
  const std::vector<int>& in_;
};

class Session {
 public:
  // rules: STN-158, STN-93
  // expect: stone: assuming
  explicit Session(std::vector<int>& log) : rec_(log), count_(0) {}
  // rules: STN-53
  // expect: stone: assuming
  void step() {
    rec_.add(count_);
    count_ = count_ < 100 ? count_ + 1 : count_;
  }

 private:
  Recorder rec_;
  int count_;
};

// --- Accepted ---------------------------------------------------------------

// rules: STN-158, STN-93
// expect: stone: assuming
std::size_t record_two(std::vector<int>& v) {
  Recorder r(v);
  r.add(1);
  r.add(2);
  return r.size();
}

// A copy holds the same loan: both write the same vector.
// rules: STN-158
// expect: stone: assuming
std::size_t copy_writes_same(std::vector<int>& v) {
  Recorder r(v);
  Recorder s = r;
  r.add(1);
  s.add(2);
  return v.size();
}

// rules: STN-158, STN-93
// expect: stone: assuming
Recorder make_recorder(std::vector<int>& v) { return Recorder(v); }

// rules: STN-158, STN-93
// expect: stone: assuming
std::size_t from_factory(std::vector<int>& v) {
  Recorder r = make_recorder(v);
  r.add(3);
  return r.size();
}

// A loan taken after the call is still valid.
// rules: STN-158, STN-62
// expect: stone: assuming
int read_after_add(std::vector<int>& v) {
  Recorder r(v);
  r.add(4);
  const int& x = v[0];
  return x;
}

// The reader refers to the vector object, which lives: moving its contents
// away leaves a valid, empty vector.
// rules: STN-158
// expect: stone: assuming
int reader_after_move() {
  std::vector<int> w{1, 2};
  Reader rd(w);
  std::vector<int> taken = std::move(w);
  return rd.at(0) + static_cast<int>(taken.size());
}

// An object that holds a recorder holds its loan.
// rules: STN-158, STN-93
// expect: stone: assuming
std::size_t nested_holder(std::vector<int>& v) {
  Session s(v);
  s.step();
  s.step();
  return v.size();
}

// Too careful: the aliasing rule at the call (STN-53) compares types, so a
// vector argument is kept apart from a recorder even when the recorder holds
// a local copy that cannot be v.
// rules: STN-158, STN-53
// expect: not-stone: argument 'v' may refer to the same object as reference field 'Recorder::out_' of 'r'
std::size_t append_copy(std::vector<int>& v) {
  std::vector<int> extra = v;
  Recorder r(extra);
  r.append(v);
  return extra.size();
}

// --- Rejected ---------------------------------------------------------------

// add may reallocate the vector the recorder holds.
// rules: STN-158, STN-62
// expect: not-stone: loans: changes 'v' while 'x' borrows 'v[*]' and is used later
int element_then_add(std::vector<int>& v) {
  Recorder r(v);
  const int& x = v[0];
  r.add(5);
  return x;
}

// first borrows the vector the recorder holds.
// rules: STN-158, STN-62
// expect: not-stone: loans: changes 'v' while 'x' borrows 'v[*]' and is used later
int first_then_push(std::vector<int>& v) {
  Recorder r(v);
  const int& x = r.first();
  v.push_back(6);
  return x;
}

// rules: STN-158, STN-62
// expect: not-stone: loans: changes 'v' while 'x' borrows 'v[*]' and is used later
int first_then_add(std::vector<int>& v) {
  Recorder r(v);
  const int& x = r.first();
  r.add(7);
  return x;
}

// rules: STN-158, STN-62
// expect: not-stone: loans: returns a loan of 'w', which does not outlive the function
Recorder holder_of_local() {
  std::vector<int> w{1};
  return Recorder(w);
}

// rules: STN-158, STN-62
// expect: not-stone: loans: 'rd' borrows a temporary that is destroyed at the end of the full-expression
int holder_of_temporary() {
  Reader rd(std::vector<int>{1, 2});
  return rd.at(0);
}

// rules: STN-158, STN-62
// expect: not-stone: loans: 'readers' borrows 'w', which goes out of scope
int holder_outlives_target() {
  std::vector<Reader> readers;
  {
    std::vector<int> w{1};
    readers.push_back(Reader(w));
  }
  return readers[0].at(0);
}

// rules: STN-158, STN-53
// expect: not-stone: argument 'v' may refer to the same object as reference field 'Recorder::out_' of 'r'
void append_same(std::vector<int>& v) {
  Recorder r(v);
  r.append(v);
}

// Two reference fields that may refer to one vector: the member functions
// could not tell (STN-53).
class Mover {
 public:
  // rules: STN-53
  // expect: not-stone: Mover has reference fields 'from_' and 'to_' that may refer to the same object
  Mover(std::vector<int>& from, std::vector<int>& to) : from_(from), to_(to) {}

 private:
  std::vector<int>& from_;
  std::vector<int>& to_;
};

// rules: STN-53
// expect: not-stone: Mover has reference fields 'from_' and 'to_' that may refer to the same object
void two_targets(std::vector<int>& a, std::vector<int>& b) { Mover m(a, b); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"Recorder::Recorder", [] { std::vector<int> v; Recorder r(v); r.add(1); return v.size() == 1 ? 0 : 1; }},
    {"Recorder::add", [] { std::vector<int> v; Recorder r(v); r.add(2); return v[0] == 2 ? 0 : 1; }},
    {"Recorder::append", [] { std::vector<int> v, o{1, 2}; Recorder r(v); r.append(o); return v.size() == 2 ? 0 : 1; }},
    {"Recorder::first", [] { std::vector<int> v{3}; Recorder r(v); return r.first() == 3 ? 0 : 1; }},
    {"Recorder::size", [] { std::vector<int> v{3}; Recorder r(v); return r.size() == 1 ? 0 : 1; }},
    {"Reader::Reader", [] { std::vector<int> v{4}; Reader rd(v); return rd.at(0) == 4 ? 0 : 1; }},
    {"Reader::at", [] { std::vector<int> v{4}; Reader rd(v); return rd.at(1) == 0 ? 0 : 1; }},
    {"Session::Session", [] { std::vector<int> v; Session s(v); s.step(); return v.size() == 1 ? 0 : 1; }},
    {"Session::step", [] { std::vector<int> v; Session s(v); s.step(); s.step(); return v[1] == 1 ? 0 : 1; }},
    {"record_two", [] { std::vector<int> v; return record_two(v) == 2 ? 0 : 1; }},
    {"copy_writes_same", [] { std::vector<int> v; return copy_writes_same(v) == 2 ? 0 : 1; }},
    {"make_recorder", [] { std::vector<int> v; Recorder r = make_recorder(v); r.add(1); return v.size() == 1 ? 0 : 1; }},
    {"from_factory", [] { std::vector<int> v; return from_factory(v) == 1 ? 0 : 1; }},
    {"read_after_add", [] { std::vector<int> v; return read_after_add(v) == 4 ? 0 : 1; }},
    {"reader_after_move", [] { return reader_after_move() == 2 ? 0 : 1; }},
    {"nested_holder", [] { std::vector<int> v; return nested_holder(v) == 2 ? 0 : 1; }},
    {"append_copy", [] { std::vector<int> v{1, 2}; return append_copy(v) == 4 ? 0 : 1; }},
    // The rejected ones: each run frees or reallocates what it still reads.
    {"element_then_add", [] { std::vector<int> v{1}; return element_then_add(v) == 1 ? 0 : 1; }},
    {"first_then_push", [] { std::vector<int> v{1}; return first_then_push(v) == 1 ? 0 : 1; }},
    {"first_then_add", [] { std::vector<int> v{1}; return first_then_add(v) == 1 ? 0 : 1; }},
    {"holder_of_temporary", [] { return holder_of_temporary() == 1 ? 0 : 1; }},
    {"holder_outlives_target", [] { return holder_outlives_target() == 1 ? 0 : 1; }})
#endif

// An unrelated reference field does not turn a pointer into a vector reader.
struct VectorParent { std::vector<int> data; int n; };

struct VectorPointer {
  const std::vector<int>* ptr;
  const int& other;
  // rules: STN-158
  // expect: stone: assuming
  VectorPointer(const std::vector<int>* p, const int& i) : ptr(p), other(i) {}
};

struct ParentPointer {
  const VectorParent* ptr;
  const int& other;
  // rules: STN-158
  // expect: stone: assuming
  ParentPointer(const VectorParent* p, const int& i) : ptr(p), other(i) {}
};

// rules: STN-57, STN-158
// expect: not-stone: borrows
int vector_pointer_after_move(std::vector<int> v, int n) {
  VectorPointer x(&v, n);
  auto taken = std::move(v);
  if (x.ptr) return x.ptr->size();
  return 0;
}

// rules: STN-57, STN-96, STN-158
// expect: not-stone: borrows
int parent_pointer_after_move(VectorParent v, int n) {
  ParentPointer x(&v, n);
  auto taken = std::move(v.data);
  if (x.ptr) return x.ptr->data.size();
  return 0;
}
