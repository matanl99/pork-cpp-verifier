// STN-4, STN-77, STN-87: std::ranges algorithms whose range forms std.txt
// gives roles to, and the numeric and permutation algorithms, in the
// built-in std trust.
// std-trust: builtin

#include <algorithm>
#include <numeric>
#include <vector>

// rules: STN-87
// expect: stone: assuming
bool all_positive(const std::vector<int>& v) { return std::ranges::all_of(v, [](int x) { return x > 0; }); }

// rules: STN-87
// expect: stone: assuming
long count_three(const std::vector<int>& v) { return std::ranges::count(v, 3); }

// rules: STN-87
// expect: stone: assuming
void sort_reverse(std::vector<int>& v) {
  std::ranges::stable_sort(v);
  std::ranges::reverse(v);
}

// rules: STN-87
// expect: stone: assuming
bool has_seven(const std::vector<int>& v) { return std::ranges::binary_search(v, 7); }

// rules: STN-77
// expect: stone: assuming
void running_sum(std::vector<int>& v) { std::partial_sum(v.begin(), v.end(), v.begin()); }

// [partial.sum]: result may be first, no other position in the range.
// rules: STN-77
// expect: not-stone: loans: iterator arguments 1 and 3 of 'std::partial_sum' may point into the same object
void shifted_sum(std::vector<int>& v) {
  if (v.size() > 2) std::partial_sum(v.begin(), v.end() - 1, v.begin() + 1);
}

// rules: STN-77
// expect: stone: assuming
int total(const std::vector<int>& v) { return std::reduce(v.begin(), v.end(), 0); }

// rules: STN-77
// expect: stone: assuming
bool next_order(std::vector<int>& v) { return std::next_permutation(v.begin(), v.end()); }

// rules: STN-77
// expect: not-stone: loans: the range (first, last) of 'std::next_permutation' is 'v[*]' to 'w[*]'
bool mixed_order(std::vector<int>& v, std::vector<int>& w) { return std::next_permutation(v.begin(), w.end()); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"all_positive", [] { return all_positive({1, 2}) && !all_positive({0}) ? 0 : 1; }},
    {"count_three", [] { return count_three({3, 1, 3}) == 2 ? 0 : 1; }},
    {"sort_reverse", [] {
       std::vector<int> v{2, 3, 1};
       sort_reverse(v);
       return v == std::vector<int>{3, 2, 1} ? 0 : 1;
     }},
    {"has_seven", [] { return has_seven({1, 7, 9}) ? 0 : 1; }},
    {"running_sum", [] {
       std::vector<int> v{1, 2, 3};
       running_sum(v);
       return v.back() == 6 ? 0 : 1;
     }},
    {"total", [] { return total({1, 2, 3}) == 6 ? 0 : 1; }},
    {"next_order", [] {
       std::vector<int> v{1, 2};
       return next_order(v) && v[0] == 2 ? 0 : 1;
     }})
#endif
