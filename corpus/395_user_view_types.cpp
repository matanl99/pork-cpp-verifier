// std-trust: builtin
//
// STN-173 (P-58): egna vytyper som std-vyer. Trust-filen har
// `view lib::Slice std::basic_string_view`, `view lib::Vector std::span`,
// `view lib::BasicView std::basic_string_view` (en klassmall) och
// `view lib::SelfView std::span`. Alla medlemmar analyseras; bara i en medlem
// med S:s namn och form får det egna pekarfältet indexeras och flyttas, och
// den medlemmens dom bär antagandet `view U S`. lib::Marked är märkt
// [[gsl::Pointer]] utan rad: ingen vy.

#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

namespace lib {

class Slice {
 public:
  // rules: STN-173
  // expect: stone
  Slice() : data_(nullptr), size_(0) {}
  // rules: STN-173
  // expect: stone
  Slice(const char* d, std::size_t n) : data_(d), size_(n) {}
  // Finns inte i S: analyseras som vanligt (STN-172 gör pekarfältet till ett lån).
  // rules: STN-173, STN-172
  // expect: stone: assuming std::basic_string::data, std::basic_string::size, type std::allocator, type std::basic_string, type std::char_traits
  Slice(const std::string& s) : data_(s.data()), size_(s.size()) {}  // NOLINT
  // rules: STN-173
  // expect: stone
  const char* data() const { return data_; }
  // rules: STN-173
  // expect: stone
  std::size_t size() const { return size_; }
  // rules: STN-173
  // expect: stone
  bool empty() const { return size_ == 0; }
  // Indexering av det egna fältet: antagandet att i är inom vyn.
  // rules: STN-173
  // expect: stone: assuming view lib::Slice std::basic_string_view
  char operator[](std::size_t i) const { return data_[i]; }
  // rules: STN-173
  // expect: stone: assuming view lib::Slice std::basic_string_view
  const char& front() const { return data_[0]; }
  // rules: STN-173
  // expect: stone: assuming view lib::Slice std::basic_string_view
  void remove_prefix(std::size_t n) {
    data_ += n;
    size_ -= n;
  }
  // Annan form än S:s size (en parameter): analyseras som vanligt.
  // rules: STN-173
  // expect: stone
  std::size_t size(int) const { return size_; }
  // Inte i S: indexering underkänns som vanligt.
  // rules: STN-39
  // expect: not-stone: unsupported expression: ArraySubscriptExpr
  char last() const { return data_[size_ - 1]; }
  // Inte i S: aritmetik underkänns som vanligt.
  // rules: STN-39
  // expect: not-stone: pointer arithmetic or ordering: +
  const char* end() const { return data_ + size_; }
  // I S, men kroppen är inte S:s: length() är precis `return size_;`.
  // rules: STN-173
  // expect: not-stone: 'length' of the view type Slice does not return 'size_'
  std::size_t length() const {
    std::puts("length");
    return size_;
  }

 private:
  const char* data_;
  std::size_t size_;
};

// Som double_conversion::Vector: en skrivbar vy som std::span<T>. Fälten är
// `T*`, som STN-172 inte godtar (bara `const T*`): medlemmarna kan inte
// analyseras, och vyn är ingen Stone-typ än (P-57b).
template <typename T>
class Vector {
 public:
  // rules: STN-172, STN-173
  // expect: not-stone: member of non-object type lib::Vector<int> (field 'start_' of lib::Vector<int> has type int *)
  Vector(T* d, int n) : start_(d), length_(n) {}
  // rules: STN-172, STN-173
  // expect: not-stone: member of non-object type lib::Vector<int> (field 'start_' of lib::Vector<int> has type int *)
  T& operator[](int i) const { return start_[i]; }

 private:
  T* start_;
  int length_;
};

template <typename Char>
class BasicView {
 public:
  // rules: STN-173
  // expect: stone
  BasicView(const Char* d, std::size_t n) : data_(d), size_(n) {}
  // rules: STN-173
  // expect: stone: assuming view lib::BasicView std::basic_string_view
  Char operator[](std::size_t i) const { return data_[i]; }

 private:
  const Char* data_;
  std::size_t size_;
};

// Granskarens view2.cpp: en konstruktor som pekar in i objektet självt.
class SelfView {
 public:
  // rules: STN-173, STN-172
  // expect: not-stone: 'SelfView' of the view type SelfView initializes 'data_' and 'size_' otherwise than S's constructors
  SelfView(const int* d, std::size_t n) : data_(reinterpret_cast<const int*>(&size_)), size_(n) { (void)d; }
  // rules: STN-173
  // expect: stone
  const int* data() const { return data_; }

