// The loan model for Stone (docs/stone_model.md), step 1: one function at a time.
//
// Places: a root (local variable, what a parameter refers to, *this,
// a temporary) and a path of fields. A step of nullptr is owned storage (an element in
// a container, the alternative in a variant, what a reference member points to):
// it can disappear when the owner changes. Fields are inline and survive.
//
// A loan is a place. Loan-carrying values (references, pointers, iterators,
// spans, lambdas with reference capture, structs containing such) hold
// loans; for local variables, which loans they hold is followed through the CFG.
//
// The checks:
//  G2  a change to place P invalidates loans that lie in owned storage
//      under P. If a variable that holds such a loan is live (clang's
//      LiveVariables) it is an error. Same when P dies (scope, temporary).
//  G3  two reference operands of the same call do not overlap if one of them
//      is written.
//  A function never returns or stores a loan of anything local.
//
// Effects of calls come from summaries (summaryOf). Without a
// summary: a non-const method writes the object, T& arguments are written,
// loan-carrying arguments may write through their loans, the result borrows owned
// storage in all reference operands. That is sound but imprecise; precision
// comes from summaries, not from more rules here.

#include "LibraryOrigin.hpp"
#include "LoanCheck.hpp"
#include "LoanLiveness.hpp"
#include "LoanModel.hpp"
#include "LoanSummaryDump.hpp"
#include "LoanChecker.hpp"
#include "CompositionRoot.hpp"
#include "MainArgs.hpp"
#include "OwnException.hpp"
#include "StdOutput.hpp"
#include "PortArray.hpp"
#include "StringLiteralArg.hpp"
#include "TemplateArgs.hpp"
#include "Assert.hpp"
#include "StdIterator.hpp"
#include "ArrayPositions.hpp"

#include "EnumSwitch.hpp"
#include "TryPaths.hpp"
#include "Memset.hpp"
#include "HintAttributes.hpp"
#include "LocalCheck.hpp"
#include "Lookup.hpp"
#include "OwningField.hpp"
#include "PlainAggregate.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/StmtCXX.h>
#include <clang/Analysis/Analyses/LiveVariables.h>
#include <clang/Lex/Lexer.h>
#include <clang/Analysis/Analyses/PostOrderCFGView.h>
#include <clang/Analysis/AnalysisDeclContext.h>
#include <clang/Analysis/CFG.h>
#include <clang/Basic/SourceManager.h>

#include <map>
#include <set>
#include <tuple>
#include <string>
#include <vector>

using namespace clang;

namespace pork {

using namespace loancheck;

bool carriesLoans(clang::QualType type) { return loancheck::Types{}.loanBearing(type); }

LoanRule libraryRule(const LoanSummaries& lib, const FunctionDecl* fd) { return libraryRuleImpl(lib, fd); }

// libstdc++'s iterator wrappers (vector, string, span) only get gsl::Pointer from
// clang once a container header is included; the same type should not depend on
// which headers are present.
// the iterators and sentinels of the views in std::ranges
// (`filter_view<V, P>::_Iterator`), classes nested in the view, which point
// into the range the view goes over.
bool isStdIteratorWrapper(const CXXRecordDecl& rd) {
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd);
  if (spec != nullptr && spec->getSpecializedTemplate()->getQualifiedNameAsString() == "__gnu_cxx::__normal_iterator")
    return true;
  // STN-243, [mdspan.mdspan]: a std::mdspan with the default accessor is a
  // view of the elements its data handle (a pointer) points to, as
  // std::span is ([[gsl::Pointer]] there, not here).
  if (spec != nullptr && spec->getSpecializedTemplate()->getQualifiedNameAsString() == "std::mdspan" &&
      pork::library::systemDeclaration(rd) && spec->getTemplateArgs().size() == 4 &&
      spec->getTemplateArgs()[3].getKind() == TemplateArgument::Type)
    if (const CXXRecordDecl* acc = spec->getTemplateArgs()[3].getAsType()->getAsCXXRecordDecl();
        acc != nullptr && acc->getQualifiedNameAsString() == "std::default_accessor")
      return true;
  llvm::StringRef n = rd.getName();
  // STN-242, [vector.bool]: the iterators of std::vector<bool> (libstdc++:
  // _Bit_iterator, _Bit_const_iterator and their base _Bit_iterator_base)
  // point to a bit in the vector's storage.
  if ((n == "_Bit_iterator" || n == "_Bit_const_iterator" || n == "_Bit_iterator_base") && library::inStdNamespace(rd) &&
      pork::library::systemDeclaration(rd))
    return true;
  const auto* outer = dyn_cast<CXXRecordDecl>(rd.getDeclContext());
  if ((n != "_Iterator" && n != "_Sentinel") || outer == nullptr) return false;
  const auto* ns = dyn_cast<NamespaceDecl>(outer->getDeclContext()->getRedeclContext());
  return ns != nullptr && ns->getQualifiedNameAsString() == "std::ranges" && outer->getName().ends_with("_view") &&
         pork::library::systemDeclaration(rd);
}

