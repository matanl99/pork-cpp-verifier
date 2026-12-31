// pork-args: --silver
//
// SLV-237: the std::error_code overloads of the std::filesystem queries,
// and the operations on a path that read its text.

// std-trust: builtin
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>

// rules: SLV-237
// expect: silver: std::filesystem::path size <= 16
bool present(const std::filesystem::path& p) {
  std::error_code ec;
  return std::filesystem::exists(p, ec);
}

// On an error file_size gives (uintmax_t)-1: + 1 wraps to 0.
// rules: SLV-237
// expect: stone: not silver (error): division by zero
std::uintmax_t per_byte(const std::filesystem::path& p) {
  std::error_code ec;
  std::uintmax_t n = std::filesystem::file_size(p, ec);
  if (n == 0) return 0;
  return 4096 / (n + 1);
}

// ... unless the code is checked first.
// rules: SLV-237
// expect: silver: std::filesystem::path size <= 16
std::uintmax_t per_byte_checked(const std::filesystem::path& p) {
  std::error_code ec;
  std::uintmax_t n = std::filesystem::file_size(p, ec);
  if (ec || n == 0 || n > 1000000) return 0;
  return 4096 / (n + 1);
}

// The code is any value, 0 too.
// rules: SLV-237
// expect: stone: not silver (error): division by zero
int per_code(const std::filesystem::path& p) {
  std::error_code ec;
  (void)std::filesystem::is_directory(p, ec);
  return 100 / ec.value();
}

// rules: SLV-237
// expect: silver: std::filesystem::path size <= 16
unsigned long per_char(const std::filesystem::path& p) {
  if (p.empty()) return 0;
  return 100 / p.string().size();
}

// rules: SLV-237
// expect: stone: not silver (error): division by zero
unsigned long per_char_unchecked(const std::filesystem::path& p) { return 100 / p.string().size(); }

// The file name of a non-empty path may still be empty ("dir/").
// rules: SLV-237
// expect: stone: not silver (error): division by zero
unsigned long per_name_char(const std::filesystem::path& p) {
  if (p.empty()) return 0;
  return 100 / p.filename().string().size();
}

// rules: SLV-237
// expect: silver: std::filesystem::path size <= 16
bool no_extension(const std::filesystem::path& p) { return p.extension().empty() || !p.stem().empty(); }

// Two short paths join within the model's bound; a joined path is never
// shorter than the second.
// rules: SLV-237
// expect: silver: std::filesystem::path size <= 16
unsigned long joined(const std::filesystem::path& p, const std::filesystem::path& q) {
  if (p.string().size() > 7 || q.empty() || q.string().size() > 7) return 0;
  return 100 / (p / q).string().size();
}

// rules: SLV-237
// expect: stone: not silver (model limit): std::filesystem::path grows past the model's bound
bool joined_any(const std::filesystem::path& p, const std::filesystem::path& q) { return (p / q).empty(); }

// An operator/ of the program over paths is its own body, not the
// library's path composition: its result is exactly the left path.
namespace own {
// rules: SLV-237
// expect: silver: std::filesystem::path size <= 16
std::filesystem::path operator/(const std::filesystem::path& left, const std::filesystem::path&) { return left; }
}  // namespace own

// rules: SLV-237
// expect: silver: std::filesystem::path size <= 16
unsigned long own_join(const std::filesystem::path& p, const std::filesystem::path& q) {
  if (p.empty()) return 0;
  return 100 / own::operator/(p, q).string().size();
}
