// Ett ägande fält (STN-106) får avrefereras för att läsas, inte för att lämna
// ut ett lån till det ägda objektet: diagnosen säger vad metoden gör.

struct Res {
  int value;
};

class HandsOut {
  Res* p_;

 public:
  // rules: STN-106
  // expect: not-stone: member of non-object type HandsOut (field 'p_' of HandsOut has type Res * (not an owning field, STN-106: 'HandsOut::ref' returns a reference into what 'p_' owns, which an owning field does not allow))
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
