#include "StackUsage.hpp"

#include <algorithm>
#include <filesystem>
#include <charconv>
#include <set>
#include <tuple>

namespace pork {

namespace {

bool digits(std::string_view s) {
  return !s.empty() && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; });
}

// A mangled name or a C identifier: no spaces, parentheses or colons, which
// GCC's demangled form has (`int f(int)`, `ns::f`).
bool linkName(std::string_view s) {
  // A byte with the high bit set is part of a UTF-8 identifier, which clang
  // keeps as it is in the mangled name (_Z6längdi).
  return !s.empty() && std::ranges::all_of(s, [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$' ||
           c == '.' || (c & 0x80) != 0;
  });
}

// A qualified name as Pork prints it (std::__throw_logic_error, operator
// new, operator delete[], ns::C::f): no signature, so no parentheses
// other than those of `operator()`.
// The routine of a `depth` line: a linker name, with an optional
// @version, or tools/stack_summary.py's <library>+0x<address>.
bool depthRoutine(std::string_view s) {
  if (std::size_t plus = s.rfind("+0x"); plus != std::string_view::npos) {
    std::string_view hex = s.substr(plus + 3);
    return linkName(s.substr(0, plus)) && !hex.empty() &&
           std::ranges::all_of(hex, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
  }
  std::size_t at = s.find('@');
  return linkName(s.substr(0, at)) &&
         (at == std::string_view::npos || std::ranges::all_of(s.substr(at), [](char c) {
           return c == '@' || linkName(std::string_view(&c, 1));
         }));
}

// The words between `depth` and the number, with single spaces.
std::string depthName(const std::vector<std::string_view>& words) {
  std::string name;
  for (std::size_t w = 1; w + 1 < words.size(); ++w) name += (w == 1 ? "" : " ") + std::string(words[w]);
  return name;
}

bool qualifiedName(std::string_view s) {
  if (s.empty() || s.front() == ' ' || s.back() == ' ') return false;
  std::string rest(s);
  for (std::size_t at = rest.find("operator()"); at != std::string::npos; at = rest.find("operator()"))
    rest.erase(at, 10);
  return std::ranges::none_of(rest, [](char c) { return c == '(' || c == ')' || c == '\t'; });
}

// The name of a `throws` line: every word after the keyword.
std::string thrower(const std::vector<std::string_view>& words) {
  std::string name;
  for (std::size_t w = 1; w < words.size(); ++w) name += (w == 1 ? "" : " ") + std::string(words[w]);
  return name;
}

// `<file>:<line>:<name>\t<bytes>\t<qualifier>` (or `<file>:<name>`): the reason it is not, or
// nothing, with the name, size and whether the qualifier is `static`.
struct Line {
  std::string_view name;
  std::uint64_t bytes = 0;
  bool isStatic = true;
};

// The size and qualifier of a line whose place gave name.
std::optional<std::string> sizeAndQualifier(std::string_view name, std::string_view size, std::string_view qualifier,
                                            Line& out) {
  if (!digits(size)) return "the size is not a number";
  std::uint64_t bytes = 0;
  auto [end, ec] = std::from_chars(size.data(), size.data() + size.size(), bytes);
  if (ec != std::errc{} || end != size.data() + size.size()) return "the size does not fit in 64 bits";
  if (qualifier != "static" && qualifier != "dynamic" && qualifier != "dynamic,bounded")
    return "the qualifier is not static, dynamic or dynamic,bounded";
  out = Line{name, bytes, qualifier == "static"};
  return std::nullopt;
}

std::optional<std::string> parse(std::string_view text, Line& out) {
  std::size_t t1 = text.find('\t');
  std::size_t t2 = t1 == std::string_view::npos ? t1 : text.find('\t', t1 + 1);
  if (t2 == std::string_view::npos || text.find('\t', t2 + 1) != std::string_view::npos)
    return "not three tab-separated fields";
  std::string_view place = text.substr(0, t1);
  std::string_view size = text.substr(t1 + 1, t2 - t1 - 1);
  std::string_view qualifier = text.substr(t2 + 1);
  std::size_t c2 = place.rfind(':');
  if (c2 == std::string_view::npos || c2 == 0) return "no <file>:<line>:<name>";
  std::string_view name = place.substr(c2 + 1);
  if (!linkName(name)) return "not clang's form (GCC's has a column and a demangled name)";
  // A function the compiler made (`t.cpp:__clang_call_terminate`) has no
  // line: `<file>:<name>`, with no other colon.
  std::size_t c1 = place.rfind(':', c2 - 1);
  if (c1 == std::string_view::npos) return sizeAndQualifier(name, size, qualifier, out);
  if (c1 == 0 || !digits(place.substr(c1 + 1, c2 - c1 - 1))) return "no <file>:<line>:<name>";
  // GCC: `<file>:<line>:<column>:<name>`, here line would be the column.
  std::size_t c0 = place.rfind(':', c1 - 1);
  if (c0 != std::string_view::npos && digits(place.substr(c0 + 1, c1 - c0 - 1)))
    return "not clang's form (GCC's has a column and a demangled name)";
  return sizeAndQualifier(name, size, qualifier, out);
}

}  // namespace

