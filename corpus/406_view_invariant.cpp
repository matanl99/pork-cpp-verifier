// F-30 (STN-173): en egen vytyp (`view U S`) får bara indexera och flytta
// sitt pekarfält med S:s egna uttryck, och fälten ändras bara i S:s former.
// Då betyder antagandet `view U S` exakt S:s förvillkor: anroparen som
// håller sig inom size() håller sig inom bufferten.
// std-trust: builtin

#include <cstddef>
#include <string>

namespace inv {

class Good {
 public:
  Good() = default;
  // rules: STN-173
  // expect: stone
  Good(const char* p, std::size_t n) : data_(p), size_(n) {}
  // rules: STN-173
  // expect: stone: assuming std::basic_string::data, std::basic_string::size
  explicit Good(const std::string& s) : data_(s.data()), size_(s.size()) {}
  // rules: STN-173
  // expect: stone
  std::size_t size() const { return size_; }
  // rules: STN-173
  // expect: stone
  std::size_t length() const { return size_; }
  // rules: STN-173
  // expect: stone
  bool empty() const { return size_ == 0; }
  // rules: STN-173
  // expect: stone
  const char* data() const { return data_; }
  // rules: STN-173
  // expect: stone: assuming view inv::Good std::basic_string_view
  const char& operator[](std::size_t i) const { return data_[i]; }
  // rules: STN-173
  // expect: stone: assuming view inv::Good std::basic_string_view
  const char& front() const { return data_[0]; }
  // rules: STN-173
  // expect: stone: assuming view inv::Good std::basic_string_view
  const char& back() const { return data_[size_ - 1]; }
  // rules: STN-173
  // expect: stone: assuming view inv::Good std::basic_string_view
  void remove_prefix(std::size_t n) {
    data_ += n;
    size_ -= n;
  }
  // rules: STN-173
  // expect: stone
  void remove_suffix(std::size_t n) { size_ -= n; }
  // Inte i S: läser bara, och anropar S:s medlemmar.
  // rules: STN-173
  // expect: stone: assuming view inv::Good std::basic_string_view
  bool starts_with(char c) const { return !empty() && front() == c; }

 private:
  const char* data_ = nullptr;
  std::size_t size_ = 0;
};

// rules: STN-173
// expect: stone: assuming
char last_of(const std::string& s) {
  const Good v(s);
  return v.empty() ? '\0' : v.back();
}

// rules: STN-173
// expect: stone: assuming
char after_prefix(const std::string& s) {
  Good v(s);
  if (v.size() < 2) return '\0';
  v.remove_prefix(1);
  v.remove_suffix(1);
  return v[0];
}

// Ett annat index än parametern.
class BadIndex {
 public:
  // rules: STN-173
  // expect: stone
  BadIndex(const char* p, std::size_t n) : data_(p), size_(n) {}
  // rules: STN-173
  // expect: stone
  std::size_t size() const { return size_; }
  // rules: STN-173
  // expect: not-stone: unsupported expression: ArraySubscriptExpr
  char operator[](std::size_t i) const { return data_[i + size_]; }

 private:
  const char* data_ = nullptr;
  std::size_t size_ = 0;
};

// front() som inte är data_[0].
class BadFront {
 public:
  // rules: STN-173
  // expect: stone
  BadFront(const char* p, std::size_t n) : data_(p), size_(n) {}
  // rules: STN-173
  // expect: not-stone: unsupported expression: ArraySubscriptExpr
  char front() const { return data_[size_]; }

 private:
  const char* data_ = nullptr;
  std::size_t size_ = 0;
};

// remove_prefix åt fel håll.
class BadPrefix {
 public:
  // rules: STN-173
  // expect: stone
  BadPrefix(const char* p, std::size_t n) : data_(p), size_(n) {}
  // rules: STN-173
  // expect: not-stone: 'remove_prefix' of the view type BadPrefix changes
  void remove_prefix(std::size_t n) {
    data_ -= n;
    size_ += n;
  }

 private:
  const char* data_ = nullptr;
  std::size_t size_ = 0;
};

// remove_prefix som flyttar pekaren men inte minskar storleken.
class HalfPrefix {
 public:
  // rules: STN-173
  // expect: stone
  HalfPrefix(const char* p, std::size_t n) : data_(p), size_(n) {}
  // rules: STN-173
  // expect: not-stone: 'remove_prefix' of the view type HalfPrefix changes 'data_'
  void remove_prefix(std::size_t n) { data_ += n; }

 private:
  const char* data_ = nullptr;
  std::size_t size_ = 0;
};

// En konstruktor som säger att vyn är större än bufferten.
class BadCtor {
 public:
  // rules: STN-173
  // expect: not-stone: 'BadCtor' of the view type BadCtor initializes 'data_' and 'size_' otherwise than S's constructors
  BadCtor(const char* p, std::size_t n) : data_(p), size_(n + 8) {}

 private:
  const char* data_ = nullptr;
  std::size_t size_ = 0;
};

// En medlem utanför S som ändrar storleken.
class BadGrow {
 public:
  // rules: STN-173
  // expect: stone
  BadGrow(const char* p, std::size_t n) : data_(p), size_(n) {}
  // rules: STN-173
  // expect: not-stone: 'grow' of the view type BadGrow changes 'size_'
  void grow() { size_ += 8; }

 private:
  const char* data_ = nullptr;
  std::size_t size_ = 0;
};

// size() som inte är fältet.
class BadSize {
 public:
  // rules: STN-173
  // expect: stone
  BadSize(const char* p, std::size_t n) : data_(p), size_(n) {}
  // rules: STN-173
  // expect: not-stone: 'size' of the view type BadSize does not return 'size_'
  std::size_t size() const { return size_ + 1; }

 private:
  const char* data_ = nullptr;
  std::size_t size_ = 0;
};

// Indexparametern ändras före indexeringen.
class BadParam {
 public:
  // rules: STN-173
  // expect: stone
  BadParam(const char* p, std::size_t n) : data_(p), size_(n) {}
  // rules: STN-173
  // expect: not-stone: 'operator[]' of the view type BadParam changes its parameter 'i'
  char operator[](std::size_t i) const {
    i += 1;
    return data_[i];
  }

 private:
  const char* data_ = nullptr;
  std::size_t size_ = 0;
};

// empty() som inte är size_ == 0.
class BadEmpty {
 public:
  // rules: STN-173
  // expect: stone
  BadEmpty(const char* p, std::size_t n) : data_(p), size_(n) {}
  // rules: STN-173
  // expect: not-stone: 'empty' of the view type BadEmpty is not 'size_' == 0
  bool empty() const { return size_ < 2; }

 private:
  const char* data_ = nullptr;
  std::size_t size_ = 0;
};

// rules: STN-173
// expect: not-stone: calls non-stone 'inv::BadIndex::operator[]'
char index_bad(const std::string& s) {
  const BadIndex v(s.data(), s.size());
  return v.size() > 0 ? v[0] : '\0';
}

// rules: STN-173
// expect: not-stone: calls non-stone 'inv::BadGrow::grow'
void grow_bad(const std::string& s) {
  BadGrow v(s.data(), s.size());
  v.grow();
}

}  // namespace inv

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"inv::last_of", [] { return (inv::last_of("abc") == 'c' && inv::last_of("") == '\0') ? 0 : 1; }},
    {"inv::after_prefix", [] { return (inv::after_prefix("abc") == 'b' && inv::after_prefix("a") == '\0') ? 0 : 1; }},
    {"inv::index_bad", [] { return inv::index_bad(std::string(40, 'x')) == 'y' ? 1 : 0; }})
#endif
