// std-trust: builtin
// A range-for over a std::valarray of scalars (STN-35): std::begin and
// std::end are pointers into the valarray's own array. What the body may
// change is the loan model's (STN-62), as for a std::vector.
#include <cstddef>
#include <valarray>

// rules: STN-35
// expect: stone: assuming type std::valarray
long total(const std::valarray<long>& samples) {
  long sum = 0;
  for (long s : samples) sum += s;
  return sum;
}

// rules: STN-35
// expect: stone: assuming type std::valarray
void clear_all(std::valarray<double>& levels) {
  for (double& level : levels) level = 0.0;
}

// rules: STN-35
// expect: stone: assuming type std::valarray
std::size_t count_positive(std::valarray<int> values) {
  std::size_t n = 0;
  for (const int& v : values)
    if (v > 0) ++n;
  return n;
}

// An empty valarray: the loop does not run.
// rules: STN-35
// expect: stone: assuming std::valarray::valarray
int over_empty() {
  std::valarray<int> none;
  int seen = 0;
  for (int v : none) seen += v;
  return seen;
}

// A shifted copy is a temporary valarray, kept alive by the loop.
// rules: STN-35, STN-151
// expect: stone: assuming std::valarray::shift
int shifted_total(const std::valarray<int>& values) {
  int sum = 0;
  for (int v : values.shift(1)) sum += v;
  return sum;
}

// --- Rejected ---

// rules: STN-35, STN-62
// expect: not-stone: loans: changes 'values' while the range-for iterator borrows 'values[*]'
int grows(std::valarray<int> values) {
  int sum = 0;
  for (int v : values) {
    sum += v;
    values.resize(8);
  }
  return sum;
}

// rules: STN-35, STN-62
// expect: not-stone: loans: changes 'values' while 'v' borrows 'values[*]'
int replaced(std::valarray<int> values) {
  int sum = 0;
  for (const int& v : values) {
    values = std::valarray<int>(3);
    sum += v;
  }
  return sum;
}

// rules: STN-35
// expect: not-stone: range-for over std::valarray<int *>
int through_pointers(std::valarray<int*> cells) {
  int sum = 0;
  for (int* c : cells) sum += *c;
  return sum;
}
