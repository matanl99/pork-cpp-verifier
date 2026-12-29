// std-trust: builtin
// The Filesystem TS path (std::experimental::filesystem::path) is written to
// a stream as std::quoted(p.string()), like std::filesystem::path
// (STN-170). Only the output: the TS's file system operations stay
// untrusted.
#include <experimental/filesystem>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>

namespace tsfs = std::experimental::filesystem;

// rules: STN-170
// expect: stone: assuming output std::cout
void show_ts_path(const tsfs::path& p) { std::cout << "path " << p << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout
void show_ts_text(const tsfs::path& p) {
  std::ostringstream text;
  text << p;
  std::cout << text.str() << '\n';
}

// rules: STN-170
// expect: stone: assuming output std::cout
void show_std_path(const std::filesystem::path& p) { std::cout << p << '\n'; }

// The file system itself is not read.
// rules: STN-170
// expect: not-stone: calls 'std::experimental::filesystem::canonical' with no definition
void show_canonical(const tsfs::path& p) { std::cout << tsfs::canonical(p) << '\n'; }

// rules: STN-170
// expect: not-stone: calls 'std::experimental::filesystem::current_path' with no definition
void show_current() { std::cout << tsfs::current_path() << '\n'; }
