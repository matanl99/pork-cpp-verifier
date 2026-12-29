// std-trust: builtin
#include <iterator>
#include <list>
#include <vector>

// rules: STN-35
// expect: stone: assuming
int traverse() {
  std::list<int> values{3, 5, 7};
  std::counted_iterator it(values.begin(), 3);
  int sum = 0;
  while (it != std::default_sentinel) {
    sum += *it;
    ++it;
  }
  return sum;
}

// rules: STN-35
// expect: stone: assuming
int prefix() {
  std::vector<int> values{2, 4, 8};
  auto it = std::counted_iterator(values.begin(), 2);
  int sum = 0;
  for (; it != std::default_sentinel; ++it) sum += *it;
  return sum;
}

// rules: STN-35
// expect: stone: assuming
int last_element() {
  std::vector<int> values{3, 6, 9};
  std::counted_iterator it(values.begin() + 1, 2);
  ++it;
  return *it.base();
}

// rules: STN-35
// expect: stone: assuming
bool zero() {
  std::list<int> values{};
  std::counted_iterator it(values.begin(), 0);
  return it == std::default_sentinel;
}

// rules: STN-35
// expect: stone: assuming
bool exhausted() {
  std::list<int> values{1};
  std::counted_iterator it(values.cbegin(), 1);
  ++it;
  return it.count() == 0;
}

// rules: STN-35
// expect: not-stone: bounded std::counted_iterator
int too_many() {
  std::vector<int> values{3, 6, 9};
  std::counted_iterator it(values.begin() + 1, 3);
  return *it;
}

// rules: STN-35
// expect: not-stone: bounded std::counted_iterator
int negative() {
  std::list<int> values{2};
  std::counted_iterator it(values.begin(), -1);
  return *it;
}

// rules: STN-35
// expect: not-stone: bounded std::counted_iterator
int unrepresentable() {
  std::list<int> values{2};
  std::counted_iterator it(values.begin(), 18446744073709551615ULL);
  return *it;
}

// rules: STN-35
// expect: not-stone: bounded std::counted_iterator
int unknown(int n) {
  std::vector<int> values{1, 2};
  std::counted_iterator it(values.begin(), n);
  return *it;
}

// rules: STN-35
// expect: not-stone: bounded std::counted_iterator
int past_end() {
  std::list<int> values{9};
  std::counted_iterator it(values.begin(), 1);
  ++it;
  ++it;
  return it.count();
}

// rules: STN-35
// expect: not-stone: bounded std::counted_iterator
int read_empty() {
  std::vector<int> values{9};
  std::counted_iterator it(values.begin(), 0);
  return *it;
}

// rules: STN-35
// expect: not-stone: bounded std::counted_iterator
int after_step() {
  std::list<int> values{9};
  std::counted_iterator it(values.begin(), 1);
  ++it;
  return *it.base();
}

// rules: STN-35
// expect: not-stone: bounded std::counted_iterator
int invalidated() {
  std::vector<int> values{5, 6};
  std::counted_iterator it(values.begin(), 2);
  values.clear();
  return *it;
}

// rules: STN-35
// expect: not-stone: bounded std::counted_iterator
int two_steps() {
  std::list<int> values{9};
  std::counted_iterator it(values.begin(), 1);
  while (it != std::default_sentinel) {
    ++it;
    ++it;
  }
  return 0;
}

// rules: STN-35
// expect: not-stone: bounded std::counted_iterator
int changed_before() {
  std::vector<int> values{4, 5};
  values.pop_back();
  std::counted_iterator it(values.begin(), 2);
  return *it;
}

// rules: STN-35
// expect: not-stone: bounded std::counted_iterator
int unknown_range(const std::list<int>& items) {
  std::counted_iterator it(items.begin(), 1);
  return *it;
}

// rules: STN-35
// expect: not-stone: bounded std::counted_iterator
int aliased() {
  std::vector<int> values{3, 5};
  std::counted_iterator it(values.begin(), 1);
  auto& alias = it;
  ++alias;
  return *it;
}

// rules: STN-35
// expect: not-stone: bounded std::counted_iterator
int check_after_loop() {
  std::list<int> values{3, 5};
  std::counted_iterator it(values.begin(), 2);
  while (it != std::default_sentinel) {
    ++it;
  }
  return *it;
}
