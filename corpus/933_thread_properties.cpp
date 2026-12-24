// STN-250: whether a type may change thread (be copied, moved or lent to
// write to another thread) and whether it may be shared (read by several
// threads at once). Both are derived from the type: a value type that
// borrows nothing has both. A reason names the property that is missing and
// why, also through a field of an enclosing type.
// std-trust: builtin
#include <functional>
#include <future>
#include <span>
#include <thread>

struct Inbox {
  int value;
};

// rules: STN-250
// expect: stone
int take(Inbox& q) {
  int x = q.value;
  q.value = 0;
  return x;
}

// rules: STN-250
// expect: stone
int peek(const Inbox& q) {
  return q.value;
}

// Inbox may change thread: lent to write to one thread.
// rules: STN-206, STN-250
// expect: stone: assuming type std::jthread
int exclusive() {
  Inbox q{9};
  int out = 0;
  {
    std::jthread t([&q, &out] { out = take(q); });
  }
  return out + q.value;
}

// Inbox may be shared: read by two tasks at once.
// rules: STN-192, STN-250
// expect: stone: assuming std::async, std::cref, std::future::get
int shared_read() {
  Inbox q{3};
  auto a = std::async(std::launch::async, peek, std::cref(q));
  auto b = std::async(std::launch::async, peek, std::cref(q));
  int x = a.get();
  return x + b.get();
}

// Lent to write to two threads at once: the loan model rejects it.
// rules: STN-206, STN-250
// expect: not-stone: uses 'q' while the task of 't' may write 'q' (STN-206)
int double_take() {
  Inbox q{9};
  int a = 0;
  {
    std::jthread t(take, std::ref(q));
    std::jthread u(take, std::ref(q));
  }
  return a + q.value;
}

// A port: its implementation may reach anything, or be bound to its thread.
struct Port {
  virtual ~Port() = default;
  virtual int next() = 0;
};

// rules: STN-250
// expect: stone: assuming dispatch Port::next
int pull(Port& p) {
  return p.next();
}

// rules: STN-206, STN-250
// expect: not-stone: which lends the task a Port, which may not change thread: it is not a value type (Port is polymorphic)
int lend_port(Port& p) {
  int r = 0;
  {
    std::jthread t(pull, std::ref(p));
  }
  return r;
}

// rules: STN-250
// expect: stone
int read_port(const Port& p) {
  (void)p;
  return 0;
}

// rules: STN-192, STN-250
// expect: not-stone: which lends the task a Port, which may not be shared: it is not a value type (Port is polymorphic)
int share_port(const Port& p) {
  auto a = std::async(std::launch::async, read_port, std::cref(p));
  return a.get();
}

// A type that holds a view borrows what the view reaches.
struct Window {
  std::span<const int> s;
};

// rules: STN-250
// expect: stone: assuming type std::span
int first(Window w) {
  return w.s.empty() ? 0 : w.s[0];
}

// rules: STN-190, STN-250
// expect: not-stone: calls std::async with the argument w of type Window, which may not change thread: it borrows, and the other thread would reach what it borrows
int copy_window(std::span<const int> s) {
  Window w{s};
  auto f = std::async(std::launch::async, first, w);
  return f.get();
}

// A field bound to a thread makes the enclosing type not a value type.
struct Worker {
  std::jthread t;
  int n;
};

// rules: STN-169, STN-250
// expect: not-stone: field 't' of Worker has type std::jthread
int count(const Worker& w) {
  return w.n;
}
