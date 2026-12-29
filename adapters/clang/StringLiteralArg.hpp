#pragma once

// Strängliteral som argument till en `const char*`-parameter:
// `print_line("klart")`. Delas av LocalCheck (Stone) och CTranslate (Silver).
//
// Literalen är oföränderlig och lever hela programmet, så att skicka den
// läser bara konstant data. Pekaren tillåts bara här, direkt som argument:
// inte i variabler, aritmetik, jämförelser eller ?:. Mottagaren är betrodd,
// eller en Stone-funktion med en observerande pekarparameter (STN-112).

#include <clang/AST/APValue.h>
#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/StmtCXX.h>
#include <clang/Basic/SourceManager.h>
#include <clang/AST/Type.h>

#include <optional>
#include <vector>
#include <string>
#include "LibraryOrigin.hpp"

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

// STN-35: the hidden range variable extends both the list and its
// backing array. Each pointer is a direct decay of immutable static text.
inline std::optional<std::vector<const clang::Expr*>> literalListRange(const clang::CXXForRangeStmt& rf) {
  using namespace clang;
  const Expr* range = rf.getRangeInit()->IgnoreParens();
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(range->getType()->getAsCXXRecordDecl());
  if (!spec || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::initializer_list" ||
      !library::systemDeclaration(*spec) || spec->getTemplateArgs().size() != 1)
    return std::nullopt;
  const auto& arg = spec->getTemplateArgs()[0];
  if (arg.getKind() != TemplateArgument::Type || arg.getAsType().hasQualifiers() ||
      !isConstCharPointer(arg.getAsType()))
    return std::nullopt;
  if (const auto* cleanup = dyn_cast<ExprWithCleanups>(range)) range = cleanup->getSubExpr()->IgnoreParens();
  const auto* temp = dyn_cast<MaterializeTemporaryExpr>(range);
  const auto* owner = rf.getRangeStmt()->getSingleDecl();
  if (!temp || temp->getExtendingDecl() != owner) return std::nullopt;
  const Expr* value = temp->getSubExpr()->IgnoreParens();
  std::vector<const Expr*> items;
  if (const auto* empty = dyn_cast<CXXTemporaryObjectExpr>(value);
      empty && empty->getNumArgs() == 0 && empty->getConstructor()->isDefaultConstructor() &&
      library::systemDeclaration(*empty->getConstructor()))
    return items;
  if (const auto* cast = dyn_cast<CXXFunctionalCastExpr>(value); cast && cast->getCastKind() == CK_NoOp)
    value = cast->getSubExpr()->IgnoreParens();
  const auto* list = dyn_cast<CXXStdInitializerListExpr>(value);
  if (!list) return std::nullopt;
  const auto* backing = dyn_cast<MaterializeTemporaryExpr>(list->getSubExpr());
  if (!backing || backing->getExtendingDecl() != owner) return std::nullopt;
  const auto* array = dyn_cast<InitListExpr>(backing->getSubExpr());
  if (!array || array->hasArrayFiller()) return std::nullopt;
  for (const Expr* item : array->inits()) {
    if (!stringLiteralArg(item, arg.getAsType())) return std::nullopt;
    items.push_back(item);
  }
  return items;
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

// STN-22: every address in a constant value points into a string literal
// (or is null): `constexpr std::string_view name = "pork";`, a table of
// them, a struct with such a field. The literal is never written and lives
// until the program ends, so the constant reaches nothing that can change.
inline bool literalAddressesOnly(const clang::APValue& v) {
  using namespace clang;
  switch (v.getKind()) {
    case APValue::Int:
    case APValue::Float:
    case APValue::FixedPoint:
    case APValue::ComplexInt:
    case APValue::ComplexFloat:
      return true;
    case APValue::LValue: {
      if (v.isNullPointer()) return true;
      const auto* e = v.getLValueBase().dyn_cast<const Expr*>();
      return e != nullptr && isa<StringLiteral>(e);
    }
    case APValue::Array: {
      for (unsigned k = 0; k < v.getArrayInitializedElts(); ++k)
        if (!literalAddressesOnly(v.getArrayInitializedElt(k))) return false;
      return !v.hasArrayFiller() || literalAddressesOnly(v.getArrayFiller());
    }
    case APValue::Struct: {
      for (unsigned k = 0; k < v.getStructNumBases(); ++k)
        if (!literalAddressesOnly(v.getStructBase(k))) return false;
      for (unsigned k = 0; k < v.getStructNumFields(); ++k)
        if (!literalAddressesOnly(v.getStructField(k))) return false;
      return true;
    }
    default:
      return false;  // a union, a member pointer, an indeterminate value
  }
}

// No pointer or reference to something writable anywhere in the type: a
// string literal can then only be read through the value.
inline bool readOnlyAddresses(clang::QualType t) {
  using namespace clang;
  t = t.getCanonicalType();
  if (t->isMemberPointerType()) return false;
  if (t->isReferenceType() || t->isAnyPointerType()) {
    QualType to = t->getPointeeType();
    return to.isConstQualified() && !to.isVolatileQualified() && readOnlyAddresses(to);
  }
  if (const auto* at = dyn_cast<ArrayType>(t.getTypePtr())) return readOnlyAddresses(at->getElementType());
  const auto* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr) return true;
  if (!rd->hasDefinition() || rd->isUnion()) return false;
  rd = rd->getDefinition();
  for (const CXXBaseSpecifier& b : rd->bases())
    if (!readOnlyAddresses(b.getType())) return false;
  for (const FieldDecl* f : rd->fields())
    if (f->isMutable() || !readOnlyAddresses(f->getType())) return false;
  return true;
}

