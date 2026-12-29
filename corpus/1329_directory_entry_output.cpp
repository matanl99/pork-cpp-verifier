// std-trust: builtin
// [fs.dir.entry.io]: `os << d` writes d.path() as a path is written; it asks
// the file system nothing (STN-170).
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <system_error>

namespace files = std::filesystem;

// rules: STN-170
// expect: stone: assuming output std::cout
void show_entry(const files::directory_entry& entry) { std::cout << "entry " << entry << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout
void show_entry_text(const files::directory_entry& entry) {
  std::ostringstream text;
  text << entry;
  std::cout << text.str().size() << '\n';
}

// Listing a directory reads the file system under STN-174's assumption; the
// entries are then written as paths.
// rules: STN-170, STN-174
// expect: stone: assuming filesystem: no race
void list_names(const files::path& dir) {
  std::error_code ec;
  for (const files::directory_entry& entry : files::directory_iterator(dir, ec)) std::cout << entry << '\n';
}

// An entry held in a field of the program's class.
struct Named {
  files::directory_entry entry;
};

// rules: STN-170
// expect: stone: assuming output std::cout
void show_named(const Named& n) { std::cout << n.entry << '\n'; }

// A class of the program derived from the entry: std's inserter takes the
// entry by const reference, so the base's path() is written and no code of
// the program runs (directory_entry is not polymorphic).
struct Tagged : files::directory_entry {
  int tag = 0;
};

// rules: STN-170
// expect: stone: assuming output std::cout
void show_tagged(const Tagged& t) { std::cout << t << '\n'; }
