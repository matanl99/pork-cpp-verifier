// STN-88: std::shared_ptr<T> and std::weak_ptr<T> are shared owners when T
// is a value type. Every copy reaches the same object: a write through one
// owner is a write in the object of every owner of a T (STN-236), and
// through a const std::shared_ptr only reads (STN-70). Emptiness is followed
// as for std::unique_ptr
// (STN-89): std::make_shared gives a full owner, a default owner, a
// moved-from owner and the result of lock() may be empty.
// std-trust: builtin

#include <memory>
#include <utility>
#include <vector>

struct Tally {
  int count = 0;
  std::vector<int> marks;
  // rules: STN-88
  // expect: stone: assuming
  int first() const { return marks.empty() ? 0 : marks.front(); }
  // rules: STN-88
  // expect: stone: assuming
  void bump() { ++count; }
};

struct Holder {
  std::shared_ptr<Tally> tally;
};

// --- Stone ------------------------------------------------------------------

// Two copies read the same object at once.
// rules: STN-88
// expect: stone: assuming
int read_through_two_copies() {
  auto p = std::make_shared<Tally>();
  std::shared_ptr<Tally> q = p;
  const int& a = p->count;
  const int& b = q->count;
  return a + b + static_cast<int>(q.use_count());
}

// The aliasing case that STN-88 used to reject, now with reads on both sides.
// rules: STN-88
// expect: stone: assuming
int both_read(const Holder& a, const Holder& b) {
  if (!a.tally || !b.tally) return 0;
  const std::vector<int>& seen = b.tally->marks;
  return a.tally->first() + static_cast<int>(seen.size());
}

// A const member function through the owner reads.
// rules: STN-88
// expect: stone: assuming
int call_const_member(const std::shared_ptr<const Tally>& t) { return t ? t->first() : -1; }

// A vector of shared owners, read element by element.
// rules: STN-88, STN-35
// expect: stone: assuming
int sum_counts(const std::vector<std::shared_ptr<Tally>>& all) {
  int sum = 0;
  for (const std::shared_ptr<Tally>& t : all)
    if (t) sum += t->count;
  return sum;
}

// lock() after a check of its result.
// rules: STN-88, STN-89
// expect: stone: assuming
int count_if_alive(const std::weak_ptr<Tally>& w) {
  if (std::shared_ptr<Tally> t = w.lock()) return t->count;
  return -1;
}

// A weak owner made from a shared one, and asked whether it has expired.
// rules: STN-88
// expect: stone: assuming
bool gone_after_reset() {
  auto p = std::make_shared<Tally>();
  std::weak_ptr<Tally> w = p;
  p.reset();
  return w.expired();
}

// Copy the object out, change the copy, share the new one.
// rules: STN-88
// expect: stone: assuming
std::shared_ptr<const Tally> bumped(const std::shared_ptr<const Tally>& old) {
  Tally next = old ? *old : Tally{};
  next.bump();
  return std::make_shared<const Tally>(std::move(next));
}

// Another owner may go away while a reference into the object lives: the
// owner it was read through still holds the object.
// rules: STN-88, STN-62
// expect: stone: assuming
int other_owner_dropped() {
  auto p = std::make_shared<Tally>();
  auto q = p;
  const int& c = p->count;
  q.reset();
  return c;
}

// A std::unique_ptr handed over to shared ownership keeps its type.
// rules: STN-88, STN-69
// expect: stone: assuming
std::shared_ptr<Tally> share(std::unique_ptr<Tally> u) { return std::shared_ptr<Tally>(std::move(u)); }

// Adding const to the shared type.
// rules: STN-88
// expect: stone: assuming
std::shared_ptr<const Tally> as_const(const std::shared_ptr<Tally>& p) { return p; }

// --- Not Stone --------------------------------------------------------------

// Through a const std::shared_ptr only reads (STN-70, as for std::unique_ptr).
// rules: STN-88, STN-70
// expect: not-stone: writable access through a const std::shared_ptr<Tally>
void write_field(const std::shared_ptr<Tally>& p) { p->count = 1; }

// A write with no loan into the object alive (STN-236).
// rules: STN-88, STN-236
// expect: stone: assuming
void write_through_local() {
  auto p = std::make_shared<Tally>();
  p->marks.push_back(1);
}

