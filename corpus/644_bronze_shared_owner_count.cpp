// BRZ-3: use_count, expired and lock read the control block that every
// owner and observer of an object shares. A reset or a copy of another
// owner changes what they return, and the flow follows each variable, not
// the count they share: the flow is not computed. The value an owner points
// at is followed as before.

// std-trust: builtin
#include <memory>
#include <pork/annotations.hpp>

namespace owners {

// rules: BRZ-3
// expect: stone: not bronze: flow not computed: call of 'std::weak_ptr::expired' reads the count of owners, which other owners change
// expect-violation
int expired_after_reset(int a, int b) {
    PORK_DEPENDS_RESULT(a);
    auto p = std::make_shared<int>(a);
    std::weak_ptr<int> w = p;
    if (b != 0) p.reset();
    return w.expired() ? 1 : 0;
}

// rules: BRZ-3
// expect: stone: not bronze: flow not computed: call of 'std::weak_ptr::lock' reads the count of owners, which other owners change
// expect-violation
int locked_after_reset(int a, int b) {
    PORK_DEPENDS_RESULT(a);
    auto p = std::make_shared<int>(a);
    std::weak_ptr<int> w = p;
    if (b != 0) p.reset();
    auto q = w.lock();
    return q ? 1 : 0;
}

// rules: BRZ-3
// expect: stone: not bronze: flow not computed: call of 'std::shared_ptr::use_count' reads the count of owners, which other owners change
// expect-violation
long counted_after_copy(int a, int b) {
    PORK_DEPENDS_RESULT(a);
    auto p = std::make_shared<int>(a);
    std::shared_ptr<int> q;
    if (b != 0) q = p;
    return p.use_count();
}

// The value is followed: the result depends on a only.
// rules: BRZ-2
// expect: bronze: assuming
int value_of_owner(int a, int b) {
    PORK_DEPENDS_RESULT(a);
    auto p = std::make_shared<int>(a);
    auto q = p;
    static_cast<void>(b);
    return *q;
}

}  // namespace owners

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"owners::expired_after_reset", [] { return owners::expired_after_reset(3, 1) == 1 ? 0 : 1; }},
    {"owners::counted_after_copy", [] { return owners::counted_after_copy(3, 1) == 2 ? 0 : 1; }},
    {"owners::value_of_owner", [] { return owners::value_of_owner(3, 1) == 3 ? 0 : 1; }})
#endif
