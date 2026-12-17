// STN-201: a std::function given to a std function that calls it before it
// returns. The call is a dispatching call of it; as a comparator, every
// conversion to its signature shall be a strict weak ordering, as far as
// STN-177 sees at the conversion. Each signature is used for one purpose
// only, since a call dispatches to every conversion of its signature.
// std-trust: builtin
#include <algorithm>
#include <functional>
#include <vector>

// --- a comparator ---------------------------------------------------------

using ByLong = std::function<bool(long, long)>;

// rules: STN-201, STN-177
// expect: stone: assuming dispatch std::function::operator()
void sort_longs(std::vector<long>& v, const ByLong& before) { std::sort(v.begin(), v.end(), before); }

// rules: STN-201
// expect: stone: assuming dispatch std::function::operator()
void ascending(std::vector<long>& v) {
  sort_longs(v, [](long a, long b) { return a < b; });
}

// rules: STN-201
// expect: stone: assuming dispatch std::function::operator()
void descending(std::vector<long>& v) {
  ByLong later;
  later = [](long a, long b) { return a > b; };
  sort_longs(v, later);
}

using ByShort = std::function<bool(short, short)>;

// rules: STN-201, STN-177
// expect: not-stone: orders by std::function<bool (short, short)>, which may hold the comparator a lambda (a >= b), which is not a strict weak ordering (STN-177, [alg.sorting]) (converted in 'not_strict', STN-201)
void sort_shorts(std::vector<short>& v, const ByShort& before) { std::sort(v.begin(), v.end(), before); }

// rules: STN-201, STN-177
// expect: not-stone: calls non-stone 'sort_shorts'
void not_strict(std::vector<short>& v) {
  sort_shorts(v, [](short a, short b) { return a >= b; });
}

using ByRef = std::function<bool(int&, int&)>;

// rules: STN-201, STN-177
// expect: not-stone: orders by std::function<bool (int &, int &)>, which may hold the comparator 'lambda at line 50' (takes 'a' as a non-const reference), which may change the elements it compares (STN-177, [alg.sorting]) (converted in 'changes_elements', STN-201)
void changes_elements(std::vector<int>& v) {
  ByRef before = [](int& a, int& b) {
    a += 1;
    return a < b;
  };
  std::sort(v.begin(), v.end(), before);
}

// --- other std functions that call it -------------------------------------

using Positive = std::function<bool(unsigned char)>;

// rules: STN-201
// expect: stone: assuming dispatch std::function::operator()
long count_matching(const std::vector<unsigned char>& v, const Positive& p) {
  return std::count_if(v.begin(), v.end(), p);
}

// rules: STN-201
// expect: stone: assuming dispatch std::function::operator()
long count_nonzero(const std::vector<unsigned char>& v) {
  return count_matching(v, [](unsigned char c) { return c != 0; });
}

// A predicate shall not change the elements (STN-189).
// rules: STN-201, STN-189
// expect: not-stone: calls std::count_if with std::function<bool (double &)>, which may change the elements it is given (STN-189, [algorithms.requirements])
long count_changing(std::vector<double>& v, const std::function<bool(double&)>& p) {
  return std::count_if(v.begin(), v.end(), p);
}

// --- a std function that may keep it --------------------------------------

// rules: STN-201
// expect: not-stone: passes const std::function<float (float)> to 'std::cref', which may keep it or call it after it returns (STN-201)
float through_cref(const std::function<float(float)>& f) {
  auto r = std::cref(f);
  return r.get()(1.0F);
}
