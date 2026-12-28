// STN-54: an interface argument whose parameter the callee never names
// does not make the call reach a port.

struct Meter {
  virtual ~Meter() = default;
  virtual int reading() const = 0;
};

// rules: STN-54
// expect: stone
int floor_of(const Meter&) { return 3; }
// rules: STN-54
// expect: stone
int ceiling_of(const Meter& m [[maybe_unused]]) { return 7; }
// rules: STN-54
// expect: stone: assuming dispatch Meter::reading
int sample(const Meter& m) { return m.reading(); }
// rules: STN-54
// expect: stone
int hand_on(const Meter& m) { return floor_of(m); }
int elsewhere(const Meter& m);

// rules: STN-54
// expect: stone
int span_of(const Meter& m) { return ceiling_of(m) - floor_of(m); }

// rules: STN-54
// expect: not-stone: side effect inside expression: call to 'sample' reaches a port
int sample_and_floor(const Meter& m) { return sample(m) + floor_of(m); }

// rules: STN-54
// expect: not-stone: side effect inside expression: call to 'hand_on' reaches a port
int handed_on(const Meter& m) { return hand_on(m) + floor_of(m); }

// rules: STN-54
// expect: not-stone: side effect inside expression: call to 'elsewhere' reaches a port
int defined_elsewhere(const Meter& m) { return elsewhere(m) + floor_of(m); }
