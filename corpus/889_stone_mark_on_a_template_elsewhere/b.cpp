// The definitions and explicit instantiations of the templates of a.cpp.

template <class T>
// rules: STN-45
// expect: used<int>: not-stone
// expect-violation
int used(T x) {
  static int n = 0;
  return n += x;
}
template int used<int>(int);

template <class T>
// rules: STN-45
// expect: unused<long>: not-stone
// expect-violation
int unused(T x) {
  static int n = 0;
  return n += static_cast<int>(x);
}
template int unused<long>(long);
