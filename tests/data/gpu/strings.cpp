#include <string>
#include <string_view>
int first_char(const std::string& s) { return s[0] == 'a' ? 1 : 0; }
int last_char(std::string_view s) { return s.back(); }
int find_x(std::string_view s) {
  auto pos = s.find('x');
  return s[pos];
}
int digits(std::string_view s) {
  int n = 0;
  for (char c : s) {
    if (c < '0' || c > '9') return -1;
    n = n * 10 + (c - '0');
    if (n > 1000) return -2;
  }
  return 100 / (n - 19);
}
int prefix(std::string_view s) {
  if (s.starts_with("0x")) return s[2];
  return 0;
}
int compare(const std::string& s) {
  if (s == "abc") return 10 / (int(s.size()) - 3);
  return 1;
}
int substr_len(std::string_view s) {
  auto t = s.substr(1);
  return int(t.size());
}
int append(const std::string& s) {
  std::string t = s;
  t += '!';
  return 5 / (int(t.size()) - 3);
}
int empty_front(const std::string& s) { return s.front(); }
int count_spaces(std::string_view s) {
  int k = 0;
  for (char c : s) if (c == ' ') ++k;
  return 7 / (k - 2);
}
int safe_len(std::string_view s) { return s.empty() ? 0 : s[0]; }
