// STN-40, STN-6: en lambda med auto-parametrar (eller en mallparameterlista)
// är en mall; varje instans bedöms som en vanlig lambdakropp, och krav på
// parametrarna hamnar hos anroparen.
// std-trust: builtin
#include <algorithm>
#include <string>
#include <vector>

// ---- godkänns
// rules: STN-40, STN-6
// expect: stone
int direct(int x) { const auto twice = [](auto a) { return a * 2; }; return twice(x); }
// rules: STN-40, STN-6
// expect: stone
double two_types(int x, double d) { const auto add1 = [](auto a) { return a + 1; }; return add1(x) + add1(d); }
// rules: STN-40, STN-6
// expect: stone: assuming std::vector::empty, std::vector::front, type std::allocator, type std::vector
int cref(const std::vector<int>& v) { const auto first = [](const auto& c) { return c.empty() ? 0 : c.front(); }; return first(v); }
// rules: STN-40, STN-6
// expect: stone: assuming std::basic_string::size, type std::allocator, type std::basic_string, type std::char_traits
std::size_t str_len(const std::string& s) { const auto len = [](const auto& t) { return t.size(); }; return len(s); }
// rules: STN-40, STN-6
// expect: stone: assuming std::sort, std::vector::begin, std::vector::end, strict weak order 'lambda at line 24', type std::allocator, type std::vector
void sort_desc(std::vector<int>& v) { std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a > b; }); }
// rules: STN-40, STN-6
// expect: stone: assuming std::any_of, std::vector::begin, std::vector::end, type std::allocator, type std::vector
bool any_neg(const std::vector<int>& v) { return std::any_of(v.begin(), v.end(), [](auto x) { return x < 0; }); }
// rules: STN-40, STN-6
// expect: stone: assuming std::for_each, std::vector::begin, std::vector::end, type std::allocator, type std::vector
void write_ref(std::vector<int>& v) { std::for_each(v.begin(), v.end(), [](auto& e) { e = e + 1; }); }
// rules: STN-40, STN-6
// expect: stone
int capture(int k, int x) { const auto addk = [k](auto a) { return a + k; }; return addk(x); }
// rules: STN-40, STN-6
// expect: stone
int templ(int x) { const auto f = []<class T>(T a) { return a + T{1}; }; return f(x); }
// rules: STN-40, STN-6
// expect: stone
int fwd(int x) { const auto f = [](auto&& a) { return a + 1; }; return f(x); }
// rules: STN-40, STN-6
// expect: stone: assuming std::vector::push_back, type std::allocator, type std::vector
void write_fwd(std::vector<int>& v) { const auto f = [](auto&& c) { c.push_back(1); }; f(v); }
// rules: STN-40, STN-6
// expect: stone
long via_pointer(const long* p) { const auto f = [](auto a) { return *a; }; if (p == nullptr) return 0; return f(p); }
// Kravet från instansen med en pekare hamnar hos anroparen.
// rules: STN-40, STN-6
// expect: stone: requires non-null 'p'
long null_pointer(const long* p) { const auto f = [](auto a) { return *a; }; return f(p); }

// ---- underkänns
// rules: STN-40, STN-6
// expect: not-stone: returns a reference that is not a field of *this or a const& parameter
const int& bad_ref() { const auto f = [](const auto& a) -> const auto& { return a; }; return f(1); }
// rules: STN-40, STN-6
// expect: not-stone: loans: 'r' borrows a temporary that is destroyed at the end of the full-expression
int dangle_ref() { const auto f = [](const auto& a) -> const auto& { return a; }; const int& r = f(1); return r; }
// rules: STN-40, STN-6
// expect: not-stone: (lambda closure type)
auto escape(int k) { return [&k](auto a) { return a + k; }; }
// rules: STN-40, STN-6
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int write_while_borrowed(std::vector<int>& v) { if (v.empty()) return 0; const int& r = v[0]; const auto f = [](auto& c) { c.push_back(1); }; f(v); return r; }
