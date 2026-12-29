// std-trust: builtin
// STN-168: the same lvalue given twice to the forwarding references of a
// std container's emplace family is only copied from when the element is
// built only from builtin types and std templates.
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// rules: STN-168
// expect: stone: assuming std::map::emplace_hint
void hinted(std::map<int, int>& m, int k) { m.emplace_hint(m.end(), k, k); }

// rules: STN-168
// expect: stone: assuming std::map::emplace
void plain(std::map<int, int>& m, int k) { m.emplace(k, k); }

// rules: STN-168
// expect: stone: assuming std::unordered_map::try_emplace
void tried(std::unordered_map<int, int>& m, int k) { m.try_emplace(k, k); }

// rules: STN-168
// expect: stone: assuming std::vector::emplace
void positioned(std::vector<std::pair<int, int>>& v, int k) { v.emplace(v.end(), k, k); }

// rules: STN-168
// expect: stone: assuming std::map::emplace_hint
void strings(std::map<std::string, std::string>& m, std::string s) { m.emplace_hint(m.end(), s, s); }

// --- Rejected ---

// A constructor of the program's own may change what it is given.
struct Counted {
  int value;
  // rules: STN-168
  // expect: stone
  Counted(int& from, int& count) : value(from) { ++count; }
};

// rules: STN-168
// expect: not-stone: loans: operands 'k' and 'k' of the call to 'std::vector<Counted>::emplace' may be the same object
void own_class(std::vector<Counted>& v, int k) { v.emplace(v.end(), k, k); }

// rules: STN-168
// expect: not-stone: loans: operands 'k' and 'k' of the call to 'std::map<int, Counted>::try_emplace' may be the same object
void own_mapped(std::map<int, Counted>& m, int k) { m.try_emplace(m.end(), 1, k, k); }

// The same object moved from in the same call.
// rules: STN-168
// expect: not-stone: 'k' is used in the same call as std::move(k)
void moved(std::map<int, int>& m, int k) { m.emplace_hint(m.end(), k, std::move(k)); }

// An element of the map itself.
// rules: STN-168
// expect: not-stone: loans: operands 'm' and 'm[*].second' of the call to 'std::map<int, int>::emplace_hint'
void own_element(std::map<int, int>& m) { m.emplace_hint(m.end(), m.begin()->second, m.begin()->second); }