std::string niebloid(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr || md->getOverloadedOperator() != OO_Call || !inStd(*md)) return {};
  llvm::StringRef name = md->getParent()->getName();
  // libstdc++'s customization point objects (CPO) in std::ranges, such as
  // `std::ranges::__access::_Size` for std::ranges::size.
  if (const auto* ns = dyn_cast<NamespaceDecl>(md->getParent()->getDeclContext()->getRedeclContext());
      ns != nullptr && (ns->getName() == "__access" || ns->getName() == "__cust_access") && name.consume_front("_") &&
      !name.empty() && !name.starts_with("_"))
    return name.lower();
  // std::ranges::iter_swap, `std::ranges::__iswap::_IterSwap`
  // ([iterator.cust.swap]).
  if (const auto* ns = dyn_cast<NamespaceDecl>(md->getParent()->getDeclContext()->getRedeclContext());
      ns != nullptr && ns->getName() == "__iswap" && name == "_IterSwap")
    return "iter_swap";
  if (!name.consume_front("__") || !name.consume_back("_fn")) return {};
  return name.str();
}

namespace {

// STN-125: the lambdas written in a function body (not in nested lambdas,
// those are checked with their own enclosing lambda). Each instance of a generic
// lambda's call operator.
struct LambdaOperators : DynamicRecursiveASTVisitor {
  LambdaOperators() { ShouldVisitTemplateInstantiations = true; ShouldVisitImplicitCode = true; }
  std::vector<std::pair<const LambdaExpr*, const CXXMethodDecl*>> found;
  // The semantic form of an initializer list (where CXXDefaultInitExpr appears).
  bool TraverseLambdaExpr(LambdaExpr* le) override {
    const CXXMethodDecl* op = le->getCallOperator();
    if (const FunctionTemplateDecl* t = op->getDescribedFunctionTemplate()) {
      for (const FunctionDecl* spec : t->specializations())
        if (const auto* m = dyn_cast<CXXMethodDecl>(spec)) found.emplace_back(le, m);
    } else {
      found.emplace_back(le, op);
    }
    // The initializers of the captures belong to the enclosing function.
    for (Expr* init : le->capture_inits())
      if (init != nullptr && !TraverseStmt(init)) return false;
    return true;
  }
  // A default member initializer or a default argument runs where
  // it is used; the expression is not a child in the AST. Once per declaration
  // (a default argument may call its own function).
  std::set<const Decl*, SrcLess> defaults;
  bool TraverseCXXDefaultInitExpr(CXXDefaultInitExpr* e) override {
    if (defaults.insert(e->getField()).second && e->getExpr() != nullptr) return TraverseStmt(e->getExpr());
    return true;
  }
  bool TraverseCXXDefaultArgExpr(CXXDefaultArgExpr* e) override {
    if (defaults.insert(e->getParam()).second && e->getExpr() != nullptr) return TraverseStmt(e->getExpr());
    return true;
  }
  // A default constructor not written by the user, in our own
  // code, is checked in the caller (LocalCheck defaultInit): its initializers
  // (the fields' default initializers) run where the object is built.
  bool VisitCXXConstructExpr(CXXConstructExpr* ce) override {
    const CXXConstructorDecl* ctor = ce->getConstructor();
    if (ctor == nullptr || !ctor->isDefaultConstructor() || ctor->isUserProvided() ||
        pork::library::systemDeclaration(*ctor))
      return true;
    if (const FunctionDecl* def = nullptr; ctor->isDefined(def)) ctor = cast<CXXConstructorDecl>(def);
    if (!defaults.insert(ctor).second) return true;
    for (const CXXCtorInitializer* init : ctor->inits())
      if (init->getInit() != nullptr && !TraverseStmt(init->getInit())) return false;
    return true;
  }
  // Local classes are functions of their own (VisitFunctionDecl).
  bool TraverseCXXRecordDecl(CXXRecordDecl*) override { return true; }
};

}  // namespace

