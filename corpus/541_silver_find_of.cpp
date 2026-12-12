// pork-args: --silver
//
// SLV-54: find_first_of, find_first_not_of, find_last_of and
// find_last_not_of on std::string and std::string_view ([string.find]). The
// proofs depend on the model's answer: the index is used as an index, and a
// branch is only safe if the found character is (not) in the set.

// std-trust: builtin
#include <string>
#include <string_view>

// Trimming: both ends, then the indices bound a substring. cbmc proves it
// in about 2 s; esbmc needs 30 to 40 s for the two searches with the substr
// after them (more than the corpus's 10 s), though each part alone is fast.
// rules: SLV-54
// expect: silver: assuming
// expect[esbmc]: stone: not silver: prover failed: esbmc timed out
std::string trim(const std::string& s) {
  auto b = s.find_first_not_of(" \t\r\n");
  if (b == std::string::npos) return std::string();
  auto e = s.find_last_not_of(" \t\r\n");
  return s.substr(b, e - b + 1);
}

// rules: SLV-54
// expect: stone: not silver: precondition of 'std::string::operator[]': index <= size()
char first_unchecked(const std::string& s) { return s[s.find_first_not_of(' ')]; }

// The found character is not in the set, so s[s.size() + 1] is never reached.
// rules: SLV-54
// expect: silver: assuming
char first_not_of_answer(const std::string& s) {
  auto i = s.find_first_not_of(' ');
  return i != std::string::npos && s[i] == ' ' ? s[s.size() + 1] : 0;
}

// The found character is in the set.
// rules: SLV-54
// expect: silver: assuming
char first_of_answer(std::string_view v) {
  auto i = v.find_first_of(",;");
  return i != std::string_view::npos && v[i] != ',' && v[i] != ';' ? v[v.size()] : 0;
}

// pos past the end: the search starts at size() - 1 ([string.find]).
// rules: SLV-54
// expect: silver: assuming
char last_of_clamped(const std::string& s) {
  auto i = s.find_last_of('x', 1000);
  return i == std::string::npos ? 0 : s[i];
}

// The found character is not in the set, searching backwards.
// rules: SLV-54
// expect: silver: assuming
char last_not_of_answer(const std::string& s, unsigned pos) {
  auto i = s.find_last_not_of("ab", pos);
  return i != std::string::npos && (s[i] == 'a' || s[i] == 'b' || i > pos) ? s[s.size() + 1] : 0;
}

// An empty set: find_first_of finds nothing, so the index is npos.
// rules: SLV-54
// expect: stone: not silver: precondition of 'std::string::operator[]': index <= size()
char empty_set_of(const std::string& s) { return s[s.find_first_of("")]; }

// An empty set: find_first_not_of finds pos when pos < size().
// rules: SLV-54
// expect: silver: assuming
char empty_set_not_of(const std::string& s) {
  if (s.size() < 3) return 0;
  return s[s.find_first_not_of("", 2)];
}

// find_last_* on an empty string is npos.
// rules: SLV-54
// expect: stone: not silver: precondition of 'std::string::operator[]': index <= size()
char last_unchecked(const std::string& s) { return s[s.find_last_of('a')]; }
