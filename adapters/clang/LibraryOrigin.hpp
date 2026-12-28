#pragma once

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/ExprCXX.h>
#include <clang/Basic/SourceManager.h>

namespace pork::library {

// Where a declaration comes from: the one place pork asks clang. Every
// rule reads the origin through the named queries below, never clang's
// isInSystemHeader or isInStdNamespace itself.
//
// The questions stay separate. "In a system header" (the library's code,
// whose body is not the project's to check), "in namespace std" (the
// library's names, also a program's specialization of a std template)
// and "the project's" are different answers: a program specialization in
// std is a library call for flow, and its body is still inspected.
enum class Origin {
  project,                // declared outside a system header
  projectSpecialization,  // in namespace std, outside the implementation's headers
  std,                    // in namespace std or __gnu_cxx, in the implementation's headers
  libc,                   // in a system header, at namespace scope outside a namespace
  outside,                // in a system header, any other library
};

struct OriginOf {
  Origin origin;
  const char* reason;  // what decided it, for a message
};

// A location in a system header (a header found through a system include
// path, -isystem, or marked with #pragma GCC system_header).
inline bool systemLocation(const clang::SourceManager& sm, clang::SourceLocation at) {
  return sm.isInSystemHeader(at);
}

inline bool inStdNamespace(const clang::Decl& d) {
  return d.isInStdNamespace();
}

// The context is namespace std itself (not one nested in it).
inline bool stdContext(const clang::DeclContext& dc) {
  return dc.isStdNamespace();
}

// STN-67: the implementation's headers. clang marks a header found
// through any system include directory as a system header, and keeps the
// directories the driver adds for the implementation (-internal-isystem,
// -internal-externc-isystem: the C++ library's, the C library's, the
// compiler's own) in the same group as every other system directory
// (-isystem, -cxx-isystem from CPLUS_INCLUDE_PATH, -iwithprefix, a cc1
// flag through -Xclang), and a header can declare itself a system header
// (#pragma GCC system_header). Only the driver's job tells them apart.
//
// For the unit being analysed, ClangFactsSource builds the driver's job
// for the command (`internal`, before each compile) and, once the unit's
// search paths are known, resolves them and the unit's other system
// directories. When the job cannot be built, none is the implementation's
// (std code is then analysed, never trusted unseen). Outside a pork
// analysis (a unit test, another tool) every system header is taken for
// the implementation's, as before.
struct ImplementationHeaders {
  bool analysed = false;                     // a pork analysis set it for this unit
  std::vector<std::string> internal;         // its -internal-(externc-)isystem directories
  const clang::SourceManager* sm = nullptr;  // the unit `dirs` and `files` are for
  std::vector<std::string> dirs;             // the implementation's: real paths, each ending in '/'
  std::vector<std::string> namedDirs;        // the unit's other system directories, real paths
  std::map<unsigned, bool> files;            // FileID -> an implementation header
};
inline thread_local ImplementationHeaders implementationHeaders;

// The location is in one of the implementation's headers.
inline bool implementationLocation(const clang::SourceManager& sm, clang::SourceLocation at) {
  auto& h = implementationHeaders;
  if (h.sm != &sm) return true;
  const clang::FileID id = sm.getFileID(sm.getExpansionLoc(at));
  auto [it, fresh] = h.files.try_emplace(id.getHashValue(), false);
  if (fresh)
    if (auto file = sm.getFileEntryRefForID(id)) {
      // The deepest directory the header is under decides: a directory
      // the command line names inside the implementation's (-isystem
      // /usr/include/dep) is not the implementation's, and naming one of
      // the implementation's parents (-isystem /usr/include) does not
      // make the C++ library below it the program's.
      const llvm::StringRef path = sm.getFileManager().getCanonicalName(*file);
      std::size_t implementation = 0, named = 0;
      for (const std::string& dir : h.dirs)
        if (path.starts_with(dir)) implementation = std::max(implementation, dir.size());
      for (const std::string& dir : h.namedDirs)
        if (path.starts_with(dir)) named = std::max(named, dir.size());
      it->second = implementation > named;
    }
  return it->second;
}

inline bool loanNamespace(const clang::Decl& d);

// STN-67: a declaration in std's namespaces is the standard library's
// only in the implementation's own headers. One in another system header
// (a dependency through -isystem, CMake's SYSTEM include directories, or
// #pragma GCC system_header) is the program's code, a specialization of a std template
// most of all: its body is analysed and pork's trust in std does not
// cover it.
inline bool stdOutsideTheImplementation(const clang::Decl& d) {
  return loanNamespace(d) && !implementationLocation(d.getASTContext().getSourceManager(), d.getLocation());
}

// A location of d (its expansion, the start of its range) in a system
// header, and d the library's: what systemDeclaration asks, at a location
// of the caller's choosing.
inline bool systemCodeAt(const clang::Decl& d, clang::SourceLocation at) {
  return systemLocation(d.getASTContext().getSourceManager(), at) && !stdOutsideTheImplementation(d);
}

inline bool systemDeclaration(const clang::Decl& d) {
  return systemLocation(d.getASTContext().getSourceManager(), d.getLocation()) && !stdOutsideTheImplementation(d);
}

inline OriginOf origin(const clang::Decl& d) {
  if (!systemDeclaration(d))
    return !inStdNamespace(d) ? OriginOf{Origin::project, "outside a system header"}
           : systemLocation(d.getASTContext().getSourceManager(), d.getLocation())
               ? OriginOf{Origin::projectSpecialization,
                          "in namespace std, in a system header that is not the implementation's"}
               : OriginOf{Origin::projectSpecialization, "in namespace std, outside a system header"};
  if (loanNamespace(d)) return {Origin::std, "in namespace std or __gnu_cxx, in a system header"};
  if (d.getDeclContext()->getRedeclContext()->isTranslationUnit())
    return {Origin::libc, "at namespace scope in a system header"};
  return {Origin::outside, "in a system header"};
}

// The named queries. Each is what origin() would answer, asked without
// building the whole answer where it is on a hot path.

// The project's own declaration: project or projectSpecialization.
inline bool projectDeclaration(const clang::Decl& d) {
  return !systemDeclaration(d);
}

inline bool loanNamespace(const clang::Decl& d) {
  using namespace clang;
  for (const DeclContext* dc = d.getDeclContext(); dc; dc = dc->getParent()) {
    // A linkage specification around a top-level namespace is transparent.
    const auto* ns = dyn_cast<NamespaceDecl>(dc);
    if (ns && ns->getParent()->getRedeclContext()->isTranslationUnit())
      return ns->getName() == "std" || ns->getName() == "__gnu_cxx";
  }
  return false;
}

inline bool usesLibraryLoanRules(const clang::FunctionDecl& f) {
  return loanNamespace(f) || systemDeclaration(f);
}

inline bool flowLibraryCall(const clang::FunctionDecl& f) {
  const auto* dc = f.getDeclContext();
  return inStdNamespace(f) || (dc->isRecord() && inStdNamespace(*llvm::cast<clang::Decl>(dc)));
}

inline bool checkConstructorThrows(const clang::CXXConstructorDecl& ctor) {
  return inStdNamespace(*ctor.getParent()) || systemDeclaration(ctor);
}

inline bool usesThrowTables(const clang::FunctionDecl& f) {
  const auto* method = llvm::dyn_cast<clang::CXXMethodDecl>(&f);
  return systemDeclaration(f) || (method && systemDeclaration(*method->getParent()));
}

// A member can have a definition in the program even if its class was
// declared in a system header. Inspect the definition, never its first decl.
inline const clang::FunctionDecl* programDefinition(const clang::FunctionDecl& f) {
  const auto* def = f.getDefinition();
  return def && !systemDeclaration(*def) ? def : nullptr;
}

// A step of an iterator ([iterator.operations], [range.iter.op.next]):
// std::next/std::prev, and the function objects std::ranges::next/prev,
// whose call is an operator() call on the object. One rule, every
// spelling. `count` is null when it is left out (a step of 1). A bound
// (std::ranges::next(i, s), (i, n, s)) is no step here.
struct IteratorStep {
  bool next;
  const clang::Expr* base;
  const clang::Expr* count;
};

inline bool rangesNamespace(const clang::DeclContext* dc) {
  using namespace clang;
  const auto* ns = dyn_cast<NamespaceDecl>(dc);
  while (ns != nullptr && ns->isInline()) ns = dyn_cast<NamespaceDecl>(ns->getParent());
  if (ns == nullptr || ns->getName() != "ranges") return false;
  const DeclContext* parent = ns->getParent();
  while (const auto* inl = dyn_cast<NamespaceDecl>(parent)) {
    if (!inl->isInline()) break;
    parent = inl->getParent();
  }
  return stdContext(*parent);
}

// The name and the arguments, the iterator first, of a call of a std
// iterator operation: a free function in std, or the operator() of a
// function object in std::ranges.
struct IteratorOperation {
  llvm::StringRef name;
  llvm::ArrayRef<const clang::Expr*> args;
};

inline std::optional<IteratorOperation> iteratorOperation(const clang::Expr* e) {
  using namespace clang;
  const auto* call = dyn_cast_or_null<CallExpr>(e);
  if (call == nullptr) return std::nullopt;
  llvm::ArrayRef<const Expr*> args(call->getArgs(), call->getNumArgs());
  if (const auto* op = dyn_cast<CXXOperatorCallExpr>(call)) {
    if (op->getOperator() != OO_Call || args.empty()) return std::nullopt;
    const auto* ref = dyn_cast<DeclRefExpr>(args.front()->IgnoreParenImpCasts());
    const auto* var = ref != nullptr ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
    if (var == nullptr || var->getIdentifier() == nullptr || !rangesNamespace(var->getDeclContext()))
      return std::nullopt;
    return IteratorOperation{var->getName(), args.drop_front()};
  }
  const FunctionDecl* f = call->getDirectCallee();
  if (f == nullptr || !inStdNamespace(*f) || f->getIdentifier() == nullptr) return std::nullopt;
  return IteratorOperation{f->getName(), args};
}

inline std::optional<IteratorStep> iteratorStep(const clang::Expr* e) {
  using namespace clang;
  auto op = iteratorOperation(e);
  if (!op || (op->name != "next" && op->name != "prev") || op->args.empty() || op->args.size() > 2)
    return std::nullopt;
  const Expr* count = nullptr;
  if (op->args.size() == 2 && !isa<CXXDefaultArgExpr>(op->args[1])) {
    if (!op->args[1]->IgnoreParenImpCasts()->getType()->isIntegralOrEnumerationType()) return std::nullopt;
    count = op->args[1];
  }
  return IteratorStep{op->name == "next", op->args.front(), count};
}

// std::advance(it, n) and std::ranges::advance(it, n) with an integer n:
// `it += n` ([iterator.operations], [range.iter.op.advance]). The
// iterator and the count; a bound (std::ranges::advance(it, s),
// (it, n, s)) is no such step.
struct IteratorAdvance {
  const clang::Expr* iterator;
  const clang::Expr* count;
};

inline std::optional<IteratorAdvance> iteratorAdvance(const clang::Expr* e) {
  auto op = iteratorOperation(e);
  if (!op || op->name != "advance" || op->args.size() != 2 ||
      !op->args[1]->IgnoreParenImpCasts()->getType()->isIntegralOrEnumerationType())
    return std::nullopt;
  return IteratorAdvance{op->args[0], op->args[1]};
}

// std::ranges::begin(r), end, cbegin or cend: a call of the operator() of
// the object of that name in std::ranges, with the range alone
// ([range.access]). Its name ("begin", "end", "cbegin", "cend") and the
// range, else none.
struct RangesAccess {
  llvm::StringRef name;
  const clang::Expr* range;
};

inline std::optional<RangesAccess> rangesAccess(const clang::Expr* e) {
  using namespace clang;
  const auto* op = dyn_cast_or_null<CXXOperatorCallExpr>(e);
  if (op == nullptr || op->getOperator() != OO_Call || op->getNumArgs() != 2) return std::nullopt;
  const auto* ref = dyn_cast<DeclRefExpr>(op->getArg(0)->IgnoreParenImpCasts());
  const auto* var = ref != nullptr ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
  if (var == nullptr || var->getIdentifier() == nullptr || !rangesNamespace(var->getDeclContext()))
    return std::nullopt;
  llvm::StringRef name = var->getName();
  if (name != "begin" && name != "end" && name != "cbegin" && name != "cend") return std::nullopt;
  return RangesAccess{name, op->getArg(1)};
}

// std::as_const(x) ([utility.as.const]): x itself as a const lvalue, as
// the NoOp cast `a` to `const int[3]` is; the operand, else none.
inline const clang::Expr* asConstOperand(const clang::Expr* e) {
  using namespace clang;
  const auto* call = dyn_cast_or_null<CallExpr>(e != nullptr ? e->IgnoreParens() : nullptr);
  if (call == nullptr || call->getNumArgs() != 1) return nullptr;
  const FunctionDecl* f = call->getDirectCallee();
  if (f == nullptr || f->getIdentifier() == nullptr || f->getName() != "as_const" || !inStdNamespace(*f) ||
      !systemDeclaration(*f))
    return nullptr;
  return call->getArg(0)->IgnoreParens();
}

// `c.end()` or `c.cend()` of a std class whose iterator is a pointer (a
// std::string_view, an initializer_list, a std::array): one past the last
// element, never one to read through ([iterator.requirements.general]).
inline bool pointerEndCall(const clang::Expr* e) {
  using namespace clang;
  const auto* mc = dyn_cast_or_null<CXXMemberCallExpr>(e != nullptr ? e->IgnoreParenImpCasts() : nullptr);
  const CXXMethodDecl* m = mc != nullptr ? mc->getMethodDecl() : nullptr;
  return m != nullptr && mc->getNumArgs() == 0 && m->getIdentifier() != nullptr &&
         (m->getName() == "end" || m->getName() == "cend") && mc->getType()->isPointerType() &&
         inStdNamespace(*m->getParent()) && systemDeclaration(*m);
}

}  // namespace pork::library
