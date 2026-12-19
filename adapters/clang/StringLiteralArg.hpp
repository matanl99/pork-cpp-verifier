#pragma once

// Strängliteral som argument till en `const char*`-parameter:
// `print_line("klart")`. Delas av LocalCheck (Stone) och CTranslate (Silver).
//
// Literalen är oföränderlig och lever hela programmet, så att skicka den
// läser bara konstant data. Pekaren tillåts bara här, direkt som argument:
// inte i variabler, aritmetik, jämförelser eller ?:. Mottagaren är betrodd,
// eller en Stone-funktion med en observerande pekarparameter (STN-112).

#include <clang/AST/Decl.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/Basic/SourceManager.h>
#include <clang/AST/Type.h>

#include <string>

namespace pork {

// `const char*` (vanlig char, inte signed/unsigned char).
inline bool isConstCharPointer(clang::QualType t) {
  using namespace clang;
  const auto* p = t.getCanonicalType()->getAs<PointerType>();
  if (p == nullptr) return false;
  QualType pointee = p->getPointeeType();
  if (!pointee.isConstQualified() || pointee.isVolatileQualified()) return false;
  return pointee->isSpecificBuiltinType(BuiltinType::Char_S) || pointee->isSpecificBuiltinType(BuiltinType::Char_U);
}

// Literalen om `arg` är en vanlig strängliteral (inte u8/u/U/L) som omvandlas
// till parametertypen `param` = `const char*`, annars nullptr. I C++ är
// literalen `const char[N]` (ArrayToPointerDecay); i C är den `char[N]`
// (ArrayToPointerDecay + NoOp till const).
inline const clang::StringLiteral* stringLiteralArg(const clang::Expr* arg, clang::QualType param) {
  using namespace clang;
  if (arg == nullptr || !isConstCharPointer(param)) return nullptr;
  const Expr* e = arg->IgnoreParens();
  if (const auto* noop = dyn_cast<ImplicitCastExpr>(e); noop != nullptr && noop->getCastKind() == CK_NoOp)
    e = noop->getSubExpr()->IgnoreParens();
  const auto* decay = dyn_cast<ImplicitCastExpr>(e);
  if (decay == nullptr || decay->getCastKind() != CK_ArrayToPointerDecay) return nullptr;
  const auto* lit = dyn_cast<StringLiteral>(decay->getSubExpr()->IgnoreParens());
  if (lit == nullptr || !lit->isOrdinary()) return nullptr;
  return lit;
}

// STN-229: a wide, UTF-8, UTF-16 or UTF-32 literal (L"", u8"", u"", U"")
// given to a `const CharT*` parameter of its own character type. Constant
// data with a closing '\0' of its type, as an ordinary literal; the caller
// decides which callees may take it.
inline const clang::StringLiteral* typedStringLiteralArg(const clang::Expr* arg, clang::QualType param) {
  using namespace clang;
  if (arg == nullptr) return nullptr;
  const auto* p = param.getCanonicalType()->getAs<PointerType>();
  if (p == nullptr || !p->getPointeeType().isConstQualified() || p->getPointeeType().isVolatileQualified())
    return nullptr;
  const Expr* e = arg->IgnoreParens();
  if (const auto* noop = dyn_cast<ImplicitCastExpr>(e); noop != nullptr && noop->getCastKind() == CK_NoOp)
    e = noop->getSubExpr()->IgnoreParens();
  const auto* decay = dyn_cast<ImplicitCastExpr>(e);
  if (decay == nullptr || decay->getCastKind() != CK_ArrayToPointerDecay) return nullptr;
  const auto* lit = dyn_cast<StringLiteral>(decay->getSubExpr()->IgnoreParens());
  if (lit == nullptr || lit->isOrdinary() || lit->isUnevaluated()) return nullptr;
  const auto* at = dyn_cast<ConstantArrayType>(lit->getType()->getAsArrayTypeUnsafe());
  if (at == nullptr) return nullptr;
  QualType ch = p->getPointeeType().getUnqualifiedType().getCanonicalType();
  if (ch != at->getElementType().getUnqualifiedType().getCanonicalType()) return nullptr;
  return lit;
}

// STN-172: `constexpr const char* const s = "";` (eller nullptr): en
// konstant som pekar på statiskt minne som aldrig ändras.
inline bool staticStringConstant(const clang::VarDecl& vd) {
  using namespace clang;
  if (!vd.isConstexpr() || !vd.getType().isConstQualified() || !isConstCharPointer(vd.getType())) return false;
  const VarDecl* def = nullptr;
  const Expr* init = vd.getAnyInitializer(def);
  if (init == nullptr) return false;
  return stringLiteralArg(init, vd.getType()) != nullptr || isa<CXXNullPtrLiteralExpr>(init->IgnoreParenImpCasts());
}

// Under konverteringar och temporärer, men inte under ett ConstantExpr
// (IgnoreImplicit tar bort det också).
inline const clang::Expr* withoutConversions(const clang::Expr* e) {
  using namespace clang;
  for (;;) {
    e = e->IgnoreParens();
    if (const auto* x = dyn_cast<ImplicitCastExpr>(e)) e = x->getSubExpr();
    else if (const auto* x = dyn_cast<MaterializeTemporaryExpr>(e)) e = x->getSubExpr();
    else if (const auto* x = dyn_cast<CXXBindTemporaryExpr>(e)) e = x->getSubExpr();
    else return e;
  }
}

// STN-29: formatsträngen i `std::format("n = {}", n)`. Ett
// consteval-anrop (ConstantExpr) av konstruktorn för std::basic_format_string
// (eller fmt:s motsvarighet, STN-170) i en systemheader, med en vanlig strängliteral som enda argument. Det körs
// vid kompileringen, och värdet lånar bara literalens statiska lagring.
inline bool formatStringFromLiteral(const clang::Expr* e) {
  using namespace clang;
  const auto* k = dyn_cast<ConstantExpr>(e);
  if (k == nullptr || !k->isImmediateInvocation()) return false;
  const auto* ce = dyn_cast<CXXConstructExpr>(k->getSubExpr()->IgnoreImplicit());
  if (ce == nullptr || ce->getNumArgs() != 1 || !ce->getConstructor()->isConsteval()) return false;
  const CXXConstructorDecl* ctor = ce->getConstructor();
  const auto* lit = dyn_cast<StringLiteral>(ce->getArg(0)->IgnoreParenImpCasts());
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(ctor->getParent());
  if (lit == nullptr || !lit->isOrdinary() || spec == nullptr ||
      !ctor->getASTContext().getSourceManager().isInSystemHeader(ctor->getLocation()))
    return false;
  // fmt (fmtlib) har samma kontroll vid kompileringen: fmt::fstring (fmt 12),
  // tidigare fmt::basic_format_string.
  std::string name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  return name == "std::basic_format_string" || name == "fmt::fstring" || name == "fmt::basic_format_string";
}

// STN-170: `stdout` eller `stderr` (<cstdio>) som utström till std::print
// och std::println. Ett namn ur systemheadern, inget annat av typen FILE*.
inline bool standardFile(const clang::Expr* e) {
  using namespace clang;
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || !vd->hasExternalStorage() || vd->getIdentifier() == nullptr ||
      !vd->getASTContext().getSourceManager().isInSystemHeader(vd->getLocation()))
    return false;
  return vd->getName() == "stdout" || vd->getName() == "stderr";
}

// Literalens innehåll som C-literal; allt utom skrivbar ASCII som oktalt
// escape, så att resultatet alltid är giltig C.
inline std::string cStringLiteral(const clang::StringLiteral& lit) {
  std::string out = "\"";
  for (char ch : lit.getString()) {
    auto c = static_cast<unsigned char>(ch);
    if (c == '"' || c == '\\') {
      out += '\\';
      out += static_cast<char>(c);
    } else if (c >= 0x20 && c < 0x7f) {
      out += static_cast<char>(c);
    } else {
      out += '\\';
      out += static_cast<char>('0' + ((c >> 6) & 7));
      out += static_cast<char>('0' + ((c >> 3) & 7));
      out += static_cast<char>('0' + (c & 7));
    }
  }
  return out + "\"";
}

}  // namespace pork
