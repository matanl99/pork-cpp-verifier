// Checks whose search has no depth limit: an answer past any depth is the
// same as near the top.

// std-trust: builtin
#include <future>
#include <span>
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

// STN-205: a local reference is the array it is bound to, through any
// number of references.
// rules: STN-205
// expect: stone: assuming
void fill(std::span<int> s, int k) {
  for (int& x : s) x = k;
}

// rules: STN-205
// expect: not-stone: parts [0, 2) and [0, 2) of 'a' that overlap
int overlap_through_70_references() {
  int a[4] = {};
  int (&r0)[4] = a;
  int (&r1)[4] = r0;
  int (&r2)[4] = r1;
  int (&r3)[4] = r2;
  int (&r4)[4] = r3;
  int (&r5)[4] = r4;
  int (&r6)[4] = r5;
  int (&r7)[4] = r6;
  int (&r8)[4] = r7;
  int (&r9)[4] = r8;
  int (&r10)[4] = r9;
  int (&r11)[4] = r10;
  int (&r12)[4] = r11;
  int (&r13)[4] = r12;
  int (&r14)[4] = r13;
  int (&r15)[4] = r14;
  int (&r16)[4] = r15;
  int (&r17)[4] = r16;
  int (&r18)[4] = r17;
  int (&r19)[4] = r18;
  int (&r20)[4] = r19;
  int (&r21)[4] = r20;
  int (&r22)[4] = r21;
  int (&r23)[4] = r22;
  int (&r24)[4] = r23;
  int (&r25)[4] = r24;
  int (&r26)[4] = r25;
  int (&r27)[4] = r26;
  int (&r28)[4] = r27;
  int (&r29)[4] = r28;
  int (&r30)[4] = r29;
  int (&r31)[4] = r30;
  int (&r32)[4] = r31;
  int (&r33)[4] = r32;
  int (&r34)[4] = r33;
  int (&r35)[4] = r34;
  int (&r36)[4] = r35;
  int (&r37)[4] = r36;
  int (&r38)[4] = r37;
  int (&r39)[4] = r38;
  int (&r40)[4] = r39;
  int (&r41)[4] = r40;
  int (&r42)[4] = r41;
  int (&r43)[4] = r42;
  int (&r44)[4] = r43;
  int (&r45)[4] = r44;
  int (&r46)[4] = r45;
  int (&r47)[4] = r46;
  int (&r48)[4] = r47;
  int (&r49)[4] = r48;
  int (&r50)[4] = r49;
  int (&r51)[4] = r50;
  int (&r52)[4] = r51;
  int (&r53)[4] = r52;
  int (&r54)[4] = r53;
  int (&r55)[4] = r54;
  int (&r56)[4] = r55;
  int (&r57)[4] = r56;
  int (&r58)[4] = r57;
  int (&r59)[4] = r58;
  int (&r60)[4] = r59;
  int (&r61)[4] = r60;
  int (&r62)[4] = r61;
  int (&r63)[4] = r62;
  int (&r64)[4] = r63;
  int (&r65)[4] = r64;
  int (&r66)[4] = r65;
  int (&r67)[4] = r66;
  int (&r68)[4] = r67;
  int (&r69)[4] = r68;
  std::span<int> s(a);
  std::span<int> t(r69);
  auto f = std::async(std::launch::async, fill, s.first(2), 1);
  auto g = std::async(std::launch::async, fill, t.first(2), 2);
  f.get();
  g.get();
  return a[0];
}
