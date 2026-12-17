// pork-args: --silver
//
// SLV-130 with a contract proved only up to N elements: model B proves the
// caller for every size while it assumes the contracts it relies on. A
// called function that is itself silver only up to N elements (a loop over
// its whole span) holds for no more, so the caller keeps model A's bound:
// summing 9 million bytes of 255 into an int overflows in the callee. A
// caller that model A could not prove (a line its bounded inputs never
// reach) is not silver then.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <vector>
#include <pork/annotations.hpp>

namespace bounded_callee {

// The whole span into an int: silver only up to --vector-bound elements.
// rules: SLV-130
// expect: silver: assuming std::span size <= 16
bool total_into(std::span<const std::uint8_t> s, int& t) {
    PORK_PRE(true);
    PORK_POST(bool, true);
    int x = 0;
    for (std::size_t j = 0; j < s.size(); ++j) x += s[j];
    t = x;
    return true;
}

// rules: SLV-130
// expect: silver: assuming std::span size <= 16
int once(std::span<const std::uint8_t> s) {
    int t = 0;
    total_into(s, t);
    return t;
}

// A step with k, proved by induction (SLV-125).
// rules: SLV-130
// expect: silver: assuming std::span size <= 16
bool total_at(std::span<const std::uint8_t> s, std::size_t k, int& t) {
    PORK_PRE(k < s.size());
    PORK_POST(bool, true);
    int x = 0;
    for (std::size_t j = 0; j < s.size(); ++j) x += s[j];
    t = x;
    return true;
}

// rules: SLV-125, SLV-130
// expect: silver: assuming std::span size <= 16
int every_round(std::span<const std::uint8_t> s) {
    int t = 0;
    for (std::size_t k = 0; k < s.size(); ++k)
        if (!total_at(s, k, t)) break;
    return t;
}

// rules: SLV-130
// expect: silver: assuming std::vector size <= 16
bool vector_total(const std::vector<std::uint8_t>& v, int& t) {
    PORK_PRE(true);
    PORK_POST(bool, true);
    int x = 0;
    for (std::size_t j = 0; j < v.size(); ++j) x += v[j];
    t = x;
    return true;
}

// rules: SLV-130
// expect: silver: assuming std::vector size <= 16
int vector_once(const std::vector<std::uint8_t>& v) {
    int t = 0;
    vector_total(v, t);
    return t;
}

// rules: SLV-130
// expect: silver: assuming std::deque size <= 16
bool deque_total(const std::deque<std::uint8_t>& d, int& t) {
    PORK_PRE(true);
    PORK_POST(bool, true);
    int x = 0;
    for (std::size_t j = 0; j < d.size(); ++j) x += d[j];
    t = x;
    return true;
}

// rules: SLV-130
// expect: silver: assuming std::deque size <= 16
int deque_once(const std::deque<std::uint8_t>& d) {
    int t = 0;
    deque_total(d, t);
    return t;
}

class Buffer {
public:
    // rules: SLV-130
    // expect: silver: assuming std::vector size <= 16
    bool total(int& t) const {
        PORK_PRE(true);
        PORK_POST(bool, true);
        int x = 0;
        for (std::size_t j = 0; j < bytes_.size(); ++j) x += bytes_[j];
        t = x;
        return true;
    }

    // rules: SLV-130
    // expect: silver: assuming std::vector size <= 16
    int sum() const {
        int t = 0;
        total(t);
        return t;
    }

private:
    std::vector<std::uint8_t> bytes_;
};

// Model A never reaches the call: only model B would make it silver.
// rules: SLV-130
// expect: stone: not silver (callee): relies on the contract of 'bounded_callee::total_into', which is silver only up to 16 elements, while model B gives it any size
int only_large(std::span<const std::uint8_t> s) {
    int t = 0;
    if (s.size() > 40) total_into(s, t);
    return t;
}

// A contract proved for every size: the caller is too.
// rules: SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
bool first_into(std::span<const std::uint8_t> s, int& t) {
    PORK_PRE(!s.empty());
    PORK_POST(bool, true);
    t = s[0];
    return true;
}

// rules: SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int first(std::span<const std::uint8_t> s) {
    int t = 0;
    if (!s.empty()) first_into(s, t);
    return t;
}

}  // namespace bounded_callee
