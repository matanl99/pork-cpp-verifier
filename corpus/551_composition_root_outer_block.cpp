// STN-188: the ports of a composition root may be locals of an enclosing
// block, declared alone before the statement that holds the root. They
// outlive the root, which lives to the end of its own block; after that
// block they are free again.

struct Input {
  // rules: STN-188
  // expect: stone
  virtual ~Input() = default;
  virtual int read() = 0;
};

struct Ticker final : Input {
  int n = 0;
  // rules: STN-188
  // expect: stone
  int read() override {
    n += 1;
    return n;
  }
};

class Reader final {
 public:
  // rules: STN-188
  // expect: stone
  explicit Reader(Input& in) : in_(in) {}
  // rules: STN-188
  // expect: stone
  virtual ~Reader() = default;
  // rules: STN-188
  // expect: stone: assuming dispatch Input::read
  int twice() {
    int first = in_.read();
    return first + in_.read();
  }

 private:
  Input& in_;
};

// The root in an if block; the adapter is used again after that block.
// rules: STN-188
// expect: stone: assuming dispatch Input::read
int in_branch(bool deep) {
  Ticker t;
  int r = 0;
  if (deep) {
    Reader reader(t);
    r = reader.twice();
  }
  return r + t.n;
}

// A root per loop iteration.
// rules: STN-188
// expect: stone: assuming dispatch Input::read
int in_loop() {
  Ticker t;
  int sum = 0;
  for (int i = 0; i < 3; ++i) {
    Reader reader(t);
    sum += reader.twice();
  }
  return sum;
}

// Two blocks deep.
// rules: STN-188
// expect: stone: assuming dispatch Input::read
int two_deep(bool a, bool b) {
  Ticker t;
  if (a) {
    if (b) {
      Reader reader(t);
      return reader.twice();
    }
  }
  return t.n;
}

// While the root lives the adapter is not used, also from the inner block.
// rules: STN-188
// expect: not-stone: uses 't' while the composition root 'reader' borrows it
int used_while_borrowed(bool deep) {
  Ticker t;
  if (deep) {
    Reader reader(t);
    t.n = 5;
    return reader.twice();
  }
  return 0;
}

// The adapter in the if block, the root in a block inside it.
// rules: STN-188
// expect: stone: assuming dispatch Input::read
int adapter_in_middle(bool deep) {
  if (deep) {
    Ticker t;
    {
      Reader reader(t);
      return reader.twice();
    }
  }
  Ticker u;
  return u.n;
}

// An enclosing block's adapter declared together with another local is not
// declared alone.
// rules: STN-188
// expect: not-stone: each reference argument of its constructor shall name a local declared alone before it in its block or an enclosing one
int not_alone(bool deep) {
  Ticker t, u;
  if (deep) {
    Reader reader(t);
    return reader.twice();
  }
  return u.n;
}

// A lambda body is a boundary: the adapter of the enclosing function is a
// capture there, not a local of an enclosing block.
// rules: STN-188
// expect: not-stone: local variable 'reader' is no composition root: each reference argument of its constructor shall name a local declared alone before it in its block or an enclosing one
int across_lambda() {
  Ticker t;
  auto f = [&t]() {
    Reader reader(t);
    return reader.twice();
  };
  return f();
}
