// The translation to C: literals, expressions, casts, conversions, from_chars, format.
#include "LibraryOrigin.hpp"
#include "OwnerAssignment.hpp"
#include "PostIdentity.hpp"
#include "Translator.hpp"
#include "Lookup.hpp"

#include <functional>
#include <llvm/ADT/StringExtras.h>

using namespace clang;

namespace pork::ctranslate {

namespace {
// An arithmetic operation (a check in C: overflow, division, shift)
// anywhere in e, also in a nested `?:`; not inside a call's callee, which
// the prover checks in the callee's own body.
bool computes(const Expr* e) {
  if (e == nullptr) return false;
  if (const auto* b = dyn_cast<BinaryOperator>(e))
    if (b->isAdditiveOp() || b->isMultiplicativeOp() || b->isShiftOp() || b->isCompoundAssignmentOp()) return true;
  if (const auto* u = dyn_cast<UnaryOperator>(e))
    if (u->getOpcode() == UO_Minus || u->isIncrementDecrementOp()) return true;
  if (isa<LambdaExpr>(e)) return false;
  for (const Stmt* child : e->children())
    if (const auto* x = dyn_cast_or_null<Expr>(child); x != nullptr && computes(x)) return true;
  return false;
}
}  // namespace

// A hint about a costly product is misleading when one factor has
// very few possible values. This filter never changes proof arithmetic.
static bool simpleFactor(const Expr* e, ASTContext& ctx, unsigned depth = 0) {
  if (!e || depth > 8) return false;
  e = e->IgnoreParens();
  if (e->getType()->isBooleanType()) return true;
  if (const auto* cast = dyn_cast<CastExpr>(e))
    return cast->getSubExpr()->getType()->isIntegerType() && simpleFactor(cast->getSubExpr(), ctx, depth + 1);
  if (const auto* ref = dyn_cast<DeclRefExpr>(e)) {
    const auto* v = dyn_cast<VarDecl>(ref->getDecl());
    return v && v->isLocalVarDecl() && v->getType().isConstQualified() && !v->getType().isVolatileQualified() &&
           simpleFactor(v->getInit(), ctx, depth + 1);
  }
  if (const auto* choice = dyn_cast<ConditionalOperator>(e))
    return choice->getTrueExpr()->getIntegerConstantExpr(ctx) && choice->getFalseExpr()->getIntegerConstantExpr(ctx);
  if (const auto* b = dyn_cast<BinaryOperator>(e)) {
    if (b->getOpcode() == BO_Rem) {
      auto divisor = b->getRHS()->getIntegerConstantExpr(ctx);
      return divisor && !divisor->isNegative() && divisor->getLimitedValue() <= 16;
    }
    if (b->getOpcode() == BO_Sub && b->getLHS()->IgnoreParenImpCasts()->getType()->isCharType()) {
      const auto* ch = dyn_cast<CharacterLiteral>(b->getRHS()->IgnoreParenImpCasts());
      return ch && ch->getValue() == '0';
    }
  }
  return false;
}

// --- Litteraler -----------------------------------------------------------
Text Translator::intLiteral(const llvm::APSInt& v, QualType t) {
  t = t.getCanonicalType();
  if (const auto* ed = dyn_cast_or_null<EnumDecl>(t->getAsTagDecl())) t = ed->getIntegerType();
  const auto* bt = t->getAs<BuiltinType>();
  if (bt == nullptr) return fail("integer constant of type " + t.getAsString());
  if (bt->getKind() == BuiltinType::Bool) return std::string(v.getBoolValue() ? "1" : "0");
  if (bt->getKind() == BuiltinType::Int128 || bt->getKind() == BuiltinType::UInt128) {
    TRY(ct, cType(t));
    // C has no 128-bit literal suffix. Combine two unsigned halves before casting.
    auto bits = v.extOrTrunc(128);
    return "((" + ct + ")(((unsigned __int128)" + std::to_string(bits.extractBitsAsZExtValue(64, 64)) +
           "ULL << 64) | " + std::to_string(bits.extractBitsAsZExtValue(64, 0)) + "ULL))";
  }
  std::string digits;
  if (v.isSigned() && v.isMinSignedValue() && v.getBitWidth() > 1) {
    llvm::APSInt one(llvm::APInt(v.getBitWidth(), 1), false);
    digits = "(" + llvm::toString(v + one, 10) + " - 1";  // INT_MIN går inte att skriva direkt
  } else {
    digits = llvm::toString(v, 10);
    if (digits.front() == '-') digits = "(" + digits;
  }
  bool paren = digits.front() == '(';
  const char* suffix = nullptr;
  switch (bt->getKind()) {
    case BuiltinType::Int: suffix = ""; break;
    case BuiltinType::UInt: suffix = "u"; break;
    case BuiltinType::Long: suffix = "l"; break;
    case BuiltinType::ULong: suffix = "ul"; break;
    case BuiltinType::LongLong: suffix = "ll"; break;
    case BuiltinType::ULongLong: suffix = "ull"; break;
    default: break;
  }
  if (suffix != nullptr) return digits + suffix + (paren ? ")" : "");
  TRY(ct, cType(t));
  return "((" + ct + ")" + digits + (paren ? ")" : "") + ")";
}

Text Translator::floatLiteral(const llvm::APFloat& v, QualType t) {
  const auto* bt = t.getCanonicalType()->getAs<BuiltinType>();
  if (bt == nullptr) return fail("floating constant of type " + t.getAsString());
  // SLV-137: an infinity is the compiler's own constant, which the provers
  // read as the value; C has no literal for it.
  if (v.isInfinity() && (bt->getKind() == BuiltinType::Float || bt->getKind() == BuiltinType::Double)) {
    std::string inf = bt->getKind() == BuiltinType::Float ? "__builtin_inff()" : "__builtin_inf()";
    return v.isNegative() ? "(-" + inf + ")" : inf;
  }
  char buf[64];
  const char* suffix = "";
  if (bt->getKind() == BuiltinType::Float) {
    std::snprintf(buf, sizeof buf, "%.9g", static_cast<double>(v.convertToFloat()));
    suffix = "f";
  } else if (bt->getKind() == BuiltinType::Double) {
    std::snprintf(buf, sizeof buf, "%.17g", v.convertToDouble());
  } else {
    return fail("floating constant of type " + t.getAsString());
  }
  std::string s = buf;
  if (s.find_first_of("ni") != std::string::npos) return fail("non-finite constant");
  if (s.find_first_of(".e") == std::string::npos) s += ".0";
  s += suffix;
  return s.front() == '-' ? "(" + s + ")" : s;
}

Text Translator::constant(const APValue& v, QualType t) {
  if (v.isInt()) return intLiteral(v.getInt(), t);
  if (v.isFloat()) return floatLiteral(v.getFloat(), t);
  // SLV-44: en konstant tabell (STN-75), också av structar.
  if (v.isArray()) {
    const ConstantArrayType* at = ctx_.getAsConstantArrayType(t);
    if (at == nullptr) return fail("constant of type " + t.getAsString() + " is not supported");
    TRY(ct, cType(t));
    std::string parts;
    for (unsigned k = 0; k < v.getArraySize(); ++k) {
      const APValue& el = k < v.getArrayInitializedElts() ? v.getArrayInitializedElt(k) : v.getArrayFiller();
      TRY(x, constant(el, at->getElementType()));
      parts += (parts.empty() ? "" : ", ") + x;
    }
    return "(" + ct + "){{" + parts + "}}";
  }
  // SLV-198: what current() gave; its numbers are unknown in the model.
  if (v.isStruct() && isSourceLocation(t)) return sourceLocationValue();
  if (v.isStruct() && isOrdering(t)) {  // std::strong_ordering::less m.fl. (SLV-60)
    if (v.getStructNumFields() != 1 || !v.getStructField(0).isInt())
      return fail("constant of type " + t.getAsString() + " is not supported");
    return "((signed char)" + llvm::toString(v.getStructField(0).getInt(), 10) + ")";
  }
  if (v.isStruct() && chronoInfo(t)) return chronoConstantValue(v, t);  // SLV-232
  if (v.isStruct() && stdArraySpec(t) != nullptr) {
    const ConstantArrayType* at = ownedArray(t);
    if (at == nullptr || v.getStructNumFields() != 1) return fail("constant of type " + t.getAsString() + " is not supported");
    return constant(v.getStructField(0), QualType(at, 0));
  }
  // SLV-45: a constexpr table can contain views of string literals.
  // Match the pointer and count by kind, independent of their order.
  // A slice must never silently turn into the entire literal.
  if (v.isStruct() && viewSpec(t) && v.getStructNumBases() == 0 && v.getStructNumFields() == 2) {
    unsigned ptr = v.getStructField(0).isLValue() ? 0 : 1;
    const auto& data = v.getStructField(ptr);
    const auto& size = v.getStructField(1 - ptr);
    if (data.isLValue() && size.isInt() && data.getLValueOffset().isZero()) {
      const auto* base = data.getLValueBase().dyn_cast<const Expr*>();
      const auto* lit = dyn_cast_or_null<StringLiteral>(base);
      if (lit && lit->isOrdinary() && lit->getBytes().size() == size.getInt().getLimitedValue() &&
          !lit->getBytes().contains('\0'))
        return viewLiteral(t, *lit);
    }
  }
  if (v.isStruct()) {
    const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition() || v.getStructNumBases() != 0 || pork::library::systemDeclaration(*rd))
      return fail("constant of type " + t.getAsString() + " is not supported");
    TRY(ct, cType(t));
    std::string parts;
    unsigned k = 0;
    for (const FieldDecl* f : rd->getDefinition()->fields()) {
      if (f->isUnnamedBitField()) {  // SLV-87: finns inte i C-structen
        ++k;
        continue;
      }
      TRY(x, constant(v.getStructField(k++), f->getType()));
      parts += (parts.empty() ? "" : ", ") + x;
    }
    return "(" + ct + "){" + parts + "}";
  }
  return fail("constant of type " + t.getAsString() + " is not supported");
}

// --- Uttryck --------------------------------------------------------------
namespace {
// The locals of a function body that hide a parameter or a local of an
// enclosing scope, with a name of their own (varName).
struct HidingWalk {
  std::vector<std::vector<std::string>> scopes;
  std::map<const VarDecl*, std::string>& out;
  unsigned count = 0;

  bool visible(llvm::StringRef n) const {
    for (const auto& sc : scopes)
      for (const auto& v : sc)
        if (v == n) return true;
    return false;
  }
  void declare(const VarDecl* vd) {
    if (vd->getName().empty()) return;
    if (vd->isLocalVarDecl() && visible(vd->getName()))
      out[vd] = "pork_l" + std::to_string(count++) + "_" + vd->getName().str();
    scopes.back().push_back(vd->getName().str());
  }
  void params(const FunctionDecl& fd) {
    for (const ParmVarDecl* p : fd.parameters())
      if (!p->getName().empty()) scopes.back().push_back(p->getName().str());
  }
  void walk(const Stmt* s) {
    if (s == nullptr) return;
    if (const auto* ds = dyn_cast<DeclStmt>(s)) {
      for (const Decl* d : ds->decls())
        if (const auto* vd = dyn_cast<VarDecl>(d)) {
          walk(vd->getInit());
          declare(vd);
        }
      return;
    }
    if (const auto* le = dyn_cast<LambdaExpr>(s)) {
      for (const Expr* init : le->capture_inits()) walk(init);
      scopes.emplace_back();
      for (const LambdaCapture& cap : le->captures())
        if (cap.capturesVariable())
          if (const auto* vd = dyn_cast<VarDecl>(cap.getCapturedVar()); vd != nullptr && vd->isInitCapture())
            scopes.back().push_back(vd->getName().str());
      if (const CXXMethodDecl* op = le->getCallOperator()) params(*op);
      walk(le->getBody());
      scopes.pop_back();
      return;
    }
    bool scope = isa<CompoundStmt, ForStmt, IfStmt, WhileStmt, SwitchStmt, CXXForRangeStmt, CXXCatchStmt>(s);
    if (scope) scopes.emplace_back();
    if (const auto* c = dyn_cast<CXXCatchStmt>(s); c != nullptr && c->getExceptionDecl() != nullptr)
      declare(c->getExceptionDecl());
    if (const auto* f = dyn_cast<CXXForRangeStmt>(s)) {
      walk(f->getInit());
      walk(f->getRangeInit());
      declare(f->getLoopVariable());
      walk(f->getBody());
    } else {
      for (const Stmt* k : s->children()) walk(k);
    }
    if (scope) scopes.pop_back();
  }
};
}  // namespace

void Translator::findHidingLocals(const FunctionDecl& fd, std::map<const VarDecl*, std::string>& out) {
  HidingWalk w{{{}}, out};
  w.params(fd);
  w.walk(fd.getBody());
}

// The object of a static member (`S{10 / x}.n`, `make().f()`) is evaluated
// although the member does not use it ([expr.ref]): its translation, or
// nothing when it is a variable or `this`.
std::optional<Text> Translator::onceObject(const Expr* object, const std::string& what, QualType type,
                                           const std::function<Text()>& call) {
  if (object == nullptr || isPath(object) || isThis(object) || object == boundObject_.first) return std::nullopt;
  if (!object->IgnoreImplicit()->isPRValue() || object->getType()->isPointerType())
    return fail(what + " on the result of a call or an assignment (not translated yet)");
  TRY(v, expr(object));
  TRY(ct, cType(type.getNonReferenceType().getUnqualifiedType()));
  std::string name = "pork_once" + std::to_string(++loops_);
  auto saved = boundObject_;
  boundObject_ = {object, name};
  Text r = call();
  boundObject_ = saved;
  if (!r) return r;
  return "({ " + ct + " " + name + " = " + v + "; " + *r + "; })";
}

