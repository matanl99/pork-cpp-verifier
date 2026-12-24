#include <vector>
#include <string>
#include <string_view>
int branch(int x) {
  if (x != 421337) return 7;
  else return 10 / (x == 421337 ? x - 421337 : 1);
}
int loops(unsigned n) {
  int k = 0;
  for (unsigned j = 0; j < n && j < 5; ++j) {
    unsigned i = 0;
    while (i < j) {
      ++i;
      if (i == 1) continue;
      if (i == 3) break;
      ++k;
    }
  }
  return 42 / (k - 3);
}
struct Counters {
  int offset;
  std::vector<int> values;
  int read() const {
    if (values.empty()) return 0;
    return values[values.size()];
  }
};
int string_index(const std::string& text) {
  if (text.empty()) return 1;
  return text.at(text.size());
}
int view_index(std::string_view text) {
  if (text.size() == 3 && text[0] == 'x') return text[3];
  return 1;
}
int bounded(unsigned n) {
  int k = 0;
  for (unsigned i = 0; i < n && i < 3; ++i) ++k;
  return 7 / (k + 1);
}
