// STN-22: a constant with static storage whose value holds addresses, all of
// them into string literals. A literal is never written and lives until the
// program ends, so reading through the constant reaches nothing that can
// change. Any other address in the value keeps the constant out.

// std-trust: builtin
#include <cstddef>
#include <string_view>
using namespace std::string_view_literals;

constexpr std::string_view kName = "name";
constexpr std::string_view kNone;
constexpr std::string_view kSuffixed = "suffixed"sv;
inline constexpr std::string_view kBraced{"braced"};
const std::string_view kConstOnly = "const";
constexpr std::string_view kTable[] = {"a", "bb", "ccc"};
constexpr const char* kText = "text";
constexpr std::string_view kFromText{kText};

struct Entry {
  std::string_view name;
  int id;
};
constexpr Entry kEntry{"entry", 1};
constexpr Entry kEntries[] = {{"x", 1}, {"y", 2}};

struct Tagged {
  static constexpr std::string_view tag = "tag";
};

struct Label {
  const char* text;
  int n;
};
constexpr Label kLabel{"label", 2};

struct Initial {
  const char& first;
  int id;
};
constexpr Initial kInitial{"abc"[0], 42};

// rules: STN-22
// expect: stone: assuming type std::basic_string_view
std::size_t ok_size() { return kName.size(); }

// A reference field bound to a character of a literal.
// rules: STN-22
// expect: stone
char ok_reference_field() { return kInitial.first; }

// rules: STN-22
// expect: stone: assuming type std::basic_string_view
bool ok_empty() { return kNone.empty(); }

// rules: STN-22
// expect: stone: assuming type std::basic_string_view
std::size_t ok_suffixed() { return kSuffixed.size(); }

// rules: STN-22
// expect: stone: assuming type std::basic_string_view
std::size_t ok_braced() { return kBraced.size(); }

// rules: STN-22
// expect: stone: assuming type std::basic_string_view
std::size_t ok_const_only() { return kConstOnly.size(); }

// rules: STN-22
// expect: stone: assuming type std::basic_string_view
char ok_front() { return kName.empty() ? ' ' : kName.front(); }

// The copy borrows the literal, which outlives every caller.
// rules: STN-22
// expect: stone: assuming type std::basic_string_view
std::string_view ok_returned() { return kName; }

// rules: STN-22
// expect: stone: assuming type std::basic_string_view
std::string_view ok_copied() {
  std::string_view v = kName;
  return v.substr(0, 1);
}

// rules: STN-22
// expect: stone: assuming type std::basic_string_view
bool ok_compared(std::string_view s) { return s == kName; }

// rules: STN-22
// expect: stone: assuming type std::basic_string_view
std::size_t ok_element(std::size_t i) { return i < 3 ? kTable[i].size() : 0; }

// rules: STN-22
// expect: stone: assuming type std::basic_string_view
std::size_t ok_table_loop() {
  std::size_t n = 0;
  for (std::string_view s : kTable) n += s.size();
  return n;
}

// rules: STN-22
// expect: stone: assuming type std::basic_string_view
std::size_t ok_field() { return kEntry.name.size(); }

// rules: STN-22
// expect: stone: assuming type std::basic_string_view
std::size_t ok_element_field() { return kEntries[0].name.size(); }

// rules: STN-22
// expect: stone: assuming type std::basic_string_view
std::size_t ok_static_member() { return Tagged::tag.size(); }

// rules: STN-22
// expect: stone: assuming type std::basic_string_view
std::size_t ok_from_constant_pointer() { return kFromText.size(); }

// rules: STN-22
// expect: stone
int ok_pointer_field_unread() { return kLabel.n; }

// rules: STN-22, STN-99
// expect: stone: assuming type std::basic_string_view
std::size_t ok_static_local() {
  static constexpr std::string_view s = "local";
  return s.size();
}

// rules: STN-22, STN-99
// expect: stone: assuming type std::basic_string_view
std::string_view ok_static_local_returned() {
  static constexpr std::string_view s = "local";
  return s;
}

// rules: STN-22, STN-99
// expect: stone: assuming type std::basic_string_view
std::size_t ok_static_local_table() {
  static constexpr std::string_view t[] = {"a", "b"};
  std::size_t n = 0;
  for (std::string_view s : t) n += s.size();
  return n;
}

// ---- other addresses ----

char buffer[4] = "abc";
constexpr std::string_view kOverBuffer{buffer, 3};
constexpr char* kBufferPointer = buffer;
const std::string_view kThroughPointer{kBufferPointer, 3};
constexpr char kChars[] = "abc";
constexpr std::string_view kOverChars{kChars, 3};
std::string_view changing = "changing";
extern const std::string_view kElsewhere;

struct Writable {
  char* p;
};
constexpr Writable kWritable{buffer};

// The view reads a buffer that the program may write.
// rules: STN-22
// expect: not-stone: uses variable 'kOverBuffer' with static storage
std::size_t bad_over_buffer() { return kOverBuffer.size(); }

// The same buffer, reached through a constant pointer.
// rules: STN-22
// expect: not-stone: variable 'kThroughPointer' with static storage holds an address that does not point into a string literal (STN-22)
std::size_t bad_through_pointer() { return kThroughPointer.size(); }

// A constant array is not a literal: only literals are followed.
// rules: STN-22
// expect: not-stone: variable 'kOverChars' with static storage holds an address that does not point into a string literal (STN-22)
std::size_t bad_over_chars() { return kOverChars.size(); }

// rules: STN-22
// expect: not-stone: uses variable 'changing' with static storage
std::size_t bad_not_const() { return changing.size(); }

// Its value is not known here.
// rules: STN-22
// expect: not-stone: uses variable 'kElsewhere' with static storage
std::size_t bad_elsewhere() { return kElsewhere.size(); }

// rules: STN-22
// expect: not-stone: uses variable 'kWritable' with static storage
int bad_writable_field() { return kWritable.p == nullptr ? 0 : 1; }

char letter = 'a';
struct Aliased {
  const char& c;
};
constexpr Aliased kAliased{letter};
constexpr const char& kLiteralReference = "abc"[0];

// The reference field reaches a variable that the program may write.
// rules: STN-22
// expect: not-stone: uses variable 'kAliased' with static storage
char bad_reference_field() { return kAliased.c; }

// A reference with static storage is not followed, whatever it is bound to.
// rules: STN-22
// expect: not-stone: uses variable 'kLiteralReference' with static storage
char bad_reference_variable() { return kLiteralReference; }
