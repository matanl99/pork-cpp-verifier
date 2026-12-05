#pragma once

// STN-170: utskrift till standardströmmarna. Delas av LocalCheck (Stone) och
// LoanCheck (lånemodellen).

#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/Basic/SourceManager.h>

#include <string>

namespace pork {

// std::cout, std::cerr eller std::clog (namnet ur systemheadern), annars tomt.
inline std::string standardStream(const clang::Expr* e) {
  using namespace clang;
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || !vd->getASTContext().getSourceManager().isInSystemHeader(vd->getLocation())) return {};
  std::string name = vd->getQualifiedNameAsString();
  return name == "std::cout" || name == "std::cerr" || name == "std::clog" ? name : std::string();
}

// `std::ostream&`: en icke-const lvalue-referens till std::basic_ostream<char>.
inline bool isOutputStreamRef(clang::QualType t) {
  using namespace clang;
  if (!t->isLValueReferenceType()) return false;
  QualType p = t->getPointeeType();
  if (p.isConstQualified() || p.isVolatileQualified()) return false;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(p->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::basic_ostream" ||
      spec->getTemplateArgs().size() == 0)
    return false;
  const TemplateArgument& ch = spec->getTemplateArgs()[0];
  return ch.getKind() == TemplateArgument::Type && ch.getAsType()->isSpecificBuiltinType(BuiltinType::Char_S);
}

// En egen inserterare: `std::ostream& operator<<(std::ostream&, T)` utanför
// systemheaders, där T tas som värde eller const-referens (den läser bara).
inline bool userInserter(const clang::FunctionDecl& fd) {
  using namespace clang;
  if (fd.getOverloadedOperator() != OO_LessLess || fd.getNumParams() != 2 || isa<CXXMethodDecl>(fd) ||
      fd.getASTContext().getSourceManager().isInSystemHeader(fd.getLocation()))
    return false;
  QualType second = fd.getParamDecl(1)->getType();
  if (second->isReferenceType() && !second->getPointeeType().isConstQualified()) return false;
  return isOutputStreamRef(fd.getParamDecl(0)->getType()) && isOutputStreamRef(fd.getReturnType());
}

// En `std::ostream&`-parameter: "std::ostream&", annars tomt.
inline std::string streamParameter(const clang::Expr* e) {
  using namespace clang;
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* pv = dr != nullptr ? dyn_cast<ParmVarDecl>(dr->getDecl()) : nullptr;
  return pv != nullptr && isOutputStreamRef(pv->getType()) ? "std::ostream&" : std::string();
}

// Ett steg i en kedja: `<<` ur en systemheader eller en egen inserterare.
inline const clang::CXXOperatorCallExpr* insertionStep(const clang::Expr* e) {
  using namespace clang;
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
  const FunctionDecl* fd = oc != nullptr ? oc->getDirectCallee() : nullptr;
  if (fd == nullptr || oc->getOperator() != OO_LessLess || oc->getNumArgs() != 2) return nullptr;
  if (!fd->getASTContext().getSourceManager().isInSystemHeader(fd->getLocation()) && !userInserter(*fd))
    return nullptr;
  return oc;
}

// Strömmen längst till vänster i `s << a << b`: std::cout, std::cerr,
// std::clog eller en std::ostream&-parameter, under steg som insertionStep
// godtar; annars tomt.
inline std::string insertionStream(const clang::Expr* e) {
  using namespace clang;
  for (;;) {
    e = e->IgnoreParenImpCasts();
    const CXXOperatorCallExpr* oc = insertionStep(e);
    if (oc == nullptr) {
      std::string s = standardStream(e);
      return s.empty() ? streamParameter(e) : s;
    }
    e = oc->getArg(0);
  }
}

}  // namespace pork
