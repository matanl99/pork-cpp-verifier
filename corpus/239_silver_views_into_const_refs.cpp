// pork-args: --silver
//
// SLV-59: en `const T&`-parameter där T innehåller en std::string, och *this i
// en const-metod på en sådan klass, är pekare i C. En std::string_view in i
// dem pekar då på anroparens sträng, som i C++, i stället för att avböjas.
// Bevisen med `10 / z` hänger på att vyn ser rätt tecken.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <pork/annotations.hpp>

// rules: SLV-59, SLV-45
// expect: silver: assuming
std::string_view tail(const std::string& s) {
  std::string_view v = s;
  return v.empty() ? v : v.substr(1);
}

// rules: SLV-59
// expect: silver: assuming
int tail_of_local() {
  std::string s = "xyz";
  std::string_view t = tail(s);
  int z = 0;
  return t.size() == 2 && t[0] == 'y' ? 1 : 10 / z;
}

// En temporär som argument: en kopia som lever i anroparens block.
// rules: SLV-59
// expect: silver: assuming
int tail_of_temporary() { return static_cast<int>(tail("abc").size()); }

// rules: SLV-59
// expect: stone: not silver: precondition of 'std::string_view::operator[]': index < size()
char first_unchecked(const std::string& s) {
  std::string_view v = s;
  return v[0];
}

struct Named {
  std::string name;
  int id = 0;
};

// Fält, element och innehåll i optional: T innehåller en std::string.
// rules: SLV-59
// expect: silver: assuming
std::string_view name_of(const Named& n) { return n.name; }

// rules: SLV-59
// expect: silver: assuming
int name_of_temporary() {
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte vyn; Silver bevisar att grenen inte nås
  return name_of(Named{"ab", 1}).size() == 2 ? 1 : 10 / z;
}

// rules: SLV-59
// expect: silver: assuming
char first_name(const std::vector<std::string>& v) {
  if (v.empty()) return 0;
  std::string_view w = v[0];
  return w.empty() ? 0 : w[0];
}

// rules: SLV-59
// expect: silver: assuming
int optional_size(const std::optional<std::string>& o) {
  if (!o) return 0;
  std::string_view w = *o;
  return static_cast<int>(w.size() % 10);
}

struct Doc {
  std::string text;
  // rules: SLV-59, SLV-45
  // expect: silver: assuming
  std::string_view view() const { return text; }
  // rules: SLV-59
  // expect: silver: assuming
  int length() const { return static_cast<int>(view().size() % 9); }
};

// rules: SLV-59
// expect: silver: assuming
int doc_view() {
  Doc d{"abc"};
  d.text[0] = 'x';
  std::string_view v = d.view();
  int z = 0;
  return v.size() == 3 && v[0] == 'x' ? 1 : 10 / z;
}

// rules: SLV-59
// expect: silver: assuming
int doc_temporary() {
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte vyn; Silver bevisar att grenen inte nås
  return Doc{"ab"}.length() == 2 ? 1 : 10 / z;
}

struct Name {
  std::string text;
  // rules: SLV-59
  // expect: silver: assuming
  PORK_INVARIANT(!text.empty() && text.size() <= 3);
  // Invarianten (en const-metod som också tar en pekare) ger v[0].
  // rules: SLV-59
  // expect: silver: assuming
  char initial() const {
    std::string_view v = text;
    return v[0];
  }
};

// Ett gränssnittsanrop ändrar inte anroparens sträng: parametern pekar
// efteråt på en egen godtycklig kopia (som när den var ett värde i C).
struct Port {
  // rules: STN-50
  // expect: silver
  virtual ~Port() = default;
  virtual int look(const std::string& s) const = 0;
};

PORK_INTERFACE_CONTRACT
// rules: STN-56
// expect: stone: assuming
int look(const Port& self, const std::string& s) { PORK_POST(int r, r >= 0 && r < 10); }

struct Fixed final : Port {
  // rules: SLV-59, SLV-38
  // expect: silver: assuming
  int look(const std::string& s) const override { return s.size() < 10 ? static_cast<int>(s.size()) : 0; }
};

// rules: SLV-59
// expect: silver: assuming
int ask(const Port& p, const std::string& s) { return p.look(s); }