std::optional<Text> Translator::evaluatedObject(const MemberExpr& m) {
  const Expr* b = m.getBase()->IgnoreParenImpCasts();
  if (isa<DeclRefExpr, CXXThisExpr>(b)) return std::nullopt;
  return expr(m.getBase());
}

std::string Translator::varName(const VarDecl& vd, unsigned index) {
  std::string n = vd.getNameAsString();
  // An unnamed parameter by its own index, in the signature and in the
  // body alike: the body of a defaulted `friend bool operator==(const P&,
  // const P&)` reads both (SLV-59).
  if (const auto* pv = dyn_cast<ParmVarDecl>(&vd); n.empty() && pv != nullptr) index = pv->getFunctionScopeIndex();
  if (n.empty()) n = "pork_p" + std::to_string(index);
  // The translation names its own variables `pork_...` and the object of a
  // method `self`: a variable of the program with such a name gets the
  // prefix `pork_u_`, which no name of the translation has, so it neither
  // hides one (`double pork_cv = pork_cv;`) nor is declared twice.
  else if (n.starts_with("pork_") || n == "self")
    n = "pork_u_" + n;
  // A local variable in an inner block with the name of a parameter or of
  // an enclosing local hides it in C as in C++: from the postcondition,
  // invariant and unchanged checks written at a return there, which name
  // the parameters, and from the address of a captured variable passed at a
  // lambda call there. Such a local gets its own name in C,
  // `pork_l<k>_<name>`.
  if (vd.isLocalVarDecl()) {
    const DeclContext* dc = vd.getParentFunctionOrMethod();
    const FunctionDecl* outer = nullptr;
    while (const auto* fd = dyn_cast_or_null<FunctionDecl>(dc)) {
      outer = fd;
      const auto* md = dyn_cast<CXXMethodDecl>(fd);
      if (md == nullptr || !md->getParent()->isLambda()) break;
      dc = md->getParent()->getDeclContext();
      while (dc != nullptr && !isa<FunctionDecl>(dc) && !dc->isFileContext()) dc = dc->getParent();
    }
    if (outer != nullptr) {
      auto [it, fresh] = hidingLocals_.try_emplace(outer);
      if (fresh) findHidingLocals(*outer, it->second);
      if (auto h = it->second.find(&vd); h != it->second.end()) return h->second;
    }
    return n;
  }
  // SLV-107: ett utvidgat parameterpaket (`T... t`) ger flera parametrar
  // med samma namn; i C får de sitt index.
  if (const auto* pv = dyn_cast<ParmVarDecl>(&vd); pv != nullptr && !n.starts_with("pork_p"))
    if (const auto* fd = dyn_cast_or_null<FunctionDecl>(pv->getDeclContext()))
      for (const ParmVarDecl* other : fd->parameters())
        if (other != pv && other->getName() == pv->getName())
          return n + "_pork" + std::to_string(pv->getFunctionScopeIndex());
  return n;
}

bool Translator::isThis(const Expr* e) {
  e = strip(e);
  if (isa<CXXThisExpr>(e)) return true;
  const auto* u = dyn_cast<UnaryOperator>(e);
  return u != nullptr && u->getOpcode() == UO_Deref && isa<CXXThisExpr>(strip(u->getSubExpr()));
}

static bool twiceIsOnce(const Expr* e);

Text Translator::expr(const Expr* e) {
  if (exitResult_ && e == exitResult_) return exitValue_;
  if (!exprOverrides_.empty())  // SLV-254: the place of a union update in C
    if (auto it = exprOverrides_.find(e); it != exprOverrides_.end()) return it->second;
  if (e != nullptr && !ctx_.getLangOpts().CPlusPlus)
    if (auto u = cUnionUpdate(e)) return *u;
  // An expression can introduce long double without declaring a local
  // or using it in a signature, for example in a cast inside a comparison.
  if (e != nullptr && e->getType().getCanonicalType()->isSpecificBuiltinType(BuiltinType::LongDouble))
    if (auto type = cType(e->getType()); !type) return type;
  // STN-20, andra stycket: en `++`, `--`, `=` eller `op=` inne i ett uttryck
  // får en markör. Översättningen får inte skriva den två gånger (en
  // kontroll och en åtkomst med samma text): då ändras variabeln två
  // gånger. run() kräver att varje markör står exakt en gång.
  if (e != nullptr)  // SLV-152
    if (std::optional<Text> in = inputExpression(e)) return *in;
  if (e != nullptr)
    if (std::optional<Text> q = streamStateQuery(e)) return *q;
  if (e != nullptr)  // SLV-155
    if (std::optional<Text> q = streamMemberCall(e)) return *q;
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->isIncrementDecrementOp() && !atStatementLevel(e))
    return markedSideEffect(e);
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->isAssignmentOp() && !atStatementLevel(e))
    return markedSideEffect(e);
  return unmarkedExpr(e);
}

Text Translator::markedSideEffect(const Expr* e) {
  TRY(t, unmarkedExpr(e));
  std::string m = "/*pork_se" + std::to_string(++sideEffectMarks_) + "*/";
  issuedMarks_.push_back(m);
  return "(" + m + t + ")";
}

// Står e som en egen sats (värdet används inte): `i++;`, steget i for,
// en grens enda sats. Inte i en initierare, ett returvärde eller ett villkor.
bool Translator::atStatementLevel(const Expr* e) const {
  const Stmt* at = e;
  for (;;) {
    DynTypedNodeList ps = ctx_.getParentMapContext().getParents(*at);
    if (ps.empty()) return false;
    const Stmt* up = ps[0].get<Stmt>();
    if (up == nullptr) return false;  // en initierare (VarDecl)
    if (isa<ParenExpr, FullExpr>(up)) {
      at = up;
      continue;
    }
    if (const auto* c = dyn_cast<CStyleCastExpr>(up); c != nullptr && c->getCastKind() == CK_ToVoid) {
      at = up;
      continue;
    }
    if (isa<CompoundStmt, CaseStmt, DefaultStmt, LabelStmt>(up)) return true;
    if (const auto* f = dyn_cast<ForStmt>(up)) return f->getInc() == at || f->getBody() == at;
    if (const auto* i = dyn_cast<IfStmt>(up)) return i->getThen() == at || i->getElse() == at;
    if (const auto* w = dyn_cast<WhileStmt>(up)) return w->getBody() == at;
    if (const auto* d = dyn_cast<DoStmt>(up)) return d->getBody() == at;
    if (const auto* b = dyn_cast<BinaryOperator>(up); b != nullptr && b->getOpcode() == BO_Comma) {
      at = up;  // en kommakedja på satsnivå (STN-18)
      continue;
    }
    return false;
  }
}

// SLV-108: ett värde som kastas (en sats som bara är ett uttryck, (void)x,
// vänsterledet i a, b, argumenten i en utskrift). Frama-C tar bort ett
// uttryck utan sidoeffekt innan Eva ser det (`(void)(w * h);` blir en tom
// sats), och då larmar Eva inte för spill eller division med noll i det. En
// lokal med uttrycket som initierare står kvar, och cbmc och ESBMC bevisar
// samma sak i den. Tilldelningar, ++/-- och void står kvar ändå; en array
// kan inte initiera en lokal. Ett anrop står kvar: i C är det ett anrop
// (egen funktion, kontrakt) eller en std-modell vars kontroller är anrop
// (`__CPROVER_assert` blir `pork_eva_check` för Eva) och vars ändringar är
// sidoeffekter; i C är modellen ibland void (`s += "x"`, `ranges::sort`),
// som inte kan initiera en lokal. Ett bitfält får inte stå i __typeof__: + 0 befordrar det till int,
// som inte kan spilla.
bool Translator::keepsItself(const Expr* e) {
  if (e->getType()->isVoidType() || e->getType()->isArrayType()) return true;
  const Expr* x = e->IgnoreParens();
  if (const auto* fe = dyn_cast<FullExpr>(x)) x = fe->getSubExpr()->IgnoreParens();
  // A call that gives back an object to destroy (std::for_each's function).
  if (const auto* bt = dyn_cast<CXXBindTemporaryExpr>(x)) x = bt->getSubExpr()->IgnoreParens();
  if (const auto* b = dyn_cast<BinaryOperator>(x)) return b->isAssignmentOp();
  if (const auto* u = dyn_cast<UnaryOperator>(x)) return u->isIncrementDecrementOp();
  if (isa<CallExpr>(x)) return true;
  return false;
}

std::string Translator::discarded(const Expr* e, const std::string& t) {
  if (keepsItself(e)) return "((void)(" + t + "))";
  std::string d = "pork_dv" + std::to_string(++loops_);
  std::string type = e->refersToBitField() ? "__typeof__((" + t + ") + 0)" : "__typeof__((" + t + "))";
  return "({ " + type + " " + d + " = (" + t + "); (void)" + d + "; })";
}

