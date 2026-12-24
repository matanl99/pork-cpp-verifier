// An owning field (STN-106) may be dereferenced in a const method to be
// read, or to return a const reference into what it owns (the result
// borrows it, as the caller's loans follow); not to take its address.

struct Res {
  int value;
};

class HandsOut {
  Res* p_;

 public:
  // rules: STN-106
  // expect: stone: assuming
  HandsOut() : p_(new Res{1}) {}
  // rules: STN-106
  // expect: stone: assuming
  ~HandsOut() { delete p_; }
  HandsOut(const HandsOut&) = delete;
  HandsOut& operator=(const HandsOut&) = delete;
  // rules: STN-106
  // expect: stone: requires non-empty 'this->p_'
  const int& ref() const { return p_->value; }
};

class TakesAddress {
  Res* p_;

 public:
  // rules: STN-106
  // expect: not-stone: TakesAddress::addr
  TakesAddress() : p_(new Res{1}) {}
  // rules: STN-106
  // expect: not-stone: member of non-object type TakesAddress
  ~TakesAddress() { delete p_; }
  TakesAddress(const TakesAddress&) = delete;
  TakesAddress& operator=(const TakesAddress&) = delete;
  // rules: STN-106
  // expect: not-stone: member of non-object type TakesAddress
  const int* addr() const { return &p_->value; }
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

// ...and handed out as a const reference here, which borrows what p_ owns
// or f.
class HandsOutBranch {
  int* p_;

 public:
  // rules: STN-106
  // expect: stone: assuming
  HandsOutBranch() : p_(new int(1)) {}
  // rules: STN-106
  // expect: stone: assuming
  ~HandsOutBranch() { delete p_; }
  HandsOutBranch(const HandsOutBranch&) = delete;
  HandsOutBranch& operator=(const HandsOutBranch&) = delete;
  // rules: STN-106
  // expect: stone
  const int& ref_or(const int& f) const { return p_ ? *p_ : f; }
};
