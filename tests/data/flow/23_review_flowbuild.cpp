// Granskning av FlowBuild och Flow (2026-12-04): saknade beroenden F1–F7.
#include <map>

struct I {
  virtual void fire() const = 0;
  virtual ~I() = default;
};

// F1: ett fält skrivet före ett portanrop kan skrivas om av porten.
struct Holder {
  int x;
  // flow: return <- a, port, this
  // flow: this <- a, port, this (maybe written)
  // flow: this.x <- a, port, this (always written)
  int port_then_read(const I& port, int a) {
    x = a;
    port.fire();
    return x;
  }
};

// F2: defaulted operator= med en egen operator= i ett fält lämnar w.p.b kvar.
struct Part {
  int a, b;
  // flow: return <- o.a, this
  // flow: this.a <- o.a (always written)
  Part& operator=(const Part& o) {
    a = o.a;
    return *this;
  }
};
struct Whole {
  Part p;
  int c;
};
// flow: return <- in, w
int after(Whole w, const Whole& in) {
  w = in;
  return w.p.b;
}

// F3: en egen operator[] är ett anrop, inte en elementplats.
struct Wi {
  int x, y;
  // flow: return <- this.x
  int& operator[](int) { return x; }
};
// flow: not computed: assignment to something that is not a known place
int user_index(Wi w, int a) {
  w[0] = a;
  return w.x;
}

// F4: en egen konstruktor som når en port.
struct Notifier {
  int n;
  // flow: this.n <- k (always written)
  Notifier(const I& port, int k) : n(k) { port.fire(); }
};
struct Holder2 {
  int x;
  // flow: return <- a, port, this
  // flow: this <- a, port, this (maybe written)
  // flow: this.x <- a, port, this (always written)
  // flow: no effect: the initialisation of 't' at line 68
  int ctor_port(const I& port, int a) {
    x = a;
    Notifier t(port, 1);
    return x;
  }
};

// F5: ett omslutet argument läses inte del för del.
struct In {
  int a, b;
};
struct Box {
  In in;
};
// flow: return <- b.in.a
int first(Box b) { return b.in.a; }
// flow: return <- in, v
int wrap(In in, int v) {
  in.a = v;
  return first(Box{in});
}

// F6: m[k] på en map sätter in nyckeln.
// flow: return <- k, m
// flow: m <- k, m (maybe written)
int map_read(std::map<int, int>& m, int k) {
  int v = m[k];
  return v;
}

// F7: fält i en namnlös struct.
struct P {
  struct {
    int a;
    int b;
  } in;
};
// flow: p.in.a <- v (always written)
void anon(P& p, int v) { p.in.a = v; }