Text Translator::unmarkedExpr(const Expr* e) {
  if (!caught_.empty())
    if (std::optional<Text> t = caughtObject(e)) return *t;
  // vector<bool>: proxyn är elementet (se VectorBool.hpp).
  if (const Expr* el = bitRead(e)) return expr(el);
  if (auto [el, x] = bitWrite(e); el != nullptr) {
    TRY(l, expr(el));
    TRY(r, expr(x));
    return "(" + l + " = " + r + ")";
  }
  if (auto r = viewIterExpr(e)) return *r;  // SLV-48
  if (const auto* rw = dyn_cast<CXXRewrittenBinaryOperator>(e)) {
    if (auto r = iterRelational(*rw)) return *r;  // SLV-48
    if (auto r = seqRelational(*rw)) return *r;
    if (auto r = arrayRelational(*rw)) return *r;
    if (auto r = tupleRelational(*rw)) return *r;
    if (auto r = vocabularyOrder(*rw)) return *r;
    return expr(rw->getSemanticForm());  // a != b -> !(a == b)
  }  // a != b -> !(a == b)
  if (const auto* p = dyn_cast<ParenExpr>(e)) {
    TRY(x, expr(p->getSubExpr()));
    return "(" + x + ")";
  }
  if (std::optional<Text> v = simdExpr(e)) return *v;  // SLV-255
  // SLV-242: an allocation or release Stone accepted for a local owner.
  if (const auto* n = dyn_cast<CXXNewExpr>(e); n && localOwned(n)) return localNew(*n);
  if (const auto* d = dyn_cast<CXXDeleteExpr>(e); d && localOwned(d)) return localDelete(*d);
  if (const auto* d = dyn_cast<CXXDeleteExpr>(e)) {  // SLV-75: delete f (T utan egen destruktor)
    // SLV-75: `delete o.release();` destroys the value o handed over.
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(d->getArgument()->IgnoreParenImpCasts());
        !d->isArrayForm() && mc != nullptr && mc->getMethodDecl() != nullptr && releasedField(*mc->getMethodDecl())) {
      const FieldDecl* rf = releasedField(*mc->getMethodDecl());
      TRY(owned, ownedStruct(*rf));
      TRY(x, releaseConsumed(d->getArgument()));
      std::string tmp = "pork_rel" + std::to_string(++loops_);
      TRY(destroy, ownedDestruction(rf->getType()->getPointeeType().getUnqualifiedType(), tmp));
      return "({ " + owned + " " + tmp + " = " + x + "; " + (destroy.empty() ? "" : destroy + "; ") + "(void)0; })";
    }
    const FieldDecl* f = owningField(d->getArgument());
    if (f == nullptr || d->isArrayForm() != (arrayLength(*f) != nullptr)) return fail("delete-expression");
    TRY(x, expr(d->getArgument()));
    TRY(destroy, ownedDestruction(f->getType()->getPointeeType().getUnqualifiedType(), x));  // SLV-77
    return "(" + (destroy.empty() ? "" : destroy + ", ") + x + ".has = 0, (void)0)";
  }
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) return expr(w->getSubExpr());
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return expr(m->getSubExpr());
  if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) return expr(b->getSubExpr());
  if (const auto* s = dyn_cast<SubstNonTypeTemplateParmExpr>(e)) return expr(s->getReplacement());
  if (const auto* d = dyn_cast<CXXDefaultArgExpr>(e)) return expr(d->getExpr());
  if (const auto* d = dyn_cast<CXXDefaultInitExpr>(e)) return expr(d->getExpr());
  if (const auto* c = dyn_cast<ConstantExpr>(e)) {
    if (c->hasAPValueResult()) return constant(c->getAPValueResult(), c->getType());
    return expr(c->getSubExpr());
  }
  if (const auto* c = dyn_cast<CastExpr>(e)) return castExpr(*c);
  if (const auto* u = dyn_cast<UnaryExprOrTypeTraitExpr>(e)) {  // sizeof/alignof: värdet (Stone kräver konstant)
    std::optional<llvm::APSInt> v = u->getIntegerConstantExpr(ctx_);
    if (!v) return fail("sizeof/alignof that is not a constant");
    return intLiteral(*v, u->getType());
  }
  if (const auto* i = dyn_cast<IntegerLiteral>(e)) return intLiteral(llvm::APSInt(i->getValue(), i->getType()->isUnsignedIntegerType()), i->getType());
  if (const auto* f = dyn_cast<FloatingLiteral>(e)) return floatLiteral(f->getValue(), f->getType());
  if (const auto* b = dyn_cast<CXXBoolLiteralExpr>(e)) return std::string(b->getValue() ? "1" : "0");
  if (isa<CXXNullPtrLiteralExpr>(e)) return std::string("0");
  // SLV-187: a braced list made into a std::initializer_list argument is
  // its length and a C array of exactly its elements, a compound literal
  // that lives as long as the call needs it ([dcl.init.list]/5-6).
  if (const auto* sl = dyn_cast<CXXStdInitializerListExpr>(e); sl != nullptr && initListSpec(sl->getType()) != nullptr) {
    const auto* il = dyn_cast<InitListExpr>(sl->getSubExpr()->IgnoreImplicit());
    if (il == nullptr) return fail("std::initializer_list not made from a list (not translated yet)");
    TRY(ct, cType(sl->getType().getUnqualifiedType()));
    TRY(et, cType(initListSpec(sl->getType())->getTemplateArgs()[0].getAsType()));
    const unsigned n = il->getNumInits();
    if (n == 0) return "((" + ct + "){0ul, 0})";
    std::string elems;
    for (unsigned k = 0; k < n; ++k) {
      TRY(x, expr(il->getInit(k)));
      elems += (k == 0 ? "" : ", ") + x;
    }
    return "((" + ct + "){" + std::to_string(n) + "ul, (const " + et + "[" + std::to_string(n) + "]){" + elems + "}})";
  }
  if (const auto* c = dyn_cast<CharacterLiteral>(e)) return std::to_string(c->getValue());
  if (const auto* d = dyn_cast<DeclRefExpr>(e)) return declRef(*d);
  if (const auto* m = dyn_cast<MemberExpr>(e)) return member(*m);
  if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
    if (const auto* f = owningField(a->getBase()); f && arrayLength(*f)) {
      TRY(o, expr(a->getBase()->IgnoreParenImpCasts()));
      TRY(index, expr(a->getIdx()));
      const std::string ix = "pork_index" + std::to_string(++loops_);
      const std::string storage = "(" + o + ")";
      return "(*({ unsigned long " + ix + " = " + index + "; " +
             check(storage + ".has && " + ix + " < " + storage + ".size && " + ix + " < " + arrayCap(),
                   "owning array index must be below its length") +
             "; &" + storage + ".data[" + ix + " < " + arrayCap() + " ? " + ix + " : 0]; }))";
    }
    return subscript(*a);
  }
  if (const auto* u = dyn_cast<UnaryOperator>(e)) return unary(*u);
  if (const auto* b = dyn_cast<BinaryOperator>(e)) {
    // `std::get_if<T>(&v) != nullptr`: v holds T ([variant.get]).
    if (b->isEqualityOp()) {
      const Expr* l = b->getLHS()->IgnoreParenImpCasts();
      const Expr* r = b->getRHS()->IgnoreParenImpCasts();
      if (l->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull) == Expr::NPCK_NotNull) std::swap(l, r);
      if (l->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull) != Expr::NPCK_NotNull)
        if (auto t = getIfTest(r)) {
          if (!*t) return *t;
          return std::string(b->getOpcode() == BO_EQ ? "!" : "") + **t;
        }
    }
    if (auto t = arrayIterBinary(*b)) return *t;  // SLV-134
    if (b->getOpcode() == BO_Cmp && isOrdering(b->getType()) && b->getLHS()->getType()->isIntegralOrEnumerationType() &&
        b->getRHS()->getType()->isIntegralOrEnumerationType()) {  // SLV-60
      TRY(ct, cType(b->getLHS()->getType()));
      TRY(x, expr(b->getLHS()));
      TRY(y, expr(b->getRHS()));
      std::string k = std::to_string(++loops_);
      std::string l = "pork_ql" + k, r = "pork_qr" + k;
      return "({ " + ct + " " + l + " = " + x + "; " + ct + " " + r + " = " + y + "; (signed char)(" + l + " < " + r +
             " ? -1 : " + l + " > " + r + " ? 1 : 0); })";
    }
    if (b->getOpcode() == BO_Cmp || b->isPtrMemOp())
      return fail(std::string("operator ") + b->getOpcodeStr().str());
    // Stone godtar att en pekare (lånevärde) flyttas; i C är get_if-pekaren
    // bunden till sin dolda lokal, så det översätts inte (än).
    if (auto r = functionPointerAssign(*b)) return *r;  // SLV-160
    if (b->isAssignmentOp() && b->getLHS()->getType()->isPointerType() &&
        !(b->getOpcode() == BO_Assign && owningField(b->getLHS()) != nullptr)) {  // SLV-75 nedan
      const auto* dr = dyn_cast<DeclRefExpr>(strip(b->getLHS()));
      const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      const FieldDecl* of = b->getOpcode() == BO_Assign ? observedPointerRead(b->getLHS()) : nullptr;
      if (of != nullptr) {  // SLV-201
        TRY(l, expr(b->getLHS()));
        TRY(r, observedPointerValue(*of, b->getRHS()));
        return "(" + l + " = " + r + ")";
      }
      if (vd == nullptr || !observing_.contains(vd)) return fail("assignment to a pointer");
    }
    // SLV-75: ett ägande fält jämfört med null, eller tilldelat.
    // SLV-165: `dynamic_cast<D*>(p) == nullptr` and `!= nullptr`.
    if (b->isEqualityOp()) {
      const Expr* l = b->getLHS()->IgnoreParenImpCasts();
      const Expr* r = b->getRHS()->IgnoreParenImpCasts();
      if (isa<CXXDynamicCastExpr>(r)) std::swap(l, r);
      if (const auto* dc = dyn_cast<CXXDynamicCastExpr>(l);
          dc != nullptr && r->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull) != Expr::NPCK_NotNull) {
        TRY(t, dynamicCastTest(*dc));
        return std::string(b->getOpcode() == BO_EQ ? "!" : "") + t;
      }

    }
    if (b->isEqualityOp() && (owningField(b->getLHS()) != nullptr || owningField(b->getRHS()) != nullptr)) {
      const Expr* f = owningField(b->getLHS()) != nullptr ? b->getLHS() : b->getRHS();
      const Expr* other = f == b->getLHS() ? b->getRHS() : b->getLHS();
      if (other->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull) == Expr::NPCK_NotNull)
        return fail("comparison of an owning field with a pointer");
      TRY(x, expr(f));
      return std::string(b->getOpcode() == BO_EQ ? "!" : "") + "(" + x + ").has";
    }
    if (b->getOpcode() == BO_Assign) {
      if (const FieldDecl* f = owningField(b->getLHS())) {
        TRY(l, expr(b->getLHS()));
        TRY(r, ownedValue(*f, b->getRHS()));
        return "(" + l + " = " + r + ")";
      }
    }
    // SLV-201: an observing pointer field against null. Against another
    // pointer it is not translated: the model's inputs are objects of
    // their own, the caller's may be one.
    if (b->isComparisonOp() &&
        (observedPointerRead(b->getLHS()) != nullptr || observedPointerRead(b->getRHS()) != nullptr)) {
      const Expr* f = observedPointerRead(b->getLHS()) != nullptr ? b->getLHS() : b->getRHS();
      const Expr* other = f == b->getLHS() ? b->getRHS() : b->getLHS();
      if (!b->isEqualityOp() || !nullConstant(other))
        return fail("comparison of the pointer member '" + observedPointerRead(f)->getNameAsString() +
                    "' with another pointer (not translated: the model's objects are separate)");
      TRY(x, expr(f));
      return "(" + x + (b->getOpcode() == BO_EQ ? " == 0)" : " != 0)");
    }
    // SLV-117: a pointer member against null.
    if (b->isEqualityOp() && (unusedPointerRead(b->getLHS()) != nullptr || unusedPointerRead(b->getRHS()) != nullptr)) {
      const Expr* f = unusedPointerRead(b->getLHS()) != nullptr ? b->getLHS() : b->getRHS();
      const Expr* other = f == b->getLHS() ? b->getRHS() : b->getLHS();
      if (!nullConstant(other)) return unusedPointerUse(*unusedPointerRead(f));
      TRY(id, unusedPointerId(f));
      return "(" + id + (b->getOpcode() == BO_EQ ? " == 0)" : " != 0)");
    }
    if (b->isEqualityOp())  // from_chars_result::ptr against S.data() + k
      if (auto r = fromCharsPtrCompare(*b)) return *r;
    if (inContract_ && self_ == Self::pointer && fd_.getReturnType()->isLValueReferenceType() &&
        returnsOwnClass(fd_)) {
      if (const auto* p = postIdentityOperand(*b); p && (overrides_.contains(p) || pointers_.contains(p))) {
        const auto* arg = isa<CXXThisExpr>(b->getLHS()->IgnoreParenImpCasts()) ? b->getRHS() : b->getLHS();
        TRY(source, expr(arg->IgnoreParenImpCasts()));
        return "(" + selfPointer() + (b->getOpcode() == BO_EQ ? " == " : " != ") + source + ")";
      }
    }
    // A validated guard may skip a transfer or return early on self.
    if (const auto* m = dyn_cast<CXXMethodDecl>(&fd_); m && b->isEqualityOp() &&
        m->getNumParams() == 1 && owning_.sanctioned(b) &&
        owning_detail::selfComparison(b, *m->getParamDecl(0), b->getOpcode())) {
      const auto* arg = isa<CXXThisExpr>(b->getLHS()->IgnoreParenImpCasts()) ? b->getRHS() : b->getLHS();
      TRY(source, expr(arg));
      return "(" + selfPointer() + (b->getOpcode() == BO_EQ ? " == " : " != ") + source + ")";
    }
    // SLV-50: bara jämförelse med null; två objekt är aldrig samma i beviset.
    if (b->isEqualityOp() && b->getLHS()->getType()->isPointerType() &&
        b->getLHS()->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull) == Expr::NPCK_NotNull &&
        b->getRHS()->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull) == Expr::NPCK_NotNull)
      return fail("pointer comparison");
    if (b->getOpcode() == BO_Assign)
      if (auto s = unionStore(b->getLHS(), b->getRHS())) return *s;  // SLV-254
    TRY(l, compared(*b, b->getLHS()));
    TRY(r, compared(*b, b->getRHS()));
    const auto op = b->getOpcode();
    const bool product = op == BO_Mul || op == BO_MulAssign;
    if (product || op == BO_Div || op == BO_Rem || op == BO_DivAssign || op == BO_RemAssign) {
      const auto* compound = dyn_cast<CompoundAssignOperator>(b);
      const auto type = compound ? compound->getComputationResultType() : b->getType();
      if (type->isIntegerType()) {
        if (product) {
          // SLV-192: a product of two values that the inputs choose
          if (!b->getRHS()->getIntegerConstantExpr(ctx_) && !b->getLHS()->getIntegerConstantExpr(ctx_) &&
              !simpleFactor(b->getLHS(), ctx_) && !simpleFactor(b->getRHS(), ctx_))
            if (unsigned line = ctx_.getSourceManager().getPresumedLineNumber(
                    ctx_.getSourceManager().getExpansionLoc(b->getOperatorLoc()));
                line != 0)
              out_.openProducts.insert("the product at line " + std::to_string(line));
          if (type->isUnsignedIntegerType() && !b->getRHS()->getIntegerConstantExpr(ctx_) &&
              !b->getLHS()->getIntegerConstantExpr(ctx_))
            out_.comparison.variableArithmetic = true;
        } else if (auto divisor = b->getRHS()->getIntegerConstantExpr(ctx_)) {
          // APInt::abs treats the top bit as a sign even for an unsigned APSInt.
          if (divisor->isNegative()) *divisor = -*divisor;
          if (*divisor != 0 && !divisor->isPowerOf2()) out_.comparison.constantDivision = true;
        } else {
          out_.comparison.variableArithmetic = true;
        }
      } else if (type->isRealFloatingType() && (product || op == BO_Div || op == BO_DivAssign) &&
                 !b->getLHS()->isEvaluatable(ctx_) && !b->getRHS()->isEvaluatable(ctx_)) {
        // SLV-192: name the operation without attributing the timeout to it.
        if (unsigned line = ctx_.getSourceManager().getPresumedLineNumber(
                ctx_.getSourceManager().getExpansionLoc(b->getOperatorLoc()));
            line != 0)
          out_.openFloatOperations.insert(std::string("the floating-point ") +
                                          (product ? "multiplication" : "division") +
                                          " at line " + std::to_string(line));
      }
    }
    // [expr.ass]/1: the right operand of every assignment is sequenced
    // before the left; C leaves them unsequenced. When the right side may
    // change something (`v[1] = clear_and_seven(v)`), it runs first, into a
    // local, and the left side's address and checks come after.
    if (b->isAssignmentOp() && !effectFree(b->getRHS())) {
      TRY(rt, cType(b->getRHS()->getType()));
      std::string k = "pork_ar" + std::to_string(++loops_);
      std::string done = "(" + l + " " + b->getOpcodeStr().str() + " " + k + ")";
      std::string product;
      if (auto zero = zeroTimesInfinity(*b, l, k)) {
        if (!effectFree(b->getLHS())) return fail("a floating-point *= whose both sides have effects");
        product = *zero + "; ";
      }
      if (const auto* ca = dyn_cast<CompoundAssignOperator>(b))
        if (auto narrowed = narrowCompound(*ca, l, k)) {
          if (!*narrowed) return *narrowed;
          done = **narrowed;
        }
      return "({ " + rt + " " + k + " = " + r + "; " + product + done + "; })";
    }
    // SLV-196: the product of a zero and an infinity.
    if (auto zero = zeroTimesInfinity(*b, l, r)) {
      // Operands that only read are written twice, which keeps the
      // prover's own text of the product; a long operand, as a product
      // that has its own check, goes into a local instead.
      if (twiceIsOnce(b->getLHS()) && twiceIsOnce(b->getRHS()) &&
          (b->isAssignmentOp() || l.size() + r.size() <= 200)) {
        std::string done = "(" + l + " " + b->getOpcodeStr().str() + " " + r + ")";
        if (const auto* ca = dyn_cast<CompoundAssignOperator>(b))
          if (auto narrowed = narrowCompound(*ca, l, r)) {
            if (!*narrowed) return *narrowed;
            done = **narrowed;
          }
        return "({ " + *zero + "; " + done + "; })";
      }
      if (b->isAssignmentOp()) return fail("a floating-point *= on a place with effects");
      TRY(ft, cType(b->getType()));
      std::string n = std::to_string(++loops_);
      std::string pl = "pork_ml" + n, pr = "pork_mr" + n;
      return "({ " + ft + " " + pl + " = " + l + "; " + ft + " " + pr + " = " + r + "; " +
             *zeroTimesInfinity(*b, pl, pr) + "; (" + pl + " * " + pr + "); })";
    }
    if (auto shifted = signedShiftLeft(*b, l, r)) return *shifted;
    if (auto guarded = assumedArith(*b, l, r)) return *guarded;
    if (const auto* ca = dyn_cast<CompoundAssignOperator>(b))
      if (auto narrowed = narrowCompound(*ca, l, r)) return *narrowed;
    if (b->getOpcode() == BO_Comma) return "(" + discarded(b->getLHS(), l) + ", " + r + ")";  // SLV-108
    return "(" + l + " " + b->getOpcodeStr().str() + " " + r + ")";
  }
  if (const auto* c = dyn_cast<ConditionalOperator>(e)) {
    TRY(k, expr(c->getCond()));
    // SLV-43, STN-220: a throw-expression branch is a run-time error, as a
    // throw statement outside a try block: the proof shows it is not
    // reached. Its value (of the other branch's type) is never used.
    auto branch = [&](const Expr* x) -> Text {
      const auto* te = dyn_cast<CXXThrowExpr>(x->IgnoreParens());
      if (te == nullptr) return expr(x);
      if (!tries_.empty()) return fail("throw-expression inside a try block");
      std::string type = "an exception";
      if (const Expr* op = te->getSubExpr())
        if (const CXXRecordDecl* rd = op->getType()->getAsCXXRecordDecl()) type = rd->getQualifiedNameAsString();
      if (!c->getType()->isScalarType()) return fail("throw-expression in a ?: that is not a number");
      // An lvalue ?: only when it is read, not as a place.
      if (c->isGLValue()) {
        auto parents = ctx_.getParents(*c);
        const auto* read = parents.size() == 1 ? parents[0].get<ImplicitCastExpr>() : nullptr;
        if (read == nullptr || read->getCastKind() != CK_LValueToRValue)
          return fail("throw-expression in a ?: used as a place");
      }
      TRY(ct, cType(c->getType()));
      return Text("({ " + escapeCheck(*te, type) + " __CPROVER_assume(0); " +
                  nondet(ct) + "; })");
    };
    TRY(a, branch(c->getTrueExpr()));
    TRY(b, branch(c->getFalseExpr()));
    // For esbmc, a value whose branch computes (`p && p->n ? 100 / p->n :
    // 0`) is an `if` into a temporary: esbmc checks an operation inside a
    // branch of `?:` outside the condition's guard (a read through the
    // tested pointer becomes a null dereference), and an `if` keeps the
    // guard. cbmc and the prepasses get the `?:` (choiceAsIf).
    if (options_.choiceAsIf && !c->isGLValue() && c->getType()->isScalarType() &&
        (computes(c->getTrueExpr()) || computes(c->getFalseExpr()))) {
      TRY(ct, cType(c->getType()));
      const std::string t = "pork_cv" + std::to_string(++loops_);
      return Text("({ " + ct + " " + t + "; if (" + k + ") " + t + " = " + a + "; else " + t + " = " + b + "; " + t +
                  "; })");
    }
    return "(" + k + " ? " + a + " : " + b + ")";
  }
  if (const auto* ce = dyn_cast<CallExpr>(e)) {
    // A static member function called through an object (`S{10 / x}.f()`):
    // the object expression is evaluated first, then the call.
    if (const auto* me = dyn_cast<MemberExpr>(ce->getCallee()->IgnoreParenImpCasts()))
      if (const auto* md = dyn_cast<CXXMethodDecl>(me->getMemberDecl()); md != nullptr && md->isStatic())
        if (std::optional<Text> object = evaluatedObject(*me)) {
          if (!*object) return *object;
          TRY(r, call(*ce));
          return "({ (void)(" + **object + "); " + r + "; })";
        }
    return call(*ce);
  }
  // [dcl.fct.def.general]: __func__ is a static array in the enclosing
  // function. Clang supplies its initializer, including in instantiations.
  if (const auto* name = dyn_cast<PredefinedExpr>(e); name && name->getIdentKind() == PredefinedIdentKind::Func)
    if (const auto* lit = name->getFunctionName(); lit && lit->isOrdinary())
      return literalArray(*lit, returnOf_);
  // STN-29: an ordinary string literal is an array of its characters and the
  // terminator ([lex.string]): the array's struct, in a compound literal.
  if (const auto* lit = dyn_cast<StringLiteral>(e); lit != nullptr && lit->isOrdinary()) return literalArray(*lit);
  if (const auto* c = dyn_cast<CXXConstructExpr>(e)) return construct(*c);
  if (const auto* i = dyn_cast<InitListExpr>(e)) return initList(*i);
  // SLV-200: `(struct S){...}` (STN-260) is its list, already a compound
  // literal in C. Stone rejects its address, so it is only read.
  if (const auto* cl = dyn_cast<CompoundLiteralExpr>(e);
      cl != nullptr && cl->getType()->getAsRecordDecl() != nullptr &&
      !isa<CXXRecordDecl>(cl->getType()->getAsRecordDecl()) && !cl->getType()->isUnionType())
    if (const auto* i = dyn_cast<InitListExpr>(cl->getInitializer())) return initList(*i);
  if (const auto* pl = dyn_cast<CXXParenListInitExpr>(e)) return parenListInit(*pl);
  if (isa<ImplicitValueInitExpr>(e)) return zero(e->getType());
  // SLV-107: `int()`, `T()` för en skalär: värdeinitiering, alltså noll.
  if (isa<CXXScalarValueInitExpr>(e)) return zero(e->getType());
  if (isa<UnaryExprOrTypeTraitExpr, SizeOfPackExpr, RequiresExpr, CXXNoexceptExpr>(e)) {
    Expr::EvalResult r;
    if (e->EvaluateAsInt(r, ctx_)) return intLiteral(r.Val.getInt(), e->getType());
  }
  return fail("expression " + quotedSource(e->getSourceRange()) + " at " + where(e->getBeginLoc()) +
              " is not supported (" + e->getStmtClassName() + ")");
}

