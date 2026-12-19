// A stream call or a stream parameter that the input and output rules do not
// allow gets the reason of the rule, wherever it stands: a member call under
// the conversion to bool of a condition as when it is a statement, and a
// stream parameter passed on with the streams that may be passed on.
#include <iostream>
#include <istream>
#include <ostream>

// help: HLP-BINARY-1
// rules: STN-171
// expect: not-stone: calls 'get' on input stream std::cin (STN-171: only >>, std::getline and the state queries) [HLP-BINARY-1]
int byte_in_condition() {
  char c = 0;
  if (std::cin.get(c)) return static_cast<unsigned char>(c);
  return -1;
}

// help: HLP-BINARY-1
// rules: STN-171
// expect: not-stone: calls 'get' on input stream std::cin (STN-171: only >>, std::getline and the state queries) [HLP-BINARY-1]
int byte_then_check() {
  char c = 0;
  std::cin.get(c);
  if (std::cin) return static_cast<unsigned char>(c);
  return -1;
}

// rules: STN-171
// expect: stone: assuming input std::cin
int char_in_condition() {
  char c = 0;
  if (std::cin >> c) return static_cast<unsigned char>(c);
  return -1;
}

// rules: STN-171
// expect: stone: assuming input std::istream&
int number_from(std::istream& in) {
  int v = 0;
  if (in >> v) return v;
  return -1;
}

// rules: STN-171
// expect: not-stone: uses the stream parameter 'in' other than as the stream of >>, std::getline or a state query (STN-171): std::cin or a local std::ifstream or std::istringstream may be passed on
int forward(std::istream& in) { return number_from(in); }

// rules: STN-171
// expect: stone: assuming input std::cin, input std::istream&
int from_console() { return number_from(std::cin); }

// rules: STN-171
// expect: not-stone: uses the stream parameter 'io' other than as the stream of >>, <<, std::getline, flush, seekg, seekp, clear or a state query (STN-171): std::cin, std::cout, std::cerr, std::clog or a local stream may be passed on
int forward_both(std::iostream& io) { return number_from(io); }
