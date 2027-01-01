// std-trust: builtin
// STN-24: operator new and operator delete stay out of the built-in trust
// list. The reason for a raw new or delete names the owner types first,
// then the trust file; a function with both gets the reason of its new.

#include <new>

// rules: STN-24
// expect: not-stone: calls 'operator new' with no definition in the analysed sources, which is not trusted: use std::make_unique, std::vector or another owner type, or name 'operator new' and 'operator delete' (or their [] forms) in a trust file (STN-24)
int borrowed_once(int x) {
  int* cell = new int(x);
  int seen = *cell;
  delete cell;
  return seen;
}

// rules: STN-24
// expect: not-stone: calls 'operator new[]' with no definition in the analysed sources, which is not trusted: use std::make_unique
int squares() {
  int* table = new int[5]{};
  for (int k = 0; k < 5; ++k) table[k] = k;
  int last = table[4];
  delete[] table;
  return last;
}

struct Resource {
  int value;
};

// An owning field: the destructor frees what the constructor made.
class Owner {
 public:
  // rules: STN-24
  // expect: not-stone: calls 'operator new' with no definition in the analysed sources, which is not trusted: use std::make_unique
  explicit Owner(int value) : resource_(new Resource{value}) {}
  // rules: STN-24
  // expect: not-stone: calls 'operator delete' with no definition in the analysed sources, which is not trusted: use std::make_unique
  ~Owner() { delete resource_; }
  Owner(const Owner&) = delete;
  Owner& operator=(const Owner&) = delete;

 private:
  Resource* resource_;
};

// An owner class with new[] in the constructor and delete[] in the
// destructor stops at STN-106 first, before any callee ("untracked
// ownership transfer into possibly uninitialized"): the delete[] reason is
// checked in tests/unit/ClassifyTest.cpp.

// Placement new is out of this rule's scope: its operator new has a
// definition in <new>, and the new-expression itself is rejected first.
// rules: STN-106
// expect: not-stone: new-expression outside the initializer of an owning field (STN-106)
int placed(int x) {
  alignas(int) unsigned char buf[sizeof(int)] = {};
  int* q = new (buf) int(x);
  return *q;
}