std::optional<StackUsageError> addStackUsage(StackFrames& frames, std::string_view text, const std::string& file) {
  unsigned number = 0;
  while (!text.empty()) {
    std::size_t eol = text.find('\n');
    std::string_view line = text.substr(0, eol);
    text = eol == std::string_view::npos ? std::string_view{} : text.substr(eol + 1);
    ++number;
    if (line.ends_with('\r')) line.remove_suffix(1);
    if (line.empty()) continue;
    Line parsed;
    if (std::optional<std::string> why = parse(line, parsed)) return StackUsageError{file, number, *why};
    auto [it, fresh] = frames.try_emplace(std::string(parsed.name), StackFrame{parsed.bytes, parsed.isStatic});
    if (!fresh) {
      it->second.bytes = std::max(it->second.bytes, parsed.bytes);
      it->second.known = it->second.known && parsed.isStatic;
    }
  }
  return std::nullopt;
}

FunctionFrame frameOf(const StackFrames& frames, const std::vector<std::string>& linkNames) {
  FunctionFrame result;
  for (const std::string& name : linkNames) {
    auto it = frames.find(name);
    if (it == frames.end()) continue;
    if (!it->second.known) return FunctionFrame{FrameState::unknown, 0};
    result.state = FrameState::present;
    result.bytes = std::max(result.bytes, it->second.bytes);
  }
  return result;
}

void mergeStackGraph(StackGraph& into, StackGraph&& unit) {
  for (auto& [usr, node] : unit) {
    auto [it, fresh] = into.try_emplace(usr, std::move(node));
    if (fresh) continue;
    StackNode& have = it->second;
    if (!have.defined && node.defined) {
      have.defined = true;
      have.standardLibrary = node.standardLibrary;
      have.calls = std::move(node.calls);
      have.threads = std::move(node.threads);
    }
    for (std::string& n : node.linkNames)
      if (std::ranges::find(have.linkNames, n) == have.linkNames.end()) have.linkNames.push_back(std::move(n));
  }
}

