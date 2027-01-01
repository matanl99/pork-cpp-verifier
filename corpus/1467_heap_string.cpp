// SLV-259, SLV-260: the ghost capacity of a std::string the function
// builds. It starts as libstdc++'s small string, 15 characters held in
// place (summaries/heap.txt). Growing it to a length l > c requests
// max(l, 2c) + 1 bytes and then releases the old c + 1 if it was on the
// heap; a string built from a literal of l > 15 characters requests
// l + 1. An input string's capacity is not known, so growing one makes the
// bound unknown. With CBMC each case gets its least bound; ESBMC's search
// doubles b (expect-heap[esbmc]). The destruction of a string releases
// nothing yet, so a bound can only be larger.
// pork-args: --silver --heap
// std-trust: builtin
#include <cstddef>
#include <string>

// Within the small string: nothing.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 0 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int short_word() {
  std::string word = "hello";
  word.push_back('!');
  word += "ab";
  return static_cast<int>(word.size());
}

// 18 characters: 19 bytes. Then 20 > 18 doubles it to 36 (37 bytes) while
// the 19 are held: 56. The last character fits.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 56 bytes (requested, up to 16 elements)
// expect-heap[esbmc]: heap <= 64 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int long_word() {
  std::string word = "0123456789abcdefgh";
  word += "ij";
  word.push_back('k');
  return static_cast<int>(word.size());
}

// reserve(20) from 15 doubles to 30: 31 bytes.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 31 bytes (requested, up to 16 elements)
// expect-heap[esbmc]: heap <= 32 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int reserved() {
  std::string word;
  word.reserve(20);
  return static_cast<int>(word.size());
}

// Appending a string of up to 16 characters: 31 bytes at most.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 31 bytes (requested, up to 16 elements)
// expect-heap[esbmc]: heap <= 32 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int joined(const std::string& tail) {
  std::string word;
  word.append(tail);
  return static_cast<int>(word.size());
}

// The character as the call converts it: push_back(70) is push_back('F').
// 16 > 15 doubles to 30: 31 bytes.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 31 bytes (requested, up to 16 elements)
// expect-heap[esbmc]: heap <= 32 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int converted_char() {
  std::string word = "0123456789ABCDE";
  word.push_back(70);
  return static_cast<int>(word.size());
}

// A discarded += as the body of an if without braces.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 31 bytes (requested, up to 16 elements)
// expect-heap[esbmc]: heap <= 32 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int guarded(bool more) {
  std::string word = "0123456789ABCDE";
  if (more) word += 'F';
  return static_cast<int>(word.size());
}

// In the else branch, and as a for loop's increment.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 31 bytes (requested, up to 16 elements)
// expect-heap[esbmc]: heap <= 32 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int branches(bool more) {
  std::string word = "0123456789ABCD";
  if (more) word.push_back('x'); else word.append("FG");
  for (int i = 0; i < 1; word += 'z') ++i;
  return static_cast<int>(word.size());
}

// An input string: its capacity is the caller's.
// rules: SLV-259
// expect-heap: heap unknown (the capacity of input string 'word' is not known)
// expect: silver: assuming
int grow_input(std::string& word) {
  word.push_back('x');
  return 0;
}

// An operation without a line in summaries/heap.txt.
// rules: SLV-259
// expect-heap: heap unknown (std::basic_string::insert at
// expect: silver: assuming
int inserted() {
  std::string word;
  word.insert(0, "ab");
  return static_cast<int>(word.size());
}