// STN-29: `"ab"` as an object of its array type `const char[3]`: the
// characters and the terminator, also a NUL inside the literal. It has
// static storage ([lex.string]/9), so a pointer into it stays valid after
// the block: one constant object per literal text.
// For __func__, each function owns a separate array even when overloads
// or template specializations have the same spelling.
Text Translator::literalArray(const StringLiteral& lit, const FunctionDecl* owner) {
  TRY(t, cType(lit.getType()));
  std::string data;
  uint64_t hash = 14695981039346656037ull;  // FNV-1a over the bytes
  for (char ch : lit.getBytes()) {
    data += std::to_string(static_cast<int>(static_cast<signed char>(ch))) + ", ";
    hash = (hash ^ static_cast<unsigned char>(ch)) * 1099511628211ull;
  }
  std::string name = owner ? "pork_func_" + cFunctionName(*owner)
                           : "pork_lit_" + std::to_string(lit.getLength()) + "_" + llvm::utohexstr(hash);
  out_.decls.emplace_back("lit:" + name, "static const " + t + " " + name + " = {{" + data + "0}};\n");
  return name;
}

Text Translator::castExpr(const CastExpr& c) {
  if (auto u = cUnionRead(c)) return *u;  // SLV-254
  const Expr* sub = c.getSubExpr();
  switch (c.getCastKind()) {
    case CK_LValueToRValue:
    case CK_NoOp:
    case CK_ConstructorConversion:
    case CK_UserDefinedConversion:  // anropet (konstruktor/konverteringsfunktion) ligger under
      return expr(sub);
    case CK_IntegralCast:
      if (const auto* ed = unfixedEnum(c.getType()); ed != nullptr && !constantInEnum(*sub, *ed)) {
        TRY(x, expr(sub));
        return intToEnum(sub->getType(), c.getType(), *ed, x);
      }
      if (options_.strict && !fits(sub->getType(), c.getType()) && !constantFits(*sub, c.getType())) {
        TRY(x, expr(sub));
        return intToInt(sub->getType(), c.getType(), x);
      }
      // SLV-121: an implicit conversion is checked in every Silver run; an
      // explicit one (static_cast, also the implicit node clang
      // puts inside it) only with --silver-strict. So is a constant that
      // does not fit: `unsigned all = -1;` means that, whatever the input.
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(&c);
          ic != nullptr && !ic->isPartOfExplicitCast() && !sub->isIntegerConstantExpr(ctx_) &&
          !fits(sub->getType(), c.getType()) && !indexCheckedBySize(*ic)) {
        TRY(x, expr(sub));
        return implicitIntToInt(sub->getType(), c.getType(), x);
      }
      [[fallthrough]];
    case CK_FloatingCast:
      if (c.getCastKind() == CK_FloatingCast) {
        TRY(x, expr(sub));
        return floatCast(sub->getType(), c.getType(), x, sub);
      }
      [[fallthrough]];
    case CK_IntegralToFloating:
      if (c.getCastKind() == CK_IntegralToFloating && c.getType()->isSpecificBuiltinType(BuiltinType::Float) &&
          sub->getType()->isUnsignedIntegerOrEnumerationType() && ctx_.getIntWidth(sub->getType()) == 128) {
        TRY(f, cType(sub->getType()));
        TRY(x, expr(sub));
        // FLT_MAX is (2^24 - 1) * 2^104. Check before rounding to float.
        return checkedConversion(f, "float", x, "pork_cv <= ((unsigned __int128)0xffffff << 104)",
                                 "floating-point conversion overflow");
      }
      [[fallthrough]];
    case CK_IntegralToBoolean:
    case CK_FloatingToBoolean: {
      TRY(t, cType(c.getType()));
      TRY(x, expr(sub));
      return "((" + t + ")" + x + ")";
    }
    case CK_PointerToBoolean: {
      if (const auto* dc = dyn_cast<CXXDynamicCastExpr>(sub->IgnoreParenImpCasts()))  // SLV-165
        return dynamicCastTest(*dc);
      if (auto t = getIfTest(sub)) return *t;
      if (unusedPointerRead(sub) != nullptr) {
        TRY(id, unusedPointerId(sub));
        return "(" + id + " != 0)";
      }
      TRY(x, expr(sub));
      if (owningField(sub) != nullptr) return "(" + x + ").has";
      if (!vlaPointee(sub->getType()).isNull()) return "((" + x + ").data != 0)";  // STN-254
      return "(" + x + " != 0)";
    }
    case CK_BitCast: {
      // STN-18: C's NULL converted to another pointer type: the null pointer.
      if (!ctx_.getLangOpts().CPlusPlus && cNullPointer(sub)) return std::string("0");
      // STN-254: `&b` for `const T (*a)[n]`: {N, the elements of b}, or
      // another such pointer as it is (with const added).
      // Stone accepts no other bit cast (Checker: STN-254), so neither
      // fallback is reached from a Stone function; it fails as before.
      if (!vlaPointerCast(c)) return fail(std::string("cast ") + c.getCastKindName() + " is not supported");
      TRY(to, vlaStruct(vlaPointee(c.getType())));
      TRY(x, expr(sub));
      std::string v = "pork_vc" + std::to_string(++loops_);
      if (QualType from = vlaPointee(sub->getType()); !from.isNull()) {
        TRY(ft, vlaStruct(from));
        return "({ " + ft + " " + v + " = " + x + "; (" + to + "){" + v + ".size, " + v + ".data}; })";
      }
      const ConstantArrayType* at = ctx_.getAsConstantArrayType(sub->getType()->getPointeeType());
      if (at == nullptr) return fail(std::string("cast ") + c.getCastKindName() + " is not supported");
      TRY(pt, pointerCType(sub->getType()));
      std::string n = llvm::toString(at->getSize(), 10, false) + "ul";
      return "({ " + pt + v + " = " + x + "; (" + to + "){" + v + " ? " + n + " : 0ul, " + v + " ? &" + v + "->v[0] : 0}; })";
    }
    case CK_NullToPointer: {
      if (QualType e = vlaPointee(c.getType()); !e.isNull()) {  // STN-254
        TRY(to, vlaStruct(e));
        return "((" + to + "){0ul, 0})";
      }
      // SLV-25: a std::nullptr_t value from an expression (`std::get<
      // std::nullptr_t>(v) == nullptr`) is evaluated for its checks; the
      // value is the null pointer.
      const Expr* s = sub->IgnoreParens();
      if (isa<CXXNullPtrLiteralExpr, GNUNullExpr, IntegerLiteral>(s) || !sub->getType()->isNullPtrType()) return std::string("0");
      if (c.getType()->isPointerType())
        return fail("a std::nullptr_t value converted to a pointer (not translated yet)");
      TRY(x, expr(sub));
      return "((void)(" + x + "), 0)";
    }
    case CK_ToVoid: {
      TRY(x, expr(sub));
      return discarded(sub, x);
    }
    case CK_FloatingToIntegral: {
      TRY(x, expr(sub));
      return floatToInt(sub->getType(), c.getType(), x);
    }
    case CK_DerivedToBase:
    case CK_UncheckedDerivedToBase:
      return baseCopy(c, *sub);
    case CK_Dynamic:  // SLV-165: only a test for null is translated
      return fail("dynamic_cast used other than in a test for null (not translated yet)");
    case CK_BaseToDerived: {
      // SLV-164: *this (or this) in a method of a CRTP base, whose self is
      // the D object (Stone: every B is a D).
      const Expr* s = sub->IgnoreParenImpCasts();
      bool pointer = isa<CXXThisExpr>(s);
      const auto* md = dyn_cast<CXXMethodDecl>(&fd_);
      const CXXRecordDecl* d = md != nullptr && returnOf_ == &fd_ ? crtpDerived(*md) : nullptr;
      QualType to = c.getType()->isPointerType() ? c.getType()->getPointeeType() : c.getType();
      if (const auto* u = dyn_cast<UnaryOperator>(s); u != nullptr && u->getOpcode() == UO_Deref)
        s = u->getSubExpr()->IgnoreParenImpCasts();
      if (d == nullptr || !isa<CXXThisExpr>(s) || self_ == Self::none || to->getAsCXXRecordDecl() == nullptr ||
          to->getAsCXXRecordDecl()->getCanonicalDecl() != d->getCanonicalDecl())
        return fail(std::string("cast ") + c.getCastKindName() + " is not supported");
      if (pointer) return selfPointer();
      return selfIsPointer() ? "(*" + selfName_ + ")" : selfName_;
    }
    case CK_ArrayToPointerDecay: {
      // STN-170: a char array read as a C string by std (`s == a`,
      // std::string_view(a)): a pointer to its first element. A read past
      // the array is a finding, as for any pointer into it.
      const ConstantArrayType* at = ctx_.getAsConstantArrayType(sub->getType());
      if (at == nullptr || !at->getElementType()->isCharType())
        return fail(std::string("cast ") + c.getCastKindName() + " is not supported");
      // The array of each branch of a ?: (`(c ? "ab" : "cd")`): cbmc 6.11
      // fails an invariant on the array member of a struct value that a ?:
      // gives, `(c ? x : y).v`, so the member is taken in each branch.
      std::function<Text(const Expr*)> data = [&](const Expr* e) -> Text {
        e = e->IgnoreParens();
        if (const auto* co = dyn_cast<ConditionalOperator>(e)) {
          TRY(k, expr(co->getCond()));
          TRY(a, data(co->getTrueExpr()));
          TRY(b, data(co->getFalseExpr()));
          return "(" + k + " ? " + a + " : " + b + ")";
        }
        TRY(x, expr(e));
        return "(" + x + ").v";
      };
      return data(sub);
    }
    default:
      return fail(std::string("cast ") + c.getCastKindName() + " is not supported");
  }
}

