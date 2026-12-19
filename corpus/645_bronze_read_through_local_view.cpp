// A local iterator or reference wrapper into const elements reads its
// target when it is read, not when it was bound: `v[0] = b` after
// `auto r = v.cbegin()` changes what `*r` gives. An iterator into a
// container that is a known place is followed (BRZ-13); otherwise the flow
// of the function is not computed (BRZ-3).

// std-trust: builtin
#include <array>
#include <functional>
#include <pork/annotations.hpp>
#include <string>
#include <vector>

namespace viewreads {

// The iterator is followed (BRZ-13): the read sees b.
// rules: BRZ-13, BRZ-6
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int first_after_write(std::vector<int>& v, int b) {
    PORK_DEPENDS_RESULT(v);
    auto r = v.cbegin();
    v[0] = b;
    return *r;
}

// rules: BRZ-3
// expect: stone: not bronze: flow not computed: read of a local view or iterator, whose target is not a known place
// expect-violation
int wrapped_after_write(std::array<int, 2>& v, int b) {
    PORK_DEPENDS_RESULT(v);
    auto r = std::cref(v[0]);
    v[0] = b;
    return r.get();
}

// A local container: the read sees the write (BRZ-13).
// rules: BRZ-13, BRZ-6
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int local_after_write(int a, int b) {
    PORK_DEPENDS_RESULT(a);
    std::string s(2, static_cast<char>(a));
    auto r = s.cbegin();
    s[0] = static_cast<char>(b);
    return *r;
}

// Reading the element itself is followed.
// rules: BRZ-2
// expect: bronze: assuming
int element_after_write(std::vector<int>& v, int b) {
    PORK_DEPENDS_RESULT(v, b);
    v[0] = b;
    return v[0];
}

}  // namespace viewreads

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"viewreads::first_after_write", [] {
       std::vector<int> v{7};
       return viewreads::first_after_write(v, 8) == 8 ? 0 : 1;
     }},
    {"viewreads::local_after_write", [] { return viewreads::local_after_write(1, 2) == 2 ? 0 : 1; }})
#endif