// rules: SLV-59
// expect: silver: assuming
int ask_keeps(const Port& p) {
  std::string s = "ab";
  int k = ask(p, s);
  int z = 0;
  return s.size() == 2 && k < 10 ? 1 : 10 / z;
}

// Inne i funktionen kan strängen ha ändrats av implementationen (STN-54).
// rules: SLV-59
// expect: stone: not silver: division by zero
int after_port(const Port& p, const std::string& s) {
  if (s.size() != 2) return 0;
  int k = p.look(s);
  int z = 0;
  return s.size() == 2 && k < 10 ? 1 : 10 / z;
}

// A local const reference to a call's result is a copy in C (SLV-42); a
// view into it reads the same characters while the copy lives.
// rules: SLV-41
// expect: silver: assuming
const std::string& shorter(const std::string& a, const std::string& b) { return a.size() < b.size() ? a : b; }

// rules: SLV-59, SLV-45
// expect: silver: assuming
int shorter_view(const std::string& a) {
  std::string b = "x";
  const std::string& r = shorter(a, b);
  std::string_view v = r;
  return static_cast<int>(v.size() % 9);
}

// rules: SLV-45
// expect: silver: assuming
char first_of_shorter(const std::string& a) {
  std::string b = "xy";
  const std::string& r = shorter(a, b);
  std::string_view v = r;
  return v.empty() ? '-' : v[0];
}

// The view is returned: it would outlive the copy in C.
// rules: SLV-45
// expect: stone: not silver: cannot translate to C: std::string_view into a local const reference
std::string_view shorter_returned(const std::string& a, const std::string& b) {
  const std::string& r = shorter(a, b);
  std::string_view v = r;
  return v;
}

// The reference in an inner block: the copy ends there.
// rules: SLV-45
// expect: stone: not silver: cannot translate to C: std::string_view into a local const reference
std::size_t shorter_inner(const std::string& a, const std::string& b) {
  std::string_view v;
  {
    const std::string& r = shorter(a, b);
    v = r;
  }
  return v.size();
}

// The copy has the original's size: v.size() - a.size() is 0.
// rules: SLV-45
// expect: stone: not silver: division by zero
int shorter_wrong(const std::string& a) {
  const std::string& r = shorter(a, a);
  std::string_view v = r;
  return 10 / static_cast<int>(v.size() - a.size());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"tail", [] { return tail("abc") == "bc" && tail("").empty() ? 0 : 1; }},
    {"tail_of_local", [] { return tail_of_local() == 1 ? 0 : 1; }},
    {"tail_of_temporary", [] { return tail_of_temporary() == 2 ? 0 : 1; }},
    {"first_unchecked", [] { return first_unchecked(std::string("")) == 0 ? 0 : 1; }},
    {"name_of", [] { return name_of(Named{"ab", 1}).size() == 2 ? 0 : 1; }},
    {"name_of_temporary", [] { return name_of_temporary() == 1 ? 0 : 1; }},
    {"first_name", [] { return first_name({"xy"}) == 'x' && first_name({}) == 0 ? 0 : 1; }},
    {"optional_size", [] { return optional_size(std::string("abc")) == 3 && optional_size(std::nullopt) == 0 ? 0 : 1; }},
    {"doc_view", [] { return doc_view() == 1 ? 0 : 1; }},
    {"doc_temporary", [] { return doc_temporary() == 1 ? 0 : 1; }},
    {"Name::initial", [] { return Name{"ab"}.initial() == 'a' ? 0 : 1; }},
    {"ask_keeps", [] { return ask_keeps(Fixed{}) == 1 ? 0 : 1; }},
    {"after_port", [] { return after_port(Fixed{}, "ab") == 1 ? 0 : 1; }},
    {"shorter_view", [] { return shorter_view("abc") == 1 ? 0 : 1; }},
    {"first_of_shorter", [] { return first_of_shorter("q") == 'q' ? 0 : 1; }},
    {"shorter_returned", [] { std::string a = "ab", b = "c"; return shorter_returned(a, b) == "c" ? 0 : 1; }},
    {"shorter_inner", [] { return shorter_inner("ab", "c") == 1 ? 0 : 1; }})
#endif
