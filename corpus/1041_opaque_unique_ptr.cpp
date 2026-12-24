// STN-89: a std::unique_ptr with a deleter of the program owns the opaque
// handle of a C library (a struct without a definition) with no marking:
// the type is accepted, nothing is read through it, and the deleter is
// checked where it runs.

// std-trust: builtin

#include <pork/annotations.hpp>

#include <memory>
#include <utility>

extern "C" {
typedef struct lib_conn lib_conn;
lib_conn* conn_open(void);
int conn_send(lib_conn* c, int value);
void conn_close(lib_conn* c);
}

struct Closer {
  PORK_TRUSTED void operator()(lib_conn* c) const;
};
using Conn = std::unique_ptr<lib_conn, Closer>;
PORK_TRUSTED Conn connect();
PORK_TRUSTED int send_value(Conn& c, int value);

// rules: STN-89
// expect: stone: assuming
int use_conn(Conn& c) { return send_value(c, 7); }

// rules: STN-89
// expect: stone: assuming Closer::operator()
int session() {
  Conn c = connect();
  return c ? send_value(c, 1) : 0;
}

// rules: STN-89
// expect: stone: assuming
int handed_over(Conn& a) {
  Conn b = std::move(a);
  return b ? send_value(b, 2) : 0;
}

// The handle stays inside: a pointer to the incomplete struct is rejected.
// rules: STN-89
// expect: not-stone: expression of type pointer
int raw_handle(Conn& c) { return conn_send(c.get(), 3); }

// rules: STN-89
// expect: not-stone: loans: passes 'c', which may be empty
int never_opened() {
  Conn c;
  return send_value(c, 4);
}

struct Plain {
  // rules: STN-89
  // expect: not-stone: lib_conn is incomplete
  void operator()(lib_conn* c) const { conn_close(c); }
};

// A deleter that is not Stone (its parameter points to the incomplete
// struct) rejects the function that destroys the handle.
// rules: STN-89
// expect: not-stone: calls non-stone 'Plain::operator()'
void dropped() { std::unique_ptr<lib_conn, Plain> c; }
