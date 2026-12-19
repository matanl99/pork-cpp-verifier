// s.insert_range(p, rg) and s.replace_with_range(i1, i2, rg) of a
// std::string (STN-150): the positions point into s, the range is a
// separate source. An iterator kept from before the call is invalidated;
// the one insert_range returns is not.

// std-trust: builtin
#include <pork/annotations.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace ranges_in {

// rules: STN-150, BRZ-2
// expect: bronze: assuming
bool inserted() {
    PORK_DEPENDS_RESULT();
    std::string s("ABCA");
    s.insert_range(s.begin(), std::string_view("XY"));
    return s == "XYABCA";
}

// rules: STN-150, BRZ-2
// expect: bronze: assuming
bool replaced() {
    PORK_DEPENDS_RESULT();
    std::string s("ABCA");
    s.replace_with_range(s.begin(), s.end(), std::string_view("XY"));
    return s == "XY";
}

// rules: STN-150
// expect: stone: assuming
void from_vector(std::string& s, const std::vector<char>& v) {
    s.replace_with_range(s.begin(), s.end(), v);
}

// rules: STN-150
// expect: stone: assuming
char returned_position() {
    std::string s("ABCA");
    auto it = s.insert_range(s.begin(), std::string_view("XY"));
    return *it;
}

// rules: STN-150, STN-62
// expect: not-stone: loans: changes 's' while 'it' borrows 's[*]' and is used later
char kept_position() {
    std::string s("ABCA");
    auto it = s.begin();
    s.insert_range(s.end(), std::string_view("XY"));
    return *it;
}

// rules: STN-150, STN-62
// expect: not-stone: loans: operands 's' and 's[*]' of the call to 'std::basic_string<char>::insert_range' may be the same object and one is changed
void from_itself(std::string& s) {
    s.insert_range(s.begin(), std::string_view(s));
}

// rules: STN-150, STN-62
// expect: not-stone: loans: the iterator argument of 'std::basic_string<char>::replace_with_range' must point into 's', not 't[*]'
void positions_elsewhere(std::string& s, std::string& t) {
    s.replace_with_range(t.begin(), t.end(), std::string_view("x"));
}

}  // namespace ranges_in

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"ranges_in::inserted", [] { return ranges_in::inserted() ? 0 : 1; }},
               {"ranges_in::replaced", [] { return ranges_in::replaced() ? 0 : 1; }},
               {"ranges_in::returned_position", [] { return ranges_in::returned_position() == 'X' ? 0 : 1; }})
#endif
