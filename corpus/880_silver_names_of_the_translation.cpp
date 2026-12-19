// pork-args: --silver
//
// Names the translation to C gives its own variables (`pork_...`, and
// `self` for the object of a method) may also be names in the program: a
// variable of the program with such a name gets another name in C, so it
// neither hides a variable of the translation nor is declared twice.

// rules: SLV-2
// expect: silver
int converted_local() {
  double pork_cv = 7.5;
  return static_cast<int>(pork_cv);
}

struct Item {
  int value;
  // rules: SLV-2
  // expect: silver
  int pick(int self) const { return self; }
};

// rules: SLV-2
// expect: silver
int unnamed_first(int, int pork_p0) { return pork_p0 / 2; }
