// std-trust: builtin
#include <ranges>
#include <vector>

// The index belongs to the tuple. The second component still refers to a value.
// rules: STN-35
// expect: stone: assuming
long one_based(const std::vector<int>& samples) {
  long total = 0;
  for (auto [rank, value] : std::views::enumerate(samples)) {
    ++rank;
    total += rank * value;
  }
  return total;
}

// rules: STN-35
// expect: stone: assuming
void positions(const std::vector<int>& samples, std::vector<long>& out) {
  for (auto [offset, value] : samples | std::views::enumerate) {
    offset += 2;
    if (value) out.push_back(offset);
  }
}

// rules: STN-35
// expect: stone: assuming
void append_pairs(const std::vector<int>& a, const std::vector<int>& b, std::vector<int>& out) {
  for (const auto& [x, y] : std::views::zip(a, b)) out.push_back(x + y);
}

// rules: STN-35
// expect: stone: assuming
void copy_range(const std::vector<int>& src, std::vector<int>& dst) {
  for (auto [value] : std::views::zip(src)) dst.push_back(value);
}

// A const alias does not hide a change to the second range.
// rules: STN-35
// expect: not-stone: loans: changes 'second' while the range-for iterator borrows 'second[*]'
void append_to_second(const std::vector<int>& first, std::vector<int>& second) {
  const auto& alias = second;
  for (auto [x, y] : std::views::zip(first, alias)) second.push_back(x + y);
}

// rules: STN-35
// expect: not-stone: loans: changes 'first' while the range-for iterator borrows 'first[*]'
void invalidate_first(std::vector<int>& first, const std::vector<int>& second) {
  const auto& alias = first;
  for (auto [x, y] : std::views::zip(alias, second)) first.clear();
}

// rules: STN-35
// expect: not-stone: loans: changes 'items' while the range-for iterator borrows 'items[*]'
void invalidate_after_copy(std::vector<int>& items) {
  const auto& source = items;
  for (auto [index, item] : std::views::enumerate(source)) {
    ++index;
    items.push_back(item);
  }
}

// A reference to the local index survives an increment of the index.
// rules: STN-35
// expect: stone: assuming
long change_index_borrowed(const std::vector<int>& rows) {
  long total = 0;
  for (auto [i, row] : std::views::enumerate(rows)) {
    const auto& saved = i;
    ++i;
    total += row + saved;
  }
  return total;
}

// The same range may be read twice, but a write cannot invalidate either iterator.
// rules: STN-35
// expect: stone: assuming
void read_twice(const std::vector<int>& src, long& result) {
  for (auto [left, right] : std::views::zip(src, src)) result += left + right;
}

// rules: STN-35
// expect: not-stone: loans: operands 'src' and 'src' of the call to 'copy_range' may be the same object
void write_back(std::vector<int>& src) {
  copy_range(src, src);
}

// A pointer to the copy must not outlive the iteration.
// rules: STN-35, STN-62
// expect: not-stone: loans: 'chosen' borrows '[rank, value]', which goes out of scope
long past_iteration(const std::vector<int>& rows) {
  const long* chosen = nullptr;
  for (auto [rank, value] : std::views::enumerate(rows)) {
    if (value) chosen = &rank;
  }
  return chosen ? *chosen : 0;
}
