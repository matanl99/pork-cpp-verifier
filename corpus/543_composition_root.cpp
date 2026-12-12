// STN-188: a composition root, a local of a polymorphic class that borrows
// earlier locals of its block or an enclosing one as ports. While the root
// lives the borrowed locals are not used (a const port lets them be read), and the root keeps no other borrow.
// Each case is its own function: the rule is not only for main.

struct Source {
  // rules: STN-188
  // expect: stone
  virtual ~Source() = default;
  virtual int take() = 0;
};
struct Sink {
  // rules: STN-188
  // expect: stone
  virtual ~Sink() = default;
  virtual void put(int v) = 0;
};
struct Job {
  // rules: STN-188
  // expect: stone
  virtual ~Job() = default;
  virtual int run(int x) = 0;
};

struct Counter final : Source {
  int next = 1;
  // rules: STN-188
  // expect: stone
  int take() override {
    next += 1;
    return next;
  }
};
struct Last final : Sink {
  int value = 0;
  // rules: STN-188
  // expect: stone
  void put(int v) override { value = v; }
};
struct Both final : Source, Sink {
  int value = 0;
  // rules: STN-188
  // expect: stone
  int take() override { return value; }
  // rules: STN-188
  // expect: stone
  void put(int v) override { value = v; }
};
struct LimitsPort {
  // rules: STN-188
  // expect: stone
  virtual ~LimitsPort() = default;
  virtual int get() const = 0;
};
struct Limits final : LimitsPort {
  int top = 3;
  // rules: STN-188
  // expect: stone
  int get() const override { return top; }
};

class Pipe final : public Job {
 public:
  // rules: STN-188
  // expect: stone
  Pipe(Source& in, Sink& out) : in_(in), out_(out) {}
  // rules: STN-188
  // expect: stone: assuming dispatch Sink::put, dispatch Source::take
  int run(int x) override {
    int v = in_.take() + x;
    out_.put(v);
    return v;
  }

 private:
  Source& in_;
  Sink& out_;
};

class Capped final : public Job {
 public:
  // rules: STN-188
  // expect: stone
  explicit Capped(const LimitsPort& l) : limits_(l) {}
  // rules: STN-188
  // expect: stone: assuming dispatch LimitsPort::get
  int run(int x) override {
    int top = limits_.get();
    return x < top ? x : top;
  }

 private:
  const LimitsPort& limits_;
};

class Driver final {
 public:
  // rules: STN-188
  // expect: stone
  explicit Driver(Job& job) : job_(job) {}
  // rules: STN-188
  // expect: stone
  virtual ~Driver() = default;
  // rules: STN-188
  // expect: stone: assuming dispatch Job::run, dispatch LimitsPort::get, dispatch Sink::put, dispatch Source::take
  int go() { return job_.run(3); }

 private:
  Job& job_;
};

// rules: STN-188
// expect: stone
int peek(const Counter& c) { return c.next; }
// rules: STN-188
// expect: stone: assuming dispatch Job::run, dispatch LimitsPort::get, dispatch Sink::put, dispatch Source::take
int through(Job& j) { return j.run(2); }

// rules: STN-188
// expect: stone: assuming dispatch Sink::put, dispatch Source::take
int wired() {
  Counter in;
  Last out;
  Pipe pipe(in, out);
  return pipe.run(1);
}

// Before the root: a field write, a call that returns a value, an argument.
// rules: STN-188
// expect: stone: assuming dispatch Sink::put, dispatch Source::take
int prepared() {
  Counter in;
  Last out;
  in.next = 5;
  int first = in.take();
  int seen = peek(in);
  Pipe pipe(in, out);
  int a = pipe.run(first);
  return a + seen;
}

// The root as an argument, and as the port of a second root (two links).
// rules: STN-188
// expect: stone: assuming dispatch Job::run
int chained() {
  Counter in;
  Last out;
  Pipe pipe(in, out);
  int a = through(pipe);
  Driver driver(pipe);
  int b = driver.go();
  return a + b;
}

// A const port: the local may be read, and lent to two roots.
// rules: STN-188
// expect: stone: assuming dispatch LimitsPort::get
int shared_limits() {
  Limits limits;
  Capped a(limits);
  Capped b(limits);
  int top = limits.get();
  int x = a.run(top);
  int y = b.run(limits.top);
  return x + y;
}

// rules: STN-188
// expect: not-stone: uses 'in' while the composition root 'pipe' borrows it (STN-188)
int used_while_lent() {
  Counter in;
  Last out;
  Pipe pipe(in, out);
  in.next = 7;
  return pipe.run(1);
}

