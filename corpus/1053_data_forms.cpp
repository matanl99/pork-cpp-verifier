// STN-191, STN-257: the address of an array's elements by the std calls
// that are trusted for it: std::data on a built-in array or a std::array,
// and std::array::data(). A data() of the program's own, or of a
// specialization of std::array of its own, gets no trust.

// std-trust: builtin

#include <array>
#include <iterator>

// rules: STN-191
// expect: stone: assuming std::data
int arr_free(int (&a)[4]) {
  int* p = std::data(a);
  return *p;
}

// rules: STN-191
// expect: stone: assuming std::data, type std::array
int std_free(std::array<int, 4>& a) {
  int* p = std::data(a);
  return *p;
}

// The position rule knows a.data() + k as a position in a; dereferencing
// it is not one of the forms Stone permits.
// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: + (into an array
int std_member_step(std::array<int, 4>& a) {
  int* p = a.data() + 1;
  return *p;
}

struct Mine {
  int v[2];
  // rules: STN-11
  // expect: not-stone: return type int *
  int* data() { return v; }
};

// rules: STN-191
// expect: not-stone: loans: dereferences 'p', which may be null
int own_data(Mine& m) {
  int* p = std::data(m);
  return *p;
}

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: + [HLP-SPAN-1]
int own_member(Mine& m) {
  int* p = m.data() + 1;
  return *p;
}

struct Tag {};
namespace std {
template <>
struct array<Tag, 2> {
  Tag t[2];
  // rules: STN-11
  // expect: not-stone: return type Tag *
  Tag* data() { return t; }
};
}  // namespace std

// rules: STN-191
// expect: not-stone: calls 'std::data<std::array<Tag, 2>>' with no definition
Tag* spec_free(std::array<Tag, 2>& a) { return std::data(a); }
