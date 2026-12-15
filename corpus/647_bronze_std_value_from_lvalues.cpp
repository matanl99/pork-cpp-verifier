// BRZ-3: std::pair, std::tuple, std::optional and std::variant built from
// lvalues. Their converting constructors take a forwarding reference
// (`U&&`), which an lvalue makes `int&`; the object holds its own copy, so
// the argument is read, not written, and the flow is computed.

// std-trust: builtin
#include <optional>
#include <pork/annotations.hpp>
#include <tuple>
#include <utility>
#include <variant>

namespace values {

// rules: BRZ-2, BRZ-3
// expect: bronze: assuming
int pair_of_lvalues(int a, int b) {
    PORK_DEPENDS_RESULT(a);
    static_cast<void>(b);
    std::pair<int, int> v{a, a};
    return v.first;
}

// rules: BRZ-2, BRZ-3
// expect: bronze: assuming
int optional_of_lvalue(int a, int b) {
    PORK_DEPENDS_RESULT(a);
    static_cast<void>(b);
    std::optional<int> v{a};
    return *v;
}

// rules: BRZ-2, BRZ-3
// expect: bronze: assuming
int tuple_of_lvalues(int a, int b) {
    PORK_DEPENDS_RESULT(a);
    static_cast<void>(b);
    std::tuple<int, int> v{a, a};
    return std::get<1>(v);
}

// rules: BRZ-2, BRZ-3
// expect: bronze: assuming
int variant_of_lvalue(int a, int b) {
    PORK_DEPENDS_RESULT(a);
    static_cast<void>(b);
    std::variant<int, long> v{a};
    return std::get<0>(v);
}

// The second element comes from b.
// rules: BRZ-2
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int pair_second(int a, int b) {
    PORK_DEPENDS_RESULT(a);
    std::pair<int, int> v{a, b};
    return v.second;
}

// The pair holds a copy: a later write of x does not reach it.
// rules: BRZ-2
// expect: stone: not bronze: the assignment to 'x' at line 70 has no effect
// expect-violation
int pair_then_write(int a, int b) {
    PORK_DEPENDS_RESULT(a);
    int x = a;
    std::pair<int, int> v{x, x};
    // expect-warning: the assignment to 'x' has no effect
    x = b;
    return v.first;
}

}  // namespace values

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"values::pair_second", [] { return values::pair_second(1, 2) == 2 ? 0 : 1; }},
    {"values::pair_then_write", [] { return values::pair_then_write(1, 2) == 1 ? 0 : 1; }})
#endif