std::optional<StackUsageError> addStackSummary(StackSummary& summary, std::string_view text, const std::string& file) {
  unsigned number = 0;
  auto size = [](std::string_view n, std::uint64_t& out) {
    if (!digits(n)) return false;
    auto [end, ec] = std::from_chars(n.data(), n.data() + n.size(), out);
    return ec == std::errc{} && end == n.data() + n.size();
  };
  while (!text.empty()) {
    std::size_t eol = text.find('\n');
    std::string_view line = text.substr(0, eol);
    text = eol == std::string_view::npos ? std::string_view{} : text.substr(eol + 1);
    ++number;
    if (line.ends_with('\r')) line.remove_suffix(1);
    // A # starts a comment to the end of the line.
    if (std::size_t hash = line.find('#'); hash != std::string_view::npos) line = line.substr(0, hash);
    std::vector<std::string_view> words;
    for (std::size_t at = 0; at < line.size();) {
      std::size_t end = line.find(' ', at);
      if (end == std::string_view::npos) end = line.size();
      if (end > at) words.push_back(line.substr(at, end - at));
      at = end + 1;
    }
    if (words.empty()) continue;
    std::uint64_t bytes = 0;
    // `stack`, `inserted`: with `-nonfatal`, `-nohandler` (stack only),
    // `-depth` and `-rtldmalloc`, in that order, for what
    // tools/stack_summary.py left out or assumed.
    std::string_view keyword = words[0];
    bool nonfatal = false, nohandler = false, depth = false, rtldMalloc = false, rtldMutex = false;
    if (keyword.starts_with("stack") || keyword.starts_with("inserted")) {
      std::string_view rest = keyword.substr(keyword.starts_with("stack") ? 5 : 8);
      keyword = keyword.substr(0, keyword.size() - rest.size());
      if (rest.starts_with("-nonfatal")) {
        nonfatal = true;
        rest.remove_prefix(9);
      }
      if (keyword == "stack" && rest.starts_with("-nohandler")) {
        nohandler = true;
        rest.remove_prefix(10);
      }
      if (rest.starts_with("-depth")) {
        depth = true;
        rest.remove_prefix(6);
      }
      if (rest.starts_with("-rtldmalloc")) {
        rtldMalloc = true;
        rest.remove_prefix(11);
      }
      if (rest.starts_with("-rtldmutex")) {
        rtldMutex = true;
        rest.remove_prefix(10);
      }
      if (!rest.empty()) keyword = words[0];
    }
    // The bytes are the last field; the name is every word between.
    std::string name;
    if (words.size() >= 3 && keyword == "stack")
      for (std::size_t w = 1; w + 1 < words.size(); ++w) name += (w == 1 ? "" : " ") + std::string(words[w]);
    auto conditions = [&] {
      if (nonfatal) summary.nonfatal.insert(name);
      else summary.nonfatal.erase(name);
      if (nohandler) summary.nohandler.insert(name);
      else summary.nohandler.erase(name);
      if (depth) summary.depthBound.insert(name);
      else summary.depthBound.erase(name);
      if (rtldMalloc) summary.rtldMalloc.insert(name);
      else summary.rtldMalloc.erase(name);
      if (rtldMutex) summary.rtldMutex.insert(name);
      else summary.rtldMutex.erase(name);
    };
    if (words.size() == 3 && keyword == "stack" && linkName(words[1]) && size(words[2], bytes)) {
      summary.sizes[name] = bytes;
      summary.origins[name] = file + ":" + std::to_string(number);
      conditions();
    } else if (words.size() >= 3 && keyword == "stack" && qualifiedName(name) && size(words.back(), bytes)) {
      summary.names[name] = bytes;
      summary.origins[name] = file + ":" + std::to_string(number);
      conditions();
    } else if (words.size() == 2 && keyword == "inserted" && size(words[1], bytes)) {
      summary.inserted = bytes;
      summary.insertedNonfatal = nonfatal;
      summary.insertedDepth = depth;
      summary.insertedRtldMalloc = rtldMalloc;
      summary.insertedRtldMutex = rtldMutex;
    } else if (words.size() >= 3 && words[0] == "depth" && size(words.back(), bytes) && bytes >= 1 &&
               ((words.size() == 3 && depthRoutine(words[1])) ||
                (qualifiedName(depthName(words)) && depthName(words).find("+0x") == std::string::npos))) {
      // The routine is every word between, as for a `stack` line.
      summary.depths[depthName(words)] = bytes;
    } else if (words.size() == 2 && words[0] == "thread" && size(words[1], bytes)) {
      summary.thread = bytes;
    } else if (words.size() == 2 && words[0] == "async" && size(words[1], bytes)) {
      summary.async = bytes;
    } else if (words.size() == 2 && words[0] == "async-caller" && size(words[1], bytes)) {
      summary.asyncCaller = bytes;
    } else if (words.size() == 2 && words[0] == "unwind" && size(words[1], bytes)) {
      summary.unwind = bytes;
    } else if (words.size() >= 2 && words[0] == "throws" &&
               (words.size() == 2 ? linkName(words[1]) || qualifiedName(words[1]) : qualifiedName(thrower(words)))) {
      summary.throws.insert(thrower(words));
      summary.origins.try_emplace(thrower(words), file + ":" + std::to_string(number));
    } else {
      return StackUsageError{file, number,
                             "not `stack <name> <bytes>`, `inserted <bytes>` (either with -nonfatal, -depth, -rtldmalloc, "
                             "-rtldmutex; stack "
                             "also with -nohandler), `depth <routine> <n>` (n >= 1), `thread <bytes>`, `async <bytes>`, "
                             "`async-caller <bytes>`, `unwind <bytes>` or `throws <name>`"};
    }
  }
  return std::nullopt;
}

