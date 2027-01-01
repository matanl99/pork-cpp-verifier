// STN-267: a `const C&` parameter of a non-member function, where only bad
// fields (a union with a pointer member, STN-268, or a mutable field) keep C
// from being an object type, is
// allowed when the function does not touch a bad field, does not use the
// object as a whole (a member access, or passing it on to such a parameter
// of a non-member function, by name or as an infix operator, is not a whole
// use), writes nothing through it, and C has no thread or lock type. A
// failure names the first item that fails, in that order. No assumption is
// reported (STN-179, STN-178).
#include <memory>
#include <mutex>
#include <utility>

struct Packet {
  int len;
  union {
    int i;
    int* p;
  } payload;
  // rules: STN-179
  // expect: stone
  int size() const { return len; }
  // rules: STN-179
  // expect: not-stone: member of non-object type Packet
  int raw() const { return payload.i; }
  friend int peek(const Packet& p);
};

// rules: STN-267, STN-12
// expect: stone
int length(const Packet& p) {
  return p.len;
}

// rules: STN-267
// expect: stone
int length_by_method(const Packet& p) {
  return p.size();
}

// Passed on to a const Packet& parameter of a non-member function.
// rules: STN-267
// expect: stone
int length_passed_on(const Packet& p) {
  return length(p);
}

// rules: STN-267
// expect: stone
int length_plus(const Packet& p, int x) {
  return p.len + (x > 0 ? 1 : 0);
}

// rules: STN-267
// expect: not-stone: STN-267: reads field 'payload'
int payload_int(const Packet& p) {
  return p.payload.i;
}

// A friend reads the union field as any other function could; it is
// touched all the same.
// rules: STN-267
// expect: not-stone: STN-267: reads field 'payload'
int peek(const Packet& p) {
  return p.payload.i;
}

// rules: STN-267
// expect: not-stone: calls non-stone 'Packet::raw'
int through_raw(const Packet& p) {
  return p.raw();
}

// rules: STN-267
// expect: not-stone: STN-267: uses 'p' as a whole
int copies(const Packet& p) {
  Packet q = p;
  return q.len;
}

// rules: STN-267
// expect: not-stone: STN-267: uses 'p' as a whole
int captures(const Packet& p) {
  auto f = [&p] { return p.len; };
  return f();
}

// rules: STN-267
// expect: not-stone: STN-267: uses 'p' as a whole
int binds(const Packet& p) {
  const Packet& r = p;
  return r.len;
}

// rules: STN-267
// expect: not-stone: STN-267: uses 'p' as a whole
int std_call(const Packet& p) {
  const Packet& r = std::as_const(p);
  return r.len;
}

struct Reader {
  // A member function of another class takes the parameter as before.
  // rules: STN-267, STN-12
  // expect: not-stone: parameter 'p' has type const Packet &
  int length(const Packet& p) const { return p.len; }
  // rules: STN-267, STN-12
  // expect: not-stone: parameter 'p' has type const Packet &
  static int static_length(const Packet& p) { return p.len; }
};

// Passing it to a member function counts as using it as a whole.
// rules: STN-267
// expect: not-stone: STN-267: uses 'p' as a whole
int to_member(const Packet& p) {
  Reader r;
  return r.length(p);
}

// rules: STN-267, STN-12
// expect: not-stone: parameter 'p' has type Packet
int by_value(Packet p) {
  return p.len;
}

// rules: STN-267, STN-12
// expect: not-stone: parameter 'p' has type Packet &
int by_reference(Packet& p) {
  return p.len;
}

// rules: STN-267, STN-12
// expect: not-stone: parameter 'p' has type const Packet *
int by_pointer(const Packet* p) {
  return p->len;
}

struct Cache {
  int key;
  mutable int hits;
};

// rules: STN-267
// expect: stone
int key_of(const Cache& c) {
  return c.key;
}

// rules: STN-267
// expect: not-stone: STN-267: reads field 'hits'
int hits_of(const Cache& c) {
  return c.hits;
}

struct Locked {
  int n;
  mutable std::mutex m;
};

// rules: STN-267
// expect: not-stone: STN-267: Locked contains a thread or lock type
int locked_n(const Locked& l) {
  return l.n;
}

// Item 2 comes before item 4: taking the address of a class with a lock is
// reported as a use of the whole object.
// rules: STN-267
// expect: not-stone: STN-267: uses 'l' as a whole
int locked_whole(const Locked& l) {
  const Locked* q = std::addressof(l);
  return q == nullptr ? 0 : 1;
}

// A non-member operator is a non-member function: calling it by name or
// infix passes the object on.
struct Entry {
  int number;
  mutable int count;
};

// rules: STN-267
// expect: stone
bool operator==(const Entry& a, const Entry& b) {
  return a.number == b.number;
}

// rules: STN-267
// expect: stone
bool entry_named(const Entry& a, const Entry& b) {
  return operator==(a, b);
}

// rules: STN-267
// expect: stone
bool entry_infix(const Entry& a, const Entry& b) {
  return a == b;
}

// A member operator is a member function: its operands are not passed on
// to a non-member function.
struct Ranked {
  int rank;
  mutable int seen;
  // A member function of the same class, so STN-267 does not apply to `o`.
  // rules: STN-179
  // expect: not-stone: parameter 'o' has type const Ranked & (field 'seen' of Ranked is mutable)
  bool operator<(const Ranked& o) const { return rank < o.rank; }
};

// rules: STN-267
// expect: not-stone: STN-267: uses 'a' as a whole
bool ranked_less(const Ranked& a, const Ranked& b) {
  return a < b;
}