Reason LoanContext::Impl::runBody(const FunctionDecl& fd, Summary& summary, KeptMode* kept, int* lenient) {
  if (fd.isTemplated() || !fd.hasBody()) return std::nullopt;
  AnalysisDeclContextManager mgr(fd.getASTContext());
  CFG::BuildOptions& opts = mgr.getCFGBuildOptions();
  opts.setAllAlwaysAdd();
  // Check both arms even for a constant condition, as required by STN-244.
  if (ownership(fd).owner()) opts.PruneTriviallyFalseEdges = false;
  opts.AddLifetime = true;
  opts.AddInitializers = true;
  AnalysisDeclContext* ac = mgr.getContext(&fd);
  CFG* cfg = ac != nullptr ? ac->getCFG() : nullptr;
  if (cfg == nullptr) return std::string("cannot build the control-flow graph");
  prepareCfg(*cfg);
  LoanChecker checker(fd, liveAfter(*ac), *this, summary, kept, lenient);
  running.push_back(&fd);
  Reason r = checker.run(*cfg, *ac);
  running.pop_back();
  return r;
}

// STN-125: the function's code includes the bodies of the lambdas it writes.
Reason LoanContext::Impl::lambdasOf(const FunctionDecl& fd) {
  if (!fd.hasBody() || fd.isTemplated()) return std::nullopt;
  LambdaOperators lambdas;
  // The constructor's initializer list belongs to its code.
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd))
    for (const CXXCtorInitializer* init : ctor->inits())
      if (init->getInit() != nullptr) lambdas.TraverseStmt(init->getInit());
  lambdas.TraverseStmt(fd.getBody());
  const SourceManager& sm = fd.getASTContext().getSourceManager();
  for (const auto& [le, op] : lambdas.found) {
    Reason r;
    if (auto it = verdicts.find(op); it != verdicts.end()) r = it->second;
    else r = run(*op);
    if (r) return "lambda at line " + std::to_string(sm.getExpansionLineNumber(le->getBeginLoc())) + ": " + *r;
  }
  return std::nullopt;
}

namespace {

// A direct call of fd in its own body.
bool callsItself(const FunctionDecl& fd) {
  struct Calls : DynamicRecursiveASTVisitor {
    const FunctionDecl* self;
    bool found = false;
    explicit Calls(const FunctionDecl* f) : self(f) {}
    bool VisitCallExpr(CallExpr* c) override {
      if (const FunctionDecl* callee = c->getDirectCallee();
          callee != nullptr && callee->getCanonicalDecl() == self->getCanonicalDecl())
        found = true;
      return !found;
    }
    // A lambda is a function of its own (lambdasOf).
    bool TraverseLambdaExpr(LambdaExpr*) override { return true; }
  } calls(&fd);
  if (fd.hasBody()) calls.TraverseStmt(const_cast<Stmt*>(fd.getBody()));
  return calls.found;
}

}  // namespace

