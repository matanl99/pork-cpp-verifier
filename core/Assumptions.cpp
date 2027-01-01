#include "Assumptions.hpp"

#include <algorithm>
#include <array>
#include <map>

namespace pork {

namespace {

// Klassmallarna med alias i standarden ([string.classes], [string.view.synop],
// [iosfwd.syn], [re.syn]) och teckentyperna som ger dem.
struct Family {
  std::string_view classTemplate;  // "std::basic_string"
  std::string_view alias;          // "string": std::<prefix>string
  bool unicode;                    // också u8/u16/u32 (bara strängar och vyer)
  bool charTraits;                 // har en std::char_traits-parameter
  bool allocator;                  // äger en allokator
};

constexpr std::array kFamilies{
    Family{"std::basic_string", "string", true, true, true},
    Family{"std::basic_string_view", "string_view", true, true, false},
    Family{"std::basic_ios", "ios", false, true, false},
    Family{"std::basic_streambuf", "streambuf", false, true, false},
    Family{"std::basic_istream", "istream", false, true, false},
    Family{"std::basic_ostream", "ostream", false, true, false},
    Family{"std::basic_iostream", "iostream", false, true, false},
    Family{"std::basic_stringbuf", "stringbuf", false, true, true},
    Family{"std::basic_istringstream", "istringstream", false, true, true},
    Family{"std::basic_ostringstream", "ostringstream", false, true, true},
    Family{"std::basic_stringstream", "stringstream", false, true, true},
    Family{"std::basic_filebuf", "filebuf", false, true, false},
    Family{"std::basic_ifstream", "ifstream", false, true, false},
    Family{"std::basic_ofstream", "ofstream", false, true, false},
    Family{"std::basic_fstream", "fstream", false, true, false},
    Family{"std::basic_regex", "regex", false, false, false},
};

struct CharPrefix {
  std::string_view charType;
  std::string_view prefix;
  bool unicode;
};

constexpr std::array kChars{
    CharPrefix{"char", "", false},      CharPrefix{"wchar_t", "w", false},     CharPrefix{"char8_t", "u8", true},
    CharPrefix{"char16_t", "u16", true}, CharPrefix{"char32_t", "u32", true},
};

// Andra klasser som äger en allokator (behållarna och adaptrarna, som äger en behållare).
constexpr std::array<std::string_view, 15> kAllocatorOwners{
    "std::vector",        "std::deque",          "std::list",          "std::forward_list",
    "std::map",           "std::multimap",       "std::set",           "std::multiset",
    "std::unordered_map", "std::unordered_multimap", "std::unordered_set", "std::unordered_multiset",
    "std::stack",         "std::queue",          "std::priority_queue",
};

// Familjen för ett namn i listan: mallen själv eller ett av dess alias.
const Family* familyOf(std::string_view name) {
  for (const Family& f : kFamilies) {
    if (name == f.classTemplate) return &f;
    if (!name.starts_with("std::")) continue;
    std::string_view rest = name.substr(5);
    for (const CharPrefix& c : kChars)
      if ((f.unicode || !c.unicode) && rest.starts_with(c.prefix) && rest.substr(c.prefix.size()) == f.alias)
        return &f;
  }
  return nullptr;
}

// Ett namn (klass, fri funktion) och inte en annan sorts antagande: inget
// mellanslag utanför <...>, utom efter `operator` (`operator new`).
// tests/check_corpus.py (is_name, in_text_order) copies this rule and the
// order shortAssumptions gives: change them together.
bool isName(std::string_view a) {
  int depth = 0;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (a[i] == '<') ++depth;
    else if (a[i] == '>') --depth;
    else if (a[i] == ' ' && depth == 0 && !a.substr(0, i).ends_with("operator")) return false;
  }
  return true;
}

}  // namespace

bool isFunctionName(std::string_view a) { return !a.empty() && isName(a); }

std::string standardAlias(std::string_view classTemplate, std::string_view charType) {
  for (const Family& f : kFamilies) {
    if (f.classTemplate != classTemplate) continue;
    for (const CharPrefix& c : kChars)
      if (c.charType == charType && (f.unicode || !c.unicode))
        return "std::" + std::string(c.prefix) + std::string(f.alias);
  }
  return "";
}

std::vector<std::string> fullAssumptions(const Assumptions& assumptions) {
  // The set is ordered by text first: equal texts (one per group) lie next
  // to each other, and the order is that of the texts.
  std::vector<std::string> out;
  for (const Assumption& a : assumptions)
    if (std::string t = a.shown(); out.empty() || out.back() != t) out.push_back(std::move(t));
  return out;
}

