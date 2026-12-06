// std-trust: builtin
//
// STN-174 (STN-4): std::filesystem::path är en värdetyp som äger sin text,
// som std::string. c_str() och native() lånar sökvägen; lånemodellen följer
// lånet. En strängliteral till path kopieras in.

#include <cstddef>
#include <filesystem>
#include <string>
#include <utility>

// En tabellkatalog: fält, värdeparameter, std::move.
class TableDirectory {
 public:
  // rules: STN-174, STN-4
  // expect: stone: assuming std::filesystem::path::path, type std::filesystem::path
  explicit TableDirectory(std::filesystem::path directory) : directory_(std::move(directory)) {}

  // rules: STN-174
  // expect: stone: assuming std::filesystem::operator/, std::filesystem::path::path, std::operator+, std::to_string, type std::allocator, type std::basic_string, type std::char_traits, type std::filesystem::path
  std::filesystem::path file_for(const int year, const int number) const {
    return directory_ / (std::to_string(year) + "-" + std::to_string(number) + ".txt");
  }

  // rules: STN-174
  // expect: stone: assuming std::filesystem::path::string, type std::allocator, type std::basic_string, type std::char_traits, type std::filesystem::path
  std::string describe() const { return directory_.string(); }

 private:
  std::filesystem::path directory_;
};

// rules: STN-174
// expect: stone: assuming std::filesystem::path::filename, std::filesystem::path::string
std::string name_of(const std::filesystem::path& p) { return p.filename().string(); }

// rules: STN-174
// expect: stone: assuming std::filesystem::path::path, std::filesystem::path::replace_extension, type std::allocator, type std::basic_string, type std::char_traits, type std::filesystem::path
std::filesystem::path with_extension(std::filesystem::path p, const std::string& ext) {
  p.replace_extension(ext);
  return p;
}

// rules: STN-174
// expect: stone: assuming std::filesystem::path::operator/=, type std::allocator, type std::basic_string, type std::char_traits, type std::filesystem::path
void append(std::filesystem::path& p, const std::string& part) { p /= part; }

// rules: STN-174
// expect: stone: assuming std::filesystem::__cxx11::operator==, std::filesystem::path::filename, type std::filesystem::path
bool same_file_name(const std::filesystem::path& a, const std::filesystem::path& b) {
  return a.filename() == b.filename();
}

// En literal kopieras in i sökvägen.
// rules: STN-174
// expect: stone: assuming std::filesystem::path::operator/=, std::filesystem::path::path, std::filesystem::path::replace_extension, type std::filesystem::path
std::filesystem::path config_file(const std::filesystem::path& dir) {
  std::filesystem::path p = dir;
  p /= "config";
  p.replace_extension(".txt");
  return p;
}

// c_str() lånar p; p ändras medan lånet används.
// rules: STN-174, STN-62
// expect: not-stone: loans: changes 'p' while 'c' borrows
char dangling_c_str(std::filesystem::path p, const std::string& more) {
  const char* c = p.c_str();
  p /= more;
  return *c;
}

// native() ger en referens in i p.
// rules: STN-174, STN-62
// expect: not-stone: loans: changes 'p' while 'n' borrows
std::size_t dangling_native(std::filesystem::path p, const std::filesystem::path& q) {
  const std::string& n = p.native();
  p = q;
  return n.size();
}

// rules: STN-174, STN-62
// expect: not-stone: loans: returns a loan of 'p
const char* escaped_c_str() {
  const std::filesystem::path p("a/b");
  return p.c_str();
}

// c_str() medan p inte ändras.
// rules: STN-174, STN-62
// expect: stone: assuming std::filesystem::path::c_str, std::filesystem::path::empty, type std::filesystem::path
char first_char(const std::filesystem::path& p) {
  const char* c = p.c_str();
  return p.empty() ? '\0' : *c;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"TableDirectory::file_for", [] { return TableDirectory("t").file_for(2026, 1) == std::filesystem::path("t/2026-1.txt") ? 0 : 1; }},
    {"TableDirectory::describe", [] { return TableDirectory("t").describe() == "t" ? 0 : 1; }},
    {"name_of", [] { return name_of("a/b.txt") == "b.txt" ? 0 : 1; }},
    {"with_extension", [] { return with_extension("a/b.txt", ".md") == std::filesystem::path("a/b.md") ? 0 : 1; }},
    {"append", [] { std::filesystem::path p("a"); append(p, "b"); return p == std::filesystem::path("a/b") ? 0 : 1; }},
    {"same_file_name", [] { return same_file_name("x/f", "y/f") && !same_file_name("x/f", "x/g") ? 0 : 1; }},
    {"config_file", [] { return config_file("d") == std::filesystem::path("d/config.txt") ? 0 : 1; }},
    {"first_char", [] { return first_char("ab") == 'a' && first_char("") == '\0' ? 0 : 1; }})
#endif
