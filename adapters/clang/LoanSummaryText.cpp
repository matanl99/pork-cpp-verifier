// STN-62, over units: a function's loan summary as text, so that a unit
// that calls the function without its definition can use the summary its
// own unit derived from the body, instead of the default for a call without
// a summary. Fields are named by their USR; a summary that holds anything
// else (an absolute place, a field without a USR) is not exported, and a
// text that names a field the unit does not have is not imported: the call
// then gets the default, as before.

#include "DeclaredEffect.hpp"
#include "LoanCheck.hpp"
#include "LoanChecker.hpp"
#include "LoanModel.hpp"
#include "LocalCheck.hpp"

#include <clang/AST/DynamicRecursiveASTVisitor.h>

#include <charconv>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

using namespace clang;

namespace pork {

using namespace loancheck;

namespace {

constexpr std::string_view kVersion = "loans-3";
constexpr std::string_view kOwned = "*";  // a [*] step: owned storage, or what a slot holds

// Tokens as <length>:<bytes>, so that a USR may hold any character.
struct Writer {
  std::string out;
  bool ok = true;
  void token(std::string_view t) {
    out += std::to_string(t.size());
    out += ':';
    out += t;
  }
  void number(unsigned long v) { token(std::to_string(v)); }
  void path(const loancheck::Path& p) {
    number(p.size());
    for (const FieldDecl* f : p) {
      if (f == nullptr) {
        token(kOwned);
        continue;
      }
      std::string usr = usrOf(*f);
      if (usr.empty() || usr == kOwned) ok = false;
      token(usr);
    }
  }
  void slotPaths(const std::set<std::pair<unsigned, loancheck::Path>, SrcLess>& s) {
    number(s.size());
    for (const auto& [slot, p] : s) {
      number(slot);
      path(p);
    }
  }
  void ret(const Summary::Ret& r) {
    if (r.slot < 0) ok = false;  // an absolute place
    number(r.slot < 0 ? 0 : static_cast<unsigned>(r.slot));
    path(r.place.path);
    number(r.exclusive ? 1 : 0);
    number(r.held ? 1 : 0);
  }
};

struct Reader {
  std::string_view in;
  const std::map<std::string, const FieldDecl*>& fields;
  bool ok = true;
  std::string_view token() {
    std::size_t colon = in.find(':');
    std::size_t n = 0;
    if (colon == std::string_view::npos ||
        std::from_chars(in.data(), in.data() + colon, n).ec != std::errc{} || in.size() - colon - 1 < n) {
      ok = false;
      in = {};
      return {};
    }
    std::string_view t = in.substr(colon + 1, n);
    in.remove_prefix(colon + 1 + n);
    return t;
  }
  unsigned long number() {
    std::string_view t = token();
    unsigned long v = 0;
    if (!ok || std::from_chars(t.data(), t.data() + t.size(), v).ec != std::errc{}) ok = false;
    return v;
  }
  // A count of entries: no more than the text could hold.
  unsigned long count() {
    unsigned long n = number();
    if (n > in.size()) ok = false;
    return ok ? n : 0;
  }
  loancheck::Path path() {
    loancheck::Path p;
    for (unsigned long i = 0, n = count(); i < n && ok; ++i) {
      std::string_view t = token();
      if (t == kOwned) {
        p.push_back(nullptr);
        continue;
      }
      auto it = fields.find(std::string(t));
      if (it == fields.end() || it->second == nullptr) ok = false;  // a field this unit does not have
      else p.push_back(it->second);
    }
    return p;
  }
  std::set<std::pair<unsigned, loancheck::Path>, SrcLess> slotPaths() {
    std::set<std::pair<unsigned, loancheck::Path>, SrcLess> s;
    for (unsigned long i = 0, n = count(); i < n && ok; ++i) {
      unsigned slot = static_cast<unsigned>(number());
      s.insert({slot, path()});
    }
    return s;
  }
  Summary::Ret ret() {
    Summary::Ret r{};
    r.slot = static_cast<int>(number());
    r.place = Place{{}, path()};
    r.exclusive = number() != 0;
    r.held = number() != 0;
    return r;
  }
};

std::optional<std::string> encode(const Summary& s) {
  if (!s.known || !s.absoluteWrites.empty() || !s.requiresFullAbs.empty() || !s.requiresAllAbs.empty() ||
      !s.exitEmptyAbs.empty() || !s.throwEmptyAbs.empty())
    return std::nullopt;
  Writer w;
  w.token(kVersion);
  w.slotPaths(s.writes);
  w.number(s.keeps.size());
  for (const auto& [key, bits] : s.keeps) {
    w.number(key.first);
    w.path(key.second);
    w.number(bits);
  }
  w.slotPaths(s.heldWrites);
  w.number(s.returns.size());
  for (const Summary::Ret& r : s.returns) w.ret(r);
  w.number(s.stores.size());
  for (const Summary::Store& st : s.stores) {
    w.number(st.slot);
    w.path(st.path);
    w.ret(st.src);
  }
  w.slotPaths(s.requiresFull);
  w.slotPaths(s.requiresAll);
  w.slotPaths(s.exitEmpty);
  w.slotPaths(s.exitFull);
  w.slotPaths(s.throwEmpty);
  w.number(s.throwOutsideEmpty ? 1 : 0);
  w.number(s.exitOutsideEmpty ? 1 : 0);
  w.number(s.returnsMaybeEmpty ? 1 : 0);
  w.number(s.returnsNonNull ? 1 : 0);
  // STN-236: a write in the object behind a std::shared_ptr<T>, named by its
  // path; T is the class of the first field, so the path must start with a
  // field of T itself (not of a base, not owned storage).
  w.number(s.sharedWrites.size());
  for (const Place& sw : s.sharedWrites) {
    const FieldDecl* first = sw.path.empty() ? nullptr : sw.path.front();
    if (first == nullptr || sw.extra != 0 || sw.root.type == nullptr ||
        first->getASTContext().getCanonicalTagType(first->getParent()).getTypePtr() != sw.root.type)
      w.ok = false;
    w.path(sw.path);
  }
  if (!w.ok) return std::nullopt;
  return std::move(w.out);
}

std::optional<Summary> decode(std::string_view text, const std::map<std::string, const FieldDecl*>& fields) {
  Reader r{text, fields};
  if (r.token() != kVersion) return std::nullopt;
  Summary s;
  s.known = true;
  s.writes = r.slotPaths();
  for (unsigned long i = 0, n = r.count(); i < n && r.ok; ++i) {
    unsigned slot = static_cast<unsigned>(r.number());
    loancheck::Path p = r.path();
    s.keeps[{slot, p}] = static_cast<unsigned char>(r.number());
  }
  s.heldWrites = r.slotPaths();
  for (unsigned long i = 0, n = r.count(); i < n && r.ok; ++i) s.returns.insert(r.ret());
  for (unsigned long i = 0, n = r.count(); i < n && r.ok; ++i) {
    unsigned slot = static_cast<unsigned>(r.number());
    loancheck::Path p = r.path();
    s.stores.insert({slot, p, r.ret()});
  }
  s.requiresFull = r.slotPaths();
  s.requiresAll = r.slotPaths();
  s.exitEmpty = r.slotPaths();
  s.exitFull = r.slotPaths();
  s.throwEmpty = r.slotPaths();
  s.throwOutsideEmpty = r.number() != 0;
  s.exitOutsideEmpty = r.number() != 0;
  s.returnsMaybeEmpty = r.number() != 0;
  s.returnsNonNull = r.number() != 0;
  for (unsigned long i = 0, n = r.count(); i < n && r.ok; ++i) {
    loancheck::Path p = r.path();
    if (p.empty() || p.front() == nullptr) {
      r.ok = false;
      break;
    }
    Place sw;
    sw.root.kind = Root::shared;
    sw.root.type = p.front()->getASTContext().getCanonicalTagType(p.front()->getParent()).getTypePtr();
    sw.path = std::move(p);
    s.sharedWrites.insert(sw);
  }
  if (!r.ok || !r.in.empty()) return std::nullopt;
  return s;
}

// Every field of Summary is written and read above: a summary that lost one
// in another unit would say less than the body does. A new field changes the
// size; add it to encode and decode, then the size here.
// absoluteKeeps is not exported: it is empty without absoluteWrites, and a
// summary with those is not encoded.
static_assert(sizeof(Summary) == 840, "a new field of Summary must be exported and imported here");

}  // namespace

const Summary* LoanContext::Impl::imported(const FunctionDecl& fd) {
  const FunctionDecl* key = fd.getCanonicalDecl();
  std::string usr = usrOf(*key);
  if (usr.empty()) return nullptr;
  // The body being checked asks; a lambda's call operator for the function
  // it is written in. Every time: each asking function is noted.
  const FunctionDecl* asking = running.empty() ? nullptr : running.back();
  for (int depth = 0; asking != nullptr && depth < 64; ++depth) {
    const auto* md = dyn_cast<CXXMethodDecl>(asking);
    if (md == nullptr || !md->getParent()->isLambda()) break;
    const DeclContext* dc = md->getParent()->getDeclContext();
    while (dc != nullptr && !isa<FunctionDecl>(dc)) dc = dc->getParent();
    asking = dyn_cast_or_null<FunctionDecl>(dc);
  }
  if (asking != nullptr) wanted[asking].insert(usr);
  if (auto it = importedSummaries.find(key); it != importedSummaries.end()) return it->second ? &*it->second : nullptr;
  std::optional<Summary>& out = importedSummaries[key];
  if (imports == nullptr) return nullptr;
  auto text = imports->find(usr);
  if (text == imports->end()) return nullptr;
  if (!fieldsByUsr) {
    struct Fields : DynamicRecursiveASTVisitor {
      Fields() { ShouldVisitTemplateInstantiations = true; }
      std::map<std::string, const FieldDecl*> out;
      bool VisitFieldDecl(FieldDecl* f) override {
        // Two fields with one USR: neither is named (nullptr).
        if (std::string u = usrOf(*f); !u.empty())
          if (auto [it, fresh] = out.try_emplace(u, f); !fresh && it->second != f) it->second = nullptr;
        return true;
      }
    } fields;
    fields.TraverseDecl(fd.getASTContext().getTranslationUnitDecl());
    fieldsByUsr = std::move(fields.out);
  }
  out = decode(text->second, *fieldsByUsr);
  return out ? &*out : nullptr;
}

const Summary* LoanContext::Impl::declared(const FunctionDecl& fd) {
  const FunctionDecl* key = fd.getCanonicalDecl();
  if (auto it = declaredSummaries.find(key); it != declaredSummaries.end()) return it->second ? &*it->second : nullptr;
  std::optional<Summary>& out = declaredSummaries[key];
  auto effect = declaredEffect(fd);
  if (!effect || !*effect) return nullptr;
  // What the default for a call without a summary keeps: everything the
  // call is given may be required non-empty. What it drops: writes through
  // the arguments and what they hold, and loans kept. Places: 0 is the
  // object, i + 1 argument i (LoanChecker::operandFor).
  Summary s;
  s.known = true;
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  bool object = md != nullptr && !md->isStatic();
  if (object) s.requiresAll.insert(std::pair<unsigned, Path>{0, Path{}});
  for (unsigned i = 0; i < fd.getNumParams(); ++i) s.requiresAll.insert(std::pair<unsigned, Path>{i + 1, Path{}});
  if (**effect == DeclaredEffect::self) {
    // The object's own storage, not what it holds: the whole of it may
    // change, owners in it may be left empty.
    s.addWrite(0, Path{}, 0);
    s.exitEmpty.insert(std::pair<unsigned, Path>{0, Path{}});
  }
  out = std::move(s);
  return &*out;
}

void LoanContext::setImports(const std::map<std::string, std::string>* imports) { impl_->imports = imports; }

std::optional<std::string> LoanContext::exportSummary(const FunctionDecl& fd) const {
  auto v = impl_->verdicts.find(&fd);
  auto it = impl_->summaries.find(&fd);
  if (v == impl_->verdicts.end() || v->second || it == impl_->summaries.end() || !it->second) return std::nullopt;
  return encode(*it->second);
}

std::set<std::string> LoanContext::wanted(const FunctionDecl& fd) const {
  auto it = impl_->wanted.find(&fd);
  return it == impl_->wanted.end() ? std::set<std::string>{} : it->second;
}

}  // namespace pork
