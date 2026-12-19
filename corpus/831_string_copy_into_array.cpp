// copy() of a std::string or std::string_view into an owned char array
// (STN-191): a constant count k with the position plus k at most N stays
// inside. copy adds no terminator, and the characters it does not write
// keep their values. The destination shall not reach the characters it
// copies (traits::copy).

// std-trust: builtin
#include <array>
#include <pork/annotations.hpp>
#include <string>
#include <string_view>

namespace copies {

// rules: STN-191, BRZ-2
// expect: bronze: assuming
bool middle() {
    PORK_DEPENDS_RESULT();
    std::string s("ABCA");
    char buf[4]{};
    auto n = s.copy(buf, 2, 1);
    return n == 2 && buf[0] == 'B' && buf[1] == 'C';
}

// The copied characters depend on the string; the rest keep their values.
// rules: STN-191, BRZ-2, BRZ-6
// expect: stone: not bronze: the result depends on p, which PORK_DEPENDS does not allow
// expect-violation
char copied_forgotten(const std::string& p, char c) {
    PORK_DEPENDS_RESULT(c);
    char buf[4]{c, c, c, c};
    p.copy(buf, 2);
    return buf[3];
}

// rules: STN-191
// expect: stone: assuming
void at_offset(std::string_view v) {
    char buf[4]{};
    v.copy(buf + 2, 2);
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay (into an array
void too_many(const std::string& p) {
    char buf[4]{};
    p.copy(buf, 5);
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay (into an array
void variable_count(const std::string& p, unsigned n) {
    char buf[4]{};
    p.copy(buf, n);
}

// rules: STN-191, STN-62
// expect: not-stone: loans: the destination of the call to 'std::basic_string_view<char>::copy' may point into the characters it copies
void into_itself(std::string& s) {
    std::string_view v(s);
    v.copy(s.data(), 2, 1);
}

// rules: STN-191, STN-62
// expect: not-stone: loans: the destination of the call to 'std::basic_string_view<char>::copy' may point into the characters it copies
void array_into_itself() {
    std::array<char, 4> b{'a', 'b', 'c', 'd'};
    std::string_view v(b.begin(), b.end());
    v.copy(b.data(), 2, 1);
}

}  // namespace copies

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"copies::middle", [] { return copies::middle() ? 0 : 1; }})
#endif
