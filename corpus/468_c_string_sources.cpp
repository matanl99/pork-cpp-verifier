// STN-170: a `const char*` whose text is known to be terminated and
// alive: a string literal (static storage), a choice between such sources,
// c_str() or data() of a std::string (the loan model follows the string),
// what() of a std exception, typeid(x).name(), a local that only ever holds
// such sources, or a function of the program's own whose every return is
// one. A parameter, a char array of the program's own and
// std::string_view::data() stay rejected.
// std-trust: builtin

#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <typeinfo>

enum class Suit { hearts, spades };

// rules: STN-170
// expect: stone
const char* suit_text(Suit s) {
  switch (s) {
    case Suit::hearts: return "hearts";
    case Suit::spades: return "spades";
  }
  return "none";
}

// rules: STN-170
// expect: stone: assuming output std::cout
void show_suit(Suit s) { std::cout << suit_text(s) << '\n'; }

// rules: STN-170
// expect: stone: assuming
std::string suit_string(Suit s) { return std::string(suit_text(s)); }

// rules: STN-170
// expect: stone: assuming output std::cout
void greeting(bool formal) {
  const char* text = "hi";
  if (formal) text = "good day";
  std::cout << text << '\n';
}

// rules: STN-170
// expect: stone: assuming output std::cout
void framed(const std::string& word) { std::cout << '[' << word.c_str() << ']' << '\n'; }

// rules: STN-170
// expect: stone: assuming
void report(int code) {
  try {
    if (code < 0) throw std::invalid_argument("negative code");
  } catch (const std::exception& error) {
    std::cout << error.what() << '\n';
  }
}

// rules: STN-170
// expect: stone: assuming output std::cout
void kind_of(double value) { std::cout << typeid(value).name() << '\n'; }

// The pointer comes from the caller: its end is not known here, so the
// caller must give a C string (474).
// rules: STN-170
// expect: stone: assuming output std::cout; requires C string 'text'
void show_pointer(const char* text) { std::cout << text << '\n'; }

// Once assigned from a parameter, the local is only literals or what the
// caller gave: the caller must give a C string (474).
// rules: STN-170
// expect: stone: assuming output std::cout; requires non-null 'given', C string 'given'
void mixed(const char* given, bool use) {
  const char* text = "default";
  if (use) text = given;
  std::cout << text << '\n';
}

// A string_view need not end with a terminator.
// rules: STN-170
// expect: not-stone: inserts a value of type
void view_data(std::string_view v) { std::cout << v.data() << '\n'; }

// c_str() of a local returned: the loan model rejects it.
// rules: STN-170
// expect: not-stone: loans
const char* dangling_text() {
  const std::string local = "abc";
  return local.c_str();
}

// rules: STN-170
// expect: stone
const char* either(const char* given, bool use) { return use ? given : "none"; }

// A function that may return a parameter is no source of known text.
// rules: STN-170
// expect: not-stone: inserts a value of type const char *
void show_either(const char* given) { std::cout << either(given, true) << '\n'; }

// The address of the local is taken: it may be changed through it.
// rules: STN-170
// expect: not-stone
void through_address() {
  const char* text = "abc";
  const char** where = &text;
  std::cout << *where << text << '\n';
}

// typeid compared: two std::type_info asked, not text (STN-212).
// rules: STN-170, STN-212
// expect: stone: assuming
bool same_type(int a, long b) { return typeid(a) == typeid(b); }

// Reading p[0] observes the same loan as *p.
// rules: STN-18, STN-62
// expect: stone: assuming
char first_c_str(std::string& s) {
  const char* p = s.c_str();
  char c = p[0];
  s.clear();
  return c;
}

// rules: STN-18, STN-62
// expect: stone: assuming
char first_data(std::string& s) {
  const char* p = s.data();
  char c = (p[0]);
  s.clear();
  return c;
}

// rules: STN-18, STN-62
// expect: not-stone: loans: changes 's' while 'p' borrows 's[*]'
char after_clear(std::string& s) {
  const char* p = s.c_str();
  s.clear();
  return p[0];
}

// rules: STN-18, STN-62
// expect: stone: assuming
char changed_source(std::string& s, std::string& t) {
  const char* p = s.c_str();
  p = t.data();
  s.clear();
  return p[0];
}

// rules: STN-18, STN-62
// expect: not-stone: loans: changes 't' while 'p' borrows 't[*]'
char changed_source_cleared(std::string& s, std::string& t) {
  const char* p = s.c_str();
  p = t.data();
  t.clear();
  return p[0];
}

// rules: STN-18, STN-62
// expect: not-stone: loans: 'p' borrows 's[*]', which goes out of scope
char expired_data(std::string& initial) {
  const char* p = initial.c_str();
  {
    std::string s = "abc";
    p = s.data();
  }
  return p[0];
}

// A constant index other than zero is read like *(p + k) too; whether it
// is inside is Silver's question.
// rules: STN-18
// expect: stone: assuming
char second_char(std::string& s) { return s.c_str()[1]; }

// rules: STN-18
// expect: not-stone: unsupported expression: ArraySubscriptExpr on a pointer
char unknown_text(const char* p) { return p[0]; }

// data() of an empty view may be null, as for *s.data().
// rules: STN-18, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
char view_first(std::string_view s) { return s.data()[0]; }

// rules: STN-18
// expect: not-stone: unsupported expression: ArraySubscriptExpr on a pointer
char reassigned_view(std::string& s, std::string_view v) {
  const char* p = s.data();
  p = v.data();
  return p[0];
}

// rules: STN-18
// expect: not-stone: unsupported expression: ArraySubscriptExpr on a pointer
void write_data(std::string& s) { s.data()[0] = 'x'; }

// rules: STN-18, STN-62
// expect: stone: assuming
char empty_string_data() {
  std::string s;
  const char* p = s.data();
  return p[0];
}

// rules: STN-18
// expect: not-stone: unsupported expression: ArraySubscriptExpr on a pointer
char variable_index(std::string& s, unsigned i) { return s.data()[i]; }

// rules: STN-18, STN-20
// expect: stone: assuming
char direct_data(std::string& s) { return s.data()[0]; }

// rules: STN-18, STN-62
// expect: not-stone: loans: changes 's' while 'p' borrows 's[*]'
char replace_owner(std::string& s) {
  const char* p = s.data();
  s = "new";
  return p[0];
}
