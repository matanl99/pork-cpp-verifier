// A member function returning *this, called on a temporary, is that
// temporary, also along a chain (STN-73): the calls write only the
// temporary.

class Builder {
 public:
  // rules: STN-73
  // expect: stone
  Builder& width(int w) {
    w_ = w;
    return *this;
  }
  // rules: STN-73
  // expect: stone
  Builder& height(int h) {
    h_ = h;
    return *this;
  }
  // rules: STN-73
  // expect: stone
  Builder& operator+=(int k) {
    w_ += k;
    return *this;
  }
  // rules: STN-73
  // expect: stone
  int area() const { return w_ * h_; }

 private:
  int w_ = 1;
  int h_ = 1;
};

// rules: STN-73, STN-26
// expect: stone
int chain() { return Builder{}.width(3).height(4).area(); }

// rules: STN-73, STN-26
// expect: stone
int chain_operator() { return (Builder{} += 2).area(); }

// The temporary is copied out before it is destroyed.
// rules: STN-73, STN-26
// expect: stone
Builder configured() { return Builder{}.width(2).height(5); }

// Next to other operands: only the temporary changes.
// rules: STN-73, STN-26
// expect: stone
int chain_in_expression(int x) { return x + Builder{}.width(x).area(); }

// A reference to the temporary dangles.
// rules: STN-73, STN-31
// expect: not-stone: local reference 'b' may dangle (bound through a temporary)
int keep_reference() {
  Builder& b = Builder{}.width(3);
  return b.area();
}

// rules: STN-73, STN-31
// expect: not-stone: loans: 'b' borrows a temporary that is destroyed at the end of the full-expression: 'Builder{}'
int keep_const_reference() {
  const Builder& b = Builder{}.width(3);
  return b.area();
}

// rules: STN-73, STN-31
// expect: not-stone: loans: 'p' borrows a temporary that is destroyed at the end of the full-expression: 'Builder{}'
int keep_pointer() {
  const Builder* p = &Builder{}.width(3);
  return p->area();
}

// A temporary that borrows nothing changes only itself, also next to other
// operands (STN-109).
struct Tally {
  int n = 0;
  // rules: STN-109
  // expect: stone
  Tally& bump() {
    ++n;
    return *this;
  }
  // rules: STN-109
  // expect: stone
  int get() const { return n; }
};

// rules: STN-109, STN-73
// expect: stone
int tally_plus(int k) { return Tally{}.bump().bump().get() + k; }
