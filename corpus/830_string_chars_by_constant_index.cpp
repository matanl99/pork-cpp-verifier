// STN-18: p[k] with a constant k >= 0 is read like *(p + k) when p is
// c_str() or data() of a std::string (directly or through local pointers
// with such sources), or v.data() of a std::string_view called right
// there. The loan is checked as for *p. Whether k is inside is Silver's
// question, as for s[k]: a std::string's terminator, at size(), may be
// read; a view has none.

// std-trust: builtin
#include <pork/annotations.hpp>
#include <string>
#include <string_view>

namespace chars {

// rules: STN-18, BRZ-2
// expect: bronze: assuming
char second(const std::string& p) {
    PORK_DEPENDS_RESULT(p);
    std::string s = p;
    return s.data()[1];
}

// rules: STN-18
// expect: stone: assuming
bool terminated() {
    std::string s("ABCA");
    return s.c_str()[4] == '\0';
}

// rules: STN-18
// expect: stone: assuming
bool view_second() {
    std::string_view v("ABCA");
    return v.data()[1] == 'B';
}

// rules: STN-18
// expect: stone: assuming
char through_local(const std::string& p) {
    std::string s = p + "xy";
    const char* q = s.c_str();
    return q[1];
}

// rules: STN-18, STN-62
// expect: not-stone: loans: changes 's' while 'q' borrows 's[*]' and is used later
char after_clear() {
    std::string s("AB");
    const char* q = s.c_str();
    s.clear();
    return q[1];
}

// rules: STN-18
// expect: not-stone: unsupported expression: ArraySubscriptExpr on a pointer
char variable_index(const std::string& s, int i) {
    return s.data()[i];
}

// rules: STN-18
// expect: not-stone: unsupported expression: ArraySubscriptExpr on a pointer
void written() {
    std::string s("AB");
    s.data()[1] = 'x';
}

// data() of an empty view may be null; a check makes it known non-empty.
// rules: STN-18, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
char view_unchecked(std::string_view v) {
    return v.data()[1];
}

// rules: STN-18, STN-112
// expect: stone: assuming
char view_checked(std::string_view v) {
    if (v.empty()) return ' ';
    return v.data()[1];
}

// A view's data() kept in a variable is not followed.
// rules: STN-18
// expect: not-stone: unsupported expression: ArraySubscriptExpr on a pointer
char view_kept() {
    std::string_view v("AB");
    const char* q = v.data();
    return q[1];
}

}  // namespace chars

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"chars::second", [] { return chars::second("ab") == 'b' ? 0 : 1; }},
    {"chars::terminated", [] { return chars::terminated() ? 0 : 1; }},
    {"chars::view_second", [] { return chars::view_second() ? 0 : 1; }},
    {"chars::through_local", [] { return chars::through_local("a") == 'x' ? 0 : 1; }})
#endif
