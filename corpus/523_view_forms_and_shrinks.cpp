// STN-173: forms in a user view type that do what S does (a
// defaulted copy, a read through a conditional operator, remove_suffix
// under another name), and the precondition n <= size() that every
// remove_prefix and remove_suffix leaves in the caller's verdict, for
// std::basic_string_view as for a user view.
// std-trust: builtin
#include <cstddef>
#include <string_view>

class Span {
 public:
  // rules: STN-173
  // expect: stone
  Span(const char* d, std::size_t n) : chars_(d), count_(n) {}
  // rules: STN-173
  // expect: stone
  Span(const Span&) = default;
  // rules: STN-173
  // expect: stone
  Span& operator=(const Span&) = default;
  // rules: STN-173
  // expect: stone
  std::size_t size() const { return count_; }
  // rules: STN-173
  // expect: stone: assuming view Span std::basic_string_view
  char operator[](std::size_t i) const { return chars_[i]; }
  // rules: STN-173
  // expect: stone
  std::size_t shorter(const Span& other) const { return count_ < other.count_ ? count_ : other.count_; }
  // rules: STN-173
  // expect: stone
  void drop_one() { --count_; }
  // rules: STN-173
  // expect: stone
  void drop(std::size_t k) { count_ -= k; }
  // rules: STN-173
  // expect: not-stone: 'grow' of the view type Span changes 'count_'
  void grow(std::size_t k) { count_ += k; }
  // rules: STN-173
  // expect: not-stone: 'pick' of the view type Span changes 'count_'
  void pick(bool first, std::size_t& other) { (first ? count_ : other) = 64; }

 private:
  const char* chars_;
  std::size_t count_;
};

// Not a view: what the state holds may be a field of *this (a size_t), so
// storing it is a possible self-reference (STN-92).
class Meter {
 public:
  struct Mark {
    const std::size_t* at;
    std::size_t taken;
  };
  // rules: STN-92
  // expect: not-stone: loans: stores a loan of 'what 'm' holds[*]' in '*this.at_', which may be the same object
  void restore(const Mark& m) {
    at_ = m.at;
    taken_ = m.taken;
  }

 private:
  const std::size_t* at_ = nullptr;
  std::size_t taken_ = 0;
};

// rules: STN-173
// expect: stone: assuming view Span std::basic_string_view
char copied_first(const Span& s) {
  Span c = s;
  c = s;
  return c.size() > 0 ? c[0] : '\0';
}

// rules: STN-173
// expect: stone: assuming precondition Span::drop_one: 1 <= size(), view Span std::basic_string_view
char last_but_one(const char* text, std::size_t n) {
  Span s(text, n);
  if (s.size() < 2) return '\0';
  s.drop_one();
  return s[s.size() - 1];
}

// The precondition is what keeps this from reading past the end.
// rules: STN-173
// expect: stone: assuming precondition Span::drop_one: 1 <= size()
char drop_empty() {
  Span s("", 0);
  s.drop_one();
  return s.size() > 5 ? s[5] : '\0';
}

// rules: STN-173
// expect: stone: assuming precondition Span::drop: k <= size()
char drop_many() {
  Span s("abc", 3);
  s.drop(4);
  return s.size() > 5 ? s[5] : '\0';
}

// rules: STN-35
// expect: stone: assuming precondition std::basic_string_view::remove_suffix: n <= size()
char std_suffix_empty() {
  std::string_view v("", 0);
  v.remove_suffix(1);
  return v.size() > 5 ? v[5] : '\0';
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
 {"copied_first", [] { return copied_first(Span("ab", 2)) == 'a' ? 0 : 1; }},
 {"last_but_one", [] { return last_but_one("abc", 3) == 'b' ? 0 : 1; }},
 {"drop_empty", [] { return drop_empty() == 'x' ? 1 : 0; }},
 {"drop_many", [] { return drop_many() == 'x' ? 1 : 0; }},
 {"std_suffix_empty", [] { return std_suffix_empty() == 'x' ? 1 : 0; }})
#endif
