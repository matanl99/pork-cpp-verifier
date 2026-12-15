// STN-158: referensfält i rena dataaggregat är lånefält som lånemodellen
// följer.
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct RefHolder {
  const std::string& s;
};

struct MutRef {
  std::vector<int>& v;
};

struct TwoV {
  std::vector<int>& x;
  std::vector<int>& y;
};

// Med en egen metod är det en kontextreferens (STN-53), inte ett värde.
struct Ctx {
  std::vector<int>& v;
  // rules: STN-53
  // expect: stone: assuming
  void add() const { v.push_back(1); }
};

// --- godtas ------------------------------------------------------------------

// rules: STN-158
// expect: stone: assuming
int length(const std::string& a) {
  RefHolder h{a};
  return static_cast<int>(h.s.size());
}

// rules: STN-158
// expect: stone: assuming
void append(std::vector<int>& a) {
  MutRef m{a};
  m.v.push_back(1);
}

// rules: STN-158
// expect: stone: assuming
int size_of(RefHolder h) { return static_cast<int>(h.s.size()); }

// rules: STN-158
// expect: stone: assuming
int size_of_temporary(const std::string& a) { return size_of(RefHolder{a}); }

// En referens tillbaka genom fältet: lånemodellen ser att den lånar a.
// rules: STN-158
// expect: stone: assuming
const std::string& pick(const std::string& a) {
  RefHolder h{a};
  return h.s;
}

// Strängen byts inte ut, bara dess innehåll: referensen till objektet lever.
// rules: STN-158
// expect: stone: assuming
int cleared(std::string a) {
  RefHolder h{a};
  a.clear();
  return static_cast<int>(h.s.size());
}

// Två hållare med samma mål.
// rules: STN-158
// expect: stone: assuming
int two_holders(std::vector<int> a) {
  MutRef m{a};
  MutRef n = m;
  n.v.push_back(1);
  return static_cast<int>(m.v.size());
}

// rules: STN-158
// expect: stone: assuming
int two_fields(std::vector<int>& a, std::vector<int>& b) {
  TwoV t{a, b};
  t.x.push_back(1);
  t.y.push_back(2);
  return static_cast<int>(a.size() + b.size());
}

// --- avvisas -----------------------------------------------------------------

// rules: STN-158, STN-62
// expect: not-stone: loans: returns a loan of 't', which does not outlive the function
RefHolder dangling_holder() {
  std::string t = "x";
  return RefHolder{t};
}

// rules: STN-158, STN-62
// expect: not-stone: loans: returns a loan of 't', which does not outlive the function
const std::string& dangling_field() {
  std::string t = "x";
  RefHolder h{t};
  return h.s;
}

// Genom fältet växer a medan r pekar in i den.
// rules: STN-158, STN-62
// expect: not-stone: loans: changes 'a' while 'r' borrows 'a[*]' and is used later
int grow_through_field(std::vector<int>& a) {
  MutRef m{a};
  int& r = a[0];
  m.v.push_back(1);
  return r;
}

// Grunt const: fältet i en const-hållare är fortfarande skrivbart.
// rules: STN-158, STN-62
// expect: stone: assuming
void grow(const MutRef& m) { m.v.push_back(1); }

// rules: STN-158, STN-62
// expect: not-stone: loans: changes 'a' while 'r' borrows 'a[*]' and is used later
int grow_through_const(std::vector<int>& a) {
  int& r = a[0];
  grow(MutRef{a});
  return r;
}

// rules: STN-158, STN-62
// expect: not-stone: loans: 'v' borrows 't', which goes out of scope at line 136 while 'v' is used at line 137
int holder_in_vector() {
  std::vector<RefHolder> v;
  {
    std::string t = "x";
    v.push_back(RefHolder{t});
  }
  return static_cast<int>(v[0].s.size());
}

// Hos anroparen: pick lånar sitt argument, en temporär.
// rules: STN-158, STN-62
// expect: not-stone: loans: 'x' borrows a temporary that is destroyed at the end of the full-expression
int dangling_pick() {
  const std::string& x = pick(std::string("y"));
  return static_cast<int>(x.size());
}

// Ett ursprung per objekt: t.x och t.y kan vara samma vektor.
// rules: STN-158, STN-62
// expect: not-stone: loans: changes 't[*]' while 'r' borrows 't[*][*]' and is used later
void same_vector(TwoV t) {
  int& r = t.x[0];
  t.y.push_back(1);
  r = 2;
}

// rules: STN-158, STN-62
// expect: not-stone: loans: 'p' borrows a temporary that is destroyed at the end of the full-expression
int holder_in_pair() {
  std::pair<RefHolder, int> p{RefHolder{std::string("x")}, 1};
  return static_cast<int>(p.first.s.size());
}

// A class with member functions and a reference field is a value type too:
// the local holds the loan of a, and add writes a.
// rules: STN-158, STN-53
// expect: stone: assuming
void context_is_a_value(std::vector<int>& a) {
  Ctx c{a};
  c.add();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"length", [] { return length("abc") == 3 ? 0 : 1; }},
               {"append", [] { std::vector<int> a; append(a); return a.size() == 1 ? 0 : 1; }},
               {"size_of_temporary", [] { return size_of_temporary("ab") == 2 ? 0 : 1; }},
               {"pick", [] { std::string a = "ab"; return &pick(a) == &a ? 0 : 1; }},
               {"cleared", [] { return cleared("abc") == 0 ? 0 : 1; }},
               {"two_holders", [] { return two_holders({1}) == 2 ? 0 : 1; }},
               {"two_fields", [] { std::vector<int> a, b; return two_fields(a, b) == 2 ? 0 : 1; }},
               {"grow", [] { std::vector<int> a; grow(MutRef{a}); return a.size() == 1 ? 0 : 1; }},
               {"context_is_a_value", [] { std::vector<int> a; context_is_a_value(a); return a.size() == 1 ? 0 : 1; }})
#endif
