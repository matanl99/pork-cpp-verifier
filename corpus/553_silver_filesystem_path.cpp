// pork-args: --silver
//
// SLV-116: std::filesystem::path is translated as its text, a bounded char
// sequence. A path can be held, copied and returned; no path operation is
// translated yet.

// std-trust: builtin
#include <filesystem>
#include <utility>

class Settings {
 public:
  // A class with a path member: the other members can be proved.
  // rules: SLV-116
  // expect: silver: assuming std::filesystem::path size <= 16, type std::filesystem::path
  bool verbose() const { return verbose_; }

  // rules: SLV-116
  // expect: stone: not silver: arithmetic overflow on signed +
  int next_level() const { return level_ + 1; }

  // rules: SLV-116
  // expect: silver: assuming std::filesystem::path size <= 16, type std::filesystem::path
  std::filesystem::path log_file() const { return log_file_; }

  // Assignment is a path operation.
  // rules: SLV-116
  // expect: stone: not silver: cannot translate to C: call to trusted member function 'std::filesystem::path::operator='
  void set_log_file(std::filesystem::path p) { log_file_ = std::move(p); }

 private:
  std::filesystem::path log_file_;
  bool verbose_ = false;
  int level_ = 0;
};

// rules: SLV-116
// expect: silver: assuming std::filesystem::path size <= 16, type std::filesystem::path
std::filesystem::path same(const std::filesystem::path& p) { return p; }

// An explicit construction is a path operation.
// rules: SLV-116
// expect: stone: not silver: cannot translate to C: constructor of std::filesystem::path
std::filesystem::path kept(std::filesystem::path p) { return std::filesystem::path(std::move(p)); }

// rules: SLV-116
// expect: stone: not silver: cannot translate to C: call to trusted member function 'std::filesystem::path::empty'
bool is_empty(const std::filesystem::path& p) { return p.empty(); }

// rules: SLV-116
// expect: stone: not silver: cannot translate to C: constructor of std::filesystem::path
std::filesystem::path child(const std::filesystem::path& p) { return p / "x"; }

// rules: SLV-116
// expect: stone: not silver: no contract for 'std::filesystem::__cxx11::operator=='
bool equal(const std::filesystem::path& a, const std::filesystem::path& b) { return a == b; }