std::string callCycleAssumption(std::string_view routine, std::uint64_t depth) {
  return "the call cycle through " + std::string(routine) + " is at most " + std::to_string(depth) + " deep";
}

std::vector<std::string> unusedStackSummaryLines(const StackGraph& graph, const StackSummary& summary,
                                                 std::string_view file) {
  std::set<std::string, std::less<>> known;
  for (const auto& [usr, node] : graph) {
    if (node.defined) continue;
    known.insert(node.name);
    known.insert(node.linkNames.begin(), node.linkNames.end());
  }
  std::vector<std::pair<std::string, std::string>> unused;  // origin, name
  for (const auto& [name, origin] : summary.origins)
    if (origin.starts_with(file) && origin.size() > file.size() && origin[file.size()] == ':' &&
        !known.contains(name))
      unused.emplace_back(origin, name);
  std::ranges::sort(unused, {}, [&](const auto& u) {
    return std::stoul(u.first.substr(file.size() + 1));
  });
  std::vector<std::string> out;
  for (const auto& [origin, name] : unused)
    out.push_back(origin + ": stack summary name '" + name +
                  "' matches no called function without a body; the line is unused");
  return out;
}

namespace {

// The value of a node or a component: bytes, or the first unknown.
struct Value {
  std::optional<std::uint64_t> bytes;
  std::string unknown;
  Assumptions assumptions;
};

class Bounds {
 public:
  Bounds(const StackGraph& g, const StackFrames& f, const std::map<std::string, unsigned>& r, const StackSummary& s,
         StackTarget t, const std::string& dir)
      : graph_(g), frames_(f), rounds_(r), summary_(s), target_(t), dir_(dir),
        handlerInstalled_(std::ranges::any_of(g, [](const auto& n) { return n.second.name == kSetNewHandler; })) {}

  // The bound of a root: its own frame must be there (SLV-251 (b)).
  StackBound root(const std::string& usr) {
    auto it = graph_.find(usr);
    if (it == graph_.end() || !it->second.defined) return StackBound{std::nullopt, "no body for the function", {}};
    if (frameOf(frames_, it->second.linkNames).state == FrameState::missing)
      return StackBound{std::nullopt, "no frame for " + it->second.name, {}};
    const Value& v = of(usr);
    if (!v.bytes) return StackBound{std::nullopt, v.unknown, {}};
    return StackBound{v.bytes, "", v.assumptions};
  }

  // SLV-256, SLV-257: the root's bound with the places in its own body that
  // start a thread: bound(G) + T each; their assumptions join the root's.
  StackBound withThreads(const std::string& usr) {
    StackBound out = root(usr);
    if (auto it = graph_.find(usr); it == graph_.end() || !it->second.defined) return out;
    // Every place that runs when the root runs: in the functions it calls,
    // and in the entries of the threads they start; each once.
    std::vector<std::pair<const StackThread*, const StackNode*>> places;
    std::set<std::string> seen;
    std::vector<std::string> work{usr};
    while (!work.empty()) {
      std::string u = std::move(work.back());
      work.pop_back();
      if (!seen.insert(u).second) continue;
      auto it = graph_.find(u);
      if (it == graph_.end() || !it->second.defined) continue;
      for (const StackCall& c : it->second.calls)
        if (!c.usr.empty()) work.push_back(c.usr);
      for (const StackThread& t : it->second.threads) {
        places.emplace_back(&t, &it->second);
        if (!t.entry.empty()) work.push_back(t.entry);
      }
    }
    // The root's own places first, then the others; each in source order.
    const StackNode* self = &graph_.at(usr);
    std::ranges::stable_sort(places, {}, [&](const auto& p) {
      return std::tuple(p.second != self, p.first->file, p.first->line, p.first->column);
    });
    for (const auto& [place, in] : places) {
      const StackThread& t = *place;
      ThreadStack ts{t.file + ":" + std::to_string(t.line), std::nullopt, ""};
      if (in != self) ts.function = in->name;
      StackBound g = t.entry.empty() ? StackBound{std::nullopt, "the thread's function is not known", {}} : root(t.entry);
      const std::optional<std::uint64_t>& start = t.async ? summary_.async : summary_.thread;
      const std::string routine = t.async ? "the async task start routine" : "the thread start routine";
      if (!g.bytes) {
        ts.unknown = g.unknown;
      } else if (!start) {
        ts.unknown = "no bound for " + routine;
      } else if (auto sum = add(g.bytes, *start); !sum) {
        ts.unknown = "bound too large";
      } else {
        ts.bytes = sum;
        out.assumptions.insert(g.assumptions.begin(), g.assumptions.end());
        out.assumptions.insert(routine + " uses <= " + std::to_string(*start));
      }
      out.threads.push_back(std::move(ts));
    }
    return out;
  }

