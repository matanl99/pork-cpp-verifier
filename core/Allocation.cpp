#include "Allocation.hpp"

#include <set>
#include <vector>

namespace pork {

namespace {

std::string place(const AllocEvent& e, const FunctionFacts& in, std::string_view note) {
  std::string text = e.what;
  if (!e.file.empty()) text += " at " + e.file + ":" + std::to_string(e.line);
  text += " (";
  if (e.implicit) text += "implicit, ";
  if (!note.empty()) text += std::string(note) + ", ";
  return text + "in " + in.name + ")";
}

}  // namespace

std::map<std::string, AllocAnswer> allocationAnswers(const FactsMap& facts) {
  // STN-270 item 8: the overrides of each virtual function in the run.
  std::map<std::string, std::vector<std::string>> overriders;
  for (const auto& [usr, f] : facts)
    for (const std::string& base : f.overrides) overriders[base].push_back(usr);

  std::map<std::string, AllocAnswer> answer;
  for (const auto& [usr, f] : facts) answer[usr] = {};

  // The answer for a call from `in` of the function `usr`, by the answers
  // so far.
  auto callAnswer = [&](const AllocEvent& e, const std::string& usr, const FunctionFacts& in) -> AllocAnswer {
    auto it = facts.find(usr);
    if (it == facts.end()) return {place(e, in, "not analysed")};
    const FunctionFacts& callee = it->second;
    if (callee.trusted)
      return callee.noAlloc ? AllocAnswer{"", {"no allocation in " + callee.name}} : AllocAnswer{place(e, in, "trusted")};
    return answer.at(usr);
  };

  bool changed = true;
  while (changed) {
    changed = false;
    for (const auto& [usr, f] : facts) {
      AllocAnswer next;
      auto add = [&](const AllocAnswer& a) {
        if (!a.first.empty()) next.first = a.first;
        else next.assumed.insert(a.assumed.begin(), a.assumed.end());
      };
      if (f.trusted) next.first = f.noAlloc ? "" : f.name + " (trusted)";
      else
        for (const AllocEvent& e : f.allocEvents) {
          switch (e.kind) {
            case AllocEvent::Kind::own: next.first = place(e, f, ""); break;
            case AllocEvent::Kind::assumed: next.assumed.insert("no allocation in " + e.what); break;
            case AllocEvent::Kind::call: add(callAnswer(e, e.usr, f)); break;
            case AllocEvent::Kind::closed: {
              add(callAnswer(e, e.usr, f));
              if (auto o = overriders.find(e.usr); next.first.empty() && o != overriders.end())
                for (const std::string& target : o->second)
                  if (add(callAnswer(e, target, f)); !next.first.empty()) break;
              break;
            }
          }
          if (!next.first.empty()) break;
        }
      if (!next.first.empty()) next.assumed.clear();
      if (next != answer.at(usr)) {
        answer[usr] = std::move(next);
        changed = true;
      }
    }
  }
  return answer;
}

}  // namespace pork
