// A caller can inspect an output after catching an exception.
// std-trust: builtin
#include <algorithm>
#include <memory>
#include <pork/annotations.hpp>
#include <vector>

// rules: BRZ-7, BRZ-8
// expect: stone
int next_value(int x) { return x; }

// rules: BRZ-7, BRZ-8
// expect: stone
int fixed_value() noexcept { return 12; }

// rules: BRZ-7, BRZ-8
// expect: stone
void replace(int& out) {
    out = 0;
    out = next_value(4);
}

// rules: BRZ-7, BRZ-8
// expect: stone: assuming
void allocate(int& out) {
    out = 0;
    auto n = std::make_unique<int>(9);
    out = *n;
}

// rules: BRZ-7, BRZ-8
// expect: stone: assuming
void replace_items(std::vector<int>& out, const std::vector<int>& items) {
    out.clear();
    auto n = std::make_unique<int>(9);
    out = items;
    out.push_back(*n);
}

struct Counter {
    int value;

    // rules: BRZ-7, BRZ-8
    // expect: stone
    void update() {
        value = 0;
        value = next_value(3);
    }
};

// rules: BRZ-7, BRZ-8
// expect: stone
void no_throw(int& out) {
    // expect-warning: the assignment to 'out' has no effect
    out = 0;
    out = fixed_value();
}

// rules: BRZ-7, BRZ-8
// expect: stone
int local() {
    int value;
    // expect-warning: the assignment to 'value' has no effect
    value = 0;
    value = next_value(8);
    return value;
}

// rules: BRZ-7, BRZ-8
// expect: stone
void before_call(int& out) {
    // expect-warning: the assignment to 'out' has no effect
    out = 0;
    out = 1;
    out = next_value(2);
}

// rules: BRZ-7, BRZ-8
// expect: stone
void terminates(int& out) noexcept {
    // expect-warning: the assignment to 'out' has no effect
    out = 0;
    out = next_value(5);
}

// The extra warning paths leave the requirement verdict unchanged.
// rules: BRZ-6, BRZ-7, BRZ-8
// expect: stone: not bronze: the assignment to 'out'
// expect-violation
void checked(int& out, int x) {
    PORK_DEPENDS(out, x);
    out = 0;
    out = next_value(x);
}

// The call is on the other branch. It cannot expose the first store.
// rules: BRZ-7, BRZ-8
// expect: stone
void branches(int& out, bool choose) {
    if (choose) {
        // expect-warning: the assignment to 'out' has no effect
        out = 1;
    } else {
        out = next_value(2);
        return;
    }
    out = 3;
}

// No exception from comparing integers.
// rules: BRZ-7, BRZ-8
// expect: stone: assuming
void minimum(int& out, int x, int y) {
    // expect-warning: the assignment to 'out' has no effect
    out = 1;
    out = std::min(x, y);
}
