// std-trust: builtin
//
// STN-76, STN-10: assigning a std class through a call that is a path
// (`x.get() = "a";`, `entry(m, k) = "one";`) is a call of the class's
// operator= on the result. It changes the object or argument, as the
// built-in assignment of an int does; it is not a second side effect.
// The right side is bound to a reference that operator= reads after the
// call on the left has run, so it shall be a new value or a local const.

#include <map>
#include <string>
#include <vector>

struct Names {
  std::string first;
  std::vector<std::string> all;
  // rules: STN-76
  // expect: stone: assuming
  std::string& name() { return first; }
  // rules: STN-76
  // expect: stone: assuming
  std::string& at(std::size_t i) { return all[i]; }
  // rules: STN-76
  // expect: stone: assuming
  std::vector<std::string>& list() { return all; }
};

// rules: STN-10
// expect: stone: assuming
std::string& entry(std::map<int, std::string>& m, int k) { return m[k]; }

// rules: STN-10
// expect: stone: assuming
std::string& appended(std::vector<std::string>& v) {
  v.push_back("new");
  return v.back();
}

// rules: STN-10
// expect: stone: assuming
std::vector<int>& grown(std::vector<std::vector<int>>& v) {
  v.push_back({});
  return v.back();
}

// --- Allowed ----------------------------------------------------------------

// rules: STN-76
// expect: stone: assuming
void set_literal(Names& n) { n.name() = "ada"; }

// rules: STN-76
// expect: stone: assuming
void append_literal(Names& n) { n.at(0) += "!"; }

// rules: STN-76
// expect: stone: assuming
void set_list(Names& n) { n.list() = {"a", "b"}; }

// rules: STN-76
// expect: stone: assuming
void set_temporary(Names& n) { n.name() = std::string(n.first); }

// rules: STN-10
// expect: stone: assuming
void set_entry(std::map<int, std::string>& m) { entry(m, 1) = "one"; }

// rules: STN-10
// expect: stone: assuming
void set_entry_local(std::map<int, std::string>& m) {
  const std::string two = "two";
  entry(m, 2) = two;
}

// rules: STN-10
// expect: stone: assuming
void set_appended(std::vector<std::string>& v) {
  const std::string copy = v[0];
  appended(v) = copy;
}

// --- Rejected ---------------------------------------------------------------

// The right side is an element of v, which appended may move.
// rules: STN-10
// expect: not-stone: side effect inside expression: the right side of an assignment through 'appended' may refer to what the call changes (copy it to a local const variable first)
void set_from_element(std::vector<std::string>& v) { appended(v) = v[0]; }

// rules: STN-10
// expect: not-stone: side effect inside expression: the right side of an assignment through 'grown' may refer to what the call changes (copy it to a local const variable first)
void set_from_inner(std::vector<std::vector<int>>& v) { grown(v) = v[0]; }

// A const reference parameter may be the object the call changes.
// rules: STN-76
// expect: not-stone: side effect inside expression: the right side of an assignment through 'Names::name' may refer to what the call changes (copy it to a local const variable first)
void set_from_param(Names& n, const std::string& s) { n.name() = s; }

// rules: STN-76
// expect: not-stone: side effect inside expression: the right side of an assignment through 'Names::at' may refer to what the call changes (copy it to a local const variable first)
void set_from_call(Names& n) { n.at(0) = n.at(1); }

// A non-const local may be borrowed by what the call reaches.
// rules: STN-10
// expect: not-stone: side effect inside expression: the right side of an assignment through 'entry' may refer to what the call changes (copy it to a local const variable first)
void set_from_local(std::map<int, std::string>& m) {
  std::string s = "s";
  entry(m, 3) = s;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"set_literal", [] { Names n{"x", {"a"}}; set_literal(n); return n.first == "ada" ? 0 : 1; }},
               {"append_literal", [] { Names n{"x", {"a"}}; append_literal(n); return n.all[0] == "a!" ? 0 : 1; }},
               {"set_entry", [] { std::map<int, std::string> m; set_entry(m); return m[1] == "one" ? 0 : 1; }},
               {"set_appended", [] {
                  std::vector<std::string> v{"first"};
                  set_appended(v);
                  return v.size() == 2 && v[1] == "first" ? 0 : 1;
                }},
               {"set_from_element", [] {
                  std::vector<std::string> v{"a long string that does not fit in the small buffer"};
                  v.shrink_to_fit();
                  set_from_element(v);
                  return v.size() == 2 ? 0 : 1;
                }},
               {"set_from_inner", [] {
                  std::vector<std::vector<int>> v{{1, 2, 3}};
                  v.shrink_to_fit();
                  set_from_inner(v);
                  return v.size() == 2 ? 0 : 1;
                }});
#endif
