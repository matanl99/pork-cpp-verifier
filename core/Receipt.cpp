#include "Receipt.hpp"

#include "Assumptions.hpp"

#include <algorithm>
#include <charconv>
#include <sstream>

namespace pork {

namespace {

// A function line's level, as the report gives it: Gold when the run
// proves Gold, the function is Silver and its postcondition proved;
// Diamond when the run proves Diamond and the equivalence with its
// reference holds as well (SHD-11: the Shield line is checked against it).
std::string levelOf(const Verdict& v, LevelName top) {
  switch (v.kind) {
    case Verdict::Kind::silver: {
      const bool gold = atLeast(top, LevelName::gold) && v.gold.status == GoldResult::Status::proved;
      const bool diamond = gold && top == LevelName::diamond && v.diamond && v.diamond->proved;
      return std::string(levelWord(diamond ? LevelName::diamond : gold ? LevelName::gold : LevelName::silver));
    }
    case Verdict::Kind::stone:
      return std::string(levelWord(v.bronze && v.bronze->empty() ? LevelName::bronze : LevelName::stone));
    case Verdict::Kind::trusted: return std::string(levelWord(LevelName::trusted));
    case Verdict::Kind::notStone: break;
  }
  return std::string(levelWord(LevelName::notStone));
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

// The USR of a declaration with internal linkage names its file (`c:` and
// the path); one with external linkage starts with `c:@`.
bool internalLinkage(const std::string& usr) { return usr.starts_with("c:") && !usr.starts_with("c:@"); }

std::string_view trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
  return s;
}

// SHD-11: the Shield line against the rest of the receipt. The counts are
// those of the named lines, and a trusted function is one the Shield line
// names. The level is derived from the function lines: a function line
// lists an interface function, and the product's level is the lowest
// among all its functions, also those a receipt does not list, so the
// lowest of the lines bounds it from above. The stated level is compared
// with that bound, never taken on its word. Empty: they agree.
std::string shieldDisagreement(const Receipt& r) {
  const ReceiptShield& s = *r.shield;
  const auto product = levelNamed(s.level);
  if (!product || !levelRow(*product).shieldLevel) return "unknown level '" + s.level + "'";
  const std::map<std::string, std::size_t> named{{"trusted-functions", s.trustedFunctions.size()},
                                                 {"trusted-fields", s.trustedFields.size()},
                                                 {"declared-effects", s.effects.size()},
                                                 {"trusted-contracts", s.trustedContracts.size()},
                                                 {"library-functions", s.libraryFunctions.size()}};
  for (const auto& [key, size] : named) {
    auto count = s.counts.find(key);
    if (count == s.counts.end()) return "no count of " + key;
    if (count->second != size)
      return key + " " + std::to_string(count->second) + ", but " + std::to_string(size) + " named";
  }
  if (s.counts.size() != named.size()) return "an unknown count";
  const int stated = *levelRow(*product).rank;
  for (const auto& [usr, e] : r.entries) {
    if (e.level == LevelName::trusted) {
      if (std::ranges::find(s.trustedFunctions, e.name) == s.trustedFunctions.end())
        return e.name + " is trusted, but the shield line does not name it";
    } else if (!e.stoneOrBetter())
      return e.name + " is " + e.levelText();
    else if (*levelRow(e.level).rank < stated)
      return e.name + " is " + e.levelText() + ", below the product's level " + s.level;
  }
  return "";
}

}  // namespace

std::vector<std::pair<std::string, std::string>> receiptViaNotExported(std::string_view text) {
  std::vector<std::pair<std::string, std::string>> missing;
  auto r = parseReceipt(text);
  if (!r) return missing;
  for (const auto& [usr, e] : r->entries)
    if (!e.via.empty() && !r->entries.contains(e.via)) missing.emplace_back(usr, e.via);
  return missing;
}

namespace {

// SLV-249: the contract a receipt carries for a function whose declared
// exit Silver proved: only its exceptional contract (`<name>__exit`), led
// by a comment with the type and the guard, so that the contract's text,
// and with it every comparison and hash of it, changes with either. Empty
// when it cannot be carried: not proved, a condition that calls another
// function, or a guard that does not fit on one line.
std::string exitContract(const FunctionFacts& f, const Verdict& v) {
  // SLV-249: only a free function; a member's exit stays at most Stone.
  if (v.kind != Verdict::Kind::silver || v.provedExitType.empty() || !v.provedFor.empty() || !f.c || !*f.c ||
      !f.record.empty())
    return "";
  const CFunction& c = **f.c;
  if (c.exitType != v.provedExitType || c.contract.empty() || !c.contractCallees.empty() ||
      c.contract.find(c.name + "__exit(_Bool *pork_raised") == std::string::npos)
    return "";
  if (v.provedExitGuard.empty() || v.provedExitGuard.find_first_of("\t\r\n") != std::string::npos ||
      v.provedExitType.find_first_of("\t\r\n") != std::string::npos)
    return "";
  return std::string(kExitContractMarker) + v.provedExitType + "\t" + v.provedExitGuard + "\n" + c.contract;
}

}  // namespace

std::string writeReceipt(const FactsMap& facts, const std::map<std::string, Verdict>& verdicts,
                         const std::map<std::string, FlowSummary>& flows, const Receipts& read,
                         const std::string& porkVersion, const std::string& library, const std::string& sha256,
                         const std::vector<std::pair<std::string, std::string>>& headers,
                         const std::function<bool(const FunctionFacts&)>& include,
                         const std::map<std::string, unsigned>& headerBodies, LevelName top) {
  std::map<std::string, std::vector<std::string>> overriders;
  for (const auto& [usr, f] : facts)
    for (const std::string& base : f.overrides) overriders[base].push_back(usr);
  std::ostringstream os;
  os << kReceiptFormat << "\n";
  os << "pork " << porkVersion << "\n";
  os << "library " << library << " sha256 " << sha256 << "\n";
  for (const auto& [name, hash] : headers) os << "header " << name << " sha256 " << hash << "\n";
  if (!headers.empty()) {
    os << "header-bodies " << headerBodies.size() << "\n";
    for (const auto& [usr, hash] : headerBodies) os << "body " << hash << " " << usr << "\n";
  }
  for (const auto& [usr, f] : facts) {
    if (!f.exported || !include(f)) continue;
    const Verdict& v = verdicts.at(usr);
    // A client cannot import the body to check a wider domain. Publish
    // the bound but never export its partial contract as ordinary Silver.
    // SLV-249: nor a declared exit, whose normal contract alone would lose
    // the exceptional path: at most Stone, with its `throws E` assumption,
    // unless its exceptional contract can be carried (exitContract). Both
    // only lower the level: a rejected function stays not-stone, with its
    // reason.
    const bool declaredExit = f.declaresExit || !v.provedExitType.empty();
    const std::string exitText = exitContract(f, v);
    std::string level = levelOf(v, top);
    if ((!v.provedFor.empty() || (declaredExit && exitText.empty())) &&
        atLeast(levelNamed(level).value_or(LevelName::notStone), LevelName::stone))
      level = std::string(levelWord(LevelName::stone));
    // STN-244, STN-228: what local ownership requires of the callers is not
    // in a receipt.
    std::string reason = v.reason;
    if (f.localOwnership && !isLevel(level, LevelName::notStone) && !isLevel(level, LevelName::trusted)) {
      level = levelWord(LevelName::notStone);
      reason = kLocalOwnershipReceipt;
    }
    os << "function " << usr << "\n";
    os << "  name " << f.name << "\n";
    os << "  signature " << f.signature << "\n";
    for (const auto& [name, fingerprint] : f.receiptTypes)
      os << "  abi " << name << "\t" << fingerprint << "\n";
    os << "  level " << level << "\n";
    // DIA-8: Silver through the reference's proof; the reader checks that
    // the reference's line in this receipt is Silver.
    if (v.kind == Verdict::Kind::silver && !v.silverViaUsr.empty()) os << "  via " << v.silverViaUsr << "\n";
    if (!v.provedFor.empty()) os << "  assuming proved for " << v.provedFor << "\n";
    if (!exitText.empty() && isLevel(level, LevelName::silver))
      os << "  throws-if " << v.provedExitType << "\t" << v.provedExitGuard << "\n";
    // STN-272: only an answer that rests on no believed mark.
    if (!isLevel(level, LevelName::notStone) && v.allocationAnswered && !v.allocation && v.allocationAssumed.empty())
      os << "  allocates nothing\n";
    if (isLevel(level, LevelName::notStone)) {
      os << "  reason " << reason << "\n";
      continue;
    }
    // Each assumption with the class it belongs to after a tab (its group),
    // so the client's short form names the class as with the library's
    // sources (`std::vector`), and a declared claim in a third field.
    for (const Assumption& a : v.assumptions) {
      os << "  assuming " << a.text;
      if (!a.group.empty() || !a.claim.empty()) os << '\t' << a.group;
      if (!a.claim.empty()) os << '\t' << a.claim;
      os << "\n";
    }
    // A method with internal linkage (a class in an unnamed namespace) has
    // no override in a program that links the library, which is all a
    // dispatch line is read for; its USR also holds the path of its file.
    for (const std::string& d : dispatchesOf(facts, read, overriders, usr))
      if (!internalLinkage(d)) os << "  dispatch " << d << "\n";
    for (const std::string& r : f.requirements) os << "  requires " << r << "\n";
    // STN-188: what a composition root in a program needs of the constructor
    if (f.rootBinds) os << "  root-binds\n";
    else if (!f.rootBinding.empty() && f.rootBinding.find('\n') == std::string::npos)
      os << "  root-binding " << f.rootBinding << "\n";
    // a summary on one line (its tokens carry their lengths, so a USR may
    // hold anything; one with a line break is left out: the default)
    if (f.loanSummary && f.loanSummary->find('\n') == std::string::npos &&
        f.loanSummary->find('\r') == std::string::npos)
      os << "  loans " << *f.loanSummary << "\n";
    // STN-228: the C contract of a silver function, one translation unit:
    // the types it needs, then the contract. Not when it calls other
    // functions (in its conditions), which the caller's proof may not have.
    // SLV-249: a declared exit has only its exceptional contract.
    const bool silverLevel = atLeast(levelNamed(level).value_or(LevelName::notStone), LevelName::silver);
    if (silverLevel && ((!exitText.empty() && isLevel(level, LevelName::silver)) ||
                        (!declaredExit && f.c && *f.c && !(*f.c)->outside.empty() && (*f.c)->contractCallees.empty()))) {
      const CFunction& c = **f.c;
      std::string text = "#include \"pork_contracts.h\"\n";
      for (const auto& [key, decl] : c.decls) text += decl;
      text += exitText.empty() ? c.outside : exitText;
      std::size_t at = 0;
      while (at < text.size()) {
        std::size_t end = text.find('\n', at);
        std::string_view line = std::string_view(text).substr(at, end == std::string::npos ? std::string::npos : end - at);
        os << "  c" << (line.empty() ? "" : " ") << line << "\n";
        at = end == std::string::npos ? text.size() : end + 1;
      }
    }
    auto fl = flows.find(usr);
    if (fl == flows.end() || !fl->second.known) continue;
    const FlowSummary& sum = fl->second;
    os << "  flow";
    for (const std::string& p : sum.params) os << '\t' << p;
    os << "\n";
    for (const auto& [out, inputs] : sum.deps) {
      os << "  flow-dep\t" << out;
      for (const std::string& in : inputs) os << '\t' << in;
      os << "\n";
    }
    for (const std::string& a : sum.always) os << "  flow-always\t" << a << "\n";
    if (sum.external) os << "  flow-effect\texternal\n";
    if (sum.port) os << "  flow-effect\tport\n";
    if (sum.outside) os << "  flow-effect\toutside\n";
    if (sum.mayThrow) os << "  flow-effect\tthrows\n";
  }
  return os.str();
}

std::expected<Receipt, std::string> parseReceipt(std::string_view text) {
  Receipt r;
  ReceiptEntry* e = nullptr;
  unsigned n = 0;
  bool format = false;
  std::set<std::string> leveled;  // the functions with a level line
  std::optional<unsigned> expectedBodies;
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
      if (line != kReceiptFormat) {
        // A receipt says its format first; an older one, or another file,
        // gets a reason that says what to do.
        constexpr std::string_view head = "pork-receipt ";
        if (line.starts_with(head))
          return std::unexpected("a receipt of format " + std::string(line.substr(head.size())) +
                                 ", this pork reads format " + std::to_string(kReceiptFormatNumber) +
                                 ": regenerate the receipt with this pork");
        return bad("no receipt format line (expected '" + std::string(kReceiptFormat) +
                   "'): not a receipt, or one older than its format; regenerate it with this pork");
      }
      format = true;
      continue;
    }
    std::size_t sp = line.find_first_of(" \t");
    std::string_view key = line.substr(0, sp);
    std::string value = sp == std::string_view::npos ? std::string() : std::string(trim(line.substr(sp + 1)));
    // the fields of a flow line, separated by tabs
    auto fields = [&] {
      std::vector<std::string> out;
      if (sp == std::string_view::npos) return out;
      std::string_view rest = line.substr(sp + 1);
      while (true) {
        std::size_t t = rest.find('\t');
        out.emplace_back(rest.substr(0, t));
        if (t == std::string_view::npos) break;
        rest.remove_prefix(t + 1);
      }
      return out;
    };
    if (!indented) {
      e = nullptr;
      if (key == "pork") r.porkVersion = value;
      else if (key == "library") {
        std::size_t at = value.find(" sha256 ");
        if (at == std::string::npos) return bad("expected 'library <file> sha256 <hex>'");
        r.library = value.substr(0, at);
        r.sha256 = value.substr(at + 8);
      } else if (key == "header") {
        std::size_t at = value.rfind(" sha256 ");
        if (at == std::string::npos) return bad("expected 'header <file> sha256 <hex>'");
        r.headers.emplace_back(value.substr(0, at), value.substr(at + 8));
      } else if (key == "header-bodies" || key == "body") {
        unsigned number = 0;
        const auto* end = value.data() + value.size();
        auto [ptr, error] = std::from_chars(value.data(), end, number);
        if (error != std::errc{}) return bad("invalid header body number");
        if (key == "header-bodies") {
          if (ptr != end || expectedBodies) return bad("invalid header body count");
          expectedBodies = number;
        } else if (ptr == end || *ptr != ' ' || ptr + 1 == end ||
                   !r.headerBodies.emplace(value.substr(ptr + 1 - value.data()), number).second)
          return bad("missing or duplicate header function");
      } else if (key == "shield") {
        if (r.shield) return bad("a second shield line");
        r.shield = ReceiptShield{};
        std::istringstream in(value);
        in >> r.shield->level;
        std::string name;
        unsigned count = 0;
        while (in >> name >> count)
          if (!r.shield->counts.emplace(name, count).second) return bad("a count named twice");
        if (!in.eof()) return bad("expected 'shield <level>' and counts");
      } else if (key.starts_with("shield-")) {
        if (!r.shield) return bad("a shield fact before the shield line");
        if (value.empty()) return bad("an empty shield fact");
        if (key == "shield-trusted-function") r.shield->trustedFunctions.push_back(value);
        else if (key == "shield-trusted-field") r.shield->trustedFields.push_back(value);
        else if (key == "shield-trusted-contract") r.shield->trustedContracts.push_back(value);
        else if (key == "shield-library-function") r.shield->libraryFunctions.push_back(value);
        else if (key == "shield-declared-effect") {
          auto parts = fields();
          if (parts.size() != 2 || parts[0].empty() || parts[1].empty()) return bad("expected a name and an effect");
          r.shield->effects.emplace_back(parts[0], parts[1]);
        } else if (key == "shield-standard-library" && r.shield->standardLibrary.empty())
          r.shield->standardLibrary = value;
        else if (key == "shield-compiler-support") r.shield->compilerSupport.push_back(value);
        else return bad("unknown shield fact");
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
    else if (key == "abi") {
      auto parts = fields();
      if (parts.size() != 2 || parts[0].empty() || parts[1].empty() ||
          !e->receiptTypes.emplace(parts[0], parts[1]).second) return bad("invalid or duplicate ABI entry");
    }
    else if (key == "level") {
      const auto level = levelNamed(value);
      if (!level || !levelRow(*level).receiptFunction || !leveled.insert(e->usr).second)
        return bad("no level, an unknown one or two");
      e->level = *level;
    }
    else if (key == "reason") e->reason = value;
    else if (key == "allocates") {
      if (value != "nothing" || e->allocatesNothing) return bad("expected one 'allocates nothing'");
      e->allocatesNothing = true;
    }
    else if (key == "throws-if") {
      auto parts = fields();
      if (parts.size() != 2 || parts[0].empty() || parts[1].empty() || !e->exitType.empty())
        return bad("expected one 'throws-if <type>\t<guard>'");
      e->exitType = parts[0];
      e->exitGuard = parts[1];
    }
    else if (key == "via") {
      if (value.empty() || !e->via.empty()) return bad("no reference or two via lines");
      e->via = value;
    }
    else if (key == "assuming") {
      auto parts = fields();
      if (parts.empty() || parts.size() > 3 || parts[0].empty()) return bad("invalid assumption");
      e->assumptions.insert(Assumption(std::string(parts[0]), parts.size() > 1 ? std::string(parts[1]) : "",
                                       parts.size() > 2 ? std::string(parts[2]) : "")
                                .from(AssumptionSource::receipt));
    }
    else if (key == "dispatch") e->dispatches.insert(value);
    else if (key == "requires") e->requirements.push_back(value);
    else if (key == "root-binds") e->rootBinds = true;
    else if (key == "root-binding") e->rootBinding = value;
    else if (key == "c") {
      // the line as written: only "  c " before it is not part of it
      e->contract += std::string(raw.size() > 4 ? raw.substr(4) : std::string_view()) + "\n";
    } else if (key == "loans") {
      if (e->loans) return bad("a second loans line");
      // the text as written: only the space after the key is not part of it
      std::string_view text = raw.substr(raw.find("loans") + 6);
      while (!text.empty() && text.back() == '\r') text.remove_suffix(1);
      if (text.empty()) return bad("an empty loan summary");
      e->loans = std::string(text);
    }
    else if (key == "flow") {
      if (e->flow) return bad("a second flow line");
      e->flow = FlowSummary{};
      e->flow->known = true;
      e->flow->params = fields();
    } else if (key.starts_with("flow-")) {
      if (!e->flow) return bad("a flow fact before the flow line");
      std::vector<std::string> f = fields();
      if (f.empty() || f.front().empty()) return bad("an empty flow fact");
      if (key == "flow-dep") e->flow->deps[f.front()].insert(f.begin() + 1, f.end());
      else if (key == "flow-always" && f.size() == 1) e->flow->always.insert(f.front());
      else if (key == "flow-effect" && f.size() == 1 && f.front() == "external") e->flow->external = true;
      else if (key == "flow-effect" && f.size() == 1 && f.front() == "port") e->flow->port = true;
      else if (key == "flow-effect" && f.size() == 1 && f.front() == "outside") e->flow->outside = true;
      else if (key == "flow-effect" && f.size() == 1 && f.front() == "throws") e->flow->mayThrow = true;
      else return bad("unknown flow fact");
    } else return bad("unknown line");
  }
  if (!format) return std::unexpected(std::string("empty, expected '") + std::string(kReceiptFormat) + "'");
  if (r.library.empty() || r.sha256.empty()) return std::unexpected(std::string("no 'library <file> sha256 <hex>' line"));
  if ((!r.headers.empty() && !expectedBodies) || expectedBodies.value_or(0) != r.headerBodies.size())
    return std::unexpected(std::string("incomplete header body inventory, regenerate the receipt"));
  for (const auto& [usr, e2] : r.entries) {
    if (!leveled.contains(usr)) return std::unexpected("function " + usr + ": no level");
    if (e2.name.empty()) return std::unexpected("function " + usr + ": no name");
    // SLV-249: a declared exit's line and its exceptional contract come
    // together, on a silver function; neither alone supplies a contract.
    const bool marked = e2.contract.starts_with(std::string(kExitContractMarker)) ||
                        e2.contract.find("\n" + std::string(kExitContractMarker)) != std::string::npos;
    const bool exceptional = e2.contract.find("__exit(_Bool *pork_raised") != std::string::npos;
    if (!e2.exitType.empty()) {
      const std::string line = std::string(kExitContractMarker) + e2.exitType + "\t" + e2.exitGuard + "\n";
      if (e2.level != LevelName::silver || !exceptional || e2.contract.find(line) == std::string::npos)
        return std::unexpected("function " + usr +
                               ": a throws-if line needs level silver and the exceptional contract it names (SLV-249)");
    } else if (marked || exceptional)
      return std::unexpected("function " + usr + ": an exceptional contract without its throws-if line (SLV-249)");
  }
  // DIA-8: a function Silver via PORK_EQUIVALENT is Silver only when its
  // reference is a function of the same receipt that is Silver; otherwise
  // it is Stone here, without a contract for its callers' proofs.
  std::set<std::string> unsupported;
  for (const auto& [usr, e2] : r.entries)
    if (!e2.via.empty() && e2.provedSilver())
      if (auto ref = r.entries.find(e2.via); ref == r.entries.end() || !ref->second.provedSilver()) unsupported.insert(usr);
  for (const auto& usr : unsupported) {
    auto& e2 = r.entries.at(usr);
    e2.level = LevelName::stone;
    e2.contract.clear();
  }
  if (r.shield) {
    std::string why = shieldDisagreement(r);
    if (!why.empty()) return std::unexpected("the shield line disagrees with the receipt: " + why);
  }
  return r;
}

std::string receiptShieldLines(const ReceiptShield& s) {
  std::ostringstream os;
  os << "shield " << s.level << " trusted-functions " << s.trustedFunctions.size() << " trusted-fields "
     << s.trustedFields.size() << " declared-effects " << s.effects.size() << " trusted-contracts "
     << s.trustedContracts.size() << " library-functions " << s.libraryFunctions.size() << "\n";
  for (const auto& n : s.trustedFunctions) os << "shield-trusted-function " << n << "\n";
  for (const auto& n : s.trustedFields) os << "shield-trusted-field " << n << "\n";
  for (const auto& [n, effect] : s.effects) os << "shield-declared-effect " << n << "\t" << effect << "\n";
  for (const auto& n : s.trustedContracts) os << "shield-trusted-contract " << n << "\n";
  for (const auto& n : s.libraryFunctions) os << "shield-library-function " << n << "\n";
  if (!s.standardLibrary.empty()) os << "shield-standard-library " << s.standardLibrary << "\n";
  for (const auto& n : s.compilerSupport) os << "shield-compiler-support " << n << "\n";
  return os.str();
}

std::string contractCName(const std::string& contract) {
  std::size_t at = 0;
  while (at < contract.size()) {
    std::size_t end = contract.find('\n', at);
    if (end == std::string::npos) end = contract.size();
    std::string_view line(contract.data() + at, end - at);
    if (line.starts_with("#define f_")) {
      std::size_t space = line.find(' ', 8);
      if (space != std::string_view::npos) {
        std::string_view name = line.substr(space + 1);
        while (!name.empty() && (name.back() == ' ' || name.back() == '\r')) name.remove_suffix(1);
        return std::string(name);
      }
    }
    at = end + 1;
  }
  return {};
}

std::string receiptOwnClash(std::string_view text, const std::map<std::string, std::string>& definedIn) {
  auto receipt = parseReceipt(text);
  if (!receipt) return "";
  for (const auto& [usr, e] : receipt->entries) {
    if (!e.provedSilver()) continue;
    std::string name = contractCName(e.contract);
    if (auto it = definedIn.find(name); !name.empty() && it != definedIn.end())
      return "the contract of '" + e.name + "' is '" + name + "', which " + it->second +
             " defines too: a client cannot use both, rename the function";
  }
  return "";
}

std::string mapLinePaths(std::string_view text, std::string_view prefix,
                         const std::function<std::string(const std::string&)>& path) {
  std::string out;
  std::size_t at = 0;
  const std::string lead = std::string(prefix) + "#line ";
  while (at < text.size()) {
    std::size_t end = text.find('\n', at);
    end = end == std::string_view::npos ? text.size() : end + 1;
    std::string_view line = text.substr(at, end - at);
    at = end;
    std::size_t open = line.find('"');
    std::size_t close = line.rfind('"');
    if (!line.starts_with(lead) || open == std::string_view::npos || close <= open) {
      out += line;
      continue;
    }
    std::string old(line.substr(open + 1, close - open - 1));
    if (old.find_first_of("\\\"") != std::string::npos) {
      out += line;
      continue;
    }
    out += std::string(line.substr(0, open + 1)) + path(old) + std::string(line.substr(close));
  }
  return out;
}

namespace {
// A contract without its `#line` lines: they only place the prover's
// messages in the library's source, whose path differs between two
// directories the same library was analysed in.
std::string withoutLines(const std::string& contract) {
  std::string out;
  std::size_t at = 0;
  while (at < contract.size()) {
    std::size_t end = contract.find('\n', at);
    end = end == std::string::npos ? contract.size() : end + 1;
    std::string_view line(contract.data() + at, end - at);
    if (!line.starts_with("#line ")) out += line;
    at = end;
  }
  return out;
}
}  // namespace

std::string Receipts::contractClash() const {
  struct Seen {
    const ReceiptEntry* entry;
    std::string library;
  };
  std::map<std::string, Seen> byUsr;
  std::map<std::string, std::string> usrOfName;
  for (const Receipt& r : all)
    for (const auto& [usr, e] : r.entries) {
      if (e.contract.empty() || !e.provedSilver()) continue;
      auto [it, fresh] = byUsr.try_emplace(usr, Seen{&e, r.library});
      if (!fresh) {
        if (withoutLines(it->second.entry->contract) != withoutLines(e.contract))
          return "'" + e.name + "' has different contracts in the receipts of " + it->second.library + " and " +
                 r.library + ": a function has one contract, use one of the receipts";
        continue;
      }
      std::string name = contractCName(e.contract);
      if (name.empty()) continue;
      auto [other, freshName] = usrOfName.try_emplace(name, usr);
      if (!freshName && other->second != usr) {
        const Seen& first = byUsr.at(other->second);
        return "the contracts of '" + first.entry->name + "' (" + first.library + ") and '" + e.name + "' (" +
               r.library + ") have one C name, '" + name + "': a function has one contract, rename one of them";
      }
    }
  return {};
}

}  // namespace pork