// SLV-46: en härledd klass som const-bas (`const Base&`-argument, objektet i
// en const-metod, slicing `Base b = d;`) är en kopia av basdelen, fält för
// fält ur den platta structen (allFields): `const T&` är redan ett värde i C.
// En icke-const bas som argument eller objekt i ett anrop (SLV-46): en
// temporär B med basdelen före anropet, som skrivs tillbaka efter det
// (call). En pekare in i den härledda structen vore en konvertering mellan
// olika structtyper, som inte är exakt C (SLV-2).
// With pointee, c converts a pointer and the result is the value of the
// base part it points to (the object of a const method, which is a value in
// C).
Text Translator::baseCopy(const CastExpr& c, const Expr& sub, bool constTarget, bool pointee) {
  bool pointer = c.getType()->isPointerType();
  QualType baseType = pointer ? c.getType()->getPointeeType() : c.getType();
  const CXXRecordDecl* base = baseType->getAsCXXRecordDecl();
  if (base == nullptr || !base->hasDefinition()) return fail("conversion to an incomplete base class");
  if ((pointer || c.isGLValue()) && !baseType.isConstQualified() && !constTarget)
    return basePart(c, sub, pointer);
  if (pointer && !pointee) return fail("conversion to a pointer to the const base class " + recordName(*base));
  TRY(bt, cType(baseType.getUnqualifiedType()));
  QualType derived = pointer ? sub.getType()->getPointeeType() : sub.getType();
  TRY(dt, cType(derived.getUnqualifiedType()));
  std::string x;
  if (pointer && isThis(&sub)) {
    x = selfValue();
  } else {
    TRY(e, expr(&sub));
    x = pointer ? "(*" + e + ")" : e;
  }
  std::vector<const FieldDecl*> fields = allFields(*base->getDefinition());
  if (fields.empty()) return "(" + discarded(&sub, x) + ", (" + bt + "){0})";
  std::string t = "pork_db" + std::to_string(++loops_), init;
  for (const FieldDecl* f : fields) {
    if (!init.empty()) init += ", ";
    init += "." + f->getNameAsString() + " = " + t + "." + f->getNameAsString();
  }
  return "({ " + dt + " " + t + " = " + x + "; (" + bt + "){" + init + "}; })";
}

// SLV-46: a derived object as a non-const base in a call: a temporary B
// with the fields of the base part, declared before the call and written
// back to the derived object after it. The same program as long as the call
// reaches the derived object no other way, which Stone's aliasing rule
// (STN-53) ensures. The value is the temporary (its address for `pointer`).
Text Translator::basePart(const CastExpr& c, const Expr& sub, bool pointer) {
  QualType baseType = pointer ? c.getType()->getPointeeType() : c.getType();
  const CXXRecordDecl* base = baseType->getAsCXXRecordDecl();
  // A polymorphic base (an interface): a call through it dispatches to the
  // derived class, which may change the derived part the copy leaves out.
  if (base->getDefinition()->isPolymorphic())
    return fail("conversion to the non-const base class " + recordName(*base) + " (not translated yet)");
  if (baseParts_ == nullptr)
    return fail("conversion to the non-const base class " + recordName(*base) + " outside a call (not translated yet)");
  QualType derived = pointer ? sub.getType()->getPointeeType() : sub.getType();
  TRY(bt, cType(baseType.getUnqualifiedType()));
  TRY(dt, cType(derived.getUnqualifiedType()));
  TRY(px, pointer ? (isThis(&sub) ? address(&sub) : expr(&sub)) : address(&sub));
  std::string k = std::to_string(++loops_);
  std::string p = "pork_dp" + k, t = "pork_bp" + k, init, back;
  for (const FieldDecl* f : allFields(*base->getDefinition())) {
    std::string n = f->getNameAsString();
    init += (init.empty() ? "" : ", ") + ("." + n + " = " + p + "->" + n);
    back += p + "->" + n + " = " + t + "." + n + "; ";
  }
  baseParts_->push_back({dt + " *" + p + " = " + px + "; " + bt + " " + t + " = (" + bt + "){" + init + "}; ", back});
  return pointer ? "(&" + t + ")" : t;
}

// Heltalskonstant (t.ex. 1 i `x - 1` med unsigned long x) vars värde ryms i
// `to`: ingen kontroll behövs.
bool Translator::constantFits(const Expr& e, QualType to) const {
  std::optional<llvm::APSInt> v = e.getIntegerConstantExpr(ctx_);
  if (!v) return false;
  unsigned bits = ctx_.getIntWidth(to);
  bool targetSigned = to->isSignedIntegerOrEnumerationType();
  llvm::APSInt lo = llvm::APSInt::getMinValue(bits, !targetSigned), hi = llvm::APSInt::getMaxValue(bits, !targetSigned);
  return llvm::APSInt::compareValues(*v, lo) >= 0 && llvm::APSInt::compareValues(*v, hi) <= 0;
}

// En enum utan fast underliggande typ: bara värdena i dess intervall finns
// (det minsta bitfältet som rymmer alla uppräknade värden). Att konvertera
// ett annat värde till den är odefinierat ([expr.static.cast]).
const EnumDecl* Translator::unfixedEnum(QualType t) {
  const auto* et = t.getCanonicalType()->getAs<EnumType>();
  const EnumDecl* ed = et != nullptr ? et->getDecl()->getDefinition() : nullptr;
  return ed != nullptr && !ed->isFixed() ? ed : nullptr;
}

// Intervallet [lo, hi) för en enum utan fast typ ([dcl.enum]/8), som clangs
// EnumDecl::getValueRange men i long long. nullopt om gränserna inte ryms.
std::optional<std::pair<long long, long long>> Translator::enumRange(const EnumDecl& ed) {
  unsigned neg = ed.getNumNegativeBits(), pos = ed.getNumPositiveBits();
  unsigned exp = neg != 0 ? std::max(neg, pos + 1) - 1 : pos;
  if (exp > 62) return std::nullopt;
  long long hi = 1LL << exp;
  return std::pair{neg != 0 ? -hi : 0LL, hi};
}

bool Translator::constantInEnum(const Expr& e, const EnumDecl& ed) const {
  std::optional<llvm::APSInt> v = e.getIntegerConstantExpr(ctx_);
  auto range = enumRange(ed);
  if (!v || !range) return false;
  if (v->isSigned() ? v->getSignificantBits() > 64 : v->getActiveBits() > 63) return false;
  return v->getExtValue() >= range->first && v->getExtValue() < range->second;
}

Text Translator::intToEnum(QualType from, QualType to, const EnumDecl& ed, const std::string& x) {
  TRY(f, cType(from));
  TRY(t, cType(to));
  auto range = enumRange(ed);
  if (!range) return fail("conversion to an enum whose values do not fit in long long");
  if (ctx_.getIntWidth(from) > 64) {
    std::string cond = "pork_cv < " + std::to_string(range->second) + "LL";
    if (from->isSignedIntegerOrEnumerationType())
      cond += " && pork_cv >= " + std::to_string(range->first) + "LL";
    return checkedConversion(f, t, x, cond, "conversion to enum out of range");
  }
  std::string cond = "(long long)pork_cv >= " + std::to_string(range->first) + "LL && (long long)pork_cv < " +
                     std::to_string(range->second) + "LL";
  if (!from->isSignedIntegerOrEnumerationType())  // stora unsigned-värden blir negativa i long long
    cond = "(unsigned long long)pork_cv < 9223372036854775808ULL && " + cond;
  return checkedConversion(f, t, x, cond, "conversion to enum out of range");
}

// Ryms alla värden av heltalstypen `from` i `to`?
bool Translator::fits(QualType from, QualType to) const {
  unsigned fb = ctx_.getIntWidth(from), tb = ctx_.getIntWidth(to);
  bool fs = from->isSignedIntegerOrEnumerationType(), ts = to->isSignedIntegerOrEnumerationType();
  if (fs == ts) return fb <= tb;
  if (!fs) return fb < tb;  // unsigned -> signed: måste vara strikt bredare
  return false;             // signed -> unsigned: negativa värden ryms aldrig
}

// Kontrollerad konvertering av x till `to`: ett GNU statement expression vid
// användningen, så att assertionen får källraden (#line), inte en hjälpfunktions.
// `cond` är villkoret över pork_cv, värdet av x i typen `f`.
Text Translator::checkedConversion(const std::string& f, const std::string& t, const std::string& x,
                       const std::string& cond, const char* message) {
  return "({ " + f + " pork_cv = " + x + "; __CPROVER_assert(" + cond + ", \"" + message +
         "\"); (" + t + ")pork_cv; })";
}

// SLV-18: integer arithmetic in a postcondition that a caller assumes. The
// result there is arbitrary until the assumption, and the prover checks the
// arithmetic of an assumption too (overflow, division, shift), so an
// arbitrary result would fail it, though the function's proof showed the
// same arithmetic defined at every return. The operation is guarded: that it
// is defined is assumed first (PORK_ASSUMED), in C that cannot overflow,
// so the operation after it always passes the prover's check. Float
// arithmetic is not guarded: whether it overflows shows only in its result.
// An expression that reads places and computes, without a call, an
// assignment or a step: evaluating it twice gives the same value.
static bool twiceIsOnce(const Expr* e) {
  e = e->IgnoreParenImpCasts();
  if (isa<DeclRefExpr, IntegerLiteral, FloatingLiteral, CharacterLiteral, CXXBoolLiteralExpr, CXXThisExpr>(e))
    return true;
  if (const auto* m = dyn_cast<MemberExpr>(e)) return twiceIsOnce(m->getBase());
  if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) return twiceIsOnce(a->getBase()) && twiceIsOnce(a->getIdx());
  if (const auto* c = dyn_cast<CastExpr>(e)) return twiceIsOnce(c->getSubExpr());
  if (const auto* u = dyn_cast<UnaryOperator>(e)) return !u->isIncrementDecrementOp() && twiceIsOnce(u->getSubExpr());
  if (const auto* b = dyn_cast<BinaryOperator>(e))
    return !b->isAssignmentOp() && b->getOpcode() != BO_Comma && twiceIsOnce(b->getLHS()) && twiceIsOnce(b->getRHS());
  return false;
}

// SLV-196: a floating-point product is a NaN when one operand is zero and
// the other an infinity. The prover's NaN check sees the infinity on the
// left; this is the check for a zero on the left and an infinity on the
// right, as an assertion before the product. A right operand that is a
// finite constant and a left operand that is a constant other than zero
// need none.
std::optional<std::string> Translator::zeroTimesInfinity(const BinaryOperator& b, const std::string& l,
                                                         const std::string& r) {
  if (b.getOpcode() != BO_Mul && b.getOpcode() != BO_MulAssign) return std::nullopt;
  const auto* compound = dyn_cast<CompoundAssignOperator>(&b);
  QualType type = compound ? compound->getComputationResultType() : b.getType();
  const auto* bt = type.getCanonicalType()->getAs<BuiltinType>();
  if (bt == nullptr || !type->isRealFloatingType()) return std::nullopt;
  const char* isinf = bt->getKind() == BuiltinType::Float    ? "__CPROVER_isinff"
                      : bt->getKind() == BuiltinType::Double ? "__CPROVER_isinfd"
                                                             : "__CPROVER_isinfld";
  Expr::EvalResult v;
  if (b.getRHS()->EvaluateAsRValue(v, ctx_) && !v.HasSideEffects && v.Val.isFloat() && v.Val.getFloat().isFinite())
    return std::nullopt;
  if (b.getRHS()->EvaluateAsRValue(v, ctx_) && !v.HasSideEffects && v.Val.isInt()) return std::nullopt;
  if (b.getLHS()->EvaluateAsRValue(v, ctx_) && !v.HasSideEffects &&
      ((v.Val.isFloat() && !v.Val.getFloat().isZero()) || (v.Val.isInt() && v.Val.getInt() != 0)))
    return std::nullopt;
  auto ct = cType(type);
  if (!ct) return std::nullopt;
  // The product as the source has it, on one line.
  std::string shown;
  for (char c : sourceText(b))
    if (!std::isspace(static_cast<unsigned char>(c))) shown += c;
    else if (!shown.empty() && shown.back() != ' ') shown += ' ';
  if (shown.empty() || shown.size() > 120) shown = "a product";
  return "__CPROVER_assert(!((" + *ct + ")(" + l + ") == 0 && " + isinf + "((" + *ct + ")(" + r + "))), " +
         quoted("NaN on * in " + shown) + ")";
}