// first without requirements for moves out of places of unknown
// state; only if that rejects the function is it run again with them.
Reason LoanContext::Impl::runOnce(const FunctionDecl& fd, Summary& summary) {
  summary = Summary();
  int lenient = 0;
  Reason verdict = runBody(fd, summary, nullptr, &lenient);
  if (verdict && lenient > 0) {
    summary = Summary();
    verdict = runBody(fd, summary, nullptr);
  }
  return verdict;
}

Reason LoanContext::Impl::run(const FunctionDecl& fd) {
  Summary summary;
  Reason verdict;
  bool fixed = false;
  // STN-62: a function that calls itself. Its own calls first assume a
  // summary with no effects, then the summary the body gave, until the two
  // are the same: then the summary holds for every depth of recursion (the
  // deepest call makes no recursive call). No fixpoint within a few rounds:
  // recursion gets the default, as a call without a summary.
  if (fd.hasBody() && !fd.isTemplated() && callsItself(fd)) {
    Summary candidate;
    candidate.known = true;
    for (int round = 0; round < 6 && !fixed; ++round) {
      summaries[&fd] = candidate;
      iterating.insert(&fd);
      verdict = runOnce(fd, summary);
      iterating.erase(&fd);
      if (!summary.known) break;
      fixed = summary == candidate;
      candidate = summary;
    }
  }
  if (!fixed) {
    summaries[&fd] = std::nullopt;  // recursion gets the default
    verdict = runOnce(fd, summary);
  }
  summaries[&fd] = summary;
  verdicts[&fd] = verdict;
  // The final summary, after any fixpoint: what callers use.
  if (dumpWanted(fd, dump)) llvm::errs() << dumpSummary(fd, summaries[&fd], verdict);
  if (!verdict) {
    verdict = lambdasOf(fd);
    verdicts[&fd] = verdict;
  }
  return verdict;
}

const Summary* LoanContext::Impl::summary(const FunctionDecl& fd) {
  if (auto it = summaries.find(&fd); it != summaries.end()) {
    // a candidate of the fixpoint is for fd's own calls only
    if (iterating.contains(&fd) && (running.empty() || running.back() != &fd)) return nullptr;
    return it->second && it->second->known ? &*it->second : nullptr;
  }
  summaries[&fd] = std::nullopt;  // in progress: recursion gets the default
  run(fd);
  const std::optional<Summary>& s = summaries.at(&fd);
  return s && s->known ? &*s : nullptr;
}

LoanContext::LoanContext(const LoanSummaries& lib, bool localOwners, std::string dump)
    : impl_(std::make_unique<Impl>(Impl{lib, {}, {}})) {
  impl_->localOwners = localOwners;
  impl_->dump = std::move(dump);
}

const OwnershipFacts& LoanContext::ownership(const FunctionDecl& fd) {
  return impl_->ownership(fd);
}
LoanContext::~LoanContext() = default;

Reason LoanContext::check(const FunctionDecl& fd) {
  if (auto it = impl_->verdicts.find(&fd); it != impl_->verdicts.end()) return it->second;
  return impl_->run(fd);
}

bool LoanContext::lendsSelf(const FunctionDecl& fd) {
  if (check(fd)) return true;
  auto it = impl_->summaries.find(&fd);
  if (it == impl_->summaries.end() || !it->second || !it->second->known) return true;
  const Summary& s = *it->second;
  // Slot 0 is *this (as `selfWritten` for lambdas above).
  for (const Summary::Store& st : s.stores)
    if (st.src.slot == 0 && st.src.exclusive) return true;
  for (const Summary::Ret& r : s.returns)
    if (r.slot == 0 && r.exclusive) return true;
  return false;
}

