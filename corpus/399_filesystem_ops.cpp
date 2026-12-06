// std-trust: builtin
//
// STN-174: anrop som rör filsystemet ger antagandet `filesystem: no race`
// ([fs.race.behavior]). Både med std::error_code& och de kastande
// överlagringarna. Katalogiteratorerna bara som intervallet i en range-for.

#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

// rules: STN-174
// expect: stone: assuming filesystem: no race, std::filesystem::exists, type std::filesystem::path
bool exists_check(const std::filesystem::path& p) { return std::filesystem::exists(p); }

// rules: STN-174
// expect: stone: assuming filesystem: no race
bool exists_ec(const std::filesystem::path& p) {
  std::error_code ec;
  const bool found = std::filesystem::exists(p, ec);
  return found && !ec;
}

// rules: STN-174
// expect: stone: assuming filesystem: no race
bool make_dirs(const std::filesystem::path& p) {
  std::error_code ec;
  std::filesystem::create_directories(p, ec);
  return !ec;
}

// rules: STN-174
// expect: stone: assuming filesystem: no race
std::uintmax_t size_or_zero(const std::filesystem::path& p) {
  std::error_code ec;
  const std::uintmax_t n = std::filesystem::file_size(p, ec);
  return ec ? 0 : n;
}

// rules: STN-174
// expect: stone: assuming filesystem: no race
std::vector<std::string> names_in(const std::filesystem::path& dir) {
  std::vector<std::string> names;
  std::error_code ec;
  for (const std::filesystem::directory_entry& e : std::filesystem::directory_iterator(dir, ec)) {
    names.push_back(e.path().filename().string());
  }
  return names;
}

// rules: STN-174
// expect: stone: assuming filesystem: no race
int count_dirs(const std::filesystem::path& dir) {
  int n = 0;
  std::error_code ec;
  for (const std::filesystem::directory_entry& e : std::filesystem::recursive_directory_iterator(dir, ec)) {
    if (e.is_directory()) ++n;
  }
  return n;
}

// Utan egen std::error_category: jämförelsen med std::errc godtas.
// rules: STN-174
// expect: stone: assuming filesystem: no race
bool is_missing(const std::filesystem::path& p) {
  std::error_code ec;
  const std::filesystem::file_status st = std::filesystem::status(p, ec);
  return st.type() == std::filesystem::file_type::not_found || ec == std::errc::no_such_file_or_directory;
}

// En sökväg utan filsystemsanrop ger inget antagande om filsystemet.
// rules: STN-174
// expect: stone: assuming std::filesystem::path::extension, std::filesystem::path::string, type std::allocator, type std::basic_string, type std::char_traits, type std::filesystem::path
std::string extension_of(const std::filesystem::path& p) { return p.extension().string(); }

// Kopior av en katalogiterator delar position.
// rules: STN-174
// expect: not-stone: local variable 'it' has type std::filesystem::directory_iterator
std::string copied_iterator(const std::filesystem::path& dir) {
  std::filesystem::directory_iterator it(dir);
  const std::filesystem::directory_iterator copy = it;
  ++it;
  return copy->path().string();
}

// rules: STN-174
// expect: not-stone: local variable 'it' has type std::filesystem::directory_iterator
bool first_is_dir(const std::filesystem::path& dir) {
  std::filesystem::directory_iterator it(dir);
  return it != std::filesystem::directory_iterator() && it->is_directory();
}

// En iterator som parameter är ingen värdetyp.
// rules: STN-174
// expect: not-stone: parameter 'it' has type const std::filesystem::directory_iterator &
int count_from(const std::filesystem::directory_iterator& it) {
  int n = 0;
  for (const std::filesystem::directory_entry& e : it) {
    (void)e;
    ++n;
  }
  return n;
}

// Bara byggd i intervalluttrycket, inte ett anrop som returnerar en.
// rules: STN-174
// expect: not-stone: range-for over a directory_iterator that is not constructed in the range expression
int count_begun(const std::filesystem::path& dir) {
  int n = 0;
  for (const std::filesystem::directory_entry& e : std::filesystem::begin(std::filesystem::directory_iterator(dir))) {
    (void)e;
    ++n;
  }
  return n;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"exists_check", [] { return exists_check("/") && !exists_check("/pork-no-such-file") ? 0 : 1; }},
    {"exists_ec", [] { return exists_ec("/") && !exists_ec("/pork-no-such-file") ? 0 : 1; }},
    {"size_or_zero", [] { return size_or_zero("/pork-no-such-file") == 0 ? 0 : 1; }},
    {"names_in", [] { return names_in("/pork-no-such-file").empty() ? 0 : 1; }},
    {"count_dirs", [] { return count_dirs("/pork-no-such-file") == 0 ? 0 : 1; }},
    {"is_missing", [] { return is_missing("/pork-no-such-file") && !is_missing("/") ? 0 : 1; }},
    {"extension_of", [] { return extension_of("a/b.txt") == ".txt" ? 0 : 1; }})
#endif
