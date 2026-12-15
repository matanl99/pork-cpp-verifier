// std-trust: builtin
//
// STN-93, G3: a writable pointer read from what a const parameter holds
// borrows it shared, but writes through it are allowed (the const of the
// container is shallow). For the aliasing rule a call that writes through
// it writes, as through a pointer parameter or the address of a local.

#include <vector>

// rules: STN-21
// expect: stone
void copy_into(const int& a, int* p) {
  if (p != nullptr) *p = a;
}

// rules: STN-21
// expect: stone
void copy_ptr(const int* a, int* p) {
  if (a != nullptr && p != nullptr) *p = *a;
}

// rules: STN-21
// expect: stone
void write_two(int* p, int* r) {
  if (p != nullptr) *p = 1;
  if (r != nullptr) *r = 2;
}

// rules: STN-21
// expect: stone
void set_one(int* p) {
  if (p != nullptr) *p = 1;
}

// --- Allowed ----------------------------------------------------------------

// rules: STN-93
// expect: stone: assuming
void write_held(const std::vector<int*>& v) {
  int* q = v[0];
  set_one(q);
}

// rules: STN-93
// expect: stone: assuming
void write_each(const std::vector<int*>& v) {
  int* q = v[0];
  set_one(q);
  set_one(v[1]);
}

// rules: STN-93
// expect: stone: assuming
int read_held(const std::vector<int*>& v, int k) {
  const int* q = v[0];
  return q != nullptr ? *q + k : k;
}

// --- Rejected ---------------------------------------------------------------

// As copy_into(x, &x).
// rules: STN-93, STN-62
// expect: not-stone: loans: operands 'what 'v' holds[*]' and 'what 'v' holds[*]' of the call to 'copy_into' may be the same object and one is changed
void read_and_write(const std::vector<int*>& v) {
  int* q = v[0];
  if (q != nullptr) copy_into(*q, q);
}

// rules: STN-93, STN-62
// expect: not-stone: loans: operands 'what 'v' holds[*]' and 'what 'v' holds[*]' of the call to 'copy_ptr' may be the same object and one is changed
void pointer_pair(const std::vector<int*>& v) {
  int* q = v[0];
  if (q != nullptr) copy_ptr(q, q);
}

// rules: STN-93, STN-62
// expect: not-stone: loans: operands 'what 'v' holds[*]' and 'what 'v' holds[*]' of the call to 'copy_into' may be the same object and one is changed
void through_const(const std::vector<int*>& v) {
  const int* c = v[0];
  int* q = v[0];
  if (c != nullptr && q != nullptr) copy_into(*c, q);
}

// v[0] and v[1] may point to one object.
// rules: STN-93, STN-62
// expect: not-stone: loans: operands 'what 'v' holds[*]' and 'what 'v' holds[*]' of the call to 'write_two' may be the same object and one is changed
void two_elements(const std::vector<int*>& v) {
  int* q = v[0];
  int* r = v[1];
  write_two(q, r);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"write_each", [] {
                  int a = 0, b = 0;
                  const std::vector<int*> v{&a, &b};
                  write_each(v);
                  return a == 1 && b == 1 ? 0 : 1;
                }},
               {"read_held", [] {
                  int a = 2;
                  const std::vector<int*> v{&a};
                  return read_held(v, 3) == 5 ? 0 : 1;
                }});
#endif
