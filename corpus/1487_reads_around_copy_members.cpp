// STN-179: a user-provided copy or move constructor or assignment operator
// of the class or of a base counts as a bad field does. A method that reads
// one field and writes nothing in *this never copies, moves or assigns the
// object, so it is checked as if the members were not there, whether or not
// the class also has a bad field. A method that copies the object, or that
// writes in it (STN-180 needs a field to write around), is still rejected.
#include <string>

struct RB {
 protected:
  // rules: STN-179
  // expect: stone
  RB(int t) : m_type(t) {}
  virtual ~RB();
  // rules: STN-179
  // expect: stone
  RB(const RB&) = default;
  virtual void enforce() const = 0;
  int m_type;
};

// A scalar union and a user-provided copy constructor.
struct V1 : RB {
 protected:
  // rules: STN-179
  // expect: not-stone: member of non-object type V1
  V1(int t) : RB(t) {}
  // rules: STN-179
  // expect: not-stone: member of non-object type V1
  V1(const V1& o) : RB(o) { v = o.v; }
  // rules: STN-179
  // expect: not-stone: member of non-object type V1
  ~V1() override {}
  union {
    int v;
  };
};
struct W1 : V1 {
  // rules: STN-179
  // expect: stone
  int type() const { return m_type; }

 protected:
  // rules: STN-179
  // expect: stone
  void enforce() const override {}
};

// The same without the union.
struct V2 : RB {
 protected:
  // rules: STN-179
  // expect: not-stone: member of non-object type V2
  V2(int t) : RB(t) {}
  // rules: STN-179
  // expect: not-stone: member of non-object type V2
  V2(const V2& o) : RB(o) {}
  // rules: STN-179
  // expect: not-stone: member of non-object type V2
  ~V2() override {}
};
struct W2 : V2 {
  // rules: STN-179
  // expect: stone
  int type() const { return m_type; }
  // A copy of the object runs the copy constructor.
  // rules: STN-179
  // expect: not-stone
  int copied() const {
    W2 c = *this;
    return c.m_type;
  }
  // It writes in *this.
  // rules: STN-179
  // expect: not-stone
  void set(int t) { m_type = t; }

 protected:
  // rules: STN-179
  // expect: stone
  void enforce() const override {}
};

// A non-scalar union (a bad field) and a user-provided copy constructor.
struct V5 : RB {
 protected:
  // rules: STN-179
  // expect: not-stone: member of non-object type V5
  V5(int t) : RB(t) {}
  // rules: STN-179
  // expect: not-stone: member of non-object type V5
  V5(const V5& o) : RB(o) { new (&s) std::string(o.s); }
  // rules: STN-179
  // expect: not-stone: member of non-object type V5
  ~V5() override {}
  union {
    std::string s;
  };
};
struct W5 : V5 {
  // rules: STN-179
  // expect: stone
  int type() const { return m_type; }

 protected:
  // rules: STN-179
  // expect: stone
  void enforce() const override {}
};

// A mutable field (a bad field) and a user-provided copy constructor.
struct V6 : RB {
 protected:
  // rules: STN-179
  // expect: not-stone: member of non-object type V6
  V6(int t) : RB(t) {}
  // rules: STN-179
  // expect: not-stone: member of non-object type V6
  V6(const V6& o) : RB(o) {}
  // rules: STN-179
  // expect: not-stone: member of non-object type V6
  ~V6() override {}
  mutable int cache = 0;
};
struct W6 : V6 {
  // rules: STN-179
  // expect: stone
  int type() const { return m_type; }

 protected:
  // rules: STN-179
  // expect: stone
  void enforce() const override {}
};
