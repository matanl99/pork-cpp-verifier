#include "Classify.hpp"

#include "Assumptions.hpp"
#include "Receipt.hpp"

#include <algorithm>

namespace pork {

namespace {

using Kind = Verdict::Kind;

// STN-228: is an assumption of a receipt's entry trusted by this run? A
// trusted function or class (a bare name), `type X` and `fields C` are
// looked up in the trust list; other kinds (I/O, bounds, a nested receipt,
// a dispatch, facts of the platform) carry over as they are. The caller
// rejects an assumption of unknown kind first.
bool trustedHere(std::string_view a, const TrustList& trust) {
  // SLV-21: the library's proof assumed the contract of a trusted function;
  // the function needs this run's trust as when it is assumed by name.
  if (a.starts_with(kContractOf)) a.remove_prefix(kContractOf.size());
  // STN-171: a local string stream carries `type std::basic_istringstream`
  // (or ostringstream, stringstream) from pork's own rule, not from a trust
  // list, so every run accepts it as the library's run did. Its std::string
  // is an assumption of its own, looked up below.
  for (std::string_view builtin : {"type std::basic_istringstream", "type std::basic_ostringstream",
                                   "type std::basic_stringstream"})
    if (a == builtin) return true;
  if (a.starts_with("type ")) return TrustList::matches(trust.types, std::string(a.substr(5)));
  if (a.starts_with("fields ")) return trust.assumesFields(std::string(a.substr(7)));
  if (a.starts_with("trusted field ")) return trust.trustsField(std::string(a.substr(14)));
  if (assumptionKind(a) == AssumptionKind::trusted && isFunctionName(a))
    return trust.trustsFunction(std::string(a)) || TrustList::matches(trust.types, std::string(a));
  return true;
}

bool isTrustedWithoutDefinition(const Callee& c, const TrustList& trust) {
  return c.trusted || trust.trustsFunction(c.qualifiedName) || (!c.alias.empty() && trust.trustsFunction(c.alias));
}

// Kända implementationer av en virtuell metod (usr): metoden själv, om den
// har en definition, och alla overrides i de analyserade källorna.
using Implementations = std::map<std::string, std::vector<std::string>>;

Implementations implementationsOf(const FactsMap& facts) {
  Implementations impl;
  for (const auto& [usr, f] : facts) {
    impl[usr].push_back(usr);
    for (const std::string& base : f.overrides) impl[base].push_back(usr);
    for (const std::string& op : f.callableFor) impl[op].push_back(usr);  // STN-199
  }
  return impl;
}

const std::vector<std::string>& dispatchTargets(const Implementations& impl, const std::string& calleeUsr) {
  static const std::vector<std::string> none;
  if (!calleeUsr.starts_with(kDispatchPrefix)) return none;
  auto it = impl.find(calleeUsr.substr(kDispatchPrefix.size()));
  return it == impl.end() ? none : it->second;
}

// STN-55: ett referensargument i ett dispatchande anrop får inte kunna vara
// samma objekt som något implementationen når: en kontextreferens som når
// argumentets typ (eller tvärtom), eller ett eget fält, när någon annan kan ha
// en referens dit (en kontextreferens någonstans i programmet till en typ som
// fältet innehåller) eller implementationen kan anropa tillbaka (portfält).
Reason dispatchAlias(const FactsMap& facts, const Implementations& impl, const FunctionFacts& f) {
  std::vector<const RefShape*> programRefs;
  for (const auto& [usr, g] : facts)
    for (const RefShape& r : g.contextRefs) programRefs.push_back(&r);
  for (const DispatchCall& d : f.dispatchCalls) {
    auto it = impl.find(d.usr);
    if (it == impl.end()) continue;
    for (const std::string& target : it->second) {
      const FunctionFacts& g = facts.at(target);
      for (const ArgShape& a : d.args) {
        for (const RefShape& r : g.contextRefs) {
          // Argumentet i referensens objekt (känd väg: en av typerna längs
          // vägen), eller referensens objekt i argumentet.
          bool inside = a.known ? a.containers.contains(r.type) : r.reach.contains(a.type);
          bool overlap = inside || a.reach.contains(r.type);
          if (overlap && !(a.isConst && r.isConst))
            return "argument '" + a.text + "' may refer to the same object as reference field '" + r.field +
                   "' of the implementation '" + g.name + "'";
        }
        // STN-166: genom sina portar kan implementationen nå varje
        // kontextreferens i programmet (DocSink::doc_ bakom Fwd::sink_).
        if (g.hasPorts)
          for (const RefShape* r : programRefs) {
            bool inside = a.known ? a.containers.contains(r->type) : r->reach.contains(a.type);
            bool overlap = inside || a.reach.contains(r->type);
            if (overlap && !(a.isConst && r->isConst))
              return "argument '" + a.text + "' may refer to the same object as reference field '" + r->field +
                     "', reachable through the ports of the implementation '" + g.name + "'";
          }
        if (!g.fieldReach.contains(a.type)) continue;
        bool reachable = g.hasPorts;
        for (const RefShape* r : programRefs)
          reachable = reachable || (r->reach.contains(a.type) && g.fieldReach.contains(r->type));
        if (reachable && !(a.isConst && g.constMethod && !g.hasPorts))
          return "argument '" + a.text + "' may refer to a field of the implementation '" + g.name + "'" +
                 (g.hasPorts ? " (it has ports and may call back)" : " (a reference field elsewhere may refer to it)");
      }
    }
  }
  return std::nullopt;
}

// STN-109: funktionerna som (transitivt) kan skriva genom en dold referens.
// Minsta fixpunkt: en cykel utan egna skrivningar skriver inte. Ett
// dispatchande anrop kan nå vad som helst; en betrodd funktion utan definition
// skriver dolt utom i std (den skriver bara genom sina argument, och de
// skrivningarna har anroparen sett).
bool stdCallee(const Callee& c) {
  return c.qualifiedName.starts_with("std::") || c.qualifiedName.starts_with("__gnu_cxx::");
}
// STN-152: en betrodd funktion som trust-filen säger skriver bara genom sina argument.
bool argumentsOnly(const Callee& c, const TrustList& trust) {
  return trust.writesOnlyArguments(c.qualifiedName) || (!c.alias.empty() && trust.writesOnlyArguments(c.alias));
}
// Skriver en funktion utan definition genom en dold referens?
bool writesHiddenWithoutDefinition(const Callee& c, const TrustList& trust) {
  return !stdCallee(c) && !argumentsOnly(c, trust);
}
std::set<std::string> hiddenWriters(const FactsMap& facts, const TrustList& trust) {
  std::set<std::string> out;
  for (const auto& [usr, f] : facts)
    if (f.writesHidden) out.insert(usr);
  bool changed = true;
  while (changed) {
    changed = false;
    for (const auto& [usr, f] : facts) {
      if (out.contains(usr)) continue;
      for (const auto& [calleeUsr, callee] : f.callees) {
        // an assumption about a comparator, not a call (the std
        // function that calls it is the callee).
        if (calleeUsr.starts_with(kOrderPrefix) || calleeUsr.starts_with(kEquivalencePrefix) || calleeUsr.starts_with(kAsyncPrefix) ||
            calleeUsr.starts_with(kParallelPrefix) || calleeUsr.starts_with(kCrtpPrefix) || calleeUsr.starts_with(kCallableOrderPrefix))
          continue;
        bool writes = calleeUsr.starts_with(kDispatchPrefix) ||
                      (facts.contains(calleeUsr) ? out.contains(calleeUsr) : writesHiddenWithoutDefinition(callee, trust));
        if (writes) {
          out.insert(usr);
          changed = true;
          break;
        }
      }
    }
  }
  return out;
}

}  // namespace

namespace {

// What is wrong with a call, in the order demote tries it: first the
// implementations of a dispatch that are not Stone (one per implementation),
// then STN-174, STN-128, STN-169, a missing definition and last a called
// function that is not Stone. Empty: the call holds.
// STN-185: the program's own replacements of operator new and delete.
std::vector<std::string> allocationReplacements(const FactsMap& facts) {
  std::vector<std::string> out;
  for (const auto& [usr, f] : facts)
    if (f.replacesAllocation) out.push_back(usr);
  return out;
}

// STN-190: what is wrong with the task of a std::async call: the function
// itself (not Stone) or anything it reaches transitively. STN-204: the same
// for a function that a parallel algorithm calls (head and rule differ).
static Reason asyncTaskProblem(const FactsMap& facts, const std::map<std::string, Verdict>& v,
                               const std::string& task, const std::string& head, const std::string& rule) {
  std::set<std::string> seen;
  std::vector<std::string> todo{task};
  while (!todo.empty()) {
    std::string u = todo.back();
    todo.pop_back();
    if (!seen.insert(u).second) continue;
    auto f = facts.find(u);
    if (f == facts.end())
      return head + (u == task ? "has" : "calls a function that has") +
             " no definition in the analysed sources (a trusted function may reach state shared by every thread) (" +
             rule + ")";
    if (auto it = v.find(u); it != v.end() && it->second.kind == Kind::notStone)
      return head + (u == task ? "is" : "calls '" + f->second.name + "', which is") + " not stone (" + rule + ")";
    if (auto it = v.find(u); it != v.end() && it->second.kind == Kind::trusted)
      return head + "calls '" + f->second.name + "', trusted with pork::trusted (" + rule + ")";
    for (const auto& [cu, c] : f->second.callees) {
      // its own task, checked where it is started
      if (cu.starts_with(kAsyncPrefix) || cu.starts_with(kParallelPrefix)) continue;
      if (cu.starts_with(kOrderPrefix)) {  // a lambda comparator's body is in this function's callees
        if (facts.contains(cu.substr(kOrderPrefix.size()))) todo.push_back(cu.substr(kOrderPrefix.size()));
        continue;
      }
      if (facts.contains(cu)) {
        todo.push_back(cu);
        continue;
      }
      if (auto r = asyncLeafProblem(cu, c)) return head + *r + " (" + rule + ")";
    }
  }
  return std::nullopt;
}

std::vector<CalleeProblem> problemsOf(const FactsMap& facts, const TrustList& trust, const Implementations& impl,
                                      const std::vector<std::string>& hiddenCode,
                                      const std::vector<std::string>& replacements,
                                      const std::map<std::string, Verdict>& v, const std::string& calleeUsr,
                                      const Callee& callee) {
  std::vector<CalleeProblem> out;
  if (calleeUsr.starts_with(kAsyncPrefix) || calleeUsr.starts_with(kParallelPrefix)) {
    bool async = calleeUsr.starts_with(kAsyncPrefix);
    std::string rule = async ? "STN-190" : "STN-204";
    // STN-204: the algorithm is the callee's alias ("std::for_each").
    std::string what = !async ? "calls " + callee.alias
                       : callee.qualifiedName == "std::jthread thread" ? "starts a std::jthread"
                                                                        : "calls std::async";
    // [clocale.data.races]: setlocale may race with every function that
    // reads the locale, in any thread. If the program changes the locale
    // anywhere, no task is started.
    for (const auto& [usr, f] : facts)
      for (const auto& [cu, c] : f.callees)
        if (changesLocale(c.qualifiedName))
          return {{what + " while '" + f.name + "' (" + f.file + ":" + std::to_string(f.line) +
                       ") changes the locale with " + c.qualifiedName +
                       ", which every thread reads ([clocale.data.races]) (" + rule + ")",
                   ""}};
    std::string task = calleeUsr.substr((async ? kAsyncPrefix : kParallelPrefix).size());
    // STN-206: the thread of a std::jthread is checked as a task.
    std::string via = callee.qualifiedName == "std::jthread thread" ? "starts a std::jthread" : "calls std::async";
    std::string head = async ? via + " with " + callee.name + ", which runs in another thread and "
                             : what + " with " + callee.name + ", which runs in several threads at once and ";
    if (Reason r = asyncTaskProblem(facts, v, task, head, rule)) return {{*r, facts.contains(task) ? task : ""}};
    return {};
  }
  // STN-201: a std::function as a comparator: every target orders strictly.
  if (calleeUsr.starts_with(kCallableOrderPrefix)) {
    std::string op = calleeUsr.substr(kCallableOrderPrefix.size());
    if (auto t = impl.find(op); t != impl.end())
      for (const std::string& target : t->second)
        if (auto o = facts.at(target).callableOrder.find(op);
            o != facts.at(target).callableOrder.end() && !o->second.empty())
          return {{"orders by " + callee.name + ", which may hold the comparator " + o->second + " (converted in '" +
                       facts.at(target).name + "', STN-201)",
                   target}};
  }
  for (const std::string& target : dispatchTargets(impl, calleeUsr))
    if (v.at(target).kind == Kind::notStone)
      out.push_back({"dispatches to non-stone '" + facts.at(target).name + "'", target});
  if (!out.empty()) return out;
  // STN-174: en egen std::error_category i programmet.
  if (calleeUsr.starts_with(kNoOverridePrefix))
    if (auto o = impl.find(calleeUsr.substr(kNoOverridePrefix.size())); o != impl.end() && !o->second.empty())
      return {{"calls '" + callee.name + "', which may run '" + facts.at(o->second.front()).name +
                   "', the program's own std::error_category (STN-174)",
               ""}};
  auto it = v.find(calleeUsr);
  // STN-228: a function a receipt names has the verdict the receipt gives
  // it, also over a trust line; the overrides here of what it may dispatch
  // to shall be Stone.
  std::string library;
  const ReceiptEntry* received =
      it == v.end() && trust.receipts != nullptr ? trust.receipts->find(calleeUsr, &library) : nullptr;
  if (received != nullptr) {
    if (!received->stoneOrBetter() && received->level != LevelName::trusted)
      return {{"calls '" + callee.name + "', which the receipt of " + library + " gives " + received->levelText() +
                   (received->reason.empty() ? std::string() : " (" + received->reason + ")") + " (STN-228)",
               ""}};
    // A receipt does not widen the trust of the run: what the library's
    // verdict trusts (a std function or type, a trust file's line) shall be
    // trusted here too (--no-std-trust, another trust file).
    // An assumption this run cannot classify (a kind pork does not know,
    // or a text from another form of receipt, such as a name with its
    // declared effect appended) is not carried over: unknown is rejected.
    for (const Assumption& a : received->assumptions)
      if (a.kind == AssumptionKind::unknown)
        return {{"calls '" + callee.name + "', whose receipt from " + library + " assumes '" + a.text +
                     "', which is of no kind this run knows (STN-228)",
                 ""}};
    for (const Assumption& a : received->assumptions)
      if (const std::string& t = a.text; !trustedHere(t, trust))
        return {{"calls '" + callee.name + "', whose receipt from " + library + " assumes '" + t +
                     "', which is not trusted here (STN-228)",
                 ""}};
    for (const std::string& d : received->dispatches)
      for (const std::string& target : dispatchTargets(impl, std::string(kDispatchPrefix) + d))
        if (v.at(target).kind == Kind::notStone)
          out.push_back({"calls '" + callee.name + "' of " + library + ", which may call '" + facts.at(target).name +
                             "', not stone (STN-228)",
                         target});
    if (!out.empty()) return out;
  }
  const bool covered = received != nullptr || isTrustedWithoutDefinition(callee, trust);
  // STN-128: döljs projektkod för analysen (PORK_ANALYSIS) kan en
  // deklaration i projektet ha en definition som pork inte ser.
  if (it == v.end() && received == nullptr && !hiddenCode.empty() && callee.inProject && !callee.trusted &&
      isTrustedWithoutDefinition(callee, trust))
    return {{"calls '" + callee.name + "', declared in the project, while code is hidden from the analysis with "
             "PORK_ANALYSIS (" + hiddenCode.front() + "); the trust file does not cover it then",
             ""}};
  if (it == v.end() && !covered && threadName(callee.qualifiedName))
    return {{threadsNotSupported, ""}};
  // STN-23: the same callee may have both null and non-null arguments.
  // Describe both effects without recommending trust for command execution.
  if (it == v.end() && !covered && !callee.inProject &&
      (callee.qualifiedName == "std::system" || callee.qualifiedName == "system"))
    return {{"calls '" + callee.name + "' with no definition in the analysed sources"
             " (a null argument queries command processor availability, other arguments may execute external commands)",
             ""}};
  // STN-24: the replaceable global allocation and deallocation functions
  // stay out of the built-in trust list; the reason names the owner types
  // first.
  if (it == v.end() && !covered && globalAllocationFunction(callee.qualifiedName))
    return {{"calls '" + callee.qualifiedName +
                 "' with no definition in the analysed sources, which is not trusted: use std::make_unique, "
                 "std::vector or another owner type, or name 'operator new' and 'operator delete' (or their [] "
                 "forms) in a trust file (STN-24)",
             ""}};
  if (it == v.end() && !covered)
    return {{"calls '" + callee.name + "' with no definition in the analysed sources" +
                 (callee.qualifiedName.empty() ? std::string()
                                               : " (trust it with '" +
                                                     (callee.qualifiedName.starts_with("output ") && !callee.alias.empty()
                                                          ? callee.alias
                                                          : callee.qualifiedName) +
                                                     "' in a trust file)"),
             ""}};
  if (it != v.end() && it->second.kind == Kind::notStone) return {{"calls non-stone '" + callee.name + "'", calleeUsr}};
  // STN-185: code without a definition here (std, a trusted function) may
  // allocate or free, and then runs the program's own operator new or delete.
  if (it == v.end())
    for (const std::string& r : replacements)
      if (v.at(r).kind == Kind::notStone) {
        const FunctionFacts& rf = facts.at(r);
        return {{"calls '" + callee.name + "', which may allocate or free with the program's own '" + rf.name +
                     "' (" + rf.file + ":" + std::to_string(rf.line) + "), not stone (STN-185)",
                 r}};
      }
  return {};
}

// STN-188: a composition root whose constructor is defined in another unit:
// the constructor shall be in the analysed sources and only bind its
// reference parameters to reference fields. STN-228: or a receipt the run
// reads says that it does (its call is checked against the receipt as any
// call).
static Reason rootConstructorProblem(const FactsMap& facts, const TrustList& trust, const FunctionFacts& f) {
  for (const std::string& c : f.rootConstructors) {
    auto it = facts.find(c);
    if (it == facts.end()) {
      std::string library;
      const ReceiptEntry* received = trust.receipts != nullptr ? trust.receipts->find(c, &library) : nullptr;
      if (received != nullptr && received->rootBinds) continue;
      if (received != nullptr && !received->rootBinding.empty())
        return "local variable of a composition root: " + received->rootBinding + " (receipt " + library +
               ", STN-188)";
      if (received != nullptr)
        return "the receipt of " + library + " does not say that '" + received->name +
               "', the constructor of a composition root, only binds its reference parameters to reference fields "
               "(STN-188, STN-228)";
      return std::string("the constructor of a composition root has no definition in the analysed sources (STN-188)");
    }
    if (!it->second.rootBinding.empty())
      return "local variable of a composition root: " + it->second.rootBinding + " (STN-188)";
  }
  return std::nullopt;
}

// STN-186: the std::unique_ptr<T> element types that code which is not Stone
// fills from outside the owner model, with the first such function and how.
// A conversion std::unique_ptr<D> -> std::unique_ptr<B> anywhere carries D's
// origins to B.
struct RawOrigin {
  std::string usr;
  std::string how;
};
std::map<std::string, RawOrigin> rawOwnerOrigins(const FactsMap& facts, const std::map<std::string, Verdict>& v) {
  std::map<std::string, RawOrigin> out;
  for (const auto& [usr, f] : facts) {
    if (v.at(usr).kind != Kind::notStone) continue;
    for (const auto& [type, how] : f.rawOwners) out.try_emplace(type, RawOrigin{usr, how});
  }
  bool changed = true;
  while (changed) {
    changed = false;
    for (const auto& [usr, f] : facts)
      for (const auto& [from, to] : f.ownerConversions)
        if (auto it = out.find(from); it != out.end() && !out.contains(to)) {
          RawOrigin o = it->second;
          out.emplace(to, std::move(o));
          changed = true;
        }
  }
  return out;
}

Reason rawOwnerProblem(const FactsMap& facts, const std::map<std::string, RawOrigin>& origins,
                       const FunctionFacts& f) {
  for (const std::string& t : f.ownerTypes)
    if (auto it = origins.find(t); it != origins.end()) {
      const FunctionFacts& o = facts.at(it->second.usr);
      return "a std::unique_ptr<" + t + "> or std::shared_ptr<" + t + "> it receives may own an object from '" + o.name + "' (" + o.file + ":" +
             std::to_string(o.line) + "), not stone, which " + it->second.how +
             " (STN-186). Owner origins are tracked across the whole program by element type, including owners in fields";
    }
  return std::nullopt;
}

// [iostream.objects.overview]/6 ([narrow.stream.objects],
// [wide.stream.objects]): mixing operations on a wide stream object
// (std::wcout, std::wcerr, std::wclog) and on the corresponding narrow ones
// follows the rules for FILEs in C, where byte output on a wide-oriented
// stream (and wide output on a byte-oriented one) is undefined (C 7.21.2/4).
// The orientation is the program's, per FILE: a function that writes to
// std::wcout is Stone only if no analysed function writes bytes to stdout
// (std::cout, printf, std::print, ...), and one that writes to std::wcerr or
// std::wclog only if none writes bytes to stderr (std::cerr, std::clog).
// Output whose FILE is not recorded (fprintf, std::print to a FILE*) counts
// as both.
enum StandardFile : unsigned { toStdout = 1, toStderr = 2 };
static unsigned wideStandardOutput(const std::string& qn) {
  if (qn == "output std::wcout") return toStdout;
  if (qn == "output std::wcerr" || qn == "output std::wclog") return toStderr;
  return 0;
}
static unsigned byteStandardOutput(const std::string& qn) {
  if (!qn.starts_with("output ") || wideStandardOutput(qn) != 0) return 0;
  static const std::set<std::string> elsewhere = {"output std::ostream&",  "output std::iostream&",
                                                  "output std::ofstream",  "output std::fstream",
                                                  "output std::ostringstream", "output std::stringstream"};
  if (elsewhere.contains(qn)) return 0;
  static const std::set<std::string> out = {"output std::cout",    "output printf",    "output puts",
                                            "output putchar",     "output std::print", "output std::println",
                                            "output fmt::print",  "output fmt::println"};
  if (out.contains(qn)) return toStdout;
  if (qn == "output std::cerr" || qn == "output std::clog") return toStderr;
  return toStdout | toStderr;
}
static Reason mixedOrientation(const FactsMap& facts, const FunctionFacts& f) {
  unsigned wide = 0;
  for (const auto& [calleeUsr, callee] : f.callees) wide |= wideStandardOutput(callee.qualifiedName);
  if (wide == 0) return std::nullopt;
  for (const auto& [usr, other] : facts)
    for (const auto& [calleeUsr, callee] : other.callees)
      if (unsigned both = wide & byteStandardOutput(callee.qualifiedName))
        return std::string("writes to a wide standard stream while '") + other.name + "' (" + other.file + ":" +
               std::to_string(other.line) + ") writes bytes to " + (both & toStdout ? "stdout" : "stderr") + " (" +
               callee.qualifiedName.substr(7) + "); mixing them is undefined ([iostream.objects.overview], C 7.21.2)";
  return std::nullopt;
}

// STN-234: whether the function usr may throw, at any depth: a throw of
// its own or of a function it calls (a callee whose name is "throws T"), or
// a dispatching call. Why, or nullopt.
// STN-228: a function a receipt names throws if the library's verdict
// assumes a throw, or dispatches.
Reason throwsAt(const FactsMap& facts, const TrustList& trust, const std::string& usr) {
  std::set<std::string> seen;
  std::vector<std::string> todo{usr};
  while (!todo.empty()) {
    std::string u = todo.back();
    todo.pop_back();
    if (!seen.insert(u).second) continue;
    auto f = facts.find(u);
    if (f == facts.end()) {
      std::string library;
      const ReceiptEntry* received = trust.receipts != nullptr ? trust.receipts->find(u, &library) : nullptr;
      if (received != nullptr) {
        for (const Assumption& a : received->assumptions)
          if (const std::string& t = a.text; t.starts_with("throws "))
            return "'" + received->name + "' of " + library + " " + t;
        if (!received->dispatches.empty())
          return "'" + received->name + "' of " + library + " dispatches to '" + *received->dispatches.begin() + "'";
        continue;
      }
      if (u == usr) return std::string("it has no definition in the analysed sources");
      continue;
    }
    for (const auto& [cu, c] : f->second.callees) {
      if (c.qualifiedName.starts_with("throws "))
        return "'" + f->second.name + "' " + c.qualifiedName;
      // an implementation pork does not follow here may throw
      if (cu.starts_with(kDispatchPrefix)) return "'" + f->second.name + "' dispatches to '" + c.name + "'";
      // a function of the program, or one a receipt names
      todo.push_back(cu);
    }
  }
  return std::nullopt;
}

// STN-236: the object behind a std::shared_ptr<T> that some function writes
// through shared ownership is one place for one thread's loan model; no
// other thread may reach it. A function that hands a shared owner of that T
// to another thread (a task, a queue port) is not Stone.
Reason sharedSentProblem(const FactsMap& facts, const FunctionFacts& f) {
  for (const std::string& t : f.sharedSent)
    for (const auto& [usr, other] : facts)
      if (other.sharedWrites.contains(t))
        return "hands a std::shared_ptr of " + t + " to another thread while '" + other.name + "' (" + other.file +
               ":" + std::to_string(other.line) + ") writes " + t +
               " through shared ownership: the other thread may read it meanwhile (STN-236)";
  return std::nullopt;
}

// STN-238: the lock of a self-locking class that a function takes, itself or
// through what it calls (a function of the program, transitively), first
// found; empty when none. memo: "" none, "?" in progress.
constexpr std::string_view kUnknownLock = "\x01unknown";
constexpr std::string_view kThreadLock = "\x01thread";
std::string takesLock(const FactsMap& facts, const Implementations& impl, const std::string& usr,
                      std::map<std::string, std::string>& memo, std::string& via) {
  // A dispatching call (a virtual function, a std::function): any known
  // implementation may run.
  if (usr.starts_with(kDispatchPrefix)) {
    for (const std::string& target : dispatchTargets(impl, usr)) {
      std::string v;
      if (std::string l = takesLock(facts, impl, target, memo, v); !l.empty()) {
        via = v;
        return l;
      }
    }
    return {};
  }
  if (auto it = memo.find(usr); it != memo.end()) return it->second == "?" ? std::string() : it->second;
  auto f = facts.find(usr);
  if (f == facts.end()) return {};
  if (f->second.failureWhenHeld != LockHazard::none) {
    via = f->second.name;
    return memo[usr] = f->second.failureWhenHeld == LockHazard::thread
                         ? std::string(kThreadLock) : std::string(kUnknownLock);
  }
  if (!f->second.locks.empty() && !f->second.requiresLock) {
    via = f->second.name;
    return memo[usr] = f->second.locks;
  }
  memo[usr] = "?";
  for (const auto& [callee, c] : f->second.callees) {
    // It starts a task or a thread, which it waits for (STN-192, STN-206):
    // that thread may wait for any lock.
    if (callee.starts_with(kAsyncPrefix) || callee.starts_with(kParallelPrefix)) {
      via = f->second.name;
      return memo[usr] = std::string(kThreadLock);
    }
    std::string v;
    if (std::string l = takesLock(facts, impl, callee, memo, v); !l.empty()) {
      via = v;
      return memo[usr] = l;
    }
  }
  return memo[usr] = "";
}

// STN-238, deadlock step 1: while a function holds the lock of a
// self-locking class, nothing it calls takes a lock: two threads that take
// two locks in opposite orders wait for each other for ever, and a second
// lock of a std::mutex the thread holds is undefined behavior.
Reason nestedLockProblem(const FactsMap& facts, const Implementations& impl, const FunctionFacts& f) {
  if (f.locks.empty()) return std::nullopt;
  std::map<std::string, std::string> memo;
  for (const auto& callee : f.heldCalls) {
    if (!facts.contains(callee)) return "unknown locked call (STN-238)";
    std::string via;
    std::string l = takesLock(facts, impl, callee, memo, via);
    if (l.empty()) continue;
    if (l == kUnknownLock)
      return "calls '" + via + "' with an indirect call under lock (STN-238)";
    if (l == kThreadLock)
      return "calls '" + via + "', which starts and waits for another thread, while holding the lock of " + f.locks +
             ": that thread may wait for the lock (STN-238)";
    if (l == f.locks)
      return "calls '" + via + "', which takes the lock of " + l + " again, while holding it: a second lock of a "
             "std::mutex the thread holds is undefined behavior (STN-238)";
    return "calls '" + via + "', which takes the lock of " + l + ", while holding the lock of " + f.locks +
           ": two threads that take the two locks in opposite orders wait for each other for ever (STN-238)";
  }
  return std::nullopt;
}

// Steg 1: degradera Stone-funktioner som anropar något som inte håller. Ett
// dispatchande anrop håller bara om varje känd implementation håller; okända
// (utanför källorna) är ett antagande.
void demote(const FactsMap& facts, const TrustList& trust, const Implementations& impl,
            const std::vector<std::string>& hiddenCode, std::map<std::string, Verdict>& v) {
  const std::vector<std::string> replacements = allocationReplacements(facts);
  // The origins are not Stone by their own rules (STN-69), so they are known
  // before the fixpoint.
  const std::map<std::string, RawOrigin> origins = rawOwnerOrigins(facts, v);
  bool changed = true;
  while (changed) {
    changed = false;
    for (const auto& [usr, f] : facts) {
      if (v.at(usr).kind != Kind::stone) continue;
      if (Reason r = rawOwnerProblem(facts, origins, f)) {
        v[usr] = Verdict::notStone(*r);
        changed = true;
        continue;
      }
      if (Reason r = rootConstructorProblem(facts, trust, f)) {
        v[usr] = Verdict::notStone(*r);
        changed = true;
        continue;
      }
      if (Reason r = nestedLockProblem(facts, impl, f)) {
        v[usr] = Verdict::notStone(*r);
        changed = true;
        continue;
      }
      if (Reason r = sharedSentProblem(facts, f)) {
        v[usr] = Verdict::notStone(*r);
        changed = true;
        continue;
      }
      if (Reason r = mixedOrientation(facts, f)) {
        v[usr] = Verdict::notStone(*r);
        changed = true;
        continue;
      }
      for (const auto& [calleeUsr, callee] : f.callees) {
        std::vector<CalleeProblem> why = problemsOf(facts, trust, impl, hiddenCode, replacements, v, calleeUsr, callee);
        // STN-24: a delete reached first (callees are in USR order) gives
        // way to the new of the same function, which made the object.
        if (!why.empty() && callee.qualifiedName.starts_with("operator delete") &&
            globalAllocationFunction(callee.qualifiedName))
          for (const auto& [otherUsr, other] : f.callees)
            if (other.qualifiedName.starts_with("operator new") && globalAllocationFunction(other.qualifiedName))
              if (auto first = problemsOf(facts, trust, impl, hiddenCode, replacements, v, otherUsr, other); !first.empty()) {
                why = std::move(first);
                break;
              }
        if (!why.empty()) {
          v[usr] = Verdict::notStone(why.front().text);
          changed = true;
          break;
        }
      }
    }
  }
}

// Steg 2: samla antaganden. Mängderna växer bara, så fixpunkten nås. Ett
// dispatchande anrop ger "dispatch I::f" och de kända implementationernas antaganden.
void collectAssumptions(const FactsMap& facts, const TrustList& trust, const Implementations& impl,
                        std::map<std::string, Verdict>& v) {
  bool changed = true;
  while (changed) {
    changed = false;
    for (const auto& [usr, f] : facts) {
      if (v.at(usr).kind != Kind::stone) continue;
      Assumptions found = f.assumedTypes;
      for (const auto& [calleeUsr, callee] : f.callees) {
        // STN-190, STN-204: the task is also an ordinary callee
        if (calleeUsr.starts_with(kAsyncPrefix) || calleeUsr.starts_with(kParallelPrefix)) {
          // STN-238 (experiment): the shared state that the task reaches
          // is reached by the function that starts it.
          std::string task(calleeUsr.substr((calleeUsr.starts_with(kAsyncPrefix) ? kAsyncPrefix : kParallelPrefix).size()));
          if (auto t = v.find(task); t != v.end())
            for (const Assumption& a : t->second.assumptions)
              if (a.text.starts_with("shared state ")) found.insert(a);
          continue;
        }
        for (const std::string& target : dispatchTargets(impl, calleeUsr)) {
          const Verdict& t = v.at(target);
          if (t.kind == Kind::trusted)
            found.insert(Assumption::trusted(facts.at(target).name, {}, {}, AssumptionSource::attribute));
          else found.insert(t.assumptions.begin(), t.assumptions.end());
        }
        auto it = v.find(calleeUsr);
        std::string library;
        const ReceiptEntry* received =
            it == v.end() && trust.receipts != nullptr ? trust.receipts->find(calleeUsr, &library) : nullptr;
        if (received != nullptr) {
          // STN-228: the receipt, what the library's verdict assumes, and
          // what the overrides here that it may dispatch to assume.
          found.insert(Assumption(receiptAssumption(library)).from(AssumptionSource::receipt));
          if (received->level == LevelName::trusted)
            found.insert(Assumption::trusted(received->name, {}, {}, AssumptionSource::receipt));
          found.insert(received->assumptions.begin(), received->assumptions.end());
          for (const std::string& d : received->dispatches)
            for (const std::string& target : dispatchTargets(impl, std::string(kDispatchPrefix) + d)) {
              const Verdict& t = v.at(target);
              if (t.kind == Kind::trusted)
                found.insert(Assumption::trusted(facts.at(target).name, {}, {}, AssumptionSource::attribute));
              else found.insert(t.assumptions.begin(), t.assumptions.end());
            }
        } else if (it == v.end())
          // betrodd utan definition: namnet som betros (STN-152: med "arguments")
          found.insert(argumentsOnly(callee, trust)
                           ? Assumption("arguments " + callee.qualifiedName)
                           : Assumption::trusted(callee.qualifiedName, callee.group, callee.claim,
                                                 callee.trusted ? AssumptionSource::attribute
                                                                : AssumptionSource::trustList));
        else if (it->second.kind == Kind::trusted)  // betrodd definition (pork::trusted)
          found.insert(Assumption::trusted(callee.name, {}, callee.claim, AssumptionSource::attribute));
        else
          found.insert(it->second.assumptions.begin(), it->second.assumptions.end());
      }
      auto& mine = v.at(usr).assumptions;
      std::size_t before = mine.size();
      mine.insert(found.begin(), found.end());
      changed = changed || mine.size() != before;
    }
  }
}

}  // namespace

std::map<std::string, std::vector<CalleeProblem>> calleeProblems(const FactsMap& facts, const TrustList& trust,
                                                                const std::vector<std::string>& hiddenCode,
                                                                const std::map<std::string, Verdict>& v) {
  Implementations impl = implementationsOf(facts);
  const std::vector<std::string> replacements = allocationReplacements(facts);
  std::map<std::string, std::vector<CalleeProblem>> out;
  for (const auto& [usr, f] : facts) {
    std::vector<CalleeProblem>& mine = out[usr];
    for (const auto* calls : {&f.callees, &f.laterCallees})
      for (const auto& [calleeUsr, callee] : *calls) {
        if (calls == &f.laterCallees && f.callees.contains(calleeUsr)) continue;
        for (CalleeProblem& p : problemsOf(facts, trust, impl, hiddenCode, replacements, v, calleeUsr, callee))
          mine.push_back(std::move(p));
      }
  }
  return out;
}

// STN-115 across units: a constructor or destructor of a polymorphic class C
// hands the object to functions whose bodies are in other units. Follow
// what they do with it (FunctionFacts::objectUses): a virtual call reaches
// the final overrider in C, which is followed in turn; a pure one is
// undefined ([class.abstract]/6). A function pork has no summary of (no
// body analysed, trusted, or rejected) or one that does something with the
// object that pork does not follow is a reason too.
static Reason objectUnderConstruction(const FactsMap& facts, const FunctionFacts& f) {
  const std::string what = "the object under construction or destruction";
  std::set<std::pair<std::string, unsigned>> seen;
  // (usr, index, name, the function the constructor hands it to)
  struct Step {
    std::string usr;
    unsigned index;
    std::string name;
    std::string via;
  };
  std::vector<Step> todo;
  for (const FunctionFacts::ObjectCall& c : f.cdtorCalls) todo.push_back({c.usr, c.index, c.name, c.name});
  while (!todo.empty()) {
    Step st = std::move(todo.back());
    todo.pop_back();
    if (!seen.emplace(st.usr, st.index).second) continue;
    std::string through = st.name == st.via ? "" : " (through '" + st.via + "')";
    auto it = facts.find(st.usr);
    const FunctionFacts::ObjectUse* use = nullptr;
    if (it != facts.end() && !it->second.trusted && !it->second.local)
      if (auto u = it->second.objectUses.find(st.index); u != it->second.objectUses.end()) use = &u->second;
    if (use == nullptr)
      return "passes " + what + " to '" + st.name + "'" + through + ", whose body pork does not analyse";
    if (!use->unknown.empty()) return "passes " + what + " to '" + st.name + "'" + through + ", which " + use->unknown;
    for (const auto& [vusr, vname] : use->virtualCalls) {
      auto o = f.finalOverriders.find(vusr);
      if (o == f.finalOverriders.end())
        return "passes " + what + " to '" + st.name + "'" + through + ", which calls virtual '" + vname +
               "', not a function of its class";
      if (o->second.empty())
        return "calls pure virtual '" + vname + "' on " + what + " (through '" + st.via + "')";
      auto ov = facts.find(o->second);
      todo.push_back({o->second, FunctionFacts::kThisObject, ov != facts.end() ? ov->second.name : vname, st.via});
    }
    for (const FunctionFacts::ObjectCall& c : use->handedTo) todo.push_back({c.usr, c.index, c.name, st.via});
  }
  return std::nullopt;
}

std::map<std::string, Verdict> classify(const FactsMap& facts, const TrustList& trust,
                                         const std::vector<std::string>& hiddenCode) {
  std::map<std::string, Verdict> v;
  for (const auto& [usr, f] : facts) {
    if (f.trusted)
      v[usr] = Verdict::trust();
    else if (f.local)
      v[usr] = Verdict::notStone(*f.local);
    else
      v[usr] = Verdict::stone();
  }
  // Gränssnittskontrakt: ett per metod, och inte både i deklarationen och i
  // kontraktsfilen (C++26: pre/post på deklarationen räknas som deklarationens).
  std::map<std::string, std::string> contractOf;
  for (const auto& [usr, f] : facts) {
    if (f.contractFor.empty() || v.at(usr).kind == Kind::notStone) continue;
    auto m = facts.find(f.contractFor);
    if (m != facts.end() && m->second.declContract)
      v[usr] = Verdict::notStone("'" + m->second.name + "' has a contract in its definition and in the contract file");
    else if (!contractOf.emplace(f.contractFor, usr).second)
      v[usr] = Verdict::notStone("a second interface contract for the same method ('" + facts.at(contractOf.at(f.contractFor)).name + "')");
  }
  Implementations impl = implementationsOf(facts);
  for (const auto& [usr, f] : facts)
    if (v.at(usr).kind == Kind::stone)
      if (Reason r = dispatchAlias(facts, impl, f)) v[usr] = Verdict::notStone(*r);
  // STN-200: a callback that borrows may only go to a parameter that no
  // function along its way keeps.
  {
    std::set<std::pair<std::string, unsigned>> kept;
    for (const auto& [usr, f] : facts)
      for (unsigned i : f.keptCallables) kept.emplace(usr, i);
    for (bool changed = true; changed;) {
      changed = false;
      for (const auto& [usr, f] : facts)
        for (const FunctionFacts::CallableFlow& fl : f.callableFlows)
          if ((!facts.contains(fl.callee) || kept.contains({fl.callee, fl.calleeParam})) &&
              kept.emplace(usr, fl.param).second)
            changed = true;
    }
    for (const auto& [usr, f] : facts) {
      if (v.at(usr).kind != Kind::stone) continue;
      for (const FunctionFacts::BorrowedCallable& b : f.borrowedCallables) {
        if (!facts.contains(b.callee)) {
          v[usr] = Verdict::notStone("gives '" + b.calleeName + "' a std::function that borrows, and its body is not "
                                     "analysed: it may keep it (STN-200)");
          break;
        }
        if (kept.contains({b.callee, b.calleeParam})) {
          v[usr] = Verdict::notStone("gives '" + b.calleeName + "' a std::function that borrows, and it keeps " +
                                     "parameter " + std::to_string(b.calleeParam + 1) + " beyond the call (STN-200)");
          break;
        }
      }
    }
  }
  std::set<std::string> writers = hiddenWriters(facts, trust);
  for (const auto& [usr, f] : facts) {
    if (v.at(usr).kind != Kind::stone) continue;
    // STN-165: egen kod som en std-funktion kör (STN-67) står bland f:s
    // callees, men inte vilket std-anrop som kör den (`std::invoke(p, 1)`,
    // `std::count_if(..., std::cref(p))`). Ett läsande std-anrop räknas som
    // skrivande när någon egen kod som f kör skriver dolt.
    bool userCodeWrites = false;
    for (const auto& [calleeUsr, callee] : f.callees)
      userCodeWrites = userCodeWrites || (facts.contains(calleeUsr) && writers.contains(calleeUsr));
    for (const auto& [calleeUsr, why] : f.readOnlyCalls) {
      auto c = f.callees.find(calleeUsr);
      bool writes = facts.contains(calleeUsr) ? writers.contains(calleeUsr)
                                              : c == f.callees.end() || writesHiddenWithoutDefinition(c->second, trust) ||
                                                    (stdCallee(c->second) && userCodeWrites);
      if (writes) {
        v[usr] = Verdict::notStone(why);
        break;
      }
    }
    // STN-17: en lokal utan initierare som T&-argument kräver att den
    // anropade skriver hela parametern innan den läser den.
    if (v.at(usr).kind == Kind::stone)
      for (const FunctionFacts::OutCall& oc : f.outCalls) {
        auto it = facts.find(oc.usr);
        std::string why;
        if (it == facts.end()) {
          why = oc.what + " is not analysed";
        } else if (auto p = it->second.paramInit.find(oc.index); p == it->second.paramInit.end()) {
          why = oc.what + " does not write it";
        } else if (!p->second.empty()) {
          // per part: enough when it writes on every return what the caller needs
          auto w = it->second.paramWrites.find(oc.index);
          bool enough = oc.parts && w != it->second.paramWrites.end() &&
                        std::ranges::includes(w->second, *oc.parts);
          if (!enough) why = oc.what + " " + p->second;
        }
        if (!why.empty()) {
          v[usr] = Verdict::notStone(why);
          break;
        }
      }
    // a `const char*` argument that is no known C string, for a
    // parameter the callee uses as one.
    if (v.at(usr).kind == Kind::stone)
      for (const FunctionFacts::OutCall& cc : f.cStringCalls) {
        auto it = facts.find(cc.usr);
        if (it == facts.end() || !it->second.cStringParams.contains(cc.index)) continue;
        v[usr] = Verdict::notStone(cc.what + " must be a C string whose source Stone knows (a literal, c_str(), ...; STN-170)");
        break;
      }
    // STN-234: a function given to a function pointer parameter whose
    // targets are not known shall not throw, at any depth.
    if (v.at(usr).kind == Kind::stone)
      for (const FunctionFacts::OutCall& nc : f.noThrowCalls)
        if (Reason r = throwsAt(facts, trust, nc.usr)) {
          v[usr] = Verdict::notStone(nc.what + ", which requires a Stone function that does not throw; " + *r +
                                     " (STN-234)");
          break;
        }
    // STN-244: a call the local owner is lent to shall not throw, at any
    // depth; the owner would not be released.
    if (v.at(usr).kind == Kind::stone)
      for (const auto& [lu, name] : f.lendCalls)
        if (Reason r = throwsAt(facts, trust, lu)) {
          v[usr] = Verdict::notStone("local ownership: lends the owner to '" + name + "', which may throw: " + *r);
          break;
        }
    // STN-115 across units.
    if (v.at(usr).kind == Kind::stone && !f.cdtorCalls.empty())
      if (Reason r = objectUnderConstruction(facts, f)) v[usr] = Verdict::notStone(*r);
    // Över enheter (STN-89): lånemodellen antog att den anropade behåller
    // ett `std::unique_ptr<T>&`-argument; dess sammanfattning avgör.
    if (v.at(usr).kind == Kind::stone)
      for (const FunctionFacts::OutCall& kc : f.keptCalls) {
        auto it = facts.find(kc.usr);
        std::string why;
        if (it == facts.end()) why = kc.what + " is not analysed";
        else if (!it->second.keptOwners.contains(kc.index)) why = kc.what + " may leave it empty";
        if (!why.empty()) {
          v[usr] = Verdict::notStone("loans: " + why);
          break;
        }
      }
    // the loan model assumed that a callee in another unit requires
    // nothing of a reference argument that may be empty in part.
    if (v.at(usr).kind == Kind::stone)
      for (const FunctionFacts::OutCall& uc : f.unrequiredCalls) {
        auto it = facts.find(uc.usr);
        std::string why;
        if (it == facts.end()) why = uc.what + " is not analysed";
        else if (!it->second.unrequiredParams.contains(uc.index))
          why = uc.what + (uc.what.find(", which may be null,") != std::string::npos ? " may require it non-null"
                                                                                       : " may require it non-empty");
        if (!why.empty()) {
          v[usr] = Verdict::notStone("loans: " + why);
          break;
        }
      }
  }
  demote(facts, trust, impl, hiddenCode, v);
  collectAssumptions(facts, trust, impl, v);
  return v;
}

}  // namespace pork
