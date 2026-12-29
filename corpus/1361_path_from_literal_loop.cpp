// std-trust: builtin
// STN-35: a std::filesystem::path made by std's constructor, with the
// default format, from each string literal of a range-for.
#include <cstddef>
#include <filesystem>
#include <string>

// rules: STN-35
// expect: stone: type std::filesystem::path
std::size_t stems() {
  std::size_t total = 0;
  for (const char* name : {"docs/readme.md", "notes"}) total += std::filesystem::path(name).stem().native().size();
  return total;
}

// rules: STN-35
// expect: stone: type std::filesystem::path
std::size_t filename_size(const std::filesystem::path& where) { return where.filename().native().size(); }

// rules: STN-35
// expect: stone: type std::filesystem::path
std::size_t filenames() {
  std::size_t total = 0;
  for (const std::filesystem::path where : {"src/main.cpp", "build"}) total += filename_size(where);
  return total;
}

// A local path in the body.
// rules: STN-35
// expect: stone: type std::filesystem::path
std::size_t extensions() {
  std::size_t total = 0;
  for (const char* name : {"a.txt", "b"}) {
    std::filesystem::path file(name);
    total += file.extension().native().size();
  }
  return total;
}

// --- Rejected ---

// Another format than the default.
// rules: STN-35
// expect: not-stone: a pointer from a list of literals must only be read (STN-35)
std::size_t native_format() {
  std::size_t total = 0;
  for (const char* name : {"a", "b"}) total += std::filesystem::path(name, std::filesystem::path::native_format).native().size();
  return total;
}

// A conversion of the program's own.
struct FirstLetter {
  // rules: STN-35
  // expect: not-stone: parameter 'text' has type const char *const &
  explicit FirstLetter(const char* const& text) : letter(text[0]) {}
  char letter;
};

// rules: STN-35
// expect: not-stone: a pointer from a list of literals must only be read (STN-35)
std::size_t own_conversion() {
  std::size_t total = 0;
  for (const char* name : {"ab", "c"}) total += static_cast<std::size_t>(FirstLetter(name).letter);
  return total;
}

// A reference to the temporary path's storage kept past the statement.
// rules: STN-35
// expect: not-stone: returns a reference that is not a field of *this or a const& parameter
const std::string& kept_native() {
  const std::string* kept = nullptr;
  for (const char* name : {"a", "b"}) kept = &std::filesystem::path(name).native();
  return *kept;
}

// A pointer moved past the literal's start first.
// rules: STN-35
// expect: not-stone: a pointer from a list of literals must only be read (STN-35)
std::size_t stepped() {
  std::size_t total = 0;
  for (const char* name : {"a/b", "c"}) {
    const char* rest = name;
    ++rest;
    total += std::filesystem::path(rest).native().size();
  }
  return total;
}
