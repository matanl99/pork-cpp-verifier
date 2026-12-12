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

#include <functional>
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

// An ordinary string literal, decayed to a pointer (also through a no-op cast
// to const), else nullptr.
inline const clang::StringLiteral* ordinaryLiteral(const clang::Expr* e) {
  using namespace clang;
  for (;;) {
    e = e->IgnoreParens();
    const auto* c = dyn_cast<ImplicitCastExpr>(e);
    if (c == nullptr || (c->getCastKind() != CK_NoOp && c->getCastKind() != CK_ArrayToPointerDecay)) break;
    e = c->getSubExpr();
  }
  const auto* lit = dyn_cast<StringLiteral>(e);
  return lit != nullptr && lit->isOrdinary() ? lit : nullptr;
}

// a function whose every return is an ordinary string literal
// (`const char* name(Color c) { switch ... return "red"; }`): its result is a
// NUL-terminated string of static storage. Not virtual, defined here.
inline bool literalFunction(const clang::FunctionDecl* fd) {
  using namespace clang;
  if (fd == nullptr || !isConstCharPointer(fd->getReturnType())) return false;
  if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && md->isVirtual()) return false;
  const FunctionDecl* def = fd->getDefinition();
  if (def == nullptr || def->getBody() == nullptr) return false;
  bool any = false, all = true;
  std::function<void(const Stmt*)> walk = [&](const Stmt* x) {
    if (x == nullptr || !all || isa<LambdaExpr>(x)) return;
    if (const auto* r = dyn_cast<ReturnStmt>(x)) {
      any = true;
      all = r->getRetValue() != nullptr && ordinaryLiteral(r->getRetValue()) != nullptr;
      return;
    }
    for (const Stmt* c : x->children()) walk(c);
  };
  walk(def->getBody());
  return any && all;
}

// a `const char*` parameter whose value the body never replaces: not
// assigned, incremented or decremented, its address not taken, not bound to
// a reference, also not inside a lambda. At every use it holds the
// caller's argument.
inline bool unassignedParam(const clang::FunctionDecl& fd, const clang::ParmVarDecl& p) {
  using namespace clang;
  if (!isConstCharPointer(p.getType()) || fd.getBody() == nullptr) return false;
  if (p.getType().isConstQualified()) return true;
  auto is = [&](const Expr* e) {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    return dr != nullptr && dr->getDecl() == &p;
  };
  bool ok = true;
  std::function<void(const Stmt*)> walk = [&](const Stmt* x) {
    if (x == nullptr || !ok) return;
    if (const auto* b = dyn_cast<BinaryOperator>(x); b != nullptr && b->isAssignmentOp() && is(b->getLHS())) ok = false;
    if (const auto* u = dyn_cast<UnaryOperator>(x);
        u != nullptr && (u->isIncrementDecrementOp() || u->getOpcode() == UO_AddrOf) && is(u->getSubExpr()))
      ok = false;
    if (const auto* c = dyn_cast<CallExpr>(x))
      if (const FunctionDecl* f = c->getDirectCallee())
        for (unsigned i = 0; i < c->getNumArgs() && i < f->getNumParams(); ++i)
          if (f->getParamDecl(i)->getType()->isReferenceType() &&
              !f->getParamDecl(i)->getType().getNonReferenceType().isConstQualified() && is(c->getArg(i)))
            ok = false;
    if (const auto* d = dyn_cast<DeclStmt>(x))
      for (const Decl* dd : d->decls())
        if (const auto* v = dyn_cast<VarDecl>(dd);
            v != nullptr && v->getType()->isReferenceType() && v->getInit() != nullptr && is(v->getInit()))
          ok = false;
    if (const auto* l = dyn_cast<LambdaExpr>(x)) {
      for (const LambdaCapture& lc : l->captures())
        if (lc.capturesVariable() && lc.getCaptureKind() == LCK_ByRef && lc.getCapturedVar() == &p) ok = false;
      walk(l->getBody());
    }
    for (const Stmt* c : x->children()) walk(c);
  };
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd))
    for (const CXXCtorInitializer* init : ctor->inits()) walk(init->getInit());
  walk(fd.getBody());
  return ok;
}

// a `const char*` expression that is a NUL-terminated string living
// through the full expression, whatever the program assumes: a literal, a call
// of a literal function, c_str() or data() of a std::string, what() on a
// standard exception, typeid(x).name() for an unevaluated operand.
inline bool cStringValue(const clang::Expr* e) {
  using namespace clang;
  if (!isConstCharPointer(e->getType())) return false;
  if (ordinaryLiteral(e) != nullptr) return true;
  const Expr* x = e->IgnoreParenImpCasts();
  if (const auto* call = dyn_cast<CallExpr>(x); call != nullptr && literalFunction(call->getDirectCallee())) return true;
  const auto* mc = dyn_cast<CXXMemberCallExpr>(x);
  const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
  if (md == nullptr || mc->getNumArgs() != 0) return false;
  const SourceManager& sm = md->getASTContext().getSourceManager();
  if (!sm.isInSystemHeader(md->getLocation())) return false;
  std::string n = md->getNameAsString();
  const CXXRecordDecl* rd = md->getParent();
  if ((n == "c_str" || n == "data") && rd->isInStdNamespace() && rd->getName() == "basic_string") return true;
  if (n == "what" && rd->isInStdNamespace()) return true;
  if (n == "name" && rd->isInStdNamespace() && rd->getName() == "type_info")
    if (const auto* t = dyn_cast<CXXTypeidExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()))
      return !t->isPotentiallyEvaluated();
  return false;
}

}  // namespace pork
