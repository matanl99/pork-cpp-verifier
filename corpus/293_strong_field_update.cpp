// STN-159: en tilldelning av hela det enda lånebärande fältet ersätter
// objektets lån.
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct Cursor {
  std::string_view text;
  int pos;
};
struct Outer {
  Cursor c;
  int n;
};
struct Two {
  std::span<const int> a;
  std::span<const int> b;
};
struct Opt {
  std::optional<std::string_view> o;
};

// --- godtas ------------------------------------------------------------------

// rules: STN-159
// expect: stone: assuming
char retarget(std::string& a, const std::string& b) {
  Cursor c{a, 0};
  c.text = b;
  a.push_back('x');
  return c.text[0];
}

// rules: STN-159
// expect: stone: assuming
char retarget_nested(std::string& a, const std::string& b) {
  Outer o{Cursor{a, 0}, 1};
  o.c.text = b;
  a.push_back('x');
  return o.c.text[0];
}

// rules: STN-159
// expect: stone: assuming
char retarget_optional(std::string& a, const std::string& b) {
  // expect-warning: the initialisation of 'f' has no effect
  Opt f{a};
  f.o = std::optional<std::string_view>(b);
  a.push_back('x');
  return (*f.o)[0];
}

// --- avvisas -----------------------------------------------------------------

// Bara ibland: båda ursprungen.
// rules: STN-159, STN-93
// expect: not-stone: loans: changes 'a' while 'c' borrows 'a[*]' and is used later
char retarget_sometimes(std::string& a, const std::string& b, bool k) {
  Cursor c{a, 0};
  if (k) c.text = b;
  a.push_back('x');
  return c.text[0];
}

// Två lånefält: ett ursprung för objektet, det växer.
// rules: STN-159, STN-93
// expect: not-stone: loans: changes 'a' while 'p' borrows 'a[*]' and is used later
int two_fields(std::vector<int>& a, const std::vector<int>& b) {
  Two p{a, b};
  p.a = b;
  a.push_back(1);
  return p.a[0] + p.b[0];
}

// En konverterande tilldelning bygger optional ur vyn: växer.
// rules: STN-159, STN-93
// expect: not-stone: loans: changes 'a' while 'f' borrows 'a[*]' and is used later
char convert_optional(std::string& a, const std::string& b) {
  Opt f{a};
  f.o = std::string_view(b);
  a.push_back('x');
  return (*f.o)[0];
}

// Kopian före tilldelningen lånar fortfarande a.
// rules: STN-159, STN-93
// expect: not-stone: loans: changes 'a' while 'd' borrows 'a[*]' and is used later
char copy_keeps(std::string& a, const std::string& b) {
  Cursor c{a, 0};
  Cursor d = c;
  c.text = b;
  a.push_back('x');
  return d.text[0];
}

// rules: STN-159, STN-62
// expect: not-stone: loans: 'c' borrows 't[*]', which goes out of scope at line 105 while 'c' is used at line 106
char retarget_local(std::string& a) {
  Cursor c{a, 0};
  {
    std::string t = "q";
    c.text = t;
  }
  return c.text[0];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"retarget", [] { std::string a = "a"; return retarget(a, "b") == 'b' ? 0 : 1; }},
               {"retarget_nested", [] { std::string a = "a"; return retarget_nested(a, "b") == 'b' ? 0 : 1; }},
               {"retarget_optional", [] { std::string a = "a"; return retarget_optional(a, "b") == 'b' ? 0 : 1; }})
#endif
