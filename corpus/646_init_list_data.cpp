// STN-112: data() of a local container declared from an initializer list
// with elements is not null: the container has as many elements
// ([sequence.reqmts]). Anything that may change the container forgets it.

// std-trust: builtin
#include <pork/annotations.hpp>
#include <vector>

namespace listdata {

// rules: STN-112
// expect: stone: assuming
int first_of_list(int a) {
    std::vector<int> v{a};
    const int* r = v.data();
    return *r;
}

// rules: STN-112
// expect: stone: assuming
int first_of_assigned_list(int a, int b) {
    std::vector<int> v = {a, b};
    return *v.data();
}

// No elements: data() may be null.
// rules: STN-112
// expect: not-stone: loans: dereferences 'r', which may be null
int first_of_empty_list() {
    std::vector<int> v{};
    const int* r = v.data();
    return *r;
}

// The container may have lost its elements since.
// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int first_after_pop(int a) {
    std::vector<int> v{a};
    v.pop_back();
    return *v.data();
}

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int first_after_clear_on_a_branch(int a, bool c) {
    std::vector<int> v{a};
    if (c) v.clear();
    return *v.data();
}

}  // namespace listdata

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"listdata::first_of_list", [] { return listdata::first_of_list(4) == 4 ? 0 : 1; }},
    {"listdata::first_of_assigned_list", [] { return listdata::first_of_assigned_list(4, 5) == 4 ? 0 : 1; }})
#endif