// rules: STN-88, STN-70
// expect: not-stone: writable access through a const std::shared_ptr<Tally>
void call_non_const(const std::shared_ptr<Tally>& p) { p->bump(); }

// rules: STN-88
// expect: stone: assuming
void add_mark(Tally& t) { t.marks.push_back(2); }

// rules: STN-88, STN-70
// expect: not-stone: writable access through a const std::shared_ptr<Tally>
void hand_out_reference(const std::shared_ptr<Tally>& p) { add_mark(*p); }

// rules: STN-88, STN-70
// expect: not-stone: writable access through a const std::shared_ptr<Tally>
void write_through_get(const std::shared_ptr<Tally>& p) { p.get()->count = 2; }

// Moving the object out is a write too (rejected before STN-88 looks).
// rules: STN-88
// expect: not-stone: std::move of something other than a local variable
Tally take_out(const std::shared_ptr<Tally>& p) { return std::move(*p); }

// The old aliasing case: a write while another owner's reference lives.
// rules: STN-88, STN-236
// expect: not-stone: loans: changes 'a.tally[*].marks' while 'r' borrows 'b.tally[*].marks[*]'
int keep(Holder& a, Holder& b) {
  const int& r = b.tally->marks[0];
  a.tally->marks.push_back(1);
  return r;
}

// The owner the reference was read through is reset while it lives.
// rules: STN-88, STN-62
// expect: not-stone: loans: changes 'p' while 'c' borrows
int own_owner_reset() {
  auto p = std::make_shared<Tally>();
  const int& c = p->count;
  p.reset();
  return c;
}

// rules: STN-88, STN-89
// expect: not-stone: empty
int default_owner() {
  std::shared_ptr<Tally> p;
  return p->count;
}

// rules: STN-88, STN-89
// expect: not-stone: 'p' is used after std::move(p)
int after_move() {
  auto p = std::make_shared<Tally>();
  auto q = std::move(p);
  return p->count + q->count;
}

// rules: STN-88, STN-89
// expect: not-stone: empty
int lock_unchecked(const std::weak_ptr<Tally>& w) { return w.lock()->count; }

// rules: STN-88, STN-69
// expect: not-stone: takes ownership of a raw pointer
std::shared_ptr<Tally> from_new() { return std::shared_ptr<Tally>(new Tally); }

// The aliasing constructor points into another object.
// rules: STN-88, STN-69
// expect: not-stone: takes ownership of a raw pointer
std::shared_ptr<int> alias_field(const std::shared_ptr<Tally>& p) { return std::shared_ptr<int>(p, &p->count); }

// rules: STN-88
// expect: not-stone: std::const_pointer_cast
std::shared_ptr<Tally> drop_const(const std::shared_ptr<const Tally>& p) { return std::const_pointer_cast<Tally>(p); }

struct Shape {
  virtual ~Shape() = default;
  int value = 0;
};

// The shared type must be a value type.
// rules: STN-88
// expect: not-stone: shares ownership
int not_a_value(const std::shared_ptr<Shape>& p) { return p ? p->value : 0; }

// rules: STN-88
// expect: not-stone: shares ownership of an array
int shared_array(const std::shared_ptr<int[]>& p) { return p ? p[0] : 0; }

struct Self : std::enable_shared_from_this<Self> {
  int value = 0;
};

// rules: STN-88
// expect: not-stone: shares ownership
int from_this(const Self& s) { return s.value; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"read_through_two_copies", [] { return read_through_two_copies() == 2 ? 0 : 1; }},
               {"both_read", [] {
                  Holder a{std::make_shared<Tally>()};
                  Holder b = a;
                  return both_read(a, b) == 0 ? 0 : 1;
                }},
               {"count_if_alive", [] {
                  auto p = std::make_shared<Tally>();
                  std::weak_ptr<Tally> w = p;
                  return count_if_alive(w) == 0 ? 0 : 1;
                }},
               {"gone_after_reset", [] { return gone_after_reset() ? 0 : 1; }},
               {"bumped", [] { return bumped(nullptr)->count == 1 ? 0 : 1; }},
               {"other_owner_dropped", [] { return other_owner_dropped() == 0 ? 0 : 1; }})
#endif