 private:
  const int* data_ = nullptr;
  std::size_t size_ = 0;
};

class [[gsl::Pointer(char)]] Marked {
 public:
  // rules: STN-173
  // expect: stone
  Marked(const char* d, std::size_t n) : data_(d), size_(n) {}
  // Utan trust-rad ingen vy: indexering underkänns.
  // rules: STN-173
  // expect: not-stone: unsupported expression: ArraySubscriptExpr
  char operator[](std::size_t i) const { return data_[i]; }

 private:
  const char* data_;
  std::size_t size_;
};

}  // namespace lib

// rules: STN-173
// expect: stone: assuming view lib::Slice std::basic_string_view
char first(const lib::Slice& s) { return s.empty() ? '\0' : s[0]; }

// rules: STN-173
// expect: stone: assuming view lib::Slice std::basic_string_view
std::size_t by_value(lib::Slice s) {
  s.remove_prefix(s.empty() ? 0 : 1);
  return s.size();
}

// Konstruktorn lånar det den byggs av.
// rules: STN-173, STN-62
// expect: not-stone: loans: changes 's' while 'v' borrows
char grown(std::string s) {
  const char* p = s.data();
  const std::size_t n = s.size();
  const lib::Slice v(p, n);
  s += "0123456789012345678901234567890123456789";
  return v[0];
}

// En referens från front() lånar det vyn lånar.
// rules: STN-173, STN-62
// expect: not-stone: loans: changes 's' while
char front_after_change(std::string s) {
  if (s.empty()) return '\0';
  const char* p = s.data();
  const std::size_t n = s.size();
  const lib::Slice v(p, n);
  const char& c = v.front();
  s += "0123456789012345678901234567890123456789";
  return c;
}

// rules: STN-173, STN-62
// expect: not-stone: loans: returns a loan of 's
lib::Slice escaped() {
  const std::string s = "a string longer than the small buffer";
  return lib::Slice(s.data(), s.size());
}

// rules: STN-173
// expect: not-stone: calls non-stone
int write_through(std::vector<int>& v) {
  int* p = v.data();
  lib::Vector<int> w(p, 1);
  if (v.empty()) return 0;
  w[0] = 2;
  return 1;
}

// rules: STN-173
// expect: stone: assuming std::basic_string::data, std::basic_string::empty, std::basic_string::size, type std::allocator, type std::basic_string, type std::char_traits, view lib::BasicView std::basic_string_view
char template_view(const std::string& s) {
  const lib::BasicView<char> v(s.data(), s.size());
  return s.empty() ? '\0' : v[0];
}

// Granskarens escape: konstruktorn är inte Stone.
// rules: STN-173
// expect: not-stone: calls non-stone 'lib::SelfView::SelfView'
int escape(const int* p) {
  const lib::SelfView a(p, 1);
  const int* d = a.data();
  return d != nullptr ? *d : 0;
}

// rules: STN-173, STN-160
// expect: not-stone: loans: may store a loan of
void stored(std::vector<lib::Slice>& out) {
  const std::string s = "a string longer than the small buffer";
  out.push_back(lib::Slice(s.data(), s.size()));
}

// rules: STN-173
// expect: not-stone: calls non-stone 'lib::Marked::operator[]'
char marked(const std::string& s) {
  const lib::Marked m(s.data(), s.size());
  return s.empty() ? '\0' : m[0];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"first", [] { return first(lib::Slice("ab", 2)) == 'a' && first(lib::Slice()) == '\0' ? 0 : 1; }},
    {"by_value", [] { return by_value(lib::Slice("abc", 3)) == 2 && by_value(lib::Slice()) == 0 ? 0 : 1; }},
    {"template_view", [] { return template_view("xy") == 'x' && template_view("") == '\0' ? 0 : 1; }},
    {"grown", [] { return grown("abc") == 'a' ? 0 : 0; }},
    {"front_after_change", [] { return front_after_change("abc") == 'a' ? 0 : 0; }},
    {"escaped", [] { return escaped().size() == 0 ? 1 : 0; }},
    {"escape", [] { int x = 7; return escape(&x) == 7 ? 0 : 1; }})
#endif
