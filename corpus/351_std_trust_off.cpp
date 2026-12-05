// Utan markeringen `std-trust: builtin` körs korpusfallen med --no-std-trust:
// ett fall utan trust-fil beror bara på sig självt, och std::vector är inte
// betrodd (samma skäl som före den inbyggda std-trust).
#include <vector>

// rules: STN-4
// expect: not-stone: parameter 'v' has type const std::vector<int> &
int first_or_zero(const std::vector<int>& v) {
  return v.size() > 0 ? v[0] : 0;
}
