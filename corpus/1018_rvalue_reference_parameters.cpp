// STN-12, STN-72: a T&& parameter is analysed as a T& parameter; std::move
// from it (and std::forward<T> with T not a reference) follows the rules of
// a move source. std::forward<T&>(x) is x as an lvalue.

// std-trust: builtin

#include <string>
#include <utility>
#include <vector>

class Name {
 public:
  // rules: STN-12, STN-72
  // expect: stone: assuming
  explicit Name(std::string&& s) : s_(std::move(s)) {}
  // rules: STN-12, STN-72
  // expect: stone: assuming
  void set(std::string&& s) { s_ = std::move(s); }
  // rules: STN-1
  // expect: stone: assuming
  std::size_t size() const { return s_.size(); }

 private:
  std::string s_;
};

// rules: STN-12, STN-72
// expect: stone: assuming
void keep(std::vector<std::string>& out, std::string&& s) { out.push_back(std::move(s)); }

// rules: STN-12, STN-72
// expect: add<int &>: stone: assuming
// expect: add<int>: stone: assuming
template <typename T> void add(std::vector<int>& out, T&& x) {
  out.push_back(std::forward<T>(x));
}

// rules: STN-12, STN-72
// expect: stone: assuming
void use_add(std::vector<int>& v) {
  int a = 1;
  add(v, a);
  add(v, 2);
}

// rules: STN-12, STN-72
// expect: stone: assuming
std::size_t named(std::vector<std::string>& v) {
  std::string s = "a";
  keep(v, std::move(s));
  keep(v, std::string("b"));
  Name n(std::string("c"));
  n.set(std::string("d"));
  return v.size() + n.size();
}

// rules: STN-72
// expect: not-stone: 's' is used after std::move(s)
std::size_t used_after(std::string&& s) {
  std::string t = std::move(s);
  return s.size() + t.size();
}

// rules: STN-72
// expect: not-stone: std::move(s) in a loop
void moved_in_loop(std::vector<std::string>& out, std::string&& s) {
  for (int i = 0; i < 2; ++i) out.push_back(std::move(s));
}

// rules: STN-72, STN-57
// expect: not-stone: 'v' is used in the same call as std::move(v[...])
void own_element(std::vector<std::string>& v) { keep(v, std::move(v[0])); }

// rules: STN-12, STN-72
// expect: add_text<std::basic_string<char> &>: stone: assuming
template <typename T> void add_text(std::vector<std::string>& out, T&& x) {
  out.push_back(std::forward<T>(x));
}

// rules: STN-72, STN-62
// expect: not-stone: loans: operands 'v' and 'v[*]' of the call to 'add_text' may be the same object and one is changed
void own_element_forwarded(std::vector<std::string>& v) { add_text(v, v[0]); }