// STN-71, STN-99: an immutable view whose own list-initialization
// extends a const arithmetic array to static storage ([dcl.init.list]).
// The checker also restricts its uses, so array identity is unobservable.
inline const clang::InitListExpr* staticListArray(const clang::VarDecl& v) {
  using namespace clang;
  if (!v.isStaticLocal() || !v.isConstexpr() || v.getTLSKind() != VarDecl::TLS_None ||
      !v.hasInit() || !v.hasConstantInitialization() || v.getType().isVolatileQualified() ||
      v.getType().isDestructedType() != QualType::DK_none)
    return nullptr;
  const auto* list = dyn_cast<CXXStdInitializerListExpr>(v.getInit()->IgnoreImplicit());
  if (!list || !v.getASTContext().hasSameUnqualifiedType(v.getType(), list->getType())) return nullptr;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(list->getType()->getAsCXXRecordDecl());
  if (!spec || !library::systemDeclaration(*spec) ||
      spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::initializer_list")
    return nullptr;
  const auto* backing = dyn_cast<MaterializeTemporaryExpr>(list->getSubExpr()->IgnoreParens());
  if (!backing || backing->getExtendingDecl() != &v || backing->getStorageDuration() != SD_Static) return nullptr;
  const auto* array = dyn_cast<InitListExpr>(backing->getSubExpr()->IgnoreParens());
  if (!array || !array->getType()->isConstantArrayType()) return nullptr;
  QualType element = v.getASTContext().getAsConstantArrayType(array->getType())->getElementType();
  return element.isConstQualified() && !element.isVolatileQualified() && element->isArithmeticType() ? array : nullptr;
}

// STN-22: a const variable with static storage and constant initialization
// whose value holds addresses, all of them into string literals.
inline bool literalViewConstant(const clang::VarDecl& vd) {
  using namespace clang;
  if (vd.hasLocalStorage() || vd.getTLSKind() != VarDecl::TLS_None) return false;
  QualType t = vd.getType();
  if (t->isReferenceType() || !t.isConstant(vd.getASTContext()) || !readOnlyAddresses(t)) return false;
  const VarDecl* def = nullptr;
  const Expr* init = vd.getAnyInitializer(def);
  if (init == nullptr || def == nullptr || def->isInvalidDecl() || init->isValueDependent()) return false;
  if (!def->isConstexpr() && !def->hasConstantInitialization()) return false;
  const APValue* v = def->evaluateValue();
  return v != nullptr && literalAddressesOnly(*v);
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
      pork::library::projectDeclaration(*ctor))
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
      pork::library::projectDeclaration(*vd))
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