std::optional<int> LoanContext::keptParameter(const FunctionDecl& fd) {
  if (check(fd)) return std::nullopt;  // rejected anyway
  auto it = impl_->summaries.find(&fd);
  if (it == impl_->summaries.end() || !it->second || !it->second->known) return -1;
  for (const Summary::Store& st : it->second->stores)
    if (st.src.slot >= 1) return st.src.slot - 1;
  return std::nullopt;
}

bool LoanContext::writesSelf(const FunctionDecl& fd) {
  if (lendsSelf(fd)) return true;
  const Summary& s = *impl_->summaries.at(&fd);
  for (const auto& [slot, path] : s.writes)
    if (slot == 0) return true;
  for (const auto& [slot, path] : s.heldWrites)
    if (slot == 0) return true;
  for (const Summary::Store& st : s.stores)
    if (st.slot == 0) return true;
  return false;
}

std::set<unsigned> LoanContext::nonNullParams(const FunctionDecl& fd) const {
  std::set<unsigned> out;
  auto it = impl_->summaries.find(&fd);
  if (it == impl_->summaries.end() || !it->second) return out;
  for (const auto& [slot, path] : it->second->requiresFull)
    if (slot >= 1 && slot <= fd.getNumParams() && path.empty() && fd.getParamDecl(slot - 1)->getType()->isPointerType())
      out.insert(slot - 1);
  return out;
}

std::optional<std::vector<KeptOwnerCall>> LoanContext::checkAssumingKept(const FunctionDecl& fd) {
  Impl& im = *impl_;
  auto v = im.verdicts.find(&fd);
  if (v == im.verdicts.end() || !v->second || fd.isTemplated() || !fd.hasBody()) return std::nullopt;
  if (llvm::StringRef(*v->second).starts_with("lambda at line")) return std::nullopt;  // the body was approved
  KeptMode mode;
  mode.all = true;
  Summary summary;
  if (im.runBody(fd, summary, &mode) || mode.used.empty()) return std::nullopt;
  // Only the assumptions that are needed: one at a time is tried away (a function that
  // manages without an assumption gets no condition for it).
  std::set<std::pair<const Expr*, unsigned>, SrcLess> allowed;
  for (const auto& [key, call] : mode.used) allowed.insert(key);
  for (const auto& key : std::set(allowed)) {
    KeptMode fewer;
    fewer.allowed = allowed;
    fewer.allowed.erase(key);
    Summary s2;
    if (!im.runBody(fd, s2, &fewer)) {
      allowed = std::move(fewer.allowed);
      mode = std::move(fewer);
      summary = std::move(s2);
    }
  }
  if (im.lambdasOf(fd)) return std::nullopt;
  im.summaries[&fd] = summary;
  im.verdicts[&fd] = std::nullopt;
  std::vector<KeptOwnerCall> out;
  for (const auto& [key, call] : mode.used)
    if (allowed.contains(key)) out.push_back(call);
  return out;
}

std::set<unsigned> LoanContext::unrequiredParams(const FunctionDecl& fd) const {
  std::set<unsigned> out;
  auto v = impl_->verdicts.find(&fd);
  auto it = impl_->summaries.find(&fd);
  if (v == impl_->verdicts.end() || v->second || it == impl_->summaries.end() || !it->second || !it->second->known)
    return out;
  const Summary& s = *it->second;
  for (unsigned i = 0; i < fd.getNumParams(); ++i) {
    QualType t = fd.getParamDecl(i)->getType();
    if (!t->isLValueReferenceType() && !t->isPointerType()) continue;  // pointers too
    auto mentions = [&](const auto& reqs) {
      return std::ranges::any_of(reqs, [&](const auto& r) { return r.first == i + 1; });
    };
    if (!mentions(s.requiresFull) && !mentions(s.requiresAll)) out.insert(i);
  }
  return out;
}

