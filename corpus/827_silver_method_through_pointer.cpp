// pork-args: --silver
//
// A method called through a pointer to its own class (`p->f()`), no base
// conversion: the pointer is the object's address, so a const method gets
// the object (`*p`), a method that writes gets the pointer. And a base's
// method called by its qualified name on a const object (`c.Base::f()`,
// SLV-46) gets a copy of the base part, as through a pointer.

struct Plain {
  int n = 7;
  // rules: SLV-46
  // expect: silver
  int id() const { return n; }
};

struct Item final {
  int n = 7;
  // rules: SLV-46
  // expect: silver
  virtual int id() const { return n; }
};

struct Box {
  int data = 0;
  // rules: SLV-46
  // expect: silver
  void put(int v) { data = v; }
};

// rules: SLV-46
// expect: silver
int plain(const Plain* x) {
  if (!x) return 0;
  return x->id();
}

// rules: SLV-46
// expect: silver
int final_ptr(const Item* x) {
  if (!x) return 0;
  return x->id();
}

// rules: SLV-46
// expect: silver
void arrow(Box* b) {
  if (b) b->put(3);
}

struct Base {
  int a = 5;
  // rules: SLV-46
  // expect: silver
  virtual int value() const { return a; }
  // rules: SLV-46
  // expect: silver
  virtual ~Base() = default;
};

struct Child final : Base {
  // rules: SLV-46
  // expect: silver
  int value() const override { return 6; }
};

// rules: SLV-46
// expect: silver
int qualified(const Child& c) { return c.Base::value(); }