std::vector<std::string> shortAssumptions(const Assumptions& assumptions) {
  std::set<std::string> others, names;
  std::map<std::string, std::size_t> libraryFrames;
  for (const Assumption& a : assumptions) {
    // A declared claim stays with its own name, not under a class.
    if (!a.claim.empty()) names.insert(a.shown());
    // SLV-253: only definitions from the standard library carry this
    // group. A project's specialization in std keeps its own name.
    else if (a.group.ends_with(kEveryFrame)) ++libraryFrames[a.group];
    else if (!a.group.empty()) names.insert(a.group);
    else if (a.text.starts_with("type ")) names.emplace(a.text.substr(5));
    else if (isName(a.text)) names.emplace(a.text);
    else others.emplace(a.text);
  }
  for (const auto& [prefix, count] : libraryFrames)
    others.insert(prefix + " (" + std::to_string(count) +
                  (count == 1 ? " missing std frame counted as 0)" : " missing std frames counted as 0)"));
  bool allocatorOwner = false, traitsOwner = false;
  for (const std::string& n : names) {
    const Family* f = familyOf(n);
    allocatorOwner = allocatorOwner || (f != nullptr && f->allocator) ||
                     std::find(kAllocatorOwners.begin(), kAllocatorOwners.end(), n) != kAllocatorOwners.end();
    traitsOwner = traitsOwner || (f != nullptr && f->charTraits);
  }
  if (allocatorOwner) names.erase("std::allocator");
  if (traitsOwner) names.erase("std::char_traits");
  std::vector<std::string> out(others.begin(), others.end());
  out.insert(out.end(), names.begin(), names.end());
  return out;
}

AssumptionKind assumptionKind(std::string_view a) {
  if (a.starts_with(kContractOf) && isName(a.substr(kContractOf.size()))) return AssumptionKind::contract;
  if (a.starts_with("input ") || a.starts_with("output ") || a.starts_with("filesystem: ")) return AssumptionKind::io;
  if (a.starts_with("loop at line ") && a.ends_with(" iterations")) return AssumptionKind::derived;
  // SLV-251: what the stack summary data and the frames of a build give.
  if (a.starts_with("stack of ") || a.starts_with("compiler-inserted calls use <= ") ||
      a == "the fatal-error path is not taken" ||
      a == "rtld's allocator hooks hold only what rtld stores into them by name: its minimal allocator or libc's malloc, calloc, realloc and free" ||
      a == "rtld's mutex hooks hold only what rtld stores into them by name: its no-op stub or libc's "
           "pthread_mutex_lock and pthread_mutex_unlock" ||
      a.starts_with("the unwinder uses <= ") ||
      (a.starts_with("the call cycle through ") && a.ends_with(" deep")) ||
      a.starts_with("the thread start routine uses <= ") ||
      (a.starts_with("thread stacks of ") && a.ends_with(" bytes")) ||
      (a.find(" has every frame (no frame for ") != std::string_view::npos && a.ends_with(")")))
    return AssumptionKind::trusted;
  if (std::size_t p = a.find(" size <= "); p != std::string_view::npos) {
    std::string_view limit = a.substr(p + 9);
    return limit.starts_with("PTRDIFF_MAX / element size") ? AssumptionKind::derived : AssumptionKind::bound;
  }
  // What a trust line, a std contract or the platform gives, or a callee's
  // requirement that the caller keeps.
  constexpr std::array<std::string_view, 18> kTrusted{
      "type ",           "throws ",      "dispatch ",          "queue ",    "view ",     "arguments ",
      "every ",          "precondition ", "postcondition ",    "fields ",   "strict weak order ",
      "initialized global ", "iec559 ",  "C string ",          "receipt ", "shared state ",
      "trusted field ",  "equivalence relation "};
  if (std::ranges::any_of(kTrusted, [&](std::string_view p) { return a.starts_with(p); }) ||
      a.ends_with(" unknown") || a.find("; requires ") != std::string_view::npos ||
      a.find("::operator ") != std::string_view::npos || isName(a))
    return AssumptionKind::trusted;
  return AssumptionKind::unknown;
}

std::string_view sourceName(AssumptionSource source) {
  switch (source) {
    case AssumptionSource::analysis: return "analysis";
    case AssumptionSource::attribute: return "attribute";
    case AssumptionSource::trustList: return "trust list";
    case AssumptionSource::contract: return "contract";
    case AssumptionSource::receipt: return "receipt";
  }
  return "analysis";
}

std::string_view kindName(AssumptionKind kind) {
  switch (kind) {
    case AssumptionKind::trusted: return "trusted";
    case AssumptionKind::io: return "io";
    case AssumptionKind::bound: return "bound";
    case AssumptionKind::derived: return "derived";
    case AssumptionKind::contract: return "contract";
    case AssumptionKind::unknown: break;
  }
  return "unknown";
}

}  // namespace pork