std::set<unsigned> LoanContext::keptOwnerParams(const FunctionDecl& fd) const {
  std::set<unsigned> out;
  auto v = impl_->verdicts.find(&fd);
  auto it = impl_->summaries.find(&fd);
  if (v == impl_->verdicts.end() || v->second || it == impl_->summaries.end() || !it->second || !it->second->known)
    return out;
  for (unsigned i = 0; i < fd.getNumParams(); ++i) {
    QualType t = fd.getParamDecl(i)->getType();
    if (!t->isLValueReferenceType() || t->getPointeeType().isConstQualified()) continue;
    const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
    if (rd == nullptr || rd->getSpecializedTemplate()->getQualifiedNameAsString() != "std::unique_ptr") continue;
    // Slot i + 1 (0 = the object); a path below it counts too.
    if (std::ranges::none_of(it->second->exitEmpty, [&](const auto& e) { return e.first == i + 1; })) out.insert(i);
  }
  return out;
}

std::set<std::pair<unsigned, unsigned>> LoanContext::endsLeftToSilver(const FunctionDecl& fd) const {
  auto it = impl_->endsLeftToSilver.find(&fd);
  return it != impl_->endsLeftToSilver.end() ? it->second : std::set<std::pair<unsigned, unsigned>>{};
}

std::vector<std::string> LoanContext::requirements(const FunctionDecl& fd) const {
  auto it = impl_->summaries.find(&fd);
  if (it == impl_->summaries.end() || !it->second) return {};
  const Summary& sum = *it->second;
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  auto render = [&](unsigned slot, const Path& path, bool all) -> std::pair<bool, std::string> {
    std::string text;
    QualType t;
    if (slot == 0) {
      if (md == nullptr) return {false, ""};
      text = "this";
      t = fd.getASTContext().getCanonicalTagType(md->getParent());
    } else {
      if (slot > fd.getNumParams()) return {false, ""};
      const ParmVarDecl* p = fd.getParamDecl(slot - 1);
      text = p->getName().empty() ? "parameter " + std::to_string(slot) : p->getNameAsString();
      t = p->getType().getNonReferenceType();
    }
    bool first = true;
    for (const FieldDecl* f : path) {
      if (f == nullptr) {
        text += "[*]";
        t = QualType();
      } else {
        text += (slot == 0 && first ? "->" : ".") + f->getNameAsString();
        t = f->getType();
      }
      first = false;
    }
    // An observing pointer parameter (STN-112) is null or not; a
    // pointer field in a path is an owning field (STN-106), empty or not.
    bool pointer = !t.isNull() && t.getCanonicalType()->isPointerType() && slot != 0 && path.empty() && !all;
    return {pointer, "'" + text + "'" + (all ? " (and all it holds)" : "")};
  };
  // Per kind: "non-null 'a', 'b'", "non-empty 'p'".
  std::vector<std::string> nonNull, nonEmpty;
  auto add = [&](std::pair<bool, std::string> r) {
    std::vector<std::string>& to = r.first ? nonNull : nonEmpty;
    if (!r.second.empty() && std::ranges::find(to, r.second) == to.end()) to.push_back(std::move(r.second));
  };
  for (const auto& [slot, path] : sum.requiresFull) add(render(slot, path, false));
  for (const auto& [slot, path] : sum.requiresAll) add(render(slot, path, true));
  if (!sum.requiresFullAbs.empty() || !sum.requiresAllAbs.empty())
    add({false, "places reached through reference fields"});
  std::vector<std::string> out;
  auto join = [&](const char* kind, const std::vector<std::string>& v) {
    if (v.empty()) return;
    std::string t = kind;
    for (std::size_t i = 0; i < v.size(); ++i) t += (i == 0 ? " " : ", ") + v[i];
    out.push_back(t);
  };
  join("non-null", nonNull);
  join("non-empty", nonEmpty);
  return out;
}

Reason checkLoans(const FunctionDecl& fd) {
  static const LoanSummaries lib = [] {
    auto loaded = loadLoanSummaries();
    if (!loaded) llvm::report_fatal_error(llvm::StringRef("pork: " + loaded.error()));
    return std::move(*loaded);
  }();
  LoanContext ctx(lib);
  return ctx.check(fd);
}

}  // namespace pork
