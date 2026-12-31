// std-trust: builtin
// STN-175: catch (const std::system_error&) and
// catch (const std::filesystem::filesystem_error&) are handlers as for the
// <stdexcept> types ([syserr.syserr], [fs.class.filesystem.error]); the
// exception object is used only in e.what().
#include <filesystem>
#include <stdexcept>
#include <string_view>
#include <system_error>

// rules: STN-175
// expect: stone: assuming
bool present_or_false(const std::filesystem::path& p) {
  try {
    return std::filesystem::exists(p);
  } catch (const std::system_error&) {
    return false;
  }
}

// rules: STN-175
// expect: stone: assuming
std::size_t message_length(const std::filesystem::path& p) {
  try {
    return std::filesystem::is_directory(p) ? 1 : 0;
  } catch (const std::filesystem::filesystem_error& e) {
    return std::string_view(e.what()).size();
  }
}

// The filesystem handler first, then its base, then an unrelated one.
// rules: STN-175
// expect: stone: assuming
int classify(const std::filesystem::path& p) {
  try {
    return std::filesystem::is_regular_file(p) ? 1 : 0;
  } catch (const std::filesystem::filesystem_error&) {
    return -1;
  } catch (const std::system_error&) {
    return -2;
  } catch (const std::logic_error&) {
    return -3;
  }
}

// --- Rejected ---

// rules: STN-175
// expect: not-stone: catches std::system_error by non-const reference
bool by_reference(const std::filesystem::path& p) {
  try {
    return std::filesystem::exists(p);
  } catch (std::system_error&) {
    return false;
  }
}

// rules: STN-175
// expect: not-stone: catches std::filesystem::filesystem_error by value
bool by_value(const std::filesystem::path& p) {
  try {
    return std::filesystem::exists(p);
  } catch (std::filesystem::filesystem_error) {
    return false;
  }
}

// The error code is more than what().
// rules: STN-175
// expect: not-stone: uses the caught exception 'e' other than in e.what()
int error_value(const std::filesystem::path& p) {
  try {
    return std::filesystem::exists(p) ? 0 : 1;
  } catch (const std::system_error& e) {
    return e.code().value();
  }
}
