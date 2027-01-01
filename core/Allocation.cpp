#include "Allocation.hpp"

#include <set>
#include <vector>

namespace pork {

namespace {

AllocSite place(const AllocEvent& e, const FunctionFacts& in, std::string note) {
  return {e.what, e.file, e.line, e.implicit, std::move(note), in.name};
}

}  // namespace

std::map<std::string, AllocAnswer> allocationAnswers(const FactsMap& facts, const Receipts* receipts) {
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
    if (it == facts.end()) {
      const ReceiptEntry* r = receipts != nullptr ? receipts->find(usr) : nullptr;
      if (r == nullptr) return {place(e, in, "not analysed")};
      if (r->stoneOrBetter() && r->allocatesNothing) return {};
      return {place(e, in, "the receipt does not say it allocates nothing")};
    }
    const FunctionFacts& callee = it->second;
    if (callee.trusted)
      return callee.noAlloc ? AllocAnswer{std::nullopt, {"no allocation in " + callee.name}}
                            : AllocAnswer{place(e, in, "trusted")};
    return answer.at(usr);
  };

  bool changed = true;
  while (changed) {
    changed = false;
    for (const auto& [usr, f] : facts) {
      AllocAnswer next;
      auto add = [&](const AllocAnswer& a) {
        if (a.first) next.first = a.first;
        else next.assumed.insert(a.assumed.begin(), a.assumed.end());
      };
      if (f.trusted && !f.noAlloc) next.first = AllocSite{f.name, "", 0, false, "trusted", ""};
      else if (!f.trusted)
        for (const AllocEvent& e : f.allocEvents) {
          switch (e.kind) {
            case AllocEvent::Kind::own: next.first = place(e, f, ""); break;
            case AllocEvent::Kind::assumed: next.assumed.insert("no allocation in " + e.what); break;
            case AllocEvent::Kind::call: add(callAnswer(e, e.usr, f)); break;
            case AllocEvent::Kind::closed: {
              add(callAnswer(e, e.usr, f));
              if (auto o = overriders.find(e.usr); !next.first && o != overriders.end())
                for (const std::string& target : o->second)
                  if (add(callAnswer(e, target, f)); next.first) break;
              break;
            }
          }
          if (next.first) break;
        }
      if (next.first) next.assumed.clear();
      if (next != answer.at(usr)) {
        answer[usr] = std::move(next);
        changed = true;
      }
    }
  }
  return answer;
}

}  // namespace pork
