// Checks whose search has no depth limit: an answer past any depth is the
// same as near the top.
//
// STN-112, [class.cdtor]/6: a dynamic_cast in a constructor of a class whose
// operand is of an unrelated type, however deeply it is nested in the
// constructor's body.

struct Other {
  virtual ~Other() = default;
};
struct Side {
  // rules: STN-112
  // expect: stone
  virtual ~Side() = default;
};

struct Near : Side {
  bool found = false;
  // rules: STN-112
  // expect: not-stone: ([class.cdtor]/6)
  explicit Near(const Other& o) { found = dynamic_cast<const Side*>(&o) != nullptr; }
};

// The same cast inside 300 parentheses.
struct Deep : Side {
  bool found = false;
  // rules: STN-112
  // expect: not-stone: ([class.cdtor]/6)
  explicit Deep(const Other& o) { found = ((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((dynamic_cast<const Side*>(&o))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))) != nullptr; }
};

// rules: STN-112
// expect: stone
int outside(const Other& o) { return ((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((dynamic_cast<const Side*>(&o))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))))) != nullptr ? 1 : 0; }
