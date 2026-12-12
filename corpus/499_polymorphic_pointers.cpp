// STN-112: a pointer to a polymorphic type as a parameter is a reference
// that may be null; virtual calls through it dispatch. dynamic_cast to a
// pointer may give null and borrows the operand's object; to a reference it
// throws std::bad_cast (an assumption). Arithmetic and indexing stay
// rejected ([expr.add]/6), and so does a dynamic_cast of an operand that may
// be the object under construction ([class.cdtor]/6).
// std-trust: builtin

struct Instrument {
  // rules: STN-112
  // expect: stone
  virtual ~Instrument() = default;
  virtual int pitch() const = 0;
  virtual void tune(int by) = 0;
};
struct Flute : Instrument {
  int keys = 3;
  // rules: STN-112
  // expect: stone
  int pitch() const override { return keys + 60; }
  // rules: STN-112
  // expect: stone
  void tune(int by) override { keys = by; }
};

// rules: STN-112
// expect: stone: assuming dispatch Instrument::pitch
int pitch_or_zero(const Instrument* i) { return i != nullptr ? i->pitch() : 0; }

// rules: STN-112
// expect: stone: assuming dispatch Instrument::tune
void retune(Instrument* i) {
  if (i != nullptr) i->tune(7);
}

// rules: STN-112
// expect: stone: assuming dispatch Instrument::pitch, dispatch Instrument::tune
int play_local() {
  Flute f;
  retune(&f);
  return pitch_or_zero(&f);
}

// rules: STN-112
// expect: stone
int flute_keys(const Instrument& i) {
  const Flute* f = dynamic_cast<const Flute*>(&i);
  return f != nullptr ? f->keys : 0;
}

// rules: STN-112
// expect: stone: assuming throws std::bad_cast
int flute_keys_or_throw(const Instrument& i) { return dynamic_cast<const Flute&>(i).keys; }

// rules: STN-112
// expect: not-stone: dereferences a pointer, which may be null
int flute_keys_unchecked(const Instrument& i) { return dynamic_cast<const Flute*>(&i)->keys; }

// rules: STN-112
// expect: not-stone: unsupported expression: ArraySubscriptExpr
int second_pitch(const Instrument* i) { return i[1].pitch(); }

// rules: STN-112
// expect: not-stone: expression of type const void *
bool has_object(const Instrument* i) { return dynamic_cast<const void*>(i) != nullptr; }

struct Whole;
struct Member {
  int found = 0;
  explicit Member(const Whole* w);
  // rules: STN-112
  // expect: stone
  virtual ~Member() = default;
};

struct Whole : Member {
  // rules: STN-112
  // expect: not-stone
  Whole() : Member(nullptr) {}
};

// rules: STN-112
// expect: not-stone: ([class.cdtor]/6)
Member::Member(const Whole* w) : found(dynamic_cast<const Member*>(w) != nullptr ? 1 : 0) {}
