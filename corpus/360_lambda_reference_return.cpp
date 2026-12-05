// P-33 (STN-40, STN-10): en lambda får returnera en const-referens in i en
// const&-parameter, som en funktion. Lånemodellen följer resultatet som ett
// lån av argumentet.

#include <vector>

// rules: STN-40, STN-10
// expect: stone
int identity(int a) {
  const auto f = [](const auto& x) -> const auto& { return x; };
  return f(a);
}

// rules: STN-40, STN-10
// expect: stone: assuming std::vector::operator[]
int max_of(const std::vector<int>& v) {
  const auto f = [](const int& a, const int& b) -> const int& { return a < b ? b : a; };
  return f(v[0], v[1]);
}

// En kopia av resultatet före ändringen.
// rules: STN-40, STN-10
// expect: stone: assuming std::vector::operator[], std::vector::push_back
int copy_first(std::vector<int>& v) {
  const auto f = [](const int& x) -> const int& { return x; };
  const int r = f(v[0]);
  v.push_back(1);
  return r;
}

// --- underkänns ---

// rules: STN-40, STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int dangling(std::vector<int>& v) {
  const auto f = [](const int& x) -> const int& { return x; };
  const int& r = f(v[0]);
  v.push_back(1);
  return r;
}

// rules: STN-40, STN-10
// expect: not-stone: in lambda 'f': returns a reference to 'x', which does not outlive the call
int value_parameter(int a) {
  const auto f = [](auto x) -> const auto& { return x; };
  return f(a);
}

// rules: STN-40, STN-10
// expect: not-stone: in lambda 'f': returns a reference to 'k', which does not outlive the call
int capture(int a) {
  const int k = a;
  const auto f = [k](const int&) -> const int& { return k; };
  return f(a);
}

// rules: STN-40
// expect: not-stone: in lambda 'f': lambda returns int &
int non_const(int a) {
  const auto f = [](int& x) -> int& { return x; };
  return f(a);
}

// rules: STN-40, STN-62
// expect: not-stone: loans: 'r' borrows a temporary that is destroyed at the end of the full-expression
int temporary(int a) {
  const auto f = [](const int& x) -> const int& { return x; };
  const int& r = f(a + 1);
  return r;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"identity", [] { return identity(3) == 3 ? 0 : 1; }},
    {"max_of", [] { return max_of({1, 4}) == 4 ? 0 : 1; }},
    {"copy_first", [] { std::vector<int> v{7}; return copy_first(v) == 7 ? 0 : 1; }},
    {"dangling", [] { std::vector<int> v{7}; return dangling(v) == 123456789 ? 1 : 0; }},
    {"temporary", [] { return temporary(1) == 123456789 ? 1 : 0; }})
#endif
