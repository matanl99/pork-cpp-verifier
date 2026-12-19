// STN-201, STN-202: std::ranges algorithms with a std::function.
// std::ranges::for_each returns {last, f} (in_fun_result), which is no value
// type: discarded it is accepted, bound it is rejected. Each rejected case
// has a signature of its own: a call dispatches to every conversion of its
// signature (STN-199).
// std-trust: builtin
#include <algorithm>
#include <functional>
#include <vector>

// --- accepted --------------------------------------------------------------

// rules: STN-201
// expect: stone: assuming dispatch std::function::operator()
void visit_all(const std::vector<int>& v) {
  std::function<void(int)> f = [](int) {};
  std::ranges::for_each(v, f);
}

// rules: STN-202, STN-201
// expect: stone: assuming dispatch std::function::operator()
long sum_all(const std::vector<long>& v) {
  long sum = 0;
  std::function<void(long)> add = [&sum](long x) { sum += x; };
  std::ranges::for_each(v, add);
  (void)std::ranges::for_each(v.begin(), v.end(), add);
  return sum;
}

// rules: STN-201, STN-177
// expect: stone: assuming dispatch std::function::operator()
bool sort_floats(std::vector<float>& v) {
  std::function<bool(float, float)> less = [](float a, float b) { return a < b; };
  std::ranges::sort(v, less);
  return std::ranges::is_sorted(v, less);
}

// --- rejected --------------------------------------------------------------

// rules: STN-201
// expect: not-stone: local variable 'r' has type
void bound(const std::vector<unsigned>& v) {
  std::function<void(unsigned)> f = [](unsigned) {};
  auto r = std::ranges::for_each(v, f);
  (void)r;
}

// rules: STN-202
// expect: not-stone: std::function 'add' that captures by reference is given back by 'std::ranges::for_each', and the result is kept (STN-202)
int fun_of_result(const std::vector<char>& v) {
  int sum = 0;
  std::function<void(char)> add = [&sum](char x) { sum += x; };
  std::ranges::for_each(v, add).fun('a');
  return sum;
}
