// A field array of scalars without an initializer that the start of the
// constructor's body fills (STN-183), as a loop fills a local array: from
// 0 to its size, or constant indices 0..k-1 and a loop from k. Nothing may
// use *this before the fill.

struct M {
  double val[4];
  // rules: STN-183
  // expect: stone
  M() {
    for (int i = 0; i < 4; i++) val[i] = 0;
  }
  // rules: STN-183
  // expect: stone
  explicit M(double v0) {
    val[0] = v0;
    for (int i = 1; i < 4; ++i) val[i] = 0;
  }
  // rules: STN-183
  // expect: stone
  M(double v0, double v1) {
    const double sum = v0 + v1;  // no *this before the fill
    val[0] = v0;
    val[1] = v1;
    val[2] = sum;
    val[3] = 0;
  }
  // rules: STN-183
  // expect: stone
  M(const double (&from)[4], int scale) {
    for (int i = 0; i <= 3; ++i) {
      val[i] = from[i] * scale;
    }
  }
  // rules: STN-183
  // expect: stone
  double get(int i) const { return val[i]; }
};

template <class T, int N>
struct Mt {
  static constexpr int channels = N;
  T val[N];
  int n;
  // rules: STN-183
  // expect: Mt<double, 3>::Mt: stone
  Mt() : n(N) {
    for (int i = 0; i < channels; i++) val[i] = T(0);
  }
};

// rules: STN-183
// expect: stone
double use() {
  const M m(1.0);
  return m.get(1);
}
// rules: STN-183
// expect: stone
double use_t() {
  const Mt<double, 3> m;
  return m.val[2];
}

// --- rejected -----------------------------------------------------------------

struct Half {
  double val[4];
  // rules: STN-66
  // expect: not-stone: field 'val' of Half is not initialized by the constructor
  Half() {
    for (int i = 0; i < 3; i++) val[i] = 0;
  }
};
struct Gap {
  double val[3];
  // rules: STN-66
  // expect: not-stone: field 'val' of Gap is not initialized by the constructor
  Gap() {
    val[1] = 0;
    for (int i = 0; i < 3; i++) val[i] = 0;
  }
};
struct ReadFirst {
  double val[4];
  double s = 0;
  // rules: STN-66
  // expect: not-stone: field 'val' of ReadFirst is not initialized by the constructor
  ReadFirst() {
    s = val[0];
    for (int i = 0; i < 4; i++) val[i] = 0;
  }
};
struct CallFirst {
  double val[4];
  double s = 0;
  // rules: STN-66
  // expect: stone
  double first() const { return val[0]; }
  // rules: STN-66
  // expect: not-stone: field 'val' of CallFirst is not initialized by the constructor
  CallFirst() {
    s = first();
    for (int i = 0; i < 4; i++) val[i] = 0;
  }
};
// The value reads the array itself.
struct SelfRead {
  double val[4];
  // rules: STN-66
  // expect: not-stone: field 'val' of SelfRead is not initialized by the constructor
  SelfRead() {
    val[0] = 1;
    for (int i = 1; i < 4; i++) val[i] = val[i - 1];
  }
};
// A jump in the loop or before it.
struct Jumps {
  double val[4];
  // rules: STN-66
  // expect: not-stone: field 'val' of Jumps is not initialized by the constructor
  explicit Jumps(int k) {
    for (int i = 0; i < 4; i++) {
      if (i == k) break;
      val[i] = 0;
    }
  }
};
// The loop variable changes in the body.
struct Skips {
  double val[4];
  // rules: STN-66
  // expect: not-stone: field 'val' of Skips is not initialized by the constructor
  Skips() {
    for (int i = 0; i < 4; i++) val[i++] = 0;
  }
};
// A member initializer reads the array before the body runs.
struct InitReads {
  double val[2];
  double s;
  // rules: STN-66
  // expect: not-stone: initializer of 's' uses *this
  InitReads() : s(val[0]) {
    for (int i = 0; i < 2; i++) val[i] = 0;
  }
};

// rules: STN-66
// expect: not-stone
double use_half() {
  const Half h;
  return h.val[0];
}
