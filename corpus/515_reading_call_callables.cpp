// STN-156: a reading std call inside an expression may take a function
// object class, a function or one of std's comparison objects over scalars,
// as it may take a lambda, when every call operator takes its parameters by
// value or const&: it cannot write what the std function gives it. One that
// takes T& still makes the call writing, also through a base class.
// std-trust: builtin
#include <algorithm>
#include <functional>
#include <vector>

struct ByLength {
  // rules: STN-156
  // expect: stone
  bool operator()(int left, int right) const { return left % 100 < right % 100; }
};
struct ByLengthToo : ByLength {};
// rules: STN-156
// expect: stone
static bool shorter(const int& left, const int& right) { return left % 100 < right % 100; }

// rules: STN-156
// expect: stone: assuming
int first_not_shorter(std::vector<int>& lengths) {
  return static_cast<int>(std::lower_bound(lengths.begin(), lengths.end(), 42, ByLength{}) - lengths.begin());
}
// rules: STN-156
// expect: stone: assuming
int longest(std::vector<int>& lengths) { return *std::max_element(lengths.begin(), lengths.end(), ByLength{}) + 1; }
// rules: STN-156
// expect: stone: assuming
int longest_inherited(std::vector<int>& lengths) {
  return *std::max_element(lengths.begin(), lengths.end(), ByLengthToo{}) + 1;
}
// rules: STN-156
// expect: stone: assuming
int longest_by_function(std::vector<int>& lengths) {
  return *std::max_element(lengths.begin(), lengths.end(), shorter) + 1;
}
// rules: STN-156
// expect: stone: assuming
int largest(std::vector<int>& lengths) { return *std::max_element(lengths.begin(), lengths.end(), std::less<>{}) + 1; }

struct Reset {
  // rules: STN-156
  // expect: stone
  bool operator()(int& length) const {
    length = 0;
    return true;
  }
};
struct ResetToo : Reset {};
// rules: STN-156
// expect: stone
static bool reset(int& length) {
  length = 0;
  return true;
}

// rules: STN-21, STN-189
// expect: not-stone: which may change the elements it is given (STN-189
int resets(std::vector<int>& lengths) {
  return static_cast<int>(std::count_if(lengths.begin(), lengths.end(), Reset{})) + lengths[0];
}
// rules: STN-21, STN-189
// expect: not-stone: which may change the elements it is given (STN-189
int resets_inherited(std::vector<int>& lengths) {
  return static_cast<int>(std::count_if(lengths.begin(), lengths.end(), ResetToo{})) + lengths[0];
}
// rules: STN-21, STN-189
// expect: not-stone: which may change the elements it is given (STN-189
int resets_by_function(std::vector<int>& lengths) {
  return static_cast<int>(std::count_if(lengths.begin(), lengths.end(), reset)) + lengths[0];
}
