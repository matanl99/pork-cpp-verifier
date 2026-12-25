#include "ShieldClasses.hpp"

#include <regex>
#include <string_view>
#include <utility>

namespace pork::shield {
namespace {

// Code every C++ object may refer to that the language itself supplies:
// exception handling, operator new and delete, the integer helpers. It is
// neither a library entry nor the project's (SHD-15, class 4).
const std::set<std::string>& supportNames() {
  static const std::set<std::string> names = {"__clang_call_terminate", "__gxx_personality_v0", "_ZSt9terminatev",
                                              "memcpy", "memmove", "memset", "__divti3", "__udivti3", "__modti3",
                                              "__umodti3"};
  return names;
}

bool languageSupport(const std::string& name) {
  static constexpr std::string_view prefixes[] = {"__cxa_", "_Unwind_", "_Znwm", "_Znam", "_ZdlPv", "_ZdaPv"};
  if (supportNames().contains(name)) return true;
  for (auto p : prefixes)
    if (name.starts_with(p)) return true;
  return false;
}

// Virtual tables, type information and guard variables: data.
bool dataName(const std::string& name) {
  static const std::regex data("_Z(T[VISTHWTC]|GV).*");
  return std::regex_match(name, data);
}

}  // namespace

bool stdName(const std::string& name) {
  static const std::regex std_("_ZZ?(St|N[rVKRO]*St|N[rVKRO]*9__gnu_cxx|N[rVKRO]*10__cxxabiv1|9__gnu_cxx).*");
  return std::regex_match(name, std_);
}

ObjectClasses classifyObject(const CodeGraph& graph, const std::vector<std::string>& product,
                             const std::set<std::string>& own) {
  ObjectClasses out;
  // A relocation against a local symbol names its section: the code there.
  std::map<std::string, std::string> codeIn;
  for (const auto& [name, symbol] : graph.symbols)
    if (symbol.code) codeIn[symbol.section] = name;
  std::set<std::string> reached;

  // The walk from f's section, through data, to the code it reaches. Code
  // in std's namespaces is followed, and what it reaches is std code
  // (implementation) rather than the function's own entries.
  auto walk = [&](const std::string& f) {
    Reach r;
    std::vector<std::pair<std::string, bool>> stack{{graph.symbols.at(f).section, false}};
    std::set<std::pair<std::string, bool>> seen;
    while (!stack.empty()) {
      auto [node, inStd] = stack.back();
      stack.pop_back();
      if (!seen.insert({node, inStd}).second) continue;
      auto edges = graph.relocations.find(node);
      if (edges == graph.relocations.end()) continue;
      for (std::string t : edges->second) {
        if (auto code = codeIn.find(t); code != codeIn.end()) t = code->second;
        auto symbol = graph.symbols.find(t);
        if (t.starts_with(".")) {  // data without a name: literals, tables
          if (graph.relocations.contains(t) && !t.starts_with(".text")) stack.emplace_back(t, inStd);
        } else if (own.contains(t) || languageSupport(t) || t == f) {
          continue;
        } else if (symbol == graph.symbols.end()) {  // defined by the library
          if (!dataName(t)) {
            if (inStd)
              out.implementation.insert(t);
            else
              r.entries.insert(t);
          }
        } else if (!symbol->second.code) {
          stack.emplace_back(symbol->second.section, inStd);
        } else if (!stdName(t)) {
          reached.insert(t);
          r.outside.insert(t);
        } else {
          reached.insert(t);
          r.stdCode.insert(t);
          if (inStd)
            out.implementation.insert(t);
          else
            r.entries.insert(t);
          stack.emplace_back(symbol->second.section, true);
        }
      }
    }
    return r;
  };

  for (const auto& f : product) out.product.emplace(f, walk(f));
  // The project's virtual tables (not those of a std type): what their
  // entries reach is reached code, and an entry the library defines would
  // run library code no analysed call names.
  for (const auto& [name, symbol] : graph.symbols)
    if (!symbol.code && name.starts_with("_ZTV") && !stdName("_Z" + name.substr(4)))
      if (auto entries = walk(name).entries; !entries.empty()) out.tablesWithLibraryCode.emplace(name, entries);
  // Each reached function is walked too, to a fixpoint: a function the
  // project's inline code reaches (a constructor calling an inline
  // helper) is reached as well.
  std::vector<std::string> todo(reached.begin(), reached.end());
  while (!todo.empty()) {
    auto f = todo.back();
    todo.pop_back();
    if (out.reached.contains(f)) continue;
    auto r = walk(f);
    for (const auto* names : {&r.outside, &r.stdCode})
      for (const auto& t : *names)
        if (!out.reached.contains(t)) todo.push_back(t);
    out.reached.emplace(f, std::move(r));
  }
  const std::set<std::string> listed(product.begin(), product.end());
  for (const auto& [name, symbol] : graph.symbols)
    if (symbol.code && !listed.contains(name) && !reached.contains(name) && !supportNames().contains(name))
      out.unreached.push_back(name);
  return out;
}

}  // namespace pork::shield