 private:
  static std::optional<std::uint64_t> add(std::optional<std::uint64_t> a, std::uint64_t b) {
    std::uint64_t out = 0;
    if (!a || __builtin_add_overflow(*a, b, &out)) return std::nullopt;
    return out;
  }
  static std::optional<std::uint64_t> mul(std::uint64_t a, std::uint64_t b) {
    std::uint64_t out = 0;
    if (__builtin_mul_overflow(a, b, &out)) return std::nullopt;
    return out;
  }

  // Tarjan's components over the nodes reachable from usr; each finished
  // component is evaluated at once (its callees outside it are finished).
  void visit(const std::string& usr) {
    index_[usr] = low_[usr] = next_++;
    stack_.push_back(usr);
    onStack_.insert(usr);
    const StackNode& n = graph_.at(usr);
    if (n.defined)
      for (const StackCall& c : n.calls) {
        if (c.usr.empty() || !graph_.contains(c.usr)) continue;
        if (!index_.contains(c.usr)) {
          visit(c.usr);
          low_[usr] = std::min(low_[usr], low_[c.usr]);
        } else if (onStack_.contains(c.usr)) {
          low_[usr] = std::min(low_[usr], index_[c.usr]);
        }
      }
    if (low_[usr] != index_[usr]) return;
    std::vector<std::string> component;
    for (;;) {
      std::string w = stack_.back();
      stack_.pop_back();
      onStack_.erase(w);
      component.push_back(w);
      if (w == usr) break;
    }
    std::ranges::sort(component, {}, [&](const std::string& w) { return index_.at(w); });
    evaluate(component);
  }

  const Value& of(const std::string& usr) {
    if (!index_.contains(usr)) visit(usr);
    return values_.at(usr);
  }

  // A summary line used for a callee without a body: R + its bytes, with
  // the conditions the line was computed under.
  Value line(const std::string& name, std::uint64_t size, const StackNode& callee) {
    if (summary_.nohandler.contains(name) && handlerInstalled_)
      return Value{std::nullopt,
                   "the stack of " + name + " is known only without a new handler, and the program uses " +
                       std::string(kSetNewHandler),
                   {}};
    auto bytes = add(size, target_.returnAddress);
    if (!bytes) return Value{std::nullopt, "bound too large", {}};
    Value v{bytes, "", {"stack of " + name + " <= " + std::to_string(size)}};
    if (summary_.nonfatal.contains(name)) v.assumptions.insert(std::string(kFatalPathNotTaken));
    if (summary_.rtldMalloc.contains(name)) v.assumptions.insert(std::string(kRtldMalloc));
    if (summary_.rtldMutex.contains(name)) v.assumptions.insert(std::string(kRtldMutex));
    if (summary_.depthBound.contains(name)) {
      if (summary_.depths.empty())
        return Value{std::nullopt,
                     "the stack of " + name + " counts a call cycle a bounded number of times, and no depth line "
                     "gives the bound",
                     {}};
      for (const auto& [routine, n] : summary_.depths) v.assumptions.insert(callCycleAssumption(routine, n));
    }
    // A function that may throw: its line counts up to the unwinder,
    // which runs on top of it.
    if (throws(callee)) {
      if (!summary_.unwind) return Value{std::nullopt, "no bound for the unwinder (" + callee.name + " may throw)", {}};
      v.bytes = add(*v.bytes, *summary_.unwind);
      if (!v.bytes) return Value{std::nullopt, "bound too large", {}};
      v.assumptions.insert(unwinder());
    }
    return v;
  }

