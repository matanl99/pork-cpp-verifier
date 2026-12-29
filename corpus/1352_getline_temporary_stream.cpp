// std-trust: builtin
// STN-171: std::getline from a temporary std::istringstream made from a
// std::string, as a statement or the whole condition.
#include <cstddef>
#include <sstream>
#include <string>

#include <pork/annotations.hpp>

// rules: STN-171, BRZ-1
// expect: bronze: type std::basic_istringstream
std::string first_line(const std::string& text) {
  PORK_DEPENDS_RESULT(text);
  std::string line;
  std::getline(std::istringstream(text), line);
  return line;
}

// rules: STN-171
// expect: stone: type std::basic_istringstream
std::size_t first_field(const std::string& text) {
  std::string field;
  std::getline(std::istringstream(text), field, ';');
  return field.size();
}

// rules: STN-171
// expect: stone: type std::basic_istringstream
std::string first_or_empty(const std::string& text) {
  std::string line;
  if (std::getline(std::istringstream(text), line)) return line;
  return {};
}

// A literal turned into a std::string first.
// rules: STN-171
// expect: stone: type std::basic_istringstream
std::size_t literal_line() {
  std::string line;
  std::getline(std::istringstream(std::string("ab\ncd")), line);
  return line.size();
}

// --- Rejected ---

// The returned reference names the temporary stream.
// rules: STN-171
// expect: not-stone: local variable 'kept' has type
void kept_stream(const std::string& text) {
  std::string line;
  auto& kept = std::getline(std::istringstream(text), line);
  (void)kept;
}

// Inside an expression.
// rules: STN-171
// expect: not-stone: reads from a temporary std::istringstream inside an expression
bool read_ok(const std::string& text) {
  std::string line;
  return static_cast<bool>(std::getline(std::istringstream(text), line));
}

// Another open mode.
// rules: STN-171
// expect: not-stone: reads from a stream other than std::cin
std::string binary_line(const std::string& text) {
  std::string line;
  std::getline(std::istringstream(text, std::ios::in | std::ios::binary), line);
  return line;
}

// The target is what the text is made from.
// rules: STN-171
// expect: not-stone: loans: operands 'line[*]' and 'line' of the call to 'std::getline' may be the same object
std::size_t reread(const std::string& text) {
  std::string line;
  std::getline(std::istringstream(text), line);
  std::getline(std::istringstream(line), line);
  return line.size();
}