// The alias would arise here: the root and its port in one call.
// rules: STN-188
// expect: not-stone: uses 'in' while the composition root 'pipe' borrows it (STN-188)
int passed_while_lent() {
  Counter in;
  Last out;
  Pipe pipe(in, out);
  int a = pipe.run(1);
  return a + peek(in);
}

// rules: STN-188
// expect: not-stone: uses 'limits' while the composition root 'a' borrows it (only const member functions and reads) (STN-188)
int written_while_shared() {
  Limits limits;
  Capped a(limits);
  limits.top = 4;
  return a.run(1);
}

// A reference kept from before the root.
// rules: STN-188
// expect: not-stone: uses 'in' before the composition root 'pipe' borrows it in a way that may keep a borrow (STN-188)
int kept_reference() {
  Counter in;
  Last out;
  int& n = in.next;
  Pipe pipe(in, out);
  int a = pipe.run(1);
  return a + n;
}

// rules: STN-188
// expect: not-stone: uses 'in' before the composition root 'pipe' borrows it in a way that may keep a borrow (STN-188)
int captured() {
  Counter in;
  Last out;
  auto bump = [&] { in.next = 9; };
  Pipe pipe(in, out);
  bump();
  return pipe.run(1);
}

// rules: STN-188
// expect: not-stone: 'both' is lent to more than one port, one of them writable (STN-188)
int same_adapter_twice() {
  Both both;
  Pipe pipe(both, both);
  return pipe.run(1);
}

// rules: STN-188
// expect: not-stone: 'in' is lent to more than one port, one of them writable (STN-188)
int two_roots_one_adapter() {
  Counter in;
  Last o1;
  Last o2;
  Pipe a(in, o1);
  Pipe b(in, o2);
  int x = a.run(1);
  return x + b.run(2);
}

// rules: STN-188
// expect: not-stone: uses 'pipe' while the composition root 'driver' borrows it (STN-188)
int root_used_while_chained() {
  Counter in;
  Last out;
  Pipe pipe(in, out);
  Driver driver(pipe);
  int a = pipe.run(1);
  return a + driver.go();
}

// A temporary would dangle.
// rules: STN-188
// expect: not-stone: each reference argument of its constructor shall name a local declared alone before it in its block or an enclosing one
int temporary_port() {
  Capped a(Limits{});
  return a.run(1);
}

// An adapter of an enclosing block outlives the root (corpus 551).
// rules: STN-188
// expect: stone: assuming dispatch Sink::put, dispatch Source::take
int adapter_in_outer_block() {
  Last out;
  {
    Counter in;
    Pipe pipe(in, out);
    return pipe.run(1);
  }
}

// rules: STN-188
// expect: not-stone: each reference argument of its constructor shall name a local declared alone before it in its block or an enclosing one
int adapter_as_parameter(Counter& in) {
  Last out;
  Pipe pipe(in, out);
  return pipe.run(1);
}

// rules: STN-188
// expect: stone: assuming dispatch Source::take
int touch(Source& s) { return s.take(); }
class Eager final : public Job {
 public:
  // rules: STN-188
  // expect: stone: assuming dispatch Source::take
  explicit Eager(Source& s) : in_(s), first_(touch(s)) {}
  // rules: STN-188
  // expect: stone: assuming dispatch Source::take
  int run(int x) override {
    int v = in_.take();
    return v + first_ + x;
  }

 private:
  Source& in_;
  int first_;
};

// rules: STN-188
// expect: not-stone: the constructor of Eager uses 's' other than to bind a reference field (STN-188)
int eager_constructor() {
  Counter in;
  Eager e(in);
  return e.run(1);
}

class Open final : public Job {
 public:
  // rules: STN-188
  // expect: stone
  explicit Open(Source& s) : in(s) {}
  // rules: STN-188
  // expect: stone: assuming dispatch Source::take
  int run(int x) override { return in.take() + x; }
  Source& in;
};
// rules: STN-188
// expect: stone: assuming dispatch Job::run, dispatch LimitsPort::get, dispatch Sink::put, dispatch Source::take
int pair_up(Job& j, Source& s) {
  int a = j.run(1);
  return a + s.take();
}

// The root's port reached from outside: the root and its adapter in one call.
// rules: STN-188
// expect: not-stone: uses the composition root 'open' in a way that may keep a borrow of it or reach its ports (STN-188)
int port_reached() {
  Counter in;
  Open open(in);
  return pair_up(open, open.in);
}
