// Where scopes end with no statement between them, a borrower with a
// trivial destructor that is not read later is not live: its going out of
// scope uses nothing it borrows (STN-62).

// std-trust: builtin

#include <set>
#include <string>
#include <string_view>
#include <vector>

// rules: STN-62
// expect: stone: assuming
void erase_found(int k) {
  std::set<int> s = {1, 2, 3};
  auto it = s.find(k);
  if (it != s.end()) s.erase(it);
}

// rules: STN-62
// expect: stone: assuming
void erase_first(bool k) {
  std::vector<int> v = {1, 2};
  auto it = v.begin();
  if (k) v.erase(it);
}

// rules: STN-62
// expect: stone: assuming
void view_not_read(bool k) {
  std::string t = "abc";
  std::string_view sv = t;
  if (sv.empty()) return;
  if (k) t += "d";
}

// The view is read after its text is gone.
// rules: STN-62
// expect: not-stone: loans: 'sv' borrows 't[*]', which goes out of scope
std::size_t view_read_after(bool k) {
  std::string_view sv;
  {
    std::string t = "x";
    if (k) sv = t;
  }
  return sv.size();
}

// rules: STN-62
// expect: not-stone: loans: 'sv' borrows 't[*]', which goes out of scope
std::size_t loop_view_read_after(bool k) {
  std::string_view sv;
  for (int i = 0; i < 2; ++i) {
    std::string t = "x";
    if (k) sv = t;
  }
  return sv.size();
}
