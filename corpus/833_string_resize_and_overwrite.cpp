// s.resize_and_overwrite(n, op) (STN-235): op is a lambda written in the
// call that does not throw, calls only noexcept functions and leaves its
// parameters alone; in it p[k] with a constant k is read and written like
// *(p + k).

// std-trust: builtin
#include <pork/annotations.hpp>
#include <stdexcept>
#include <string>

namespace overwrite {

// rules: STN-235, BRZ-2
// expect: bronze: assuming
bool two_chars() {
    PORK_DEPENDS_RESULT();
    std::string s("ABCA");
    s.resize_and_overwrite(2, [](char* p, std::size_t n) {
        p[0] = 'X';
        p[1] = 'Y';
        return n;
    });
    return s == "XY";
}

// The written characters depend on what was written.
// rules: STN-235, BRZ-2, BRZ-6
// expect: stone: not bronze: the result depends on c, which PORK_DEPENDS does not allow
// expect-violation
char written(char c) {
    PORK_DEPENDS_RESULT();
    std::string s("ABCA");
    s.resize_and_overwrite(2, [c](char* p, std::size_t n) {
        p[1] = c;
        return n;
    });
    return s[1];
}

// rules: STN-235
// expect: not-stone: the operation of resize_and_overwrite throws
void throwing(std::size_t k) {
    std::string s("ABCA");
    s.resize_and_overwrite(2, [k](char* p, std::size_t n) {
        if (k > 5) throw std::runtime_error("too long");
        p[0] = 'a';
        return n;
    });
}

// rules: STN-83
// expect: stone: assuming throws std::invalid_argument
int checked(int v) {
    if (v < 0) throw std::invalid_argument("negative");
    return v;
}

// rules: STN-235
// expect: not-stone: the operation of resize_and_overwrite calls a function that may throw
void calls_throwing(int v) {
    std::string s("ABCA");
    s.resize_and_overwrite(2, [v](char* p, std::size_t n) {
        p[0] = static_cast<char>(checked(v));
        return n;
    });
}

// rules: STN-235
// expect: not-stone: the operation of resize_and_overwrite modifies its parameter 'n'
void count_changed() {
    std::string s("ABCA");
    s.resize_and_overwrite(2, [](char* p, std::size_t n) {
        p[0] = 'a';
        --n;
        return n;
    });
}

// rules: STN-235, STN-39
// expect: not-stone: in lambda argument: unsupported expression: ArraySubscriptExpr on a pointer
void variable_index(unsigned i) {
    std::string s("ABCA");
    s.resize_and_overwrite(2, [i](char* p, std::size_t n) {
        p[i] = 'x';
        return n;
    });
}

}  // namespace overwrite

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"overwrite::two_chars", [] { return overwrite::two_chars() ? 0 : 1; }},
               {"overwrite::written", [] { return overwrite::written('q') == 'q' ? 0 : 1; }})
#endif