  bool throws(const StackNode& callee) const {
    return summary_.throws.contains(callee.name) ||
           std::ranges::any_of(callee.linkNames, [&](const std::string& n) { return summary_.throws.contains(n); });
  }
  std::string unwinder() const { return "the unwinder uses <= " + std::to_string(*summary_.unwind); }

  // A throw expression: R + I (the inserted runtime, __cxa_throw, up to
  // and with its call of the unwinder) + U (the unwinder).
  Value throwAt(const StackCall& c) {
    const std::string where = std::filesystem::path(c.file).filename().string() + ":" + std::to_string(c.line);
    if (!summary_.unwind) return Value{std::nullopt, "no bound for the unwinder (a throw at " + where + ")", {}};
    if (!summary_.inserted) return Value{std::nullopt, "no bound for compiler-inserted calls", {}};
    auto bytes = add(target_.returnAddress, *summary_.inserted);
    if (bytes) bytes = add(bytes, *summary_.unwind);
    if (!bytes) return Value{std::nullopt, "bound too large", {}};
    return Value{bytes, "", {unwinder()}};
  }

  // A call leaving a component: R + the callee's value.
  Value call(const StackCall& c) {
    if (!c.unknown.empty()) return Value{std::nullopt, c.unknown, {}};
    if (c.throwSite) return throwAt(c);
    if (c.asyncCaller) {
      if (!summary_.asyncCaller) return Value{std::nullopt, "no bound for the library's part of std::async", {}};
      auto bytes = add(*summary_.asyncCaller, target_.returnAddress);
      if (!bytes) return Value{std::nullopt, "bound too large", {}};
      return Value{bytes, "", {"the library's part of std::async uses <= " + std::to_string(*summary_.asyncCaller)}};
    }
    if (c.usr.empty()) return Value{std::nullopt, "indirect call at " + c.file + ":" + std::to_string(c.line), {}};
    const StackNode& callee = graph_.at(c.usr);
    if (!callee.defined) {
      for (const std::string& name : callee.linkNames)
        if (auto it = summary_.sizes.find(name); it != summary_.sizes.end()) return line(name, it->second, callee);
      // A mangled name is more specific and wins; then the qualified name,
      // for every overload (a one-word name may be in either map).
      for (const auto* map : {&summary_.names, &summary_.sizes})
        if (auto it = map->find(callee.name); it != map->end()) return line(callee.name, it->second, callee);
      return Value{std::nullopt, callee.name + " has no frame size", {}};
    }
    Value v = values_.at(c.usr);
    if (v.bytes) {
      v.bytes = add(v.bytes, target_.returnAddress);
      if (!v.bytes) v = Value{std::nullopt, "bound too large", {}};
    }
    return v;
  }

  // Why a member of the component has no value of its own making (its
  // frame, its proved depth), or "".
  std::string ownReason(const std::string& usr, bool recursive) const {
    const StackNode& n = graph_.at(usr);
    if (frameOf(frames_, n.linkNames).state == FrameState::unknown) return "frame of " + n.name + " is not static";
    if (recursive)
      if (auto r = rounds_.find(usr); r == rounds_.end() || r->second == 0)
        return "recursion in " + n.name + " has no proved depth";
    return {};
  }

  // SLV-251: the first unknown in a depth-first walk from start, the calls
  // in source order, the component's own calls walked into; then the
  // inserted calls; "" when every term is known.
  std::string firstUnknown(const std::string& start, const std::set<std::string>& inside, bool recursive) {
    std::set<std::string> seen;
    std::string found;
    auto walk = [&](auto&& self, const std::string& usr) -> void {
      if (!found.empty() || !seen.insert(usr).second) return;
      found = ownReason(usr, recursive);
      for (const StackCall& c : graph_.at(usr).calls) {
        if (!found.empty()) return;
        if (!c.usr.empty() && inside.contains(c.usr)) self(self, c.usr);
        else if (Value v = call(c); !v.bytes) found = v.unknown;
      }
    };
    walk(walk, start);
    if (found.empty() && !summary_.inserted) found = "no bound for compiler-inserted calls";
    if (found.empty() && summary_.insertedDepth && summary_.depths.empty())
      found = "the inserted line counts a call cycle a bounded number of times, and no depth line gives the bound";
    return found;
  }

