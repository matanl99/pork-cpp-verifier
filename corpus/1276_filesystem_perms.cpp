// std-trust: builtin
#include <filesystem>

using std::filesystem::perms;

// rules: STN-174
// expect: stone: assuming std::filesystem::operator&(perms,perms)
bool can_read(perms mask) {
  return (mask & perms::owner_read) != perms::none;
}

// rules: STN-174
// expect: stone: assuming std::filesystem::operator&(perms,perms)
perms shared_bits(perms first, perms second) {
  return std::filesystem::operator&(first, second);
}

// Other bitmask types share the operator's name, not this trust entry.
// rules: STN-23
// expect: not-stone: calls 'std::filesystem::operator&' with no definition
std::filesystem::copy_options copy_bits(std::filesystem::copy_options flags) {
  return flags & std::filesystem::copy_options::recursive;
}

namespace app {
enum class perms { read, write };
perms operator&(perms, perms);

// rules: STN-23
// expect: not-stone: calls 'app::operator&' with no definition
perms custom_bits(perms flags) {
  return flags & perms::read;
}
}