std::optional<Text> Translator::assumedArith(const BinaryOperator& b, const std::string& l, const std::string& r) {
  if (!assumedPost_) return std::nullopt;
  BinaryOperatorKind op = b.getOpcode();
  QualType t = b.getType();
  if (!t->isIntegerType() || t->isBooleanType()) return std::nullopt;
  bool shift = op == BO_Shl || op == BO_Shr;
  bool divides = op == BO_Div || op == BO_Rem;
  if (!shift && !divides && op != BO_Add && op != BO_Sub && op != BO_Mul) return std::nullopt;
  bool sgn = t->isSignedIntegerType();
  if (!sgn && !shift && !divides && !options_.strict) return std::nullopt;  // wraps (SLV-29)
  auto ta = cType(b.getLHS()->getType());
  auto tb = cType(b.getRHS()->getType());
  if (!ta) return Text(std::unexpected(ta.error()));
  if (!tb) return Text(std::unexpected(tb.error()));
  unsigned w = ctx_.getIntWidth(t);
  std::string mx = w == 128 ? (sgn ? "((__int128)(~(unsigned __int128)0 >> 1))" : "(~(unsigned __int128)0)")
                            : llvm::toString(llvm::APSInt::getMaxValue(w, !sgn), 10) + (sgn ? "LL" : "ULL");
  std::string mn = sgn ? "(-" + mx + " - 1)" : "0ULL";
  std::string k = std::to_string(++loops_);
  std::string A = "pork_ga" + k, B = "pork_gb" + k;
  std::string cond;
  switch (op) {
    case BO_Add: cond = sgn ? "(" + B + " >= 0 ? " + A + " <= " + mx + " - " + B + " : " + A + " >= " + mn + " - " + B + ")"
                            : A + " <= " + mx + " - " + B;
      break;
    case BO_Sub: cond = sgn ? "(" + B + " >= 0 ? " + A + " >= " + mn + " + " + B + " : " + A + " <= " + mx + " + " + B + ")"
                            : A + " >= " + B;
      break;
    case BO_Mul:
      cond = sgn ? "(" + A + " > 0 ? (" + B + " > 0 ? " + A + " <= " + mx + " / " + B + " : " + B + " >= " + mn + " / " + A +
                       ") : (" + B + " > 0 ? " + A + " >= " + mn + " / " + B + " : (" + A + " == 0 || " + B + " >= " + mx +
                       " / " + A + ")))"
                 : "(" + B + " == 0 || " + A + " <= " + mx + " / " + B + ")";
      break;
    case BO_Div:
    case BO_Rem: cond = B + " != 0" + (sgn ? " && !(" + A + " == " + mn + " && " + B + " == -1)" : std::string());
      break;
    default: {  // a shift: the distance, and for a signed left operand of << (not C++20) no overflow
      cond = B + " >= 0 && " + B + " < " + std::to_string(w);
      if (op == BO_Shl && sgn) cond += " && " + A + " >= 0 && " + A + " <= (" + mx + " >> " + B + ")";
    }
  }
  return Text("({ " + *ta + " " + A + " = " + l + "; " + *tb + " " + B + " = " + r + "; PORK_ASSUMED(" + cond +
              ", \"\"); (" + A + " " + b.getOpcodeStr().str() + " " + B + "); })");
}

// -x on a signed integer in an assumed postcondition (assumedArith).
std::optional<Text> Translator::assumedNegation(const UnaryOperator& u, const std::string& x) {
  QualType t = u.getType();
  if (!assumedPost_ || u.getOpcode() != UO_Minus || !t->isSignedIntegerType()) return std::nullopt;
  auto ct = cType(t);
  if (!ct) return Text(std::unexpected(ct.error()));
  std::string mx = ctx_.getIntWidth(t) == 128 ? "((__int128)(~(unsigned __int128)0 >> 1))"
      : llvm::toString(llvm::APSInt::getMaxValue(ctx_.getIntWidth(t), false), 10) + "LL";
  std::string A = "pork_ga" + std::to_string(++loops_);
  return Text("({ " + *ct + " " + A + " = " + x + "; PORK_ASSUMED(" + A + " != (-" + mx + " - 1), \"\"); (-" + A +
              "); })");
}

// SLV-115: an operand of a relational comparison that the usual arithmetic
// conversions turn from signed into unsigned (`u < i`, `k < v.size()` with an
// int k). Defined in C++, but a negative value compares as a large unsigned
// one, so `-1 < 1u` is false. Equality is left alone (`x == -1` names the
// maximum value on purpose). It comes before the general check of implicit
// conversions (SLV-121), which would otherwise give a less precise finding.
Text Translator::compared(const BinaryOperator& b, const Expr* operand) {
  const auto* ic = dyn_cast<ImplicitCastExpr>(operand);
  if (!b.isRelationalOp() || ic == nullptr || ic->getCastKind() != CK_IntegralCast)
    return expr(operand);
  const Expr* sub = ic->getSubExpr();
  if (!ic->getType()->isUnsignedIntegerType() || !sub->getType()->isSignedIntegerOrEnumerationType() ||
      constantFits(*sub, ic->getType()))
    return expr(operand);
  TRY(f, cType(sub->getType()));
  TRY(t, cType(ic->getType()));
  TRY(x, expr(sub));
  return checkedConversion(f, t, x, "pork_cv >= 0LL",
                           "signed operand of a comparison with unsigned is negative");
}

// --silver-strict: heltal -> heltal som kan tappa värdet (definierat eller
// implementationsdefinierat i C++, men fel värde).
Text Translator::intToInt(QualType from, QualType to, const std::string& x) {
  TRY(f, cType(from));
  TRY(t, cType(to));
  // fits() är falsk, så källan är signed och målet smalare eller unsigned,
  // eller källan unsigned och målet inte bredare.
  unsigned bits = ctx_.getIntWidth(to);
  bool targetSigned = to->isSignedIntegerOrEnumerationType();
  // Compare before narrowing. A negative signed source must also be
  // rejected when the unsigned destination is wider.
  bool sourceSigned = from->isSignedIntegerOrEnumerationType();
  std::string cond;
  if (sourceSigned && !targetSigned) cond = "pork_cv >= 0";
  if (sourceSigned && targetSigned) {
    TRY(lo, intLiteral(llvm::APSInt::getMinValue(bits, false), to));
    cond = "pork_cv >= " + lo;
  }
  if (targetSigned || ctx_.getIntWidth(from) > bits) {
    TRY(hi, intLiteral(llvm::APSInt::getMaxValue(bits, !targetSigned), to));
    if (!cond.empty()) cond += " && ";
    cond += "pork_cv <= " + hi;
  }
  return checkedConversion(f, t, x, cond, "integer conversion out of range");
}

bool Translator::indexCheckedBySize(const ImplicitCastExpr& ic) const {
  QualType from = ic.getSubExpr()->getType().getCanonicalType(), to = ic.getType().getCanonicalType();
  return checkedIndex_.contains(&ic) && from->isSignedIntegerType() && to->isUnsignedIntegerType() &&
         ctx_.getIntWidth(to) >= ctx_.getIntWidth(from);
}

bool Translator::isByte(QualType t) const {
  t = t.getCanonicalType();
  return (t->isCharType() || t->isChar8Type()) && ctx_.getIntWidth(t) == 8;
}

Text Translator::implicitIntToInt(QualType from, QualType to, const std::string& x) {
  if (!isByte(to)) return intToInt(from, to, x);
  TRY(t, cType(to));
  if (isByte(from)) return "((" + t + ")" + x + ")";
  TRY(f, cType(from));
  std::string cond = from->isSignedIntegerOrEnumerationType()
                         ? "pork_cv >= -128LL && pork_cv <= 255LL"
                         : "pork_cv <= 255ULL";
  return checkedConversion(f, t, x, cond, "integer conversion out of range");
}

// Ett smalare flyttal (double -> float): ett ändligt värde utanför målets
// intervall är odefinierat ([conv.double]); i C blir det ±inf (SLV-9).
Text Translator::narrowFloat(QualType from, QualType to, const std::string& x) {
  TRY(f, cType(from));
  TRY(t, cType(to));
  const auto* bt = to.getCanonicalType()->getAs<BuiltinType>();
  const char* sfx = bt == nullptr                                  ? nullptr
                    : bt->getKind() == BuiltinType::Float          ? "f"
                    : bt->getKind() == BuiltinType::Double         ? "d"
                                                                   : nullptr;
  if (sfx == nullptr) return fail("floating-point conversion to " + to.getAsString());
  return checkedConversion(f, t, x, std::string("!__CPROVER_isinf") + sfx + "((" + t + ")pork_cv)",
                           "floating-point conversion overflow");
}

// SLV-212: a conversion between float and double. The provers turn a NaN
// into the target's one NaN and drop its sign, which the conversion keeps
// natively ([conv.fpprom], [conv.double], IEEE 754): a NaN converts to a
// NaN chosen freely instead, so no claim on its sign is proved. A
// constant that is not a NaN converts as before.
Text Translator::floatCast(QualType from, QualType to, const std::string& x, const Expr* source) {
  from = from.getCanonicalType().getUnqualifiedType();
  to = to.getCanonicalType().getUnqualifiedType();
  const bool narrow = ctx_.getFloatingTypeOrder(to, from) < 0;
  Expr::EvalResult r;
  if (source != nullptr && !source->isValueDependent() && source->EvaluateAsRValue(r, ctx_) && !r.HasSideEffects &&
      r.Val.isFloat() && !r.Val.getFloat().isNaN()) {
    if (narrow) return narrowFloat(from, to, x);
    TRY(t, cType(to));
    return "((" + t + ")" + x + ")";
  }
  TRY(f, cType(from));
  TRY(t, cType(to));
  std::string k = std::to_string(++loops_);
  std::string s = "pork_fcs" + k, d = "pork_fcd" + k;
  std::string conv = "((" + t + ")" + s + ")";
  if (narrow) {
    TRY(n, narrowFloat(from, to, s));
    conv = n;
  }
  return "({ " + f + " " + s + " = " + x + "; " + t + " " + d + " = " + conv + "; if (" + s + " != " + s + ") { " +
         d + " = " + nondet(t) + "; __CPROVER_assume(" + d + " != " + d + "); } " + d + "; })";
}

// Flyttal -> heltal är odefinierat om värdet inte ryms.
Text Translator::floatToInt(QualType from, QualType to, const std::string& x) {
  TRY(f, cType(from));
  TRY(t, cType(to));
  if (to->isBooleanType()) return fail("float to bool via integral cast");
  unsigned bits = ctx_.getIntWidth(to);
  auto pow2 = [](unsigned n) { return llvm::toString(llvm::APInt::getOneBitSet(n + 1, n), 10, false); };
  std::string cond;
  // At -2^127 the next smaller floating-point value is already out of
  // range. Subtracting one would round back to the valid lower endpoint.
  if (bits == 128 && to->isSignedIntegerOrEnumerationType())
    cond = "pork_cv >= -0x1p127 && pork_cv < 0x1p127";
  else if (to->isSignedIntegerOrEnumerationType())
    cond = "(long double)pork_cv > -" + pow2(bits - 1) + ".0L - 1.0L && (long double)pork_cv < " + pow2(bits - 1) + ".0L";
  else
    cond = "(long double)pork_cv > -1.0L && (long double)pork_cv < " + pow2(bits) + ".0L";
  return checkedConversion(f, t, x, cond, "float-to-integer conversion out of range");
}

Text Translator::declRef(const DeclRefExpr& d) {
  const ValueDecl* decl = d.getDecl();
  if (auto it = overrides_.find(decl); it != overrides_.end()) return it->second;
  if (const auto* ec = dyn_cast<EnumConstantDecl>(decl)) return intLiteral(ec->getInitVal(), d.getType());
  // STN-84: en bindning är sitt bindningsuttryck; för en tuple-lik typ
  // std::get<i> på den dolda variabeln (hållarvariabelns initierare).
  if (const auto* bd = dyn_cast<BindingDecl>(decl)) {
    if (const VarDecl* holding = bd->getHoldingVar()) {
      if (holding->getInit() == nullptr) return fail("structured binding '" + bd->getNameAsString() + "'");
      return expr(holding->getInit());
    }
    if (bd->getBinding() == nullptr) return fail("structured binding '" + bd->getNameAsString() + "'");
    return expr(bd->getBinding());
  }
  const auto* vd = dyn_cast<VarDecl>(decl);
  if (vd == nullptr) return fail("reference to " + decl->getNameAsString());
  if (iters_.contains(vd)) return fail("iterator '" + vd->getNameAsString() + "' used as a value (not translated yet)");
  if (arrayIters_.contains(vd))  // SLV-134: only the uses that arrayPosition reads
    return fail("std::array iterator '" + vd->getNameAsString() + "' used as a pointer (not translated yet)");
  if (vd->hasLocalStorage() || staticListArray(*vd)) {
    std::string n = varName(*vd);
    return pointers_.contains(vd) ? "(*" + n + ")" : n;
  }
  return constantVar(*vd);
}

Text Translator::constantVar(const VarDecl& vd) {
  const VarDecl* init = nullptr;
  if (vd.getAnyInitializer(init) != nullptr)
    if (const APValue* v = init->evaluateValue()) return constant(*v, vd.getType());
  return fail("variable '" + vd.getNameAsString() + "' that is not a constant");
}

