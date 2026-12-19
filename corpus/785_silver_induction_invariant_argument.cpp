// pork-args: --silver
// std-trust: builtin
//
// SLV-156, SLV-19: a step whose precondition is the invariant of its T&
// parameter's type, called in a command loop with another argument that is
// new in each round. The invariant of the loop holds for the local object
// the round passes, not for some other object.

#include <istream>
#include <optional>
#include <string>
#include <pork/annotations.hpp>

namespace kept_object {

struct Tally {
    int total = 0;
    // rules: SLV-19
    // expect: silver
    PORK_INVARIANT(total >= 0 && total <= 50);
};

// rules: SLV-19
// expect: silver
void put(Tally& t, int amount) {
    PORK_POST(void, true);
    if (amount >= 0 && amount <= 50 - t.total) t.total += amount;
}

// rules: SLV-125
// expect: silver: assuming
int width(const std::string& s) { return static_cast<int>(s.size()); }

// rules: SLV-125
// expect: silver: assuming
std::optional<int> amount_of(const std::string& s) {
    if (s.size() > 3) return std::nullopt;
    return static_cast<int>(s.size());
}

// rules: SLV-156
// expect: silver: assuming
int through_local(std::istream& in) {
    Tally t;
    std::string line;
    while (std::getline(in, line)) {
        const int w = width(line);
        put(t, w);
    }
    return t.total;
}

// rules: SLV-156
// expect: silver: assuming
int through_call(std::istream& in) {
    Tally t;
    std::string line;
    while (std::getline(in, line)) put(t, width(line));
    return t.total;
}

// rules: SLV-156
// expect: silver: assuming
int through_optional(std::istream& in) {
    Tally t;
    std::string line;
    while (std::getline(in, line)) {
        std::optional<int> a = amount_of(line);
        if (!a) return -1;
        put(t, *a);
    }
    return t.total;
}

// The object breaks the invariant before the loop.
// rules: SLV-19, SLV-156
// expect: stone: not silver: invariant of 'kept_object::Tally' on entry to 'kept_object::put'
int broken_first(std::istream& in) {
    // expect-warning: the initialisation of 't' has no effect
    Tally t;
    t.total = -1;
    std::string line;
    while (std::getline(in, line)) put(t, width(line));
    return t.total;
}

}  // namespace kept_object
