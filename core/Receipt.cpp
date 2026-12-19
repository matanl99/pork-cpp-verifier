#include "Receipt.hpp"

#include "Assumptions.hpp"

#include <sstream>

namespace pork {

namespace {

std::string levelOf(const Verdict& v) {
  switch (v.kind) {
    case Verdict::Kind::silver: return "silver";
    case Verdict::Kind::stone: return v.bronze && v.bronze->empty() ? "bronze" : "stone";
    case Verdict::Kind::trusted: return "trusted";
    case Verdict::Kind::notStone: break;
  }
  return "not-stone";
}

// The virtual methods a function may call through a dispatching call,
// directly or through the functions it calls: those in `facts`, the known
// overrides of what it dispatches to, and those a receipt names.
std::set<std::string> dispatchesOf(const FactsMap& facts, const Receipts& read,
                                   const std::map<std::string, std::vector<std::string>>& overriders,
                                   const std::string& start) {
  std::set<std::string> out;
  std::set<std::string> seen{start};
  std::vector<std::string> todo{start};
  auto visit = [&](const std::string& usr) {
    if (seen.insert(usr).second) todo.push_back(usr);
  };
  while (!todo.empty()) {
    std::string usr = std::move(todo.back());
    todo.pop_back();
    auto f = facts.find(usr);
    if (f == facts.end()) {
      if (const ReceiptEntry* e = read.find(usr)) out.insert(e->dispatches.begin(), e->dispatches.end());
      continue;
    }
    for (const auto& [calleeUsr, callee] : f->second.callees) {
      if (calleeUsr.starts_with(kDispatchPrefix)) {
        std::string m = calleeUsr.substr(kDispatchPrefix.size());
        out.insert(m);
        visit(m);
        if (auto o = overriders.find(m); o != overriders.end())
          for (const std::string& t : o->second) visit(t);
        continue;
      }
      if (calleeUsr.find(':') != std::string::npos && !calleeUsr.starts_with("c:")) continue;  // other keys
      visit(calleeUsr);
    }
  }
  return out;
}

std::string_view trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
  return s;
}

}  // namespace

std::string writeReceipt(const FactsMap& facts, const std::map<std::string, Verdict>& verdicts,
                         const Receipts& read, const std::string& porkVersion, const std::string& library,
                         const std::string& sha256, const std::function<bool(const FunctionFacts&)>& include) {
  std::map<std::string, std::vector<std::string>> overriders;
  for (const auto& [usr, f] : facts)
    for (const std::string& base : f.overrides) overriders[base].push_back(usr);
  std::ostringstream os;
  os << kReceiptFormat << "\n";
  os << "pork " << porkVersion << "\n";
  os << "library " << library << " sha256 " << sha256 << "\n";
  for (const auto& [usr, f] : facts) {
    if (!f.exported || !include(f)) continue;
    const Verdict& v = verdicts.at(usr);
    std::string level = levelOf(v);
    os << "function " << usr << "\n";
    os << "  name " << f.name << "\n";
    os << "  signature " << f.signature << "\n";
    os << "  level " << level << "\n";
    if (level == "not-stone") {
      os << "  reason " << v.reason << "\n";
      continue;
    }
    for (const std::string& a : fullAssumptions(v.assumptions)) os << "  assuming " << a << "\n";
    for (const std::string& d : dispatchesOf(facts, read, overriders, usr)) os << "  dispatch " << d << "\n";
    for (const std::string& r : f.requirements) os << "  requires " << r << "\n";
  }
  return os.str();
}

std::expected<Receipt, std::string> parseReceipt(std::string_view text) {
  Receipt r;
  ReceiptEntry* e = nullptr;
  unsigned n = 0;
  bool format = false;
  while (!text.empty()) {
    std::size_t end = text.find('\n');
    std::string_view raw = text.substr(0, end);
    text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
    ++n;
    bool indented = !raw.empty() && (raw.front() == ' ' || raw.front() == '\t');
    std::string_view line = trim(raw);
    if (line.empty() || line.starts_with('#')) continue;
    auto bad = [&](const std::string& why) {
      return std::unexpected("line " + std::to_string(n) + ": " + why + ": '" + std::string(line) + "'");
    };
    if (!format) {
      if (line != kReceiptFormat) return bad("not a receipt of this version (expected '" + std::string(kReceiptFormat) + "')");
      format = true;
      continue;
    }
    std::size_t sp = line.find(' ');
    std::string_view key = line.substr(0, sp);
    std::string value = sp == std::string_view::npos ? std::string() : std::string(trim(line.substr(sp + 1)));
    if (!indented) {
      e = nullptr;
      if (key == "pork") r.porkVersion = value;
      else if (key == "library") {
        std::size_t at = value.find(" sha256 ");
        if (at == std::string::npos) return bad("expected 'library <file> sha256 <hex>'");
        r.library = value.substr(0, at);
        r.sha256 = value.substr(at + 8);
      } else if (key == "function") {
        if (value.empty()) return bad("a function without its usr");
        auto [it, fresh] = r.entries.try_emplace(value);
        if (!fresh) return bad("the function is named twice");
        e = &it->second;
        e->usr = value;
      } else
        return bad("unknown line");
      continue;
    }
    if (e == nullptr) return bad("an indented line outside a function");
    if (key == "name") e->name = value;
    else if (key == "signature") e->signature = value;
    else if (key == "level") e->level = value;
    else if (key == "reason") e->reason = value;
    else if (key == "assuming") e->assumptions.insert(value);
    else if (key == "dispatch") e->dispatches.insert(value);
    else if (key == "requires") e->requirements.push_back(value);
    else return bad("unknown line");
  }
  if (!format) return std::unexpected(std::string("empty, expected '") + std::string(kReceiptFormat) + "'");
  if (r.library.empty() || r.sha256.empty()) return std::unexpected(std::string("no 'library <file> sha256 <hex>' line"));
  for (const auto& [usr, e2] : r.entries) {
    static const std::set<std::string> levels{"silver", "bronze", "stone", "trusted", "not-stone"};
    if (!levels.contains(e2.level)) return std::unexpected("function " + usr + ": no level or an unknown one ('" + e2.level + "')");
    if (e2.name.empty()) return std::unexpected("function " + usr + ": no name");
  }
  return r;
}

}  // namespace pork
