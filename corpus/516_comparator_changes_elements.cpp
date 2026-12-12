// STN-177: a comparator shall not change what it compares
// ([alg.sorting]/2). One that takes an element as a non-const reference is
// rejected, in every form STN-177 finds a comparator in; one taking its
// elements by value or const& keeps the strict weak order assumption.
// std-trust: builtin
#include <algorithm>
#include <queue>
#include <vector>

struct Shrink {
  // rules: STN-177
  // expect: stone
  bool operator()(int& left, int& right) const {
    --right;
    return left < right;
  }
};
struct ShrinkToo : Shrink {};
struct ShrinkAny {
  template <class T>
  // rules: STN-177
  // expect: ShrinkAny::operator()<int>: stone
  bool operator()(T& left, T& right) const {
    --right;
    return left < right;
  }
};
// rules: STN-177
// expect: stone
static bool shrink(int& left, int& right) {
  --right;
  return left < right;
}
struct Peek {
  // rules: STN-177
  // expect: stone
  bool operator()(int& left, int& right) const { return left < right; }
};

// rules: STN-177
// expect: not-stone: with the comparator 'Shrink::operator()' (takes 'left' as a non-const reference), which may change the elements it compares
void sort_shrink(std::vector<int>& heights) { std::sort(heights.begin(), heights.end(), Shrink{}); }
// rules: STN-177
// expect: not-stone: which may change the elements it compares
void sort_inherited(std::vector<int>& heights) { std::sort(heights.begin(), heights.end(), ShrinkToo{}); }
// rules: STN-177
// expect: not-stone: which may change the elements it compares
void sort_template(std::vector<int>& heights) { std::sort(heights.begin(), heights.end(), ShrinkAny{}); }
// rules: STN-177
// expect: not-stone: with the comparator 'shrink'
void sort_function(std::vector<int>& heights) { std::sort(heights.begin(), heights.end(), shrink); }
// rules: STN-177
// expect: not-stone: which may change the elements it compares
void sort_forwarding(std::vector<int>& heights) {
  std::sort(heights.begin(), heights.end(), [](auto&& left, auto&& right) { return left < right; });
}
// rules: STN-177
// expect: not-stone: which may change the elements it compares
void sort_ranges(std::vector<int>& heights) { std::ranges::sort(heights, Shrink{}); }
// A non-const reference that the body does not write through is rejected too.
// rules: STN-177
// expect: not-stone: with the comparator 'Peek::operator()'
void sort_peek(std::vector<int>& heights) { std::sort(heights.begin(), heights.end(), Peek{}); }
// rules: STN-177
// expect: not-stone: orders by 'Shrink::operator()'
int tallest(const std::vector<int>& heights) {
  std::priority_queue<int, std::vector<int>, Shrink> queue;
  for (int h : heights) queue.push(h);
  return queue.empty() ? 0 : queue.top();
}

// rules: STN-177
// expect: stone: strict weak order
void sort_const(std::vector<int>& heights) {
  std::sort(heights.begin(), heights.end(), [](const int& left, const int& right) { return left < right; });
}
// rules: STN-177
// expect: stone: strict weak order
void sort_values(std::vector<int>& heights) {
  std::sort(heights.begin(), heights.end(), [](int left, int right) { return left > right; });
}
