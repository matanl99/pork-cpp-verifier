// Den inbyggda std-trust (STN-4): utan trust-fil och utan --no-std-trust
// betros std::vector och dess medlemmar, och antagandena redovisas som för
// en trust-fil. Korpusens övriga fall körs med --no-std-trust; det här fallet
// har markeringen nedan.
// std-trust: builtin
#include <vector>

// rules: STN-4
// expect: stone: assuming std::vector::operator[], std::vector::size, type std::allocator, type std::vector
int first_or_zero(const std::vector<int>& v) {
  return v.size() > 0 ? v[0] : 0;
}

#include <functional>

// What is left out on purpose is not trusted: std::function::target, which
// gives a pointer to the stored callable (STN-199). The pointer is the
// first reason.
// rules: STN-4, STN-199
// expect: not-stone: expression of type int (*const *)()
bool holds_function(const std::function<int()>& f) {
  return f.target<int (*)()>() != nullptr;
}
