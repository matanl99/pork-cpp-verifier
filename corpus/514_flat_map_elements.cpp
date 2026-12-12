// an element of a std::flat_map through its iterator. The iterator's
// operator* gives a pair of references into the key and value containers,
// and operator-> a proxy holding that pair; `it->second` and `(*it).first`
// are the element the iterator points to, as on a std::map iterator: a read
// or write of an unknown part of the map, which the loan model follows.
// std-trust: builtin
#include <flat_map>

// rules: STN-95
// expect: stone: assuming
int price_of(const std::flat_map<int, int>& prices, int item) {
  auto it = prices.find(item);
  return it == prices.end() ? 0 : it->second;
}

// rules: STN-95
// expect: stone: assuming
int total_stock(const std::flat_map<int, int>& stock) {
  int sum = 0;
  for (auto it = stock.begin(); it != stock.end(); ++it) sum += it->second;
  return sum;
}

// rules: STN-95
// expect: stone: assuming
int first_key_sum(const std::flat_map<int, int>& stock) {
  int sum = 0;
  for (auto it = stock.begin(); it != stock.end(); ++it) sum += (*it).first;
  return sum;
}

// rules: STN-95
// expect: stone: assuming
void restock(std::flat_map<int, int>& stock, int item) {
  auto it = stock.find(item);
  if (it != stock.end()) it->second = 10;
}

// rules: STN-95
// expect: stone: assuming
void reset_first(std::flat_map<int, int>& stock) {
  if (!stock.empty()) stock.begin()->second = 0;
}

// rules: STN-95
// expect: not-stone: loans: changes 'stock' while 'it' borrows
int after_insert(std::flat_map<int, int>& stock) {
  auto it = stock.find(3);
  stock.insert_or_assign(9, 1);
  return it == stock.end() ? 0 : it->second;
}

// rules: STN-95
// expect: not-stone: loans: changes 'stock' while 'count' borrows 'stock[*].second'
int held_count(std::flat_map<int, int>& stock) {
  auto it = stock.find(3);
  if (it == stock.end()) return 0;
  int& count = it->second;
  stock.insert_or_assign(9, 1);
  return count;
}

// rules: STN-95
// expect: stone: assuming
void add_item(std::flat_map<int, int>& stock, int& count) {
  stock.insert_or_assign(count, 1);
  count = 2;
}

// rules: STN-95
// expect: not-stone: loans: operands 'stock' and 'stock[*].second' of the call to 'add_item' may be the same object
void add_own(std::flat_map<int, int>& stock) {
  auto it = stock.find(3);
  if (it != stock.end()) add_item(stock, it->second);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"price_of", [] { return price_of({{1, 5}, {3, 7}}, 3) == 7 && price_of({}, 3) == 0 ? 0 : 1; }},
               {"total_stock", [] { return total_stock({{1, 5}, {3, 7}}) == 12 ? 0 : 1; }},
               {"first_key_sum", [] { return first_key_sum({{1, 5}, {3, 7}}) == 4 ? 0 : 1; }},
               {"restock", [] {
                  std::flat_map<int, int> s{{2, 1}};
                  restock(s, 2);
                  return s[2] == 10 ? 0 : 1;
                }},
               {"reset_first", [] {
                  std::flat_map<int, int> s{{2, 1}, {4, 4}};
                  reset_first(s);
                  return s[2] == 0 && s[4] == 4 ? 0 : 1;
                }},
               {"after_insert", [] {
                  std::flat_map<int, int> s{{3, 1}};
                  return after_insert(s) >= 0 ? 0 : 1;
                }},
               {"held_count", [] {
                  std::flat_map<int, int> s{{3, 1}};
                  return held_count(s) >= 0 ? 0 : 1;
                }},
               {"add_own", [] {
                  std::flat_map<int, int> s{{3, 1}};
                  add_own(s);
                  return 0;
                }})
#endif
