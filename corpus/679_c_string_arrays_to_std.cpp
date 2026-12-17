// STN-170: a char array whose text Stone knows to be terminated (one
// initialised from an ordinary string literal, or a `const char (&)[N]`
// parameter that every caller gives such text) may decay to a `const
// char*` handed directly to std's functions that read a C string up to its
// terminator: the constructors of std::string and std::string_view, append,
// assign, compare, find, starts_with and the comparison and concatenation
// operators; or to a `const char*` parameter of the program's own. The
// pointer is not kept and not stepped, and a count after it (`s, n`) reads
// n characters, not up to the terminator: those stay rejected.
// std-trust: builtin

#include <cstddef>
#include <string>
#include <string_view>

// A pack of literals compared to a string: each element is a C string
// that every caller must give.
// rules: STN-170
// expect: stone: requires C string 'names'
template <typename... Names> bool one_of(const std::string& word, const Names&... names) {
  return ((word == names) || ...);
}

// rules: STN-170
// expect: stone: assuming
bool is_yes(const std::string& word) { return one_of(word, "yes", "y", "on"); }

// A view of the caller's literal, returned: the loan is of the parameter.
// rules: STN-170
// expect: stone: requires C string 'text'
template <std::size_t N> std::string_view view_of(const char (&text)[N]) {
  return std::string_view(text);
}

// rules: STN-170
// expect: stone: assuming
std::size_t title_size() { return view_of("Report").size(); }

// A local array from a literal, read as a C string.
// rules: STN-170
// expect: stone: assuming
std::string labelled(const std::string& value) {
  const char label[] = "value: ";
  std::string out(label);
  out.append(value);
  return out;
}

// Written only before its terminator: still terminated.
// rules: STN-170
// expect: stone: assuming
bool matches_code(const std::string& code, bool upper) {
  char pattern[] = "ab-1";
  if (upper) {
    pattern[0] = 'A';
    pattern[1] = 'B';
  }
  return code == pattern;
}

// Passed on to a `const char*` parameter of the program's own.
// rules: STN-170
// expect: stone: assuming
std::string prefixed(const char* prefix, const std::string& rest) { return std::string(prefix) + rest; }

// rules: STN-170
// expect: stone: assuming
std::string version_line(const std::string& version) {
  const char head[] = "version ";
  return prefixed(head, version);
}

// rules: STN-170
// expect: stone: assuming
std::size_t find_colon(const std::string& line) {
  const char sep[] = ":";
  return line.find(sep, 0);
}

// Not terminated: the array is not initialised from a literal.
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
bool equals_raw(const std::string& word) {
  const char letters[3] = {'a', 'b', 'c'};
  return word == letters;
}

// The terminator written over.
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
bool equals_overwritten(const std::string& word) {
  char letters[] = "ab";
  letters[2] = 'c';
  return word == letters;
}

// A count after the pointer reads that many characters, not up to the
// terminator.
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
std::string first_letters(const std::string& rest) {
  const char head[] = "abcdef";
  return std::string(head, 3) + rest;
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
std::size_t find_counted(const std::string& line) {
  const char sep[] = "::";
  return line.find(sep, 0, 2);
}

// The pointer kept.
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
const char* first_of(const char (&text)[4]) { return text; }

// A caller that gives an array without a known terminator.
// rules: STN-170
// expect: not-stone: argument 1 of the call to 'view_of<3UL>' must be a C string whose source Stone knows
std::size_t raw_size() {
  const char letters[3] = {'x', 'y', 'z'};
  return view_of(letters).size();
}

// A view of a local array returned: the loan model rejects it.
// rules: STN-170
// expect: not-stone: loans: returns a loan of 'name[*]', which does not outlive the function
std::string_view local_view() {
  const char name[] = "local";
  return std::string_view(name);
}
