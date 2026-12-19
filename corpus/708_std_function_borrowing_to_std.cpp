// STN-202: a local std::function that captures by reference, given to a std
// function that calls it before it returns (STN-201). Its captures are
// arguments of the call. std::for_each gives it back: the result shall be
// discarded. Each rejected case has a signature of its own: a call
// dispatches to every conversion of its signature (STN-199).
// std-trust: builtin
#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

// --- accepted --------------------------------------------------------------

// rules: STN-202, STN-201
// expect: stone: assuming dispatch std::function::operator()
int sum_all(const std::vector<int>& v) {
  int sum = 0;
  std::function<void(int)> add = [&sum](int x) { sum += x; };
  std::for_each(v.begin(), v.end(), add);
  (void)std::for_each(v.begin(), v.end(), add);
  return sum;
}

// rules: STN-202, STN-201
// expect: stone: assuming dispatch std::function::operator()
long count_big(const std::vector<long>& v) {
  long limit = 10;
  std::function<bool(long)> big = [&limit](long x) { return x > limit; };
  long n = std::count_if(v.begin(), v.end(), big);
  return n;
}

// --- rejected --------------------------------------------------------------

// rules: STN-202
// expect: not-stone: std::function 'add' that captures by reference is given back by 'std::for_each', and the result is kept (STN-202)
std::function<void(short)> given_back(const std::vector<short>& v) {
  short sum = 0;
  std::function<void(short)> add = [&sum](short x) { sum += x; };
  return std::for_each(v.begin(), v.end(), add);
}

// Kept, the copy would grow w while the loop walks it.
// rules: STN-202
// expect: not-stone: std::function 'push' that captures by reference is given back by 'std::for_each', and the result is kept (STN-202)
int kept_copy(const std::vector<char>& s) {
  std::vector<int> w{1, 2, 3};
  std::function<void(char)> push = [&w](char c) { w.push_back(c); };
  std::function<void(char)> g = std::for_each(s.begin(), s.end(), push);
  int total = 0;
  for (int& x : w) {
    g('a');
    total += x;
  }
  return total;
}

// rules: STN-202, STN-154
// expect: not-stone: lambda argument writes 'v', captured by reference
int grows(std::vector<unsigned> v) {
  std::function<void(unsigned)> grow = [&v](unsigned x) { v.push_back(x); };
  std::for_each(v.begin(), v.end(), grow);
  return 0;
}

// rules: STN-202, STN-189
// expect: not-stone: calls std::ranges::count_if with std::function<bool (double &)>, which may change the elements it is given (STN-189, [algorithms.requirements])
long changes(std::vector<double>& v) {
  int n = 0;
  std::function<bool(double&)> pred = [&n](double& x) {
    x = 0;
    ++n;
    return true;
  };
  long k = std::ranges::count_if(v, pred);
  return k + n;
}

// rules: STN-202
// expect: not-stone: std::function 'add' that captures by reference can only be called, tested or given to a std::function parameter of the program's own function (STN-202)
float moved(const std::vector<float>& v) {
  float sum = 0;
  std::function<void(float)> add = [&sum](float x) { sum += x; };
  std::function<void(float)> g = std::move(add);
  std::for_each(v.begin(), v.end(), g);
  return sum;
}
