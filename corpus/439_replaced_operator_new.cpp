// STN-185: a program may replace the global operator new and delete
// ([replacement.functions]). The std contracts assume the standard ones, so
// when the analysed sources replace one and the replacement is not Stone,
// a call to code pork has no definition for (std, a trusted function) may
// run the program's own code: it is not Stone. A function that calls no
// such code is judged as before.
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <new>
#include <vector>

// rules: STN-185
// expect: not-stone
void* operator new(std::size_t n) {
  void* p = std::malloc(n == 0 ? 1 : n);
  if (p == nullptr) throw std::bad_alloc();
  return p;
}
// rules: STN-185
// expect: not-stone
void operator delete(void* p) noexcept { std::free(p); }
// rules: STN-185
// expect: not-stone
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

// rules: STN-185
// expect: not-stone: which may allocate or free with the program's own 'operator
int pushes(int v) {
  std::vector<int> a;
  a.push_back(v);
  return a[0];
}
// rules: STN-185
// expect: not-stone: which may allocate or free with the program's own 'operator
int makes(int v) {
  const auto p = std::make_unique<long>(v);
  return static_cast<int>(*p);
}
// rules: STN-185
// expect: stone
int adds(int v) { return v + 1; }
// A caller of a function that allocates follows the call graph.
// rules: STN-185
// expect: not-stone: calls non-stone 'pushes'
int calls_pushes(int v) { return pushes(v) + adds(v); }
