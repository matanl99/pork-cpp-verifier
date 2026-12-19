// A local std::string_view whose values all view a string literal, a local
// or parameter std::string, a std::string_view parameter or another such
// view has a flow (BRZ-11): a read of the view reads the view and the
// strings it may view as they are then. A view of a literal depends only
// on what moved it.

// std-trust: builtin
#include <pork/annotations.hpp>
#include <string>
#include <string_view>

namespace views {

// rules: BRZ-11
// expect: bronze: assuming
bool literal_size() {
    PORK_DEPENDS_RESULT();
    std::string_view s("ABCA");
    return s.size() == 4;
}

// rules: BRZ-11
// expect: bronze: assuming
bool literal_find() {
    PORK_DEPENDS_RESULT();
    std::string_view s("ABCA");
    return s.find('A') == 0 && s[1] == 'B';
}

// rules: BRZ-11
// expect: bronze: assuming
bool shortened(unsigned n) {
    PORK_DEPENDS_RESULT(n);
    std::string_view s("ABCA");
    s.remove_prefix(n);
    return s == "BCA";
}

// The view of a parameter keeps its dependency on it.
// rules: BRZ-11
// expect: bronze: assuming
char first_of(const std::string& p) {
    PORK_DEPENDS_RESULT(p);
    std::string_view v = p;
    return v.substr(0, 1)[0];
}

// rules: BRZ-11, BRZ-6
// expect: stone: not bronze: the result depends on p, which PORK_DEPENDS does not allow
// expect-violation
char first_of_forgotten(const std::string& p) {
    PORK_DEPENDS_RESULT();
    std::string_view v = p;
    return v[0];
}

// A write of the viewed string after the view was taken is read through it.
// rules: BRZ-11, BRZ-6
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
char written_after(int a, char b) {
    PORK_DEPENDS_RESULT(a);
    std::string o(2, static_cast<char>(a));
    std::string_view v = o;
    o[0] = b;
    return v[0];
}

// rules: BRZ-11
// expect: bronze: assuming
char written_after_allowed(int a, char b) {
    PORK_DEPENDS_RESULT(a, b);
    std::string o(2, static_cast<char>(a));
    std::string_view v = o;
    o[0] = b;
    return v[0];
}

// An assigned view depends on what chose its value.
// rules: BRZ-11, BRZ-6
// expect: stone: not bronze: the result depends on c, which PORK_DEPENDS does not allow
// expect-violation
char chosen(bool c, std::string_view p, std::string_view q) {
    PORK_DEPENDS_RESULT(p, q);
    std::string_view v = p;
    if (c) v = q;
    return v.empty() ? ' ' : v[0];
}

// A view that is swapped is not followed.
// rules: BRZ-3
// expect: stone: not bronze: flow not computed: call of 'std::basic_string_view<char>::swap' changes an object that is not a known place
// expect-violation
char swapped(std::string_view p, std::string_view q) {
    PORK_DEPENDS_RESULT(p, q);
    std::string_view v = p;
    std::string_view w = q;
    v.swap(w);
    return v.empty() ? ' ' : v[0];
}

}  // namespace views

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"views::shortened", [] { return views::shortened(1) ? 0 : 1; }},
    {"views::written_after_allowed", [] { return views::written_after_allowed('a', 'b') == 'b' ? 0 : 1; }})
#endif
