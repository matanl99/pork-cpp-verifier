// pork-args: --silver
//
// SLV-233: the std::filesystem queries give any value, or throw
// std::filesystem::filesystem_error when the system reports an error.
// Uncaught, that throw is a run-time error.

// std-trust: builtin
#include <exception>
#include <filesystem>
#include <stdexcept>

// rules: SLV-233
// expect: stone: not silver (error): std::filesystem::exists throws std::filesystem::filesystem_error
bool present(const std::filesystem::path& p) { return std::filesystem::exists(p); }

// rules: SLV-233
// expect: silver: std::filesystem::path size <= 16
bool present_or_not(const std::filesystem::path& p) {
  try {
    return std::filesystem::exists(p);
  } catch (const std::exception&) {
    return false;
  }
}

// A logic_error handler does not catch it.
// rules: SLV-233
// expect: stone: not silver (error): std::filesystem::is_directory throws std::filesystem::filesystem_error
bool folder(const std::filesystem::path& p) {
  try {
    return std::filesystem::is_directory(p);
  } catch (const std::logic_error&) {
    return false;
  }
}

// The size is any value: adding one may wrap, which is defined.
// rules: SLV-233
// expect: silver: std::filesystem::path size <= 16
unsigned long long size_plus_one(const std::filesystem::path& p) {
  try {
    return std::filesystem::file_size(p) + 1;
  } catch (const std::runtime_error&) {
    return 0;
  }
}

// ... but as a divisor it may be zero.
// rules: SLV-233
// expect: stone: not silver (error): division by zero
unsigned long long per_kilobyte(const std::filesystem::path& p) {
  try {
    return 1024 / std::filesystem::file_size(p);
  } catch (const std::exception&) {
    return 0;
  }
}
