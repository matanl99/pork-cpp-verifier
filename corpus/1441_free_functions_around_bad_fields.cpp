// STN-267: a `const C&` parameter of a non-member function, where only bad
// fields (a union, a mutable field) keep C from being an object type, is
// allowed when the function does not touch a bad field, does not use the
// object as a whole and writes nothing through it. No assumption is
// reported (STN-179, STN-178).
#include <mutex>
#include <utility>

struct Packet {
  int len;
  union {
    int i;
    float f;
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

// A friend may name the private field; it is touched all the same.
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
