#pragma once

#include <optional>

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
  projectSpecialization,  // in namespace std, declared outside a system header
  std,                    // in namespace std or __gnu_cxx, in a system header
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

inline bool systemDeclaration(const clang::Decl& d) {
  return systemLocation(d.getASTContext().getSourceManager(), d.getLocation());
}

inline bool loanNamespace(const clang::Decl& d);

inline OriginOf origin(const clang::Decl& d) {
  if (!systemDeclaration(d))
    return inStdNamespace(d) ? OriginOf{Origin::projectSpecialization, "in namespace std, outside a system header"}
                             : OriginOf{Origin::project, "outside a system header"};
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

inline std::optional<IteratorStep> iteratorStep(const clang::Expr* e) {
  using namespace clang;
  const auto* call = dyn_cast_or_null<CallExpr>(e);
  if (call == nullptr) return std::nullopt;
  llvm::ArrayRef<const Expr*> args(call->getArgs(), call->getNumArgs());
  llvm::StringRef name;
  if (const auto* op = dyn_cast<CXXOperatorCallExpr>(call)) {
    if (op->getOperator() != OO_Call || args.empty()) return std::nullopt;
    const auto* ref = dyn_cast<DeclRefExpr>(args.front()->IgnoreParenImpCasts());
    const auto* var = ref != nullptr ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
    if (var == nullptr || var->getIdentifier() == nullptr || !rangesNamespace(var->getDeclContext()))
      return std::nullopt;
    name = var->getName();
    args = args.drop_front();
  } else {
    const FunctionDecl* f = call->getDirectCallee();
    if (f == nullptr || !inStdNamespace(*f) || f->getIdentifier() == nullptr) return std::nullopt;
    name = f->getName();
  }
  if ((name != "next" && name != "prev") || args.empty() || args.size() > 2) return std::nullopt;
  const Expr* count = nullptr;
  if (args.size() == 2 && !isa<CXXDefaultArgExpr>(args[1])) {
    if (!args[1]->IgnoreParenImpCasts()->getType()->isIntegralOrEnumerationType()) return std::nullopt;
    count = args[1];
  }
  return IteratorStep{name == "next", args.front(), count};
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
