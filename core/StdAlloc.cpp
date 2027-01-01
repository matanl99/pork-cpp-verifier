#include "StdAlloc.hpp"

#include <sstream>

namespace pork {

std::string stdAllocName(std::string_view name) {
  if (name.starts_with("__gnu_cxx::") || name.starts_with("std::")) return std::string(name);
  return "std::" + std::string(name);
}

namespace {

std::set<std::string> splitList(const std::string& s) {
  std::set<std::string> out;
  std::size_t start = 0;
  while (start <= s.size()) {
    std::size_t comma = s.find(',', start);
    if (comma == std::string::npos) comma = s.size();
    if (comma > start) out.insert(stdAllocName(s.substr(start, comma - start)));
    start = comma + 1;
  }
  return out;
}

}  // namespace

StdAllocList parseStdAlloc(std::string_view text) {
  StdAllocList list;
  std::istringstream in{std::string(text)};
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line.starts_with('#')) continue;
    const std::size_t open = line.find(" [");
    const std::size_t close = line.find(']', open == std::string::npos ? 0 : open);
    const std::size_t space = line.find(' ');
    if (open == std::string::npos || close == std::string::npos || space == std::string::npos || space >= open) {
      list.problems.push_back(line);
      continue;
    }
    const std::string kind = line.substr(0, space);
    const std::string name = line.substr(space + 1, open - space - 1);
    StdAllocLine l;
    l.section = line.substr(open + 2, close - open - 2);
    std::istringstream rest(line.substr(close + 1));
    std::string word;
    bool bad = false;
    while (rest >> word) {
      if (word == "destroys") l.destroys = true;
      else if (word == "scalars") l.scalars = true;
      else if (word == "elements") l.elements = true;
      else if (word == "on" && rest >> word) l.on = splitList(word);
      else bad = true;
    }
    if (bad || l.section.empty() || name.empty()) {
      list.problems.push_back(line);
      continue;
    }
    if (kind == "class") list.classes[stdAllocName(name)] = l;
    else if (kind == "member") list.members[stdAllocName(name)] = l;
    else if (kind == "function") {
      // Several lines may name one function on different classes
      // (operator== on iterators, on strings): keep each.
      std::string key = name;
      for (unsigned i = 1; list.functions.contains(key); ++i) key = name + "#" + std::to_string(i);
      list.functions[key] = l;
    } else if (kind == "erased") list.erased.insert(stdAllocName(name));
    else list.problems.push_back(line);
  }
  return list;
}

std::vector<const StdAllocLine*> StdAllocList::function(std::string_view qualified) const {
  std::string_view bare = qualified;
  if (bare.starts_with("std::")) bare.remove_prefix(5);
  else if (bare.starts_with("__gnu_cxx::")) bare.remove_prefix(11);
  else if (bare.find("::") != std::string_view::npos) return {};
  std::vector<const StdAllocLine*> out;
  auto it = functions.lower_bound(std::string(bare));
  for (; it != functions.end(); ++it) {
    std::string_view key = it->first;
    if (key.substr(0, key.find('#')) != bare) break;
    out.push_back(&it->second);
  }
  return out;
}

const StdAllocLine* StdAllocList::member(const std::string& cls, const std::string& name, unsigned params,
                                         bool constructor, bool move) const {
  if (auto c = classes.find(cls); c != classes.end()) return &c->second;
  std::string key = cls + "::" + name;
  if (move)
    if (auto m = members.find(key + "(move)"); m != members.end()) return &m->second;
  if (constructor) key += "(" + std::to_string(params) + ")";
  auto m = members.find(key);
  return m != members.end() ? &m->second : nullptr;
}

const StdAllocList& stdAllocList() {
  static const StdAllocList list = parseStdAlloc(stdAllocText());
  return list;
}

}  // namespace pork
