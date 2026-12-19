// A const member of a standard iterator (operator*, operator->) and a
// comparison or difference of such iterators only read (BRZ-12): `*s.begin()`
// and `s.end() != s.begin()` on a std::string s depend on s, as with
// cbegin() and cend(). A write through the reference they give needs a
// known place.

// std-trust: builtin
#include <pork/annotations.hpp>
#include <string>

namespace iterreads {

// rules: BRZ-12
// expect: bronze: assuming
bool first() {
    PORK_DEPENDS_RESULT();
    std::string s("ABCA");
    return *s.begin() == 'A';
}

// rules: BRZ-12
// expect: bronze: assuming
bool last() {
    PORK_DEPENDS_RESULT();
    std::string s("ABCA");
    return *s.rbegin() == 'A';
}

// rules: BRZ-12
// expect: bronze: assuming
bool bounds_differ() {
    PORK_DEPENDS_RESULT();
    std::string s("ABCA");
    return s.end() != s.begin() && s.rend() != s.rbegin();
}

// The read keeps its dependency on the string.
// rules: BRZ-12, BRZ-6
// expect: stone: not bronze: the result depends on p, which PORK_DEPENDS does not allow
// expect-violation
bool first_of(const std::string& p) {
    PORK_DEPENDS_RESULT();
    std::string s = p;
    return !s.empty() && *s.begin() == 'A';
}

// rules: BRZ-12
// expect: bronze: assuming
long length_of(const std::string& p) {
    PORK_DEPENDS_RESULT(p);
    std::string s = p;
    return s.end() - s.begin();
}

// A write through the iterator has no known place.
// rules: BRZ-3
// expect: stone: not bronze: flow not computed: assignment to something that is not a known place
// expect-violation
char written(char c) {
    PORK_DEPENDS_RESULT(c);
    std::string s("AB");
    *s.begin() = c;
    return s[0];
}

}  // namespace iterreads

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"iterreads::first", [] { return iterreads::first() ? 0 : 1; }},
    {"iterreads::length_of", [] { return iterreads::length_of("abc") == 3 ? 0 : 1; }})
#endif
