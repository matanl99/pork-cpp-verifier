// Ett ägande fält (STN-106) får avrefereras för att läsas, inte för att lämna
// ut ett lån till det ägda objektet: diagnosen säger vad metoden gör.

struct Res {
  int value;
};

class HandsOut {
  Res* p_;

 public:
  // rules: STN-106
  // expect: not-stone: HandsOut::ref: untracked return from possibly owned
  HandsOut() : p_(new Res{1}) {}
  // rules: STN-106
  // expect: not-stone: member of non-object type HandsOut
  ~HandsOut() { delete p_; }
  HandsOut(const HandsOut&) = delete;
  HandsOut& operator=(const HandsOut&) = delete;
  // rules: STN-106
  // expect: not-stone: member of non-object type HandsOut
  const int& ref() const { return p_->value; }
};

class Reads {
  Res* p_;

 public:
  // rules: STN-106
  // expect: stone: assuming
  Reads() : p_(new Res{1}) {}
  // rules: STN-106
  // expect: stone: assuming
  ~Reads() { delete p_; }
  Reads(const Reads&) = delete;
  Reads& operator=(const Reads&) = delete;
  // rules: STN-106
  // expect: stone
  int read() const { return p_ ? p_->value : 0; }
};

// A branch of ?: is used as the whole expression is: read as a value here.
class ReadsBranch {
  int* p_;

 public:
  // rules: STN-106
  // expect: stone: assuming
  ReadsBranch() : p_(new int(1)) {}
  // rules: STN-106
  // expect: stone: assuming
  ~ReadsBranch() { delete p_; }
  ReadsBranch(const ReadsBranch&) = delete;
  ReadsBranch& operator=(const ReadsBranch&) = delete;
  // rules: STN-106
  // expect: stone
  int value_or(int f) const { return p_ ? *p_ : f; }
};

// ...and handed out as a reference here.
class HandsOutBranch {
  int* p_;

 public:
  // rules: STN-106
  // expect: not-stone: HandsOutBranch::ref_or: untracked return from possibly owned
  HandsOutBranch() : p_(new int(1)) {}
  // rules: STN-106
  // expect: not-stone: member of non-object type HandsOutBranch
  ~HandsOutBranch() { delete p_; }
  HandsOutBranch(const HandsOutBranch&) = delete;
  HandsOutBranch& operator=(const HandsOutBranch&) = delete;
  // rules: STN-106
  // expect: not-stone: member of non-object type HandsOutBranch
  const int& ref_or(const int& f) const { return p_ ? *p_ : f; }
};
