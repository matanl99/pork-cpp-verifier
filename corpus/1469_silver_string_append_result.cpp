// pork-args: --silver
// std-trust: builtin
// SLV-35: += and append give the string itself ([string.op.append]
// returns *this), so a read of the result reads the appended string. An
// index one past it is out of bounds.
#include <cstddef>
#include <string>

// rules: SLV-35
// expect: silver: assuming
int after_literal() {
  std::string word = "x";
  int cells[4] = {};
  const std::size_t k = (word += "ab").size();
  return cells[k];
}

// rules: SLV-35
// expect: stone: not silver (error): array
int after_literal_too_far() {
  std::string word = "x";
  int cells[3] = {};
  const std::size_t k = (word += "ab").size();
  return cells[k];
}

// rules: SLV-35
// expect: silver: assuming
int after_character() {
  std::string word;
  int cells[2] = {};
  const std::size_t k = (word += 'y').size();
  return cells[k];
}

// rules: SLV-35
// expect: stone: not silver (error): array
int after_character_too_far() {
  std::string word;
  int cells[1] = {};
  const std::size_t k = (word += 'y').size();
  return cells[k];
}

// rules: SLV-35
// expect: silver: assuming
int appended_letter() {
  std::string word;
  const std::string tail = "ab";
  int cells[2] = {};
  const char second = word.append(tail)[1];
  return cells[second - 'a'];
}

// rules: SLV-35
// expect: stone: not silver (error): array
int appended_letter_too_far() {
  std::string word;
  const std::string tail = "ab";
  int cells[1] = {};
  const char second = word.append(tail)[1];
  return cells[second - 'a'];
}

// rules: SLV-35
// expect: silver: assuming
std::size_t returned_size() {
  std::string word;
  return (word += "ab").size();
}