  void evaluate(const std::vector<std::string>& component) {
    std::set<std::string> inside(component.begin(), component.end());
    bool recursive = component.size() > 1 || std::ranges::any_of(graph_.at(component.front()).calls, [&](const StackCall& c) {
                       return c.usr == component.front();
                     });
    // The sum over the component and the deepest path below it; known is
    // false when a term is unknown, total empty when the sum overflows.
    bool known = summary_.inserted.has_value();
    std::optional<std::uint64_t> total = std::uint64_t{0};
    Assumptions assumptions;
    std::uint64_t deepest = target_.redZone;  // max(Z, R + I, the calls leaving)
    for (const std::string& usr : component) {
      const StackNode& n = graph_.at(usr);
      FunctionFrame frame = frameOf(frames_, n.linkNames);
      if (frame.state == FrameState::unknown) known = false;
      if (frame.state == FrameState::missing) {
        const std::string prefix = dir_ + kEveryFrame;
        assumptions.emplace(prefix + " (no frame for " + n.name + ")", n.standardLibrary ? prefix : "");
      }
      if (recursive) {
        auto r = rounds_.find(usr);
        if (r == rounds_.end() || r->second == 0) {
          known = false;
        } else {
          auto times = add(std::optional<std::uint64_t>(frame.bytes), target_.returnAddress);
          auto part = times ? mul(r->second, *times) : std::nullopt;
          total = part ? add(total, *part) : std::nullopt;
        }
      } else {
        total = add(total, frame.bytes);
      }
      for (const StackCall& c : n.calls) {
        if (!c.usr.empty() && inside.contains(c.usr)) continue;
        Value v = call(c);
        assumptions.insert(v.assumptions.begin(), v.assumptions.end());
        if (!v.bytes) known = false;
        else deepest = std::max(deepest, *v.bytes);
      }
    }
    if (summary_.inserted) {
      assumptions.insert("compiler-inserted calls use <= " + std::to_string(*summary_.inserted));
      if (summary_.insertedNonfatal) assumptions.insert(std::string(kFatalPathNotTaken));
      if (summary_.insertedRtldMalloc) assumptions.insert(std::string(kRtldMalloc));
      if (summary_.insertedRtldMutex) assumptions.insert(std::string(kRtldMutex));
      if (summary_.insertedDepth && summary_.depths.empty()) known = false;
      if (summary_.insertedDepth)
        for (const auto& [routine, n] : summary_.depths) assumptions.insert(callCycleAssumption(routine, n));
      if (auto i = add(*summary_.inserted, target_.returnAddress)) deepest = std::max(deepest, *i);
      else total = std::nullopt;
    }
    if (known && total) {
      if (auto bytes = add(total, deepest)) {
        for (const std::string& usr : component) values_[usr] = Value{bytes, "", assumptions};
        return;
      }
    }
    // Each member's reason starts from itself, whatever root asked first.
    for (const std::string& usr : component) {
      std::string why = known ? "" : firstUnknown(usr, inside, recursive);
      values_[usr] = Value{std::nullopt, why.empty() ? "bound too large" : why, {}};
    }
  }

  const StackGraph& graph_;
  const StackFrames& frames_;
  const std::map<std::string, unsigned>& rounds_;
  const StackSummary& summary_;
  StackTarget target_;
  std::string dir_;
  // SLV-251: the program names std::set_new_handler (-nohandler lines are unusable).
  bool handlerInstalled_;
  std::map<std::string, unsigned> index_, low_;
  unsigned next_ = 0;
  std::vector<std::string> stack_;
  std::set<std::string> onStack_;
  std::map<std::string, Value> values_;
};

}  // namespace

std::map<std::string, StackBound> stackBounds(const StackGraph& graph, const StackFrames& frames,
                                              const std::map<std::string, unsigned>& rounds,
                                              const StackSummary& summary, StackTarget target,
                                              const std::vector<std::string>& roots, const std::string& dir) {
  Bounds bounds(graph, frames, rounds, summary, target, dir);
  std::map<std::string, StackBound> out;
  for (const std::string& r : roots) out[r] = bounds.withThreads(r);
  return out;
}

}  // namespace pork
