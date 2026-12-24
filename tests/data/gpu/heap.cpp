#include <string_view>
#include <vector>
// The harness gives each element of the vector storage of its own.
int total_length(const std::vector<std::string_view>& words) {
  int n = 0;
  for (auto w : words) n += int(w.size());
  return 100 / (n - 5);
}
int first_letters(const std::vector<std::string_view>& words) {
  int n = 0;
  for (auto w : words)
    if (!w.empty() && w[0] == 'q') ++n;
  return 10 / (n - 2);
}
int second_word(const std::vector<std::string_view>& words) {
  if (words.size() < 2) return 0;
  return words[1][0];
}
int safe_words(const std::vector<std::string_view>& words) {
  int n = 0;
  for (auto w : words)
    if (w.empty()) ++n;
  return n;
}