// from_chars_result, and to_chars_result (SLV-135), which has the same model.
bool Translator::fromCharsResult(QualType t) {
  const auto* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
  return rd != nullptr && (rd->getName() == "from_chars_result" || rd->getName() == "to_chars_result") &&
         library::inStdNamespace(*rd);
}

bool Translator::toCharsResult(QualType t) {
  const auto* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
  return rd != nullptr && rd->getName() == "to_chars_result" && library::inStdNamespace(*rd);
}

bool Translator::isToChars(const FunctionDecl& f) {
  return f.getIdentifier() != nullptr && f.getName() == "to_chars" && library::inStdNamespace(f);
}

// `b.data()` of a local std::array<char, N> (not a reference): b and N.
std::optional<std::pair<const VarDecl*, std::uint64_t>> Translator::charArrayData(const Expr* e) {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(peel(e));
  if (mc == nullptr || mc->getNumArgs() != 0 || !hasName(mc->getMethodDecl(), "data"))
    return std::nullopt;
  QualType ot = mc->getImplicitObjectArgument()->getType().getNonReferenceType().getCanonicalType();
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(ot->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getName() != "array" || !library::inStdNamespace(*spec)) return std::nullopt;
  const TemplateArgumentList& args = spec->getTemplateArgs();
  if (args.size() != 2 || args[0].getKind() != TemplateArgument::Type ||
      args[1].getKind() != TemplateArgument::Integral)
    return std::nullopt;
  QualType el = args[0].getAsType().getCanonicalType();
  if (!el->isSpecificBuiltinType(BuiltinType::Char_S) && !el->isSpecificBuiltinType(BuiltinType::Char_U))
    return std::nullopt;
  const auto* dr = dyn_cast<DeclRefExpr>(peel(mc->getImplicitObjectArgument()));
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || !vd->hasLocalStorage() || vd->getType()->isReferenceType() || isa<ParmVarDecl>(vd))
    return std::nullopt;
  return std::pair{vd, args[1].getAsIntegral().getZExtValue()};
}

// Evaluate an explicit base or format exactly once, even though the
// conversion model leaves the digits unknown. Read the implementation's
// chars_format enumerators rather than assuming a particular encoding.
Text Translator::charsOptions(const CallExpr& call, bool writing) {
  if (call.getNumArgs() == 3 || isa<CXXDefaultArgExpr>(call.getArg(3))) return std::string();
  const Expr* option = call.getArg(3);
  TRY(x, expr(option));
  std::string name = writing ? "std::to_chars" : "std::from_chars";
  std::string v = "pork_option" + std::to_string(++loops_);
  std::string setup = "__typeof__(" + x + ") " + v + " = " + x + "; ";
  std::string condition, requirement;
  if (call.getArg(2)->getType()->isIntegerType()) {
    condition = v + " >= 2 && " + v + " <= 36";
    requirement = "base is between 2 and 36";
  } else {
    const auto* format = option->getType()->getAsEnumDecl();
    if (!format || !hasName(format, "chars_format")) return fail("expected std::chars_format");
    for (const auto* e : format->enumerators()) {
      if (!hasName(e, "general") && !hasName(e, "fixed") && !hasName(e, "scientific") && !hasName(e, "hex")) continue;
      if (!condition.empty()) condition += " || ";
      condition += v + " == " + std::to_string(e->getInitVal().getSExtValue());
    }
    if (condition.empty()) return fail("unknown std::chars_format");
    requirement = "format is a named std::chars_format value";
  }
  return setup + "__CPROVER_assert(" + condition + ", \"precondition of '" + name + "': " + requirement + "\"); ";
}

// Both the write and the later string copy must use the same upper bound.
std::optional<std::uint64_t> Translator::toCharsLength(const CallExpr& call) {
  QualType value = call.getArg(2)->getType().getCanonicalType().getUnqualifiedType();
  if (value->isRealFloatingType()) {
    bool single = value->isSpecificBuiltinType(BuiltinType::Float) && ctx_.getTypeSize(value) == 32;
    bool dbl = value->isSpecificBuiltinType(BuiltinType::Double) && ctx_.getTypeSize(value) == 64;
    if (!single && !dbl) return std::nullopt;
    if (call.getNumArgs() == 3) return single ? 15 : 24;
    // General format uses at most precision significant digits plus
    // a sign, decimal point and e+NNN (or leading fractional zeros).
    if (call.getNumArgs() != 5) return std::nullopt;
    const auto* format = dyn_cast<DeclRefExpr>(call.getArg(3)->IgnoreParenImpCasts());
    auto precision = call.getArg(4)->getIntegerConstantExpr(ctx_);
    if (!format || !isa<EnumConstantDecl>(format->getDecl()) || !hasName(format->getDecl(), "general") ||
        !precision || precision->isNegative() || precision->getLimitedValue() > 17)
      return std::nullopt;
    return std::max<std::uint64_t>(1, precision->getZExtValue()) + 7;
  }
  if (!value->isIntegerType() || call.getNumArgs() > 4) return std::nullopt;
  unsigned base = 10;
  if (call.getNumArgs() == 4 && !isa<CXXDefaultArgExpr>(call.getArg(3))) {
    // A runtime base needs room for the longest possible form (binary).
    auto b = call.getArg(3)->getIntegerConstantExpr(ctx_);
    base = b && b->getLimitedValue() >= 2 && b->getLimitedValue() <= 36 ? b->getZExtValue() : 2;
  }
  unsigned bits = static_cast<unsigned>(ctx_.getTypeSize(value));
  bool sign = value->isSignedIntegerType();
  auto magnitude = sign ? llvm::APInt::getSignedMinValue(bits) : llvm::APInt::getMaxValue(bits);
  std::uint64_t length = sign ? 1 : 0;
  do {
    ++length;
    magnitude = magnitude.udiv(base);
  } while (!magnitude.isZero());
  return length;
}

// SLV-135: `std::to_chars(b.data(), b.data() + b.size(), value)` (or `+ N`),
// b a local std::array<char, N>, value an integer or a float or
// double: the characters are not modelled. On success
// ptr is b.data() + pos with pos in [1, min(N, length)] (toCharsLength);
// otherwise, possible only when length > N, ec is value_too_large and ptr
// is b.data() + N. b's characters are unknown after the call.
std::optional<Text> Translator::toCharsCall(const CallExpr& c, const FunctionDecl& callee) {
  if (!isToChars(callee)) return std::nullopt;
  const char* form = "std::to_chars other than `std::to_chars(b.data(), b.data() + b.size(), value)` into a local "
                     "std::array<char, N>, for an integer or a float or double in shortest or supported general form";
  if (c.getNumArgs() < 3) return Text(fail(form));
  TRY(options, charsOptions(c, true));
  auto b = charArrayData(c.getArg(0));
  if (!b) return Text(fail(form));
  const auto* add = dyn_cast<BinaryOperator>(peel(c.getArg(1)));
  if (add == nullptr || add->getOpcode() != BO_Add) return Text(fail(form));
  auto end = charArrayData(add->getLHS());
  if (!end || end->first != b->first) return Text(fail(form));
  bool whole = false;
  if (const auto* size = dyn_cast<CXXMemberCallExpr>(peel(add->getRHS()));
      size != nullptr && hasName(size->getMethodDecl(), "size")) {
    const auto* dr = dyn_cast<DeclRefExpr>(peel(size->getImplicitObjectArgument()));
    whole = dr != nullptr && dr->getDecl() == b->first;
  } else if (std::optional<llvm::APSInt> k = add->getRHS()->getIntegerConstantExpr(ctx_)) {
    whole = k->getZExtValue() == b->second;
  }
  if (!whole) return Text(fail(form));
  QualType vt = c.getArg(2)->getType().getNonReferenceType().getUnqualifiedType();
  if (vt->isBooleanType() || vt->isAnyCharacterType() || vt->isEnumeralType()) return Text(fail(form));
  std::optional<std::uint64_t> length = toCharsLength(c);
  if (!length) return Text(fail(form));
  auto tooLarge = errcValue(c, "value_too_large");
  if (!tooLarge) return Text(fail("std::errc without value_too_large"));
  TRY(rt, cType(c.getType()));
  TRY(at, cType(b->first->getType()));
  TRY(array, expr(cast<CXXMemberCallExpr>(peel(c.getArg(0)))->getImplicitObjectArgument()));
  TRY(value, expr(c.getArg(2)));
  const std::string n = std::to_string(b->second) + "ul";
  const std::string most = std::to_string(std::min<std::uint64_t>(*length, b->second)) + "ul";
  std::string k = std::to_string(++loops_);
  std::string pos = "pork_tp" + k, ec = "pork_te" + k, v = "pork_tv" + k;
  out_.assumptions.insert("std::to_chars text unknown");
  // value_too_large only when the longest text does not fit
  std::string failed = *length > b->second ? " || (" + ec + " == " + *tooLarge + " && " + pos + " == " + n + ")" : "";
  return Text("({ " + options + "__typeof__(" + value + ") " + v + " = " + value + "; (void)" + v + "; unsigned long " + pos +
              " = " + nondet("unsigned long") + "; int " + ec + " = " + nondet("int") + "; __CPROVER_assume((" + ec +
              " == 0 && " + pos + " >= 1ul && " + pos + " <= " + most + ")" + failed + "); " + array + " = " +
              nondet(at) + "; (" + rt + "){" + pos + ", " + ec + "}; })");
}

// SLV-135: `std::string(b.data(), r.ptr)`, r the result of toCharsCall on
// the same b held in a const variable or a structured binding of one: the
// pos characters of b that it wrote. Nothing when the call has another form.
std::optional<Text> Translator::toCharsString(const CXXConstructExpr& c) {
  if (c.getNumArgs() < 2) return std::nullopt;
  for (unsigned i = 2; i < c.getNumArgs(); ++i)
    if (!isa<CXXDefaultArgExpr>(c.getArg(i))) return std::nullopt;
  auto b = charArrayData(c.getArg(0));
  if (!b) return std::nullopt;
  const MemberExpr* m = dyn_cast<MemberExpr>(peel(c.getArg(1)));
  if (m == nullptr || !toCharsResult(m->getBase()->getType())) {
    const auto* dr = dyn_cast<DeclRefExpr>(peel(c.getArg(1)));
    const auto* bd = dr != nullptr ? dyn_cast<BindingDecl>(dr->getDecl()) : nullptr;
    m = bd != nullptr && bd->getBinding() != nullptr ? ptrOfBinding(bd->getBinding()) : nullptr;
  }
  if (m == nullptr || !toCharsResult(m->getBase()->getType()) || m->getMemberDecl()->getName() != "ptr")
    return std::nullopt;
  const char* form = "std::string(b.data(), r.ptr) other than with r the result of std::to_chars into b, held in a "
                     "const variable";
  const auto* dr = dyn_cast<DeclRefExpr>(peel(m->getBase()));
  const auto* holder = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (holder == nullptr || !holder->getType().isConstQualified() || holder->getInit() == nullptr)
    return Text(fail(form));
  const auto* call = dyn_cast<CallExpr>(stripInit(holder->getInit()));
  const FunctionDecl* callee = call != nullptr ? call->getDirectCallee() : nullptr;
  if (callee == nullptr || !isToChars(*callee) || call->getNumArgs() < 3) return Text(fail(form));
  auto written = charArrayData(call->getArg(0));
  if (!written || written->first != b->first) return Text(fail(form));
  std::optional<std::uint64_t> length = toCharsLength(*call);
  if (!length) return Text(fail(form));
  std::uint64_t most = std::min<std::uint64_t>(*length, b->second);
  if (most > capacity())
    return Text(fail("std::string(b.data(), r.ptr) of up to " + std::to_string(most) +
                     " characters, above --vector-bound + --vector-growth"));
  TRY(st, cType(c.getType()));
  TRY(z, zero(c.getType()));
  TRY(r, expr(m->getBase()));
  TRY(array, expr(cast<CXXMemberCallExpr>(peel(c.getArg(0)))->getImplicitObjectArgument()));
  std::string t = "pork_ts" + std::to_string(++loops_);
  std::string body = "({ " + st + " " + t + " = " + z + "; " + t + ".size = (" + r + ").pos; ";
  // [1, most] by toCharsCall: no loop, one copy per possible character
  for (std::uint64_t i = 0; i < most; ++i)
    body += "if (" + std::to_string(i) + "ul < " + t + ".size) " + t + ".data[" + std::to_string(i) + "] = (" +
            array + ").v[" + std::to_string(i) + "]; ";
  return Text(body + t + "; })");
}

bool Translator::isFromChars(const FunctionDecl& f) {
  return f.getIdentifier() != nullptr && f.getName() == "from_chars" && library::inStdNamespace(f);
}

// `S.data()`: S, a variable of type std::string or std::string_view (const
// or not, a reference or not).
const VarDecl* Translator::dataOf(const Expr* e) {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(peel(e));
  if (mc == nullptr || mc->getNumArgs() != 0 || !hasName(mc->getMethodDecl(), "data"))
    return nullptr;
  QualType ot = mc->getImplicitObjectArgument()->getType().getNonReferenceType().getUnqualifiedType();
  if (stringSpec(ot) == nullptr && viewSpec(ot) == nullptr) return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(peel(mc->getImplicitObjectArgument()));
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  return vd != nullptr && vd->hasLocalStorage() ? vd : nullptr;
}

// `S.data()` (k = nullptr) or `S.data() + k`.
const VarDecl* Translator::dataPlus(const Expr* e, const Expr*& k) {
  k = nullptr;
  if (const VarDecl* v = dataOf(e)) return v;
  const auto* b = dyn_cast<BinaryOperator>(peel(e));
  if (b == nullptr || b->getOpcode() != BO_Add) return nullptr;
  k = b->getRHS();
  return dataOf(b->getLHS());
}

