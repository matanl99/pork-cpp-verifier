// P-60 (STN-172): en strängliteral, eller en constexpr-pekare till en, som
// startvärde för ett `const char*`-fält. Pekaren lånar statiskt minne som
// lever hela programmet och aldrig ändras.
// std-trust: builtin

#include <cstddef>
#include <string>

namespace lit {

// Som leveldb::Slice.
class Slice {
 public:
  // rules: STN-172, STN-173
  // expect: stone
  Slice() : data_(""), size_(0) {}
  // rules: STN-173
  // expect: stone
  Slice(const char* d, std::size_t n) : data_(d), size_(n) {}
  // rules: STN-173
  // expect: stone
  std::size_t size() const { return size_; }

 private:
  const char* data_;
  std::size_t size_;
};

// Som Catch::StringRef: en constexpr tom sträng.
class StrRef {
 public:
  // rules: STN-172, STN-173
  // expect: stone
  StrRef() = default;
  // rules: STN-173
  // expect: stone
  std::size_t size() const { return m_size; }

 private:
  static constexpr const char* const s_empty = "";
  const char* m_start = s_empty;
  std::size_t m_size = 0;
};

// Ett aggregat med ett standardvärde.
struct Name {
  const char* text = "none";
  int len = 4;
};

// En constexpr-pekare som inte är en literal.
struct Table {
  static constexpr char cells[3] = {'a', 'b', 'c'};
  static constexpr const char* const first = cells;
  const char* p = first;
};

// rules: STN-172
// expect: stone
std::size_t empty_slice() {
  const Slice s;
  return s.size();
}

// rules: STN-172
// expect: stone
std::size_t empty_ref() {
  const StrRef r;
  return r.size();
}

// rules: STN-172
// expect: stone
int name_len() {
  const Name n;
  return n.len;
}

// Pekaren läses efter konstruktionen: målet lever hela programmet.
// rules: STN-172
// expect: stone
char first_char() {
  const Name n;
  return n.text != nullptr ? *n.text : '\0';
}

// En lokal array: lånet följer arrayen.
// rules: STN-172
// expect: not-stone: unsupported cast: ArrayToPointerDecay
Slice local_array() {
  const char buf[4] = {'a', 'b', 'c', '\0'};
  return Slice(buf, 3);
}

// rules: STN-172
// expect: not-stone: uses variable 'lit::Table::first' with static storage
int table_first() {
  const Table t;
  return t.p != nullptr ? 1 : 0;
}

// Utanför ett fälts startvärde är en literal ingen pekare.
// rules: STN-172
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int local_pointer() {
  const char* p = "abc";
  return p != nullptr ? 1 : 0;
}

}  // namespace lit

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"lit::empty_slice", [] { return lit::empty_slice() == 0 ? 0 : 1; }},
    {"lit::empty_ref", [] { return lit::empty_ref() == 0 ? 0 : 1; }},
    {"lit::name_len", [] { return lit::name_len() == 4 ? 0 : 1; }},
    {"lit::first_char", [] { return lit::first_char() == 'n' ? 0 : 1; }})
#endif
