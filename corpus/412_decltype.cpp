// STN-176 (härledda och utskrivna typer): auto, decltype(e), decltype(auto)
// och trailing return types bedöms som den typ de står för. Operanden till
// decltype körs inte. `return (x);` i decltype(auto) ger en referens.
// std-trust: builtin
#include <cstddef>
#include <vector>

// ---- trailing return type
// rules: STN-176
// expect: stone
auto trailing(int x) -> int { return x + 1; }
// rules: STN-176
// expect: stone
template <class A, class B> auto add(A a, B b) -> decltype(a + b) { return a + b; }
// rules: STN-176
// expect: stone
int use_add(int a, long b) { return static_cast<int>(add(a, b)); }
// rules: STN-176
// expect: stone
int lambda_trailing(int x) { auto f = [](int a) -> int { return a * 2; }; return f(x); }
// rules: STN-176
// expect: not-stone: returns a reference to 'x', which does not outlive the call
auto trailing_ref(int x) -> const int& { return x; }

// ---- decltype i en deklaration
// rules: STN-176
// expect: stone
int local_decltype(int x) { decltype(x) y = x * 2; return y; }
// rules: STN-176
// expect: stone: assuming std::vector::size, type std::allocator, type std::vector
std::size_t size_type(const std::vector<int>& v) { decltype(v.size()) n = v.size(); return n; }
// rules: STN-176
// expect: stone: assuming std::vector::operator[], type std::allocator, type std::vector
const int& pick(const std::vector<int>& v) { return v[0]; }
// rules: STN-176
// expect: stone: assuming std::vector::empty, std::vector::operator[], type std::allocator, type std::vector
int decltype_ref(const std::vector<int>& v) { if (v.empty()) return 0; decltype(pick(v)) r = pick(v); return r; }
// decltype((x)) är en referens till x
// rules: STN-176
// expect: stone
int paren_local() { int x = 1; decltype((x)) r = x; return r; }

// ---- decltype(auto)
// rules: STN-176
// expect: stone: assuming std::vector::front, type std::allocator, type std::vector
decltype(auto) first(const std::vector<int>& v) { return v.front(); }
// rules: STN-176
// expect: stone: assuming std::vector::empty, std::vector::front, type std::allocator, type std::vector
int use_first(const std::vector<int>& v) { if (v.empty()) return 0; return first(v); }
// rules: STN-176
// expect: stone
decltype(auto) paren(const int& x) { return (x); }
// C++23: `(x)` i return är ett xvalue, så typen blir int&&
// rules: STN-176
// expect: not-stone: return type int &&
decltype(auto) local_ref() { int x = 1; return (x); }
// rules: STN-176
// expect: not-stone: return type int &&
decltype(auto) param_ref(int x) { return (x); }
// rules: STN-176
// expect: not-stone: loans: 'r' borrows a temporary that is destroyed at the end of the full-expression
int temp_use() { const int& r = first(std::vector<int>{1, 2}); return r; }
// rules: STN-176
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int keep_then_change(std::vector<int>& v) { if (v.empty()) return 0; decltype(auto) r = first(v); v.push_back(1); return r; }

// ---- operanden till decltype körs inte
int* nonstone();
// rules: STN-176
// expect: stone
int unevaluated() { decltype(nonstone()) p = nullptr; return p == nullptr ? 1 : 0; }
// rules: STN-176
// expect: stone
int unevaluated_sizeof() { return static_cast<int>(sizeof(decltype(*nonstone()))); }