// S cannot change in the function: its type is const, or every use of it
// reads (a const member function, a copy, a value read). Then S.data() and
// S.size() are the same at the call and at every comparison.
bool Translator::textUnchanged(const VarDecl& v) {
  if (v.getType().getNonReferenceType().isConstQualified()) return true;
  struct Uses : DynamicRecursiveASTVisitor {
    const VarDecl& v;
    ASTContext& ctx;
    bool changed = false;
    Uses(const VarDecl& v, ASTContext& ctx) : v(v), ctx(ctx) {}
    bool VisitDeclRefExpr(DeclRefExpr* d) override {
      if (d->getDecl() != &v) return true;
      const Stmt* at = d;
      for (;;) {
        DynTypedNodeList ps = ctx.getParentMapContext().getParents(*at);
        const Stmt* p = ps.empty() ? nullptr : ps[0].get<Stmt>();
        if (p == nullptr) {
          changed = true;
          return false;
        }
        if (const auto* ic = dyn_cast<ImplicitCastExpr>(p)) {
          if (ic->getCastKind() == CK_LValueToRValue) return true;
          if (ic->getCastKind() == CK_NoOp && ic->getType().isConstQualified()) return true;
          at = p;
          continue;
        }
        if (isa<ParenExpr>(p)) {
          at = p;
          continue;
        }
        if (const auto* me = dyn_cast<MemberExpr>(p)) {
          const auto* md = dyn_cast<CXXMethodDecl>(me->getMemberDecl());
          if (md != nullptr && md->isConst()) return true;
        }
        if (const auto* ce = dyn_cast<CXXConstructExpr>(p))
          if (ce->getConstructor()->isCopyConstructor() && ce->getNumArgs() == 1) return true;
        changed = true;
        return false;
      }
    }
  } uses(v, ctx_);
  uses.TraverseStmt(const_cast<Stmt*>(fd_.getBody()));
  return !uses.changed;
}

// `std::from_chars(S.data(), S.data() + S.size(), value)`: S, or nullptr
// when the call does not have that form.
const VarDecl* Translator::fromCharsText(const CallExpr& c) {
  const FunctionDecl* f = c.getDirectCallee();
  if (f == nullptr || !isFromChars(*f) || c.getNumArgs() < 3) return nullptr;
  if (c.getNumArgs() > 4) return nullptr;
  QualType vt = c.getArg(2)->getType().getNonReferenceType().getUnqualifiedType();
  bool integer = vt->isIntegerType() && !vt->isBooleanType() && !vt->isAnyCharacterType() && !vt->isEnumeralType();
  if (!integer && !vt->isRealFloatingType()) return nullptr;
  const VarDecl* s = dataOf(c.getArg(0));
  const Expr* k = nullptr;
  if (s == nullptr || dataPlus(c.getArg(1), k) != s || k == nullptr) return nullptr;
  const auto* size = dyn_cast<CXXMemberCallExpr>(peel(k));
  if (size == nullptr || !hasName(size->getMethodDecl(), "size")) return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(peel(size->getImplicitObjectArgument()));
  if (dr == nullptr || dr->getDecl() != s || !textUnchanged(*s)) return nullptr;
  return s;
}

// The value of errc's enumerator, from the result type.
std::optional<std::string> Translator::errcValue(const CallExpr& c, llvm::StringRef name) {
  const auto* rd = c.getType()->getAsCXXRecordDecl();
  if (rd == nullptr) return std::nullopt;
  for (const FieldDecl* f : rd->fields())
    if (const auto* ed = f->getType()->getAsEnumDecl())
      for (const EnumConstantDecl* e : ed->enumerators())
        if (e->getName() == name) return std::to_string(e->getInitVal().getSExtValue());
  return std::nullopt;
}

// [charconv.from.chars]: the digits are not modelled. pos is in [0, size];
// ec is 0, invalid_argument or result_out_of_range; invalid_argument
// exactly when no character matched (pos == 0, ptr == first); value is
// unchanged unless ec is 0, and then unknown. Every real result fits.
// SLV-114: std::format(fmt, args...) to a std::string whose text is
// not modelled. The format string is checked at compile time
// ([format.fmt.string]), so with arguments of arithmetic type, bool, char
// or std::string(_view) and no dynamic width or precision the call cannot
// throw format_error ([format.err.report]). The result is an unknown
// std::string, as long as the fixed text at least, within the bound
// (`assuming std::format result unknown`). The arguments are evaluated.
const StringLiteral* Translator::formatLiteral(const Stmt* s) {
  if (s == nullptr) return nullptr;
  if (const auto* lit = dyn_cast<StringLiteral>(s)) return lit;
  for (const Stmt* child : s->children())
    if (const StringLiteral* lit = formatLiteral(child)) return lit;
  return nullptr;
}

// The length of the fixed text, or nothing for a dynamic width or
// precision (`{:{}}`) or a field this model does not read.
std::optional<unsigned long> Translator::formatFixedLength(llvm::StringRef f) {
  unsigned long n = 0;
  for (std::size_t i = 0; i < f.size(); ++i) {
    if (f[i] == '{' && i + 1 < f.size() && f[i + 1] == '{') { ++n; ++i; continue; }
    if (f[i] == '}' && i + 1 < f.size() && f[i + 1] == '}') { ++n; ++i; continue; }
    if (f[i] == '{') {
      std::size_t end = f.find('}', i);
      if (end == llvm::StringRef::npos || f.substr(i + 1, end - i - 1).contains('{')) return std::nullopt;
      i = end;
      continue;
    }
    ++n;
  }
  return n;
}

std::optional<Text> Translator::formatCall(const CallExpr& c, const FunctionDecl& callee) {
  if (callee.getQualifiedNameAsString() != "std::format" || c.getNumArgs() < 1) return std::nullopt;
  if (sequenceSpec(c.getType()->getAsCXXRecordDecl()) == nullptr ||
      sequenceName(*sequenceSpec(c.getType()->getAsCXXRecordDecl())) != "std::string")
    return Text(fail("std::format to another type than std::string (not translated yet)"));
  const StringLiteral* lit = formatLiteral(c.getArg(0));
  if (lit == nullptr || !lit->isOrdinary()) return Text(fail("std::format without a literal format string"));
  std::optional<unsigned long> fixed = formatFixedLength(lit->getString());
  if (!fixed) return Text(fail("std::format with a dynamic width or precision (not translated yet)"));
  // A longer fixed text than the bound would make the assumption false
  // (every proof after it vacuous).
  if (*fixed > options_.vectorBound)
    return Text(fail("std::format with more fixed text than the string bound (" +
                     std::to_string(options_.vectorBound) + "; raise --vector-bound)"));
  std::string eval;
  for (unsigned i = 1; i < c.getNumArgs(); ++i) {
    const Expr* a = c.getArg(i);
    QualType t = a->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
    const auto* seq = sequenceSpec(t->getAsCXXRecordDecl());
    bool text = (seq != nullptr && sequenceName(*seq) == "std::string") || viewSpec(t) != nullptr;
    if (!t->isArithmeticType() && !text)
      return Text(fail("std::format of " + t.getAsString() + " (not translated yet)"));
    TRY(x, expr(a));
    // A variable, not `(void)(x);`: esbmc drops an unused expression
    // statement with its checks (a division by zero went unseen).
    std::string v = "pork_fa" + std::to_string(++loops_);
    eval += "__typeof__(" + x + ") " + v + " = " + x + "; (void)" + v + "; ";
  }
  TRY(ct, cType(c.getType()));
  std::string r = "pork_fmt" + std::to_string(++loops_);
  out_.assumptions.insert("std::format result unknown");
  return Text("({ " + eval + ct + " " + r + " = " + nondet(ct) + "; __CPROVER_assume(" + r + ".size >= " +
              std::to_string(*fixed) + "ul && " + r + ".size <= " + inputBound() + "); " + r + "; })");
}

std::optional<Text> Translator::fromCharsCall(const CallExpr& c, const FunctionDecl& callee) {
  if (!isFromChars(callee)) return std::nullopt;
  const VarDecl* s = fromCharsText(c);
  if (s == nullptr)
    return Text(fail("std::from_chars other than `std::from_chars(s.data(), s.data() + s.size(), value)` for an "
                     "integer or a floating-point value, with s a string or view that the function does not change"));
  TRY(options, charsOptions(c, false));
  auto inval = errcValue(c, "invalid_argument");
  auto range = errcValue(c, "result_out_of_range");
  if (!inval || !range) return Text(fail("std::errc without invalid_argument or result_out_of_range"));
  QualType vt = c.getArg(2)->getType().getNonReferenceType().getUnqualifiedType();
  TRY(ct, cType(vt));
  TRY(rt, cType(c.getType()));
  TRY(text, expr(cast<CXXMemberCallExpr>(peel(c.getArg(0)))->getImplicitObjectArgument()));
  TRY(value, expr(c.getArg(2)));
  std::string k = std::to_string(++loops_);
  std::string n = "pork_fn" + k, pos = "pork_fp" + k, ec = "pork_fe" + k;
  return Text("({ " + options + "unsigned long " + n + " = (" + text + ").size; unsigned long " + pos + " = " + nondet("unsigned long") +
              "; int " + ec + " = " + nondet("int") + "; __CPROVER_assume(" + pos + " <= " + n + " && (" + ec +
              " == 0 || " + ec + " == " + *inval + " || " + ec + " == " + *range + ") && ((" + ec + " == " + *inval +
              ") == (" + pos + " == 0))); if (" + ec + " == 0) " + value + " = " + nondet(ct) + "; (" + rt + "){" +
              pos + ", " + ec + "}; })");
}

// `r.ptr == S.data() + k` (or S.data(), !=, either side), where r holds the
// result of fromCharsCall on the same S and is never assigned again: the
// index pos against k.
std::optional<Text> Translator::fromCharsPtrCompare(const BinaryOperator& b) {
  auto ptrOf = [&](const Expr* e) -> const MemberExpr* {
    const auto* m = dyn_cast<MemberExpr>(peel(e));
    if (m != nullptr && fromCharsResult(m->getBase()->getType()) && m->getMemberDecl()->getName() == "ptr") return m;
    // a structured binding `end` of `auto [end, ec] = ...`
    const auto* dr = dyn_cast<DeclRefExpr>(peel(e));
    const auto* bd = dr != nullptr ? dyn_cast<BindingDecl>(dr->getDecl()) : nullptr;
    if (bd != nullptr && bd->getBinding() != nullptr) return ptrOfBinding(bd->getBinding());
    return nullptr;
  };
  const MemberExpr* m = ptrOf(b.getLHS());
  const Expr* other = b.getRHS();
  if (m == nullptr) {
    m = ptrOf(b.getRHS());
    other = b.getLHS();
  }
  if (m == nullptr) return std::nullopt;
  const auto* dr = dyn_cast<DeclRefExpr>(peel(m->getBase()));
  const auto* holder = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  const char* form = "std::from_chars_result::ptr compared with something other than s.data() + k of the text it "
                     "was parsed from (held in a const variable)";
  if (holder == nullptr || !holder->getType().isConstQualified() || holder->getInit() == nullptr)
    return Text(fail(form));
  const auto* call = dyn_cast<CallExpr>(stripInit(holder->getInit()));
  const VarDecl* s = call != nullptr ? fromCharsText(*call) : nullptr;
  const Expr* k = nullptr;
  if (s == nullptr || dataPlus(other, k) != s) return Text(fail(form));
  TRY(r, expr(m->getBase()));
  std::string idx = "0ul";
  if (k != nullptr) {
    TRY(x, expr(k));
    idx = "(unsigned long)(" + x + ")";
  }
  return Text("((" + r + ").pos " + (b.getOpcode() == BO_EQ ? "==" : "!=") + " " + idx + ")");
}

const MemberExpr* Translator::ptrOfBinding(const Expr* e) {
  const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
  if (m != nullptr && fromCharsResult(m->getBase()->getType()) && m->getMemberDecl()->getName() == "ptr") return m;
  return nullptr;
}

const Expr* Translator::stripInit(const Expr* e) {
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* t = dyn_cast<MaterializeTemporaryExpr>(e)) e = t->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* c = dyn_cast<CXXConstructExpr>(e); c != nullptr && c->getNumArgs() == 1 &&
                                                             c->getConstructor()->isCopyOrMoveConstructor() &&
                                                             !c->getConstructor()->isUserProvided())  // SLV-40
      e = c->getArg(0);
    else return e;
  }
}

// SLV-165: whether `dynamic_cast<D*>(p)` is not null, when only that is
// asked: p not null, and the dynamic type fits. A D that is the static
// class or a base of it always fits; otherwise the dynamic type is not
// followed, so it may fit or not (an arbitrary value).
Text Translator::dynamicCastTest(const CXXDynamicCastExpr& dc) {
  QualType to = dc.getType();
  const Expr* op = dc.getSubExpr()->IgnoreParenImpCasts();
  if (!to->isPointerType() || !op->getType()->isPointerType() || to->isVoidPointerType())
    return fail("dynamic_cast other than to a pointer to a class, tested for null (not translated yet)");
  const CXXRecordDecl* target = to->getPointeeType()->getAsCXXRecordDecl();
  const CXXRecordDecl* source = op->getType()->getPointeeType()->getAsCXXRecordDecl();
  if (target == nullptr || source == nullptr) return fail("dynamic_cast to a pointer to a non-class type");
  std::string notNull;
  if (const auto* u = dyn_cast<UnaryOperator>(op); (u != nullptr && u->getOpcode() == UO_AddrOf) || isa<CXXThisExpr>(op)) {
    notNull = "1";  // the address of an object, or this
  } else {
    TRY(x, expr(op));
    notNull = "(" + x + " != 0)";
  }
  bool fits = target->getCanonicalDecl() == source->getCanonicalDecl() || source->isDerivedFrom(target);
  return "(" + notNull + " && " + (fits ? std::string("1") : nondet("_Bool")) + ")";
}

}  // namespace pork::ctranslate
