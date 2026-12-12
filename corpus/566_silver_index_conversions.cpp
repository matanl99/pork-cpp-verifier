// pork-args: --silver
//
// SLV-121: the index of a bounds-checked operator[] or at() that turns from
// a signed type into an unsigned one at least as wide is not checked as a
// conversion: a negative index becomes a value above any size, and the
// bounds check of the call is the finding. Other conversions stay checked.

// std-trust: builtin
#include <array>
#include <deque>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace slots {

// rules: SLV-121
// expect: stone: not silver: precondition of 'std::array::operator[]': index < size()
int in_array(const std::array<int, 8>& cells, int where) {
    return cells[where];
}

// rules: SLV-121
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size()
int in_vector(const std::vector<int>& cells, int where) {
    return cells[where];
}

// rules: SLV-121
// expect: stone: not silver: precondition of 'std::deque::operator[]': index < size()
int in_deque(const std::deque<int>& cells, int where) {
    return cells[where];
}

// rules: SLV-121
// expect: stone: not silver: precondition of 'std::string::operator[]'
char in_string(const std::string& text, int where) {
    return text[where];
}

// rules: SLV-121
// expect: stone: not silver: precondition of 'std::string_view::operator[]': index < size()
char in_view(std::string_view text, int where) {
    return text[where];
}

// rules: SLV-121
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size()
int in_span(std::span<const int> cells, int where) {
    return cells[where];
}

// rules: SLV-121
// expect: stone: not silver: precondition of 'std::vector::at': index < size()
int checked_at(const std::vector<int>& cells, int where) {
    return cells.at(where);
}

// A guarded signed index: silver, without a second check per read.
// rules: SLV-121
// expect: silver: assuming
int guarded(const std::array<int, 8>& cells, int where) {
    if (where < 0 || where >= 8) return 0;
    return cells[where];
}

// rules: SLV-121
// expect: silver: assuming
int sum_by_int(const std::array<int, 64>& cells) {
    int kept = 0;
    for (int at = 0; at < 64; ++at) {
        if (cells[at] > 0 && cells[at] < 1000) kept += cells[at];
    }
    return kept;
}

// Not an index: the conversion is still checked.
// rules: SLV-121
// expect: stone: not silver: integer conversion out of range
unsigned long as_count(int where) {
    return where;
}

}  // namespace slots
