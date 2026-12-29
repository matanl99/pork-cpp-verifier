// Checker's rules for output, C strings, streams, input, memset and memcpy.
#include "LibraryOrigin.hpp"
#include "Checker.hpp"
#include "LiteralSuffix.hpp"
#include "PlainChar.hpp"
#include "Lookup.hpp"

using namespace clang;

namespace pork::localcheck {

std::optional<Checker::OutputChain> Checker::outputChain(const Expr* e) {
  std::vector<OutputStep> steps;
  for (;;) {
    e = e->IgnoreParenImpCasts();
    const CXXOperatorCallExpr* oc = insertionStep(e);
    if (oc == nullptr) break;
    const FunctionDecl* fd = oc->getDirectCallee();
    steps.push_back({oc->getArg(1), inSystemHeader(*fd) ? nullptr : fd});
    e = oc->getArg(0);
  }
  if (steps.empty()) return std::nullopt;
  std::string name = standardStream(e);
  if (name.empty()) name = streamParameter(e);
  if (name.empty()) name = localStream(e);  // STN-170 del 1
  if (name.empty()) return std::nullopt;
  std::reverse(steps.begin(), steps.end());
  return OutputChain{name, steps, e};
}

// En manipulator utan argument (`std::endl`, `std::hex`): en funktion i std.
bool Checker::manipulator(const Expr* e) {
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* fd = dr != nullptr ? dyn_cast<FunctionDecl>(dr->getDecl()) : nullptr;
  if (fd == nullptr || !inSystemHeader(*fd)) return false;
  // [basefield.manip], [adjustfield.manip], [floatfield.manip],
  // [fmtflags.manip]: each sets or clears format flags of the stream and
  // returns it, like std::hex.
  static const std::set<std::string> names = {
      "std::endl",      "std::flush",       "std::ends",        "std::hex",          "std::dec",
      "std::oct",       "std::boolalpha",   "std::noboolalpha", "std::fixed",        "std::scientific",
      "std::hexfloat",  "std::defaultfloat", "std::left",       "std::right",        "std::internal",
      "std::showbase",  "std::noshowbase",  "std::showpoint",   "std::noshowpoint",  "std::showpos",
      "std::noshowpos", "std::uppercase",   "std::nouppercase", "std::unitbuf",      "std::nounitbuf"};
  return names.contains(fd->getQualifiedNameAsString());
}

// `std::setw(n)`, `std::setfill(c)`, `std::setprecision(n)`: argumentet läses.
const CallExpr* Checker::manipulatorCall(const Expr* e) {
  const auto* call = dyn_cast<CallExpr>(e->IgnoreImplicit());
  const FunctionDecl* fd = call != nullptr ? call->getDirectCallee() : nullptr;
  if (fd == nullptr || !inSystemHeader(*fd) || call->getNumArgs() != 1) return nullptr;
  std::string n = fd->getQualifiedNameAsString();
  return n == "std::setw" || n == "std::setfill" || n == "std::setprecision" || n == "std::setbase" ||
                 n == "std::setiosflags" || n == "std::resetiosflags"
             ? call
             : nullptr;
}

// [quoted.manip]: `out << std::quoted(s)` writes s between delimiters,
// escaping delimiters and escape characters in it. The object returned holds
// a reference to s (or the pointer of a literal) and is used up by the
// insertion: s is read, as when inserted itself. s shall be insertable as a
// string; the delimiter and the escape are characters, read.
const CallExpr* Checker::quotedCall(const Expr* e) {
  const auto* call = dyn_cast<CallExpr>(e->IgnoreImplicit());
  const FunctionDecl* fd = call != nullptr ? call->getDirectCallee() : nullptr;
  if (fd == nullptr || !inSystemHeader(*fd) || call->getNumArgs() < 1 || call->getNumArgs() > 3) return nullptr;
  if (fd->getQualifiedNameAsString() != "std::quoted") return nullptr;
  const Expr* text = call->getArg(0);
  if (text->getType()->isCharType() || !insertable(text)) return nullptr;
  return call;
}

// [quoted.manip]: std::quoted(p), with or without delimiter and escape, of
// a `const char*` p whose terminated text cStringSource knows. The result
// holds p and is used up by the insertion, which reads the text p points to.
const CallExpr* Checker::quotedCString(const Expr* e) const {
  const auto* call = dyn_cast<CallExpr>(e->IgnoreImplicit());
  const FunctionDecl* fd = call != nullptr ? call->getDirectCallee() : nullptr;
  if (fd == nullptr || !inSystemHeader(*fd) || call->getNumArgs() < 1 || call->getNumArgs() > 3 ||
      fd->getQualifiedNameAsString() != "std::quoted")
    return nullptr;
  const Expr* text = call->getArg(0);
  return charPointer(text->getType()) && cStringSource(text) ? call : nullptr;
}

// Ett insatt värde som strömmen skriver med sin egen kod (STN-170).
// STN-170: an ordinary string literal, or a `?:` whose branches are each
// one (recursively, through parentheses): `b ? " (home)" : " (away)"`.
// Every branch is static, terminated text, like the literal itself.
bool Checker::literalChoice(const Expr* arg) {
  const Expr* a = arg->IgnoreParenImpCasts();
  if (const auto* lit = dyn_cast<StringLiteral>(a)) return lit->isOrdinary();
  if (const auto* c = dyn_cast<ConditionalOperator>(a))
    return literalChoice(c->getTrueExpr()) && literalChoice(c->getFalseExpr());
  return false;
}

// The conditions of a literalChoice run code: each is checked as an
// expression of its own, the branches are constant text.
Reason Checker::choiceConditions(const Expr* arg) {
  const auto* c = dyn_cast<ConditionalOperator>(arg->IgnoreParenImpCasts());
  if (c == nullptr) return std::nullopt;
  markRead(c->getCond());
  if (auto r = expr(c->getCond())) return r;
  if (auto r = choiceConditions(c->getTrueExpr())) return r;
  return choiceConditions(c->getFalseExpr());
}

// `typeid(x)` whose only use is as the object of name(), hash_code() or
// before(), or as an operand of == or != or the argument of before() between
// two std::type_info (through implicit conversions and parentheses).
bool Checker::typeInfoQuery(const CXXTypeidExpr& ti) const {
  ParentMapContext& pm = const_cast<ASTContext&>(types_.context()).getParentMapContext();
  const Stmt* at = &ti;
  for (;;) {
    DynTypedNodeList ps = pm.getParents(*at);
    if (ps.size() != 1) return false;
    const Stmt* up = ps[0].get<Stmt>();
    if (up == nullptr) return false;
    if (isa<ParenExpr, ImplicitCastExpr, MaterializeTemporaryExpr>(up)) {
      at = up;
      continue;
    }
    if (const auto* m = dyn_cast<MemberExpr>(up)) {
      const auto* md = dyn_cast<CXXMethodDecl>(m->getMemberDecl());
      return md != nullptr && md->isConst() && systemStdClass(md->getParent(), "std::type_info") &&
             (hasName(md, "name") || hasName(md, "hash_code") || hasName(md, "before"));
    }
    // [type.info]: a == b, a != b and a.before(b) compare two type_info.
    const auto* call = dyn_cast<CallExpr>(up);
    const auto* md = call != nullptr ? dyn_cast_or_null<CXXMethodDecl>(call->getDirectCallee()) : nullptr;
    if (md == nullptr || !md->isConst() || !systemStdClass(md->getParent(), "std::type_info")) return false;
    if (isa<CXXOperatorCallExpr>(call))
      return cast<CXXOperatorCallExpr>(call)->getOperator() == OO_EqualEqual ||
             cast<CXXOperatorCallExpr>(call)->getOperator() == OO_ExclaimEqual;
    return isa<CXXMemberCallExpr>(call) && hasName(md, "before");
  }
}

// [type.index.members]: a temporary type_index constructed from typeid
// forwards name() to the same static type_info. Do not accept arbitrary
// wrappers, conversions to type_info or a stored index here.
const CXXConstructExpr* typeIndexName(const CXXMemberCallExpr& call) {
  const auto* md = call.getMethodDecl();
  if (!md || !md->isConst() || !hasName(md, "name") || call.getNumArgs() != 0 ||
      md->getParent()->getQualifiedNameAsString() != "std::type_index" ||
      !library::systemDeclaration(*md->getParent()) || !library::systemDeclaration(*md))
    return nullptr;
  const Expr* object = call.getImplicitObjectArgument();
  if (!object) return nullptr;
  object = object->IgnoreParens();
  if (const auto* cast = dyn_cast<ImplicitCastExpr>(object); cast && cast->getCastKind() == CK_NoOp)
    object = cast->getSubExpr()->IgnoreParens();
  const auto* tmp = dyn_cast<MaterializeTemporaryExpr>(object);
  if (!tmp) return nullptr;
  const Expr* init = tmp->getSubExpr()->IgnoreParens();
  if (const auto* cast = dyn_cast<CXXFunctionalCastExpr>(init); cast && cast->getCastKind() == CK_ConstructorConversion)
    init = cast->getSubExpr()->IgnoreParens();
  const auto* ctor = dyn_cast<CXXConstructExpr>(init);
  if (!ctor || ctor->getNumArgs() != 1 || !library::systemDeclaration(*ctor->getConstructor()) ||
      ctor->getConstructor()->getParent()->getCanonicalDecl() != md->getParent()->getCanonicalDecl() ||
      !isa<CXXTypeidExpr>(ctor->getArg(0)->IgnoreParens()))
    return nullptr;
  return ctor;
}

// [dcl.fct.def.general]: __func__ denotes a function-local static
// const char array initialised from a string literal.
bool Checker::functionNameText(const Expr* e) {
  const auto* name = dyn_cast<PredefinedExpr>(e);
  return name != nullptr && name->getIdentKind() == PredefinedIdentKind::Func;
}

// The decay of an ordinary string literal or __func__ to const char*.
bool Checker::literalDecay(const CastExpr& c) {
  if (c.getCastKind() != CK_ArrayToPointerDecay) return false;
  const Expr* sub = c.getSubExpr()->IgnoreParens();
  const auto* lit = dyn_cast<StringLiteral>(sub);
  if (!functionNameText(sub) && (lit == nullptr || !lit->isOrdinary())) return false;
  QualType to = c.getType();
  return to->isPointerType() && to->getPointeeType().isConstQualified();
}

// the decay of a literal choice as a whole, to a pointer to const.
bool Checker::literalChoiceDecay(const CastExpr& c) {
  if (c.getCastKind() != CK_ArrayToPointerDecay) return false;
  const Expr* sub = c.getSubExpr()->IgnoreParens();
  if (!isa<ConditionalOperator>(sub) || !literalChoice(sub)) return false;
  QualType to = c.getType();
  return to->isPointerType() && to->getPointeeType().isConstQualified();
}

bool Checker::charPointer(QualType t) {
  t = t.getNonReferenceType().getCanonicalType();
  if (const auto* a = t->getAsArrayTypeUnsafe()) return isPlainChar(a->getElementType());
  return t->isPointerType() && isPlainChar(t->getPointeeType());
}

// [locale.statics] classic() has static lifetime and standard facets.
// Follow only copies of that locale. A default constructor would instead
// read the global locale, and a named locale can throw at construction.
bool Checker::classicLocale(const Expr* e) const {
  if (!e || !systemStdClass(e->getType()->getAsCXXRecordDecl(), "std::locale")) return false;
  e = e->IgnoreParens();
  if (const auto* c = dyn_cast<ExprWithCleanups>(e)) return classicLocale(c->getSubExpr());
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return classicLocale(m->getSubExpr());
  if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) return classicLocale(b->getSubExpr());
  if (const auto* c = dyn_cast<ImplicitCastExpr>(e))
    return c->getCastKind() == CK_NoOp && classicLocale(c->getSubExpr());
  // `L(x)` of a prvalue x is x itself ([dcl.init.general]/16.6.1: no copy).
  if (const auto* c = dyn_cast<CXXFunctionalCastExpr>(e))
    return (c->getCastKind() == CK_ConstructorConversion || c->getCastKind() == CK_NoOp) &&
           classicLocale(c->getSubExpr());
  // `L{x}` of a prvalue x of the same class ([dcl.init.list]/3.2).
  if (const auto* l = dyn_cast<InitListExpr>(e))
    return l->getNumInits() == 1 && classicLocale(l->getInit(0));
  if (const auto* d = dyn_cast<DeclRefExpr>(e)) return classicLocales_.contains(dyn_cast<VarDecl>(d->getDecl()));
  if (const auto* c = dyn_cast<CXXConstructExpr>(e))
    return c->getNumArgs() == 1 && c->getConstructor()->isCopyConstructor() &&
           library::systemDeclaration(*c->getConstructor()) && classicLocale(c->getArg(0));
  const auto* call = dyn_cast<CallExpr>(e);
  if (!call || call->getNumArgs() != 0 || !isa<DeclRefExpr>(call->getCallee()->IgnoreParenImpCasts())) return false;
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(call->getDirectCallee());
  return md && md->isStatic() && md->getIdentifier() && md->getName() == "classic" &&
         systemStdClass(md->getParent(), "std::locale") && library::systemDeclaration(*md);
}

// No facet reference crosses the call. name() returns an owning string.
bool Checker::classicObservation(const CallParts& c) const {
  const auto* md = dyn_cast<CXXMethodDecl>(c.callee);
  if (!md || c.arrow || !md->isConst() || !systemStdClass(md->getParent(), "std::locale") ||
      !library::systemDeclaration(*md) || !classicLocale(c.object))
    return false;
  if (md->getIdentifier() && md->getName() == "name") return c.args.empty();
  return md->getOverloadedOperator() == OO_EqualEqual && c.args.size() == 1 && classicLocale(c.args[0]);
}

bool Checker::systemStdClass(const CXXRecordDecl* rd, const char* name) {
  if (rd == nullptr || pork::library::projectDeclaration(*rd)) return false;
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
    return spec->getSpecializedTemplate()->getQualifiedNameAsString() == name;
  return rd->getQualifiedNameAsString() == name;
}

bool Checker::constCharPointer(QualType t) {
  t = t.getCanonicalType();
  if (!t->isPointerType()) return false;
  QualType pointee = t->getPointeeType();
  return pointee.isConstQualified() && !pointee.isVolatileQualified() &&
         isPlainChar(pointee);
}

// a `const char*` value parameter of the function being checked
// that is only read (never assigned, its address never taken, no lambda
// captures it by reference), when every call of the function is one that
// Stone sees: not a lambda, not a virtual function (a call through the
// base would not check the argument), not main. Its callers must give a
// C string (FunctionFacts::cStringParams, Classify).
const ParmVarDecl* Checker::cStringParam(const DeclRefExpr* dr) const {
  const auto* p = dyn_cast<ParmVarDecl>(dr->getDecl());
  if (p == nullptr || effects_ == nullptr || moveFunction_ == nullptr || !moveFunction_->hasBody() ||
      dr->refersToEnclosingVariableOrCapture() || p->getDeclContext() != moveFunction_ ||
      !(constCharPointer(p->getType()) || constCharArrayRef(p->getType())) || moveFunction_->isMain() ||
      moveFunction_->isVariadic())
    return nullptr;
  bool arrayRef = constCharArrayRef(p->getType());
  if (const auto* md = dyn_cast<CXXMethodDecl>(moveFunction_); md != nullptr && (md->isVirtual() || md->getParent()->isLambda()))
    return nullptr;
  return onlyStringReads(p, arrayRef, moveFunction_->getBody()) ? p : nullptr;
}

// STN-35: std::filesystem::path's constructor `path(const Source&, format
// = auto_format)` with Source = const char*, called by std's own code with
// the default format ([fs.path.construct]): it reads the null-terminated
// characters the pointer points to into its own native string and keeps
// no reference to them. The construction, or nullptr.
const CXXConstructExpr* Checker::pathFromText(const Expr* at) const {
  if (at == nullptr) return nullptr;
  ParentMapContext& pm = const_cast<ASTContext&>(types_.context()).getParentMapContext();
  DynTypedNodeList ps = pm.getParents(*at);
  const auto* ce = ps.empty() ? nullptr : ps[0].get<CXXConstructExpr>();
  if (ce == nullptr || ce->getNumArgs() == 0 || ce->getArg(0) != at) return nullptr;
  const CXXConstructorDecl* ctor = ce->getConstructor();
  const CXXRecordDecl* rd = ctor->getParent();
  std::string qn = rd->getQualifiedNameAsString();
  if ((qn != "std::filesystem::path" && qn != "std::filesystem::__cxx11::path") ||
      !pork::library::systemDeclaration(*ctor) || ctor->getNumParams() == 0)
    return nullptr;
  QualType param = ctor->getParamDecl(0)->getType();
  if (!param->isLValueReferenceType() || !param->getPointeeType().isConstQualified() ||
      !constCharPointer(param->getPointeeType().getUnqualifiedType()))
    return nullptr;
  for (unsigned i = 1; i < ce->getNumArgs(); ++i)
    if (!isa<CXXDefaultArgExpr>(ce->getArg(i))) return nullptr;
  return ce;
}

bool Checker::onlyStringReads(const VarDecl* p, bool arrayRef, const Stmt* body) const {
  ParentMapContext& pm = p->getASTContext().getParentMapContext();
  bool ok = true;
  std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
    if (s == nullptr || !ok) return;
    if (const auto* lam = dyn_cast<LambdaExpr>(s))
      for (const LambdaCapture& cap : lam->captures())
        if (cap.capturesVariable() && cap.getCapturedVar() == p &&
            (!isa<ParmVarDecl>(p) || cap.getCaptureKind() == LCK_ByRef))
          ok = false;
    if (const auto* ref = dyn_cast<DeclRefExpr>(s); ref != nullptr && ref->getDecl() == p) {
      DynTypedNodeList ps = pm.getParents(*ref);
      const Expr* up = ps.empty() ? nullptr : ps[0].get<Expr>();
      while (const auto* paren = dyn_cast_or_null<ParenExpr>(up)) {
        DynTypedNodeList pp = pm.getParents(*paren);
        up = pp.empty() ? nullptr : pp[0].get<Expr>();
      }
      const auto* ic = dyn_cast_or_null<ImplicitCastExpr>(up);
      // a `const char (&)[N]` is only read through its decay to a
      // `const char*` (the array elements are const).
      CastKind read = arrayRef ? CK_ArrayToPointerDecay : CK_LValueToRValue;
      // Handed on to a `const char (&)[N]` parameter: a forward
      // (cStringArgument), the callee's need becomes this function's.
      bool forward = false;
      if (const auto* call = dyn_cast_or_null<CallExpr>(up); arrayRef && call != nullptr)
        if (const FunctionDecl* callee = call->getDirectCallee())
          for (unsigned k = 0; k < call->getNumArgs() && k < callee->getNumParams(); ++k)
            if (call->getArg(k)->IgnoreParens() == ref && constCharArrayRef(callee->getParamDecl(k)->getType()))
              forward = true;
      // A loop element given to std::filesystem::path's constructor, bound
      // to its `const Source&` (pathFromText).
      if (!arrayRef && !isa<ParmVarDecl>(p) && ic != nullptr && ic->getCastKind() == CK_NoOp &&
          pathFromText(ic) != nullptr)
        forward = true;
      else if (!isa<ParmVarDecl>(p) && (!ic || !textArgument(*ic, true)))
        ok = false;
      if (!forward && (ic == nullptr || ic->getCastKind() != read)) ok = false;  // p = ..., &p, ++p, T& r = p
    }
    for (const Stmt* k : s->children()) scan(k);
  };
  scan(body);
  if (isa<ParmVarDecl>(p))
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(moveFunction_))
      for (const CXXCtorInitializer* init : ctor->inits()) scan(init->getInit());
  return ok;
}

// `const char (&)[N]`, as a template parameter `const T&` with T =
// char[N] (`out("text")`).
bool Checker::constCharArrayRef(QualType t) {
  if (!t->isLValueReferenceType()) return false;
  QualType a = t->getPointeeType();
  const auto* arr = a->getAsArrayTypeUnsafe();
  if (arr == nullptr || !isa<ConstantArrayType>(arr)) return false;
  QualType el = a.getCanonicalType()->getAsArrayTypeUnsafe()->getElementType();
  return (a.isConstQualified() || el.isConstQualified()) && !el.isVolatileQualified() &&
         isPlainChar(el);
}

// A braced separator has a fixed last byte. Check the semantic list:
// a shorter list zero-initialises the remaining elements ([dcl.init.aggr]).
static bool terminatedSeparator(const InitListExpr& list, uint64_t size) {
  if (!size || !list.isSemanticForm() || list.getNumInits() > size) return false;
  for (const Expr* value : list.inits())
    if (!value || !isa<CharacterLiteral, IntegerLiteral>(value->IgnoreParenImpCasts())) return false;
  if (list.getNumInits() < size) return isa_and_nonnull<ImplicitValueInitExpr>(list.getArrayFiller());
  const Expr* last = list.getInit(list.getNumInits() - 1)->IgnoreParenImpCasts();
  if (const auto* ch = dyn_cast<CharacterLiteral>(last)) return ch->getValue() == 0;
  return cast<IntegerLiteral>(last)->getValue().isZero();
}

// A reference to the assignment result would also expose an element.
// Follow a statement-level comma chain to its discarded result.
static bool separatorStore(const BinaryOperator& store, ParentMapContext& pm) {
  const Stmt* at = &store;
  for (;;) {
    auto parents = pm.getParents(*at);
    if (parents.size() != 1) return false;
    const auto* up = parents[0].get<Stmt>();
    if (!up) return false;
    if (isa<CompoundStmt>(up)) return true;
    if (const auto* branch = dyn_cast<IfStmt>(up)) return branch->getThen() == at || branch->getElse() == at;
    if (const auto* loop = dyn_cast<CXXForRangeStmt>(up)) return loop->getBody() == at;
    const auto* comma = dyn_cast<BinaryOperator>(up);
    if (!isa<ParenExpr, ExprWithCleanups>(up) && !(comma && comma->getOpcode() == BO_Comma)) return false;
    at = up;
  }
}

// a char array initialised from an ordinary string literal whose
// terminator stays: a const array, or a local one whose elements are only
// written at constant indices before the literal's NUL, read by index, or
// read through its decay to a `const char*`. Not captured by reference.
bool Checker::literalArray(const VarDecl& v) const {
  // ASTContext's form carries the array's const on the element type.
  const ConstantArrayType* arr = v.getASTContext().getAsConstantArrayType(v.getType());
  if (arr == nullptr || !isPlainChar(arr->getElementType())) return false;
  const Expr* init = v.getInit();
  if (init == nullptr) return false;
  const auto* lit = dyn_cast<StringLiteral>(init->IgnoreParenImpCasts());
  const auto* list = dyn_cast<InitListExpr>(init->IgnoreParens());
  const FunctionDecl* owner = list && lambdaOperator_ ? lambdaOperator_ : moveFunction_;
  if (list) {
    if (v.getDeclContext() != owner || arr->getElementType().isVolatileQualified() ||
        !terminatedSeparator(*list, arr->getSize().getLimitedValue()))
      return false;
  } else {
    if (!lit || !lit->isOrdinary()) return false;
    if (arr->getElementType().isConstQualified()) return true;
  }
  if (!v.hasLocalStorage() || !owner || !owner->hasBody()) return false;
  uint64_t terminator = list ? arr->getSize().getLimitedValue() - 1 : lit->getLength();
  ParentMapContext& pm = v.getASTContext().getParentMapContext();
  auto parentOf = [&](const Expr* e) {
    for (;;) {
      DynTypedNodeList ps = pm.getParents(*e);
      const Expr* up = ps.empty() ? nullptr : ps[0].get<Expr>();
      if (const auto* paren = dyn_cast_or_null<ParenExpr>(up)) { e = paren; continue; }
      return up;
    }
  };
  // For a braced array check every use, even after the insertion. Nothing
  // may keep an alias or hand the pointer to a different consumer.
  auto separatorUse = [&](const ImplicitCastExpr* decay) {
    const Expr* use = parentOf(decay);
    uint64_t index = 0;
    if (const auto* sub = dyn_cast_or_null<ArraySubscriptExpr>(use)) {
      if (sub->getBase()->IgnoreParens() != decay) return false;
      auto k = sub->getIdx()->getIntegerConstantExpr(v.getASTContext());
      if (!k || k->isNegative()) return false;
      index = k->getLimitedValue();
    } else if (const auto* op = dyn_cast_or_null<UnaryOperator>(use); !op || op->getOpcode() != UO_Deref) {
      const auto* cast = dyn_cast_or_null<ImplicitCastExpr>(use);
      const Expr* arg = cast && cast->getCastKind() == CK_NoOp ? cast : decay;
      const Expr* parent = parentOf(arg);
      const auto* step = parent ? insertionStep(parent) : nullptr;
      return step && step->getArg(1)->IgnoreParens() == arg && constCharPointer(arg->getType()) &&
             library::systemDeclaration(*step->getDirectCallee()) && !insertionStream(step).empty();
    }
    const Expr* access = parentOf(use);
    if (const auto* read = dyn_cast_or_null<ImplicitCastExpr>(access))
      return read->getCastKind() == CK_LValueToRValue && index <= terminator;
    const auto* store = dyn_cast_or_null<BinaryOperator>(access);
    return index < terminator && store && store->getOpcode() == BO_Assign &&
           store->getLHS()->IgnoreParens() == use && separatorStore(*store, pm);
  };
  bool ok = true;
  std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
    if (s == nullptr || !ok) return;
    if (const auto* lam = dyn_cast<LambdaExpr>(s))
      for (const LambdaCapture& cap : lam->captures())
        if (cap.capturesVariable() && cap.getCapturedVar() == &v && (list || cap.getCaptureKind() == LCK_ByRef))
          ok = false;
    if (const auto* ref = dyn_cast<DeclRefExpr>(s); ref != nullptr && ref->getDecl() == &v) {
      const auto* decay = dyn_cast_or_null<ImplicitCastExpr>(parentOf(ref));
      if (decay == nullptr || decay->getCastKind() != CK_ArrayToPointerDecay) {
        ok = false;  // &s, a reference to s, sizeof is unevaluated but harmless: kept strict
      } else if (list) {
        if (!separatorUse(decay)) ok = false;
      } else if (const auto* sub = dyn_cast_or_null<ArraySubscriptExpr>(parentOf(decay)); sub != nullptr && sub->getBase()->IgnoreParenImpCasts() == ref) {
        Expr::EvalResult idx;
        bool constant = sub->getIdx()->EvaluateAsInt(idx, v.getASTContext());
        const auto* read = dyn_cast_or_null<ImplicitCastExpr>(parentOf(sub));
        bool isRead = read != nullptr && read->getCastKind() == CK_LValueToRValue;
        if (!isRead && !(constant && idx.Val.getInt().isNonNegative() && idx.Val.getInt().getZExtValue() < terminator))
          ok = false;
      } else {
        const auto* toConst = dyn_cast_or_null<ImplicitCastExpr>(parentOf(decay));
        bool constView = toConst != nullptr && toConst->getCastKind() == CK_NoOp && constCharPointer(toConst->getType());
        if (!constView && !constCharPointer(decay->getType())) ok = false;  // a `char*`: may write
      }
    }
    for (const Stmt* k : s->children()) scan(k);
  };
  scan(owner->getBody());
  return ok;
}

// STN-170, the caller's side: an argument for a `const char*` parameter of
// the program's own. A parameter of this function handed on is a forward
// (the callee's need becomes this function's); a known C string needs
// nothing; anything else is rejected if the callee needs a C string there.
void Checker::cStringArgument(const FunctionDecl& callee, unsigned i, const Expr* argument) {
  if (effects_ == nullptr || i >= callee.getNumParams() || inSystemHeader(callee) ||
      !(constCharPointer(callee.getParamDecl(i)->getType()) || constCharArrayRef(callee.getParamDecl(i)->getType())))
    return;
  if (const auto* d = dyn_cast<CXXDefaultArgExpr>(argument)) argument = d->getExpr();
  std::string usr = usrOf(callee);
  if (const auto* dr = dyn_cast<DeclRefExpr>(argument->IgnoreParenImpCasts()))
    if (const ParmVarDecl* p = cStringParam(dr)) {
      effects_->cStringForwards.push_back({usr, i, p->getFunctionScopeIndex(), p->getNameAsString()});
      return;
    }
  // A known source needs nothing. (A parameter of this function inside a
  // `?:` becomes a need of this function: stricter, never weaker.)
  if (cStringSource(argument)) return;
  effects_->cStringCalls.push_back(
      {usr, i, "argument " + std::to_string(i + 1) + " of the call to '" + displayName(callee) + "'", std::nullopt});
}

// STN-170: the decay of a char array whose text Stone knows to be
// terminated (cStringSource: an array initialised from an ordinary string
// literal, or a `const char (&)[N]` parameter that every caller gives such
// text) handed directly to a `const char*` parameter that reads it as a C
// string: of std::basic_string or std::basic_string_view (a constructor,
// append, assign, compare, find, rfind, starts_with, ends_with, contains),
// of std's comparison and concatenation operators, of strlen, or of a
// function of the program's own (cStringArgument checks its need, as for a
// literal). The pointer is not kept and not stepped: a count after it (`s,
// n`, which reads n characters, not up to the terminator) is not this form.
bool Checker::cStringDecay(const CastExpr& c) const {
  // a named array: a choice between arrays keeps its own reason (STN-29)
  if (c.getCastKind() != CK_ArrayToPointerDecay || !charPointer(c.getType()) ||
      !isa<DeclRefExpr>(c.getSubExpr()->IgnoreParens()))
    return false;
  return textArgument(c, false) && cStringSource(&c);
}

// A list element is read directly as text. It cannot be stored, compared
// by address or passed to code that can observe literal pooling.
bool Checker::textArgument(const CastExpr& c, bool loopElement) const {
  ParentMapContext& pm = const_cast<ASTContext&>(types_.context()).getParentMapContext();
  const Expr* at = &c;
  const Expr* up = nullptr;
  for (;;) {
    DynTypedNodeList ps = pm.getParents(*at);
    up = ps.empty() ? nullptr : ps[0].get<Expr>();
    if (isa_and_nonnull<ParenExpr>(up)) {
      at = up;
      continue;
    }
    if (const auto* ic = dyn_cast_or_null<ImplicitCastExpr>(up); ic != nullptr && ic->getCastKind() == CK_NoOp) {
      at = up;
      continue;
    }
    break;
  }
  if (up == nullptr || !constCharPointer(at->getType())) return false;
  const FunctionDecl* callee = nullptr;
  llvm::ArrayRef<const Expr*> args;
  if (const auto* call = dyn_cast<CallExpr>(up)) {
    callee = call->getDirectCallee();
    args = llvm::ArrayRef<const Expr*>(call->getArgs(), call->getNumArgs());
  } else if (const auto* ctor = dyn_cast<CXXConstructExpr>(up)) {
    callee = ctor->getConstructor();
    args = llvm::ArrayRef<const Expr*>(ctor->getArgs(), ctor->getNumArgs());
  }
  if (callee == nullptr) return false;
  // a member operator call has the object as its first argument
  unsigned shift = objectBeforeParameters(up, callee) ? 1 : 0;
  unsigned k = 0;
  while (k < args.size() && args[k] != at) ++k;
  if (k == args.size() || k < shift || k - shift >= callee->getNumParams() ||
      !constCharPointer(callee->getParamDecl(k - shift)->getType()))
    return false;
  unsigned integersAfter = 0;
  for (unsigned i = k - shift + 1; i < callee->getNumParams(); ++i)
    if (callee->getParamDecl(i)->getType()->isIntegerType()) ++integersAfter;
  bool reads = false;
  if (pork::library::projectDeclaration(*callee)) {
    reads = !loopElement && !callee->isVariadic();  // the program's own: cStringArgument
  } else if (const auto* md = dyn_cast<CXXMethodDecl>(callee);
             md != nullptr && (systemStdClass(md->getParent(), "std::basic_string") ||
                               systemStdClass(md->getParent(), "std::basic_string_view"))) {
    std::string n = md->getNameAsString();
    if (isa<CXXConstructorDecl>(md) || n == "append" || n == "assign" || n == "compare" || n == "starts_with" ||
        n == "ends_with" || n == "contains" || n == "operator=" || n == "operator+=" || n == "operator==" ||
        n == "operator<=>")
      reads = integersAfter == 0;
    else if (n == "find" || n == "rfind")
      reads = integersAfter <= 1;  // the position in the string, not a count of s
  } else if (callee->getIdentifier() != nullptr && callee->getName() == "strlen") {
    reads = true;
  } else if (callee->isOverloadedOperator() && library::inStdNamespace(*callee)) {
    OverloadedOperatorKind o = callee->getOverloadedOperator();
    reads = o == OO_EqualEqual || o == OO_ExclaimEqual || o == OO_Less || o == OO_Greater || o == OO_LessEqual ||
            o == OO_GreaterEqual || o == OO_Spaceship || o == OO_Plus;
  }
  return reads || (loopElement && callee->isOverloadedOperator() && callee->getOverloadedOperator() == OO_LessLess &&
                   library::inStdNamespace(*callee) && library::systemDeclaration(*callee));
}

// STN-170. The initializer_list overload returns an element by value.
// Every element is a literal pointer and the relation compares just the
// first character, which exists even when the literal is empty.
static bool literalMinimum(const CallExpr& call) {
  const auto* fd = call.getDirectCallee();
  if (!fd || !library::systemDeclaration(*fd) || fd->getQualifiedNameAsString() != "std::min" ||
      !isa<DeclRefExpr>(call.getCallee()->IgnoreParenImpCasts()) || call.getNumArgs() != 2 ||
      !fd->getReturnType()->isPointerType() || fd->getParamDecl(0)->getType()->isReferenceType())
    return false;
  const auto* list = dyn_cast<CXXStdInitializerListExpr>(call.getArg(0)->IgnoreParens());
  const auto* elements = list ? dyn_cast<InitListExpr>(list->getSubExpr()->IgnoreImplicit()) : nullptr;
  if (!elements || !elements->getNumInits()) return false;
  for (const Expr* item : elements->inits()) {
    const auto* lit = dyn_cast<StringLiteral>(item->IgnoreParenImpCasts());
    if (!lit || !lit->isOrdinary()) return false;
  }
  const auto* lambda = dyn_cast<LambdaExpr>(call.getArg(1)->IgnoreParens());
  if (!lambda || lambda->capture_size() || lambda->isGenericLambda()) return false;
  const auto* op = lambda->getCallOperator();
  const auto* body = dyn_cast<CompoundStmt>(lambda->getBody());
  if (!body || body->size() != 1 || op->getNumParams() != 2 || !op->getReturnType()->isBooleanType()) return false;
  const auto* ret = dyn_cast<ReturnStmt>(*body->body_begin());
  const auto* lt = ret && ret->getRetValue() ? dyn_cast<BinaryOperator>(ret->getRetValue()->IgnoreParens()) : nullptr;
  auto first = [&](const Expr* operand, unsigned i) {
    const auto* deref = dyn_cast<UnaryOperator>(operand->IgnoreParenImpCasts());
    if (!deref || deref->getOpcode() != UO_Deref) return false;
    const auto* dr = dyn_cast<DeclRefExpr>(deref->getSubExpr()->IgnoreParenImpCasts());
    const auto* param = op->getParamDecl(i);
    return dr && dr->getDecl() == param &&
           fd->getASTContext().hasSameType(param->getType().getUnqualifiedType(), fd->getReturnType());
  };
  return lt && lt->getOpcode() == BO_LT && first(lt->getLHS(), 0) && first(lt->getRHS(), 1);
}

// a C string whose text is terminated and alive where it is used:
// - an ordinary string literal, or a `?:` of such sources;
// - `s.c_str()` or `s.data()` of a std::string (the loan model follows s);
// - `e.what()` of std::exception or a std class derived from it, and
//   `typeid(x).name()` (text owned by the library);
// - a local `const char*` whose initializer and every assignment is such a
//   source, whose address is never taken and that no lambda captures;
// - a call of a function of the program's own with a definition, whose
//   every return value is such a source (checked as a callee as usual).
// Not a parameter, not a char array of the program's own (its terminator
// is not known), not std::string_view::data().
bool Checker::stdCategoryObject(const Expr* e) {
  const auto* call = e != nullptr ? dyn_cast<CallExpr>(e->IgnoreParenImpCasts()) : nullptr;
  const FunctionDecl* fd = call != nullptr ? call->getDirectCallee() : nullptr;
  if (fd == nullptr || isa<CXXMethodDecl>(fd) || call->getNumArgs() != 0 || !pork::library::systemDeclaration(*fd) ||
      !pork::library::inStdNamespace(*fd))
    return false;
  std::string n = fd->getNameAsString();
  return n == "generic_category" || n == "system_category" || n == "iostream_category" || n == "future_category";
}

bool Checker::cStringSource(const Expr* e, TextOrigin origin, int depth) const {
  if (e == nullptr || depth > 8 || !charPointer(e->getType())) return false;
  const Expr* a = e->IgnoreParenImpCasts();
  // p[0] needs actual string storage, not merely a C string contract.
  // Check every assignment to a local pointer under the same restriction.
  if (origin == TextOrigin::StringStorage) {
    if (const auto* dr = dyn_cast<DeclRefExpr>(a)) {
      if (isa<ParmVarDecl>(dr->getDecl()) || !dr->getType()->isPointerType()) return false;
    } else if (!isa<CXXMemberCallExpr>(a)) {
      return false;
    }
  }
  if (const auto* lit = dyn_cast<StringLiteral>(a)) return lit->isOrdinary();
  if (functionNameText(a)) return true;
  if (origin == TextOrigin::CString) {
    const auto* cleanup = dyn_cast<ExprWithCleanups>(a);
    const Expr* query = cleanup ? cleanup->getSubExpr()->IgnoreParenImpCasts() : a;
    if (const auto* call = dyn_cast<CXXMemberCallExpr>(query); call && typeIndexName(*call)) return true;
  }
  if (const auto* c = dyn_cast<ConditionalOperator>(a))
    return cStringSource(c->getTrueExpr(), origin, depth + 1) && cStringSource(c->getFalseExpr(), origin, depth + 1);
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(a)) {
    const CXXMethodDecl* md = mc->getMethodDecl();
    if (md == nullptr) return false;
    std::string n = md->getNameAsString();
    const CXXRecordDecl* rd = md->getParent();
    if ((n == "c_str" || n == "data") && systemStdClass(rd, "std::basic_string")) return true;
    if (origin == TextOrigin::StringStorage) return false;
    if (n == "name" && systemStdClass(rd, "std::type_info")) return true;
    // [syserr.errcat.objects]: name() of the object that generic_category(),
    // system_category(), iostream_category() or future_category() returns,
    // called on that call itself. The dynamic type is std's, its name is
    // terminated text, and the object lives until the program ends.
    if (n == "name" && systemStdClass(rd, "std::error_category") && stdCategoryObject(mc->getImplicitObjectArgument()))
      return true;
    // [support.srcloc.obs]: file_name() and function_name() are terminated
    // text with static storage (STN-215).
    if ((n == "file_name" || n == "function_name") &&
        (systemStdClass(rd, "std::source_location") || systemStdClass(rd, "std::experimental::source_location")))
      return true;
    if (n == "what" && rd != nullptr && pork::library::systemDeclaration(*md) &&
        rd->getQualifiedNameAsString().rfind("std::", 0) == 0)
      return true;
    return false;
  }
  if (const auto* call = dyn_cast<CallExpr>(a)) {
    const FunctionDecl* fd = call->getDirectCallee();
    const FunctionDecl* def = nullptr;
    if (origin == TextOrigin::CString && literalMinimum(*call)) return true;
    if (fd == nullptr || (isa<CXXMethodDecl>(fd) && cast<CXXMethodDecl>(fd)->isVirtual()) || !fd->hasBody(def) ||
        pork::library::systemDeclaration(*def))
      return false;
    if (!cStringFunctions_.contains(def)) {
      if (cStringPending_.contains(def)) return true;  // recursion: the other returns decide
      cStringPending_.insert(def);
      bool ok = true;
      bool any = false;
      std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
        if (s == nullptr || !ok || isa<LambdaExpr>(s)) return;
        if (const auto* r = dyn_cast<ReturnStmt>(s)) {
          any = true;
          ok = r->getRetValue() != nullptr && cStringSource(r->getRetValue(), origin, depth + 1);
          return;
        }
        for (const Stmt* k : s->children()) scan(k);
      };
      scan(def->getBody());
      cStringPending_.erase(def);
      if (!ok || !any) return false;
      cStringFunctions_.insert(def);
    }
    return true;
  }
  if (const auto* dr = dyn_cast<DeclRefExpr>(a)) {
    // A `const char*` parameter that every caller must give a C string
    // (FunctionFacts::cStringParams; the requirement is shown).
    if (const ParmVarDecl* p = cStringParam(dr)) {
      effects_->cStringParams.emplace(p->getFunctionScopeIndex(), p->getNameAsString());
      return true;
    }
    const auto* v = dyn_cast<VarDecl>(dr->getDecl());
    if (v && literalLoopVariables_.contains(v) && !dr->refersToEnclosingVariableOrCapture())
      return origin == TextOrigin::CString;
    if (v != nullptr && !isa<ParmVarDecl>(v) && v->getType()->isArrayType() && !dr->refersToEnclosingVariableOrCapture())
      return literalArray(*v);
    if (v == nullptr || !v->hasLocalStorage() || isa<ParmVarDecl>(v) || v->getType()->isReferenceType() ||
        !v->getType()->isPointerType() || dr->refersToEnclosingVariableOrCapture())
      return false;
    if (v->getInit() == nullptr || !cStringSource(v->getInit(), origin, depth + 1)) return false;
    if (moveFunction_ == nullptr || !moveFunction_->hasBody()) return false;
    ParentMapContext& pm = v->getASTContext().getParentMapContext();
    bool ok = true;
    std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
      if (s == nullptr || !ok) return;
      if (const auto* lam = dyn_cast<LambdaExpr>(s)) {
        for (const LambdaCapture& cap : lam->captures())
          if (cap.capturesVariable() && cap.getCapturedVar() == v && cap.getCaptureKind() == LCK_ByRef) ok = false;
      }
      if (const auto* ref = dyn_cast<DeclRefExpr>(s); ref != nullptr && ref->getDecl() == v) {
        DynTypedNodeList ps = pm.getParents(*ref);
        const Expr* up = ps.empty() ? nullptr : ps[0].get<Expr>();
        while (const auto* paren = dyn_cast_or_null<ParenExpr>(up)) {
          DynTypedNodeList pp = pm.getParents(*paren);
          up = pp.empty() ? nullptr : pp[0].get<Expr>();
        }
        if (const auto* ic = dyn_cast_or_null<ImplicitCastExpr>(up); ic != nullptr && ic->getCastKind() == CK_LValueToRValue) {
          // read
        } else if (const auto* b = dyn_cast_or_null<BinaryOperator>(up);
                   b != nullptr && b->getOpcode() == BO_Assign && b->getLHS()->IgnoreParens() == ref) {
          if (!cStringSource(b->getRHS(), origin, depth + 1)) ok = false;
        } else {
          ok = false;  // &p, a reference to p, ++p, p += n ...
        }
      }
      for (const Stmt* k : s->children()) scan(k);
    };
    scan(moveFunction_->getBody());
    return ok;
  }
  return false;
}

// STN-18: p[k] with a constant k >= 0 where p is c_str() or data() of a
// std::string (directly or through local pointers, as cStringSource), or
// `v.data()[k]` of a std::string_view. Only a read, like *(p + k); the
// loan of p is checked as for *p. Whether k is inside (k <= size() for a
// std::string, whose terminator may be read; k < size() for a view) is
// Silver's question, as for s[k].
bool Checker::stringCharRead(const ArraySubscriptExpr& a) const {
  const Expr* idx = a.getIdx()->IgnoreParenImpCasts();
  Expr::EvalResult r;
  if (idx->isValueDependent() || !idx->EvaluateAsInt(r, types_.context()) || r.Val.getInt().isNegative())
    return false;
  if (cStringSource(a.getBase(), TextOrigin::StringStorage)) return true;
  const auto* mc = dyn_cast<CXXMemberCallExpr>(a.getBase()->IgnoreParenImpCasts());
  const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
  return md != nullptr && md->getIdentifier() != nullptr && md->getName() == "data" && mc->getNumArgs() == 0 &&
         systemStdClass(md->getParent(), "std::basic_string_view");
}

// [time.clock.system.nonmembers], [time.clock.local]: a sys_time (or a
// local_time, written as the sys_time) with an integer count is written as
// std::format("{:L%F %T}", tp), and a sys_days as its year_month_day; only
// integer fields, no code of the program's own runs. Other clocks
// (utc_clock needs the leap-second database) stay out. `precondition`:
// the count is signed and 64 bits or more, and not in days, so the start
// of its day (floor<days>, converted back to the count) may not fit: near
// the count's minimum it overflows in the library.
bool Checker::outputTimePoint(const clang::ClassTemplateSpecializationDecl& spec, bool& precondition) {
  using namespace clang;
  if (spec.getTemplateArgs().size() != 2) return false;
  const TemplateArgument& clock = spec.getTemplateArgs()[0];
  const TemplateArgument& dur = spec.getTemplateArgs()[1];
  if (clock.getKind() != TemplateArgument::Type || dur.getKind() != TemplateArgument::Type) return false;
  const CXXRecordDecl* c = clock.getAsType()->getAsCXXRecordDecl();
  std::string cn = c != nullptr ? c->getQualifiedNameAsString() : "";
  if (cn != "std::chrono::system_clock" && cn != "std::chrono::_V2::system_clock" && cn != "std::chrono::local_t")
    return false;
  const auto* d = dyn_cast_or_null<ClassTemplateSpecializationDecl>(dur.getAsType()->getAsCXXRecordDecl());
  if (d == nullptr || d->getSpecializedTemplate()->getQualifiedNameAsString() != "std::chrono::duration" ||
      d->getTemplateArgs().size() != 2 || d->getTemplateArgs()[0].getKind() != TemplateArgument::Type ||
      d->getTemplateArgs()[1].getKind() != TemplateArgument::Type)
    return false;
  QualType rep = d->getTemplateArgs()[0].getAsType().getCanonicalType();
  if (!rep->isIntegerType() || rep->isEnumeralType() || rep->isBooleanType()) return false;
  bool days = false;
  if (const auto* r = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
          d->getTemplateArgs()[1].getAsType()->getAsCXXRecordDecl());
      r != nullptr && r->getTemplateArgs().size() == 2 &&
      r->getTemplateArgs()[0].getKind() == TemplateArgument::Integral &&
      r->getTemplateArgs()[1].getKind() == TemplateArgument::Integral)
    days = r->getTemplateArgs()[0].getAsIntegral() == 86400 && r->getTemplateArgs()[1].getAsIntegral() == 1;
  precondition = !days && rep->isSignedIntegerType() && spec.getASTContext().getTypeSize(rep) >= 64;
  return true;
}

// libstdc++'s std::flat_map iterator (std::_Flat_map_impl<...>::_Iterator).
bool Checker::isFlatMapIterator(const CXXRecordDecl* rd) {
  const auto* outer = dyn_cast<CXXRecordDecl>(rd->getDeclContext());
  return rd->getName() == "_Iterator" && outer != nullptr && outer->getName() == "_Flat_map_impl" &&
         library::inStdNamespace(*outer) &&
         pork::library::systemDeclaration(*rd);
}

// in `it->second` or `(*it).first` on a std::flat_map iterator,
// the call of the iterator's operator* or operator-> (through the proxy
// that operator-> gives); otherwise nullptr.
const CXXOperatorCallExpr* Checker::flatMapElementAccess(const MemberExpr& m) {
  const auto* field = dyn_cast<FieldDecl>(m.getMemberDecl());
  if (field == nullptr || (field->getName() != "first" && field->getName() != "second")) return nullptr;
  auto strip = [](const Expr* e) {
    for (;;) {
      e = e->IgnoreParens();
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(e); ic != nullptr && ic->getCastKind() == CK_NoOp)
        e = ic->getSubExpr();
      else if (const auto* mt = dyn_cast<MaterializeTemporaryExpr>(e))
        e = mt->getSubExpr();
      else
        return e;
    }
  };
  auto onIterator = [](const Expr* e, OverloadedOperatorKind op) -> const CXXOperatorCallExpr* {
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
    if (oc == nullptr || oc->getOperator() != op || oc->getNumArgs() != 1) return nullptr;
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
    if (md == nullptr || !inSystemHeader(*md)) return nullptr;
    const CXXRecordDecl* rd = oc->getArg(0)->getType().getNonReferenceType()->getAsCXXRecordDecl();
    return rd != nullptr && isFlatMapIterator(rd) ? oc : nullptr;
  };
  const Expr* base = strip(m.getBase());
  if (!m.isArrow()) return onIterator(base, OO_Star);
  // it->second: proxy.operator->() on the proxy from it.operator->().
  const auto* proxy = dyn_cast<CXXOperatorCallExpr>(base);
  if (proxy == nullptr || proxy->getOperator() != OO_Arrow || proxy->getNumArgs() != 1) return nullptr;
  const auto* pmd = dyn_cast_or_null<CXXMethodDecl>(proxy->getDirectCallee());
  if (pmd == nullptr || !inSystemHeader(*pmd) || pmd->getParent()->getName() != "pointer") return nullptr;
  return onIterator(strip(proxy->getArg(0)), OO_Arrow);
}

// `wide`: the stream is std::wcout, std::wcerr or std::wclog; it
// also takes wide literals and std::wstring/std::wstring_view, and widens
// ordinary text ([ostream.inserters.character]).
bool Checker::insertable(const Expr* arg, bool wide) {
  if (literalChoice(arg)) return true;
  const Expr* a = arg->IgnoreParenImpCasts();
  if (const auto* lit = dyn_cast<StringLiteral>(a)) return lit->isOrdinary() || (wide && lit->isWide());
  if (const auto* ch = dyn_cast<CharacterLiteral>(a))
    return ch->getKind() == CharacterLiteralKind::Ascii || (wide && ch->getKind() == CharacterLiteralKind::Wide);
  QualType t = arg->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
  if (t->isBooleanType() || t->isIntegerType()) return !t->isEnumeralType();
  if (t->isRealFloatingType()) return true;
  // STN-174, [fs.path.io]: a std::filesystem::path is written as
  // std::quoted(p.string()).
  if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
      rd != nullptr && pork::library::systemDeclaration(*rd)) {
    std::string n = rd->getQualifiedNameAsString();
    if (n == "std::filesystem::path" || n == "std::filesystem::__cxx11::path") return true;
    // The Filesystem TS (ISO/IEC TS 18822, 8.6.2 path inserter): the same
    // quoted output of p.string() for std::experimental::filesystem::path.
    static const std::set<std::string, std::less<>> tsPath = {
        "std::experimental::filesystem::path", "std::experimental::filesystem::v1::path",
        "std::experimental::filesystem::v1::__cxx11::path"};
    if (tsPath.contains(n)) return true;
    // [fs.dir.entry.io] (LWG 3171): `os << d` is `os << d.path()`, the path
    // the entry holds; nothing asks the file system.
    if (n == "std::filesystem::directory_entry" || n == "std::filesystem::__cxx11::directory_entry") return true;
    // [time.cal.day.nonmembers] ... [time.cal.ymwdlast.nonmembers]:
    // a calendar value is written through std::format with a fixed
    // specification ("{:%F}" and the like), and an invalid value adds
    // " is not a valid ..."; only integer fields, no code of the program's
    // own runs.
    static const std::set<std::string> calendar = {
        "std::chrono::day",           "std::chrono::month",          "std::chrono::year",
        "std::chrono::weekday",       "std::chrono::weekday_indexed", "std::chrono::weekday_last",
        "std::chrono::month_day",     "std::chrono::month_day_last", "std::chrono::month_weekday",
        "std::chrono::month_weekday_last", "std::chrono::year_month", "std::chrono::year_month_day",
        "std::chrono::year_month_day_last", "std::chrono::year_month_weekday",
        "std::chrono::year_month_weekday_last"};
    if (calendar.contains(n)) return true;
  }
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getTemplateArgs().size() == 0) return false;
  std::string name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  bool system = pork::library::systemDeclaration(*spec);
  // [bitset.operators]: the bits as characters '0' and '1'.
  if (name == "std::bitset" && system) return true;
  // [complex.ops]: "(re,im)" with the stream's flags; only for float,
  // double and long double, so no code of the program's own runs.
  if (name == "std::complex" && system) {
    const TemplateArgument& v = spec->getTemplateArgs()[0];
    return v.getKind() == TemplateArgument::Type && v.getAsType()->isRealFloatingType();
  }
  // [time.duration.io]: the count, then the unit suffix; only for an
  // arithmetic count, so no code of the program's own runs.
  if (name == "std::chrono::duration" && system) {
    const TemplateArgument& v = spec->getTemplateArgs()[0];
    return v.getKind() == TemplateArgument::Type && v.getAsType()->isArithmeticType() &&
           !v.getAsType()->isEnumeralType();
  }
  if (name == "std::chrono::time_point" && system) {
    bool unused = false;
    return outputTimePoint(*spec, unused);
  }
  if (name != "std::basic_string" && name != "std::basic_string_view") return false;
  const TemplateArgument& ch = spec->getTemplateArgs()[0];
  if (ch.getKind() != TemplateArgument::Type) return false;
  if (wide) return ch.getAsType()->isWideCharType();
  return isPlainChar(ch.getAsType());
}

// STN-170: en egen inserterare returnerar sin första parameter, själv eller
// som vänstra led i en kedja (`return out << a.value << " år";`).
Reason Checker::streamReturnSource(const Expr* e) {
  const auto* dr = e != nullptr ? dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts()) : nullptr;
  if (dr != nullptr && dr->getDecl() == streamReturn_) return std::nullopt;
  const Expr* inner = e != nullptr ? e->IgnoreParens() : nullptr;
  if (const auto* w = dyn_cast_or_null<ExprWithCleanups>(inner)) inner = w->getSubExpr();
  auto chain = inner != nullptr ? outputChain(inner) : std::nullopt;
  const Expr* root = inner;
  while (root != nullptr) {
    const CXXOperatorCallExpr* oc = insertionStep(root->IgnoreParenImpCasts());
    if (oc == nullptr) break;
    root = oc->getArg(0);
  }
  const auto* rootRef = root != nullptr ? dyn_cast<DeclRefExpr>(root->IgnoreParenImpCasts()) : nullptr;
  if (!chain || rootRef == nullptr || rootRef->getDecl() != streamReturn_)
    return std::string("an inserter may only return its stream parameter (STN-170)");
  return outputStatement(*chain);
}

// STN-170 del 1: deklarationen av en lokal utström. std::ofstream: utan
// argument, eller en sökväg (std::string, en literal) och
// möjligen ett öppningsläge (en konstant); std::ostringstream: utan argument
// eller ett läge. Aldrig en kopia eller flytt (strömmar kopieras inte,
// och en flytt skulle ge två namn på en buffert).
Reason Checker::streamLocal(const VarDecl& vd, const std::string& kind) {
  std::string head = "local variable '" + localName(vd) + "' of type " + kind;
  const auto* ce = vd.getInit() != nullptr ? dyn_cast<CXXConstructExpr>(vd.getInit()->IgnoreImplicit()) : nullptr;
  if (ce != nullptr && ce->getConstructor()->isCopyOrMoveConstructor())
    return head + " is moved from another stream (STN-170: a stream is never moved or copied)";
  if (ce == nullptr || !inSystemHeader(*ce->getConstructor()))
    return head + " is not constructed by std (STN-170)";
  if (vd.getType().isConstQualified() || vd.getType().isVolatileQualified())
    return head + " shall not be const or volatile (STN-170)";
  const ASTContext& ctx = vd.getASTContext();
  unsigned n = ce->getNumArgs();
  unsigned first = 0;
  bool file = kind == "std::ofstream" || kind == "std::ifstream" || kind == "std::fstream";
  std::string rule = kind == "std::ofstream" || kind == "std::ostringstream" ? "STN-170" : "STN-171";
  if ((file || kind == "std::istringstream" || kind == "std::stringstream") && n >= 1 && !isa<CXXDefaultArgExpr>(ce->getArg(0)) &&
      !ce->getArg(0)->getType()->isEnumeralType() && !ce->getArg(0)->getType()->isIntegerType()) {
    const Expr* arg = ce->getArg(0);
    QualType t = arg->getType().getNonReferenceType().getUnqualifiedType();
    // [ofstream.cons], [ifstream.cons]: sökvägen läses som en NUL-avslutad
    // sträng; en godtycklig const char* kan sakna NUL, en std::string och en
    // literal inte. [istringstream.cons]: texten kopieras ur en std::string
    // (eller en std::string_view, som har sin längd).
    // STN-187: argv[k] after main's guard on argc, a C string as well.
    bool literal = isa<StringLiteral>(arg->IgnoreParenImpCasts()) || (file && argvRead(arg));
    const auto* str = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
    std::string tn = str != nullptr ? str->getSpecializedTemplate()->getQualifiedNameAsString() : "";
    bool ok = tn == "std::basic_string" || (!file && tn == "std::basic_string_view");
    // STN-170: också en std::filesystem::path (STN-174). Konstruktorn läser
    // s.c_str() och sparar inget ([ifstream.cons]), som för en std::string.
    if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl(); file && rd != nullptr) {
      std::string qn = rd->getQualifiedNameAsString();
      ok = ok || ((qn == "std::filesystem::path" || qn == "std::filesystem::__cxx11::path") &&
                  pork::library::systemDeclaration(*rd));
    }
    if (!literal && !ok)
      return head + (file ? " is opened with a path of type " : " is constructed from a value of type ") +
             t.getAsString() + " (" + rule +
             (file ? ": a std::string, a std::filesystem::path or a literal)"
                   : ": a std::string, a std::string_view or a literal)");
    if (!literal) {
      markRead(arg);
      if (auto r = expr(arg)) return r;
    }
    first = 1;
  }
  for (unsigned i = first; i < n; ++i) {
    const Expr* a = ce->getArg(i);
    if (isa<CXXDefaultArgExpr>(a)) continue;
    if (!a->isCXX11ConstantExpr(ctx)) return head + " is opened with a mode that is not a constant (" + rule + ")";
  }
  // En fil är ut- eller indata utanför programmet; en sträng bara en std-typ.
  if (kind == "std::ofstream") callees_.emplace("output:" + kind, Callee{kind, "output " + kind, true, ""});
  else if (kind == "std::ifstream") callees_.emplace("input:" + kind, Callee{kind, "input " + kind, true, ""});
  else if (kind == "std::fstream") {
    callees_.emplace("input:" + kind, Callee{kind, "input " + kind, true, ""});
    callees_.emplace("output:" + kind, Callee{kind, "output " + kind, true, ""});
  }
  // These three are accepted from a receipt by every run (trustedHere in
  // core/Classify.cpp, STN-228): keep the two lists alike.
  else callees_.emplace("type:" + kind, Callee{kind, kind == "std::ostringstream"  ? "type std::basic_ostringstream"
                                                     : kind == "std::stringstream" ? "type std::basic_stringstream"
                                                                                    : "type std::basic_istringstream",
                                               true, ""});
  return std::nullopt;
}

// STN-170 del 1: medlemmar som godtas på en lokal utström. Frågorna
// läser strömmen; close och flush ändrar den (bara som egen sats).
std::optional<bool> Checker::streamMember(const CXXMethodDecl& md, const std::string& kind) {
  if (isa<CXXConversionDecl>(md)) return false;  // `if (f)`
  std::string n = md.getNameAsString();
  if (n == "good" || n == "fail" || n == "bad" || n == "eof" || n == "operator!") return false;
  bool file = kind == "std::ofstream" || kind == "std::ifstream" || kind == "std::fstream";
  if (file && n == "is_open") return false;
  // STN-171 part 3: seeking in a stream of both directions (the direction
  // is followed by streamDirections).
  bool both = kind == "std::fstream" || kind == "std::stringstream" || kind == "std::iostream&";
  if (both && (n == "seekg" || n == "seekp")) return true;
  // STN-231: clear() sets the state flags of any local stream ([iostate.flags]).
  if (n == "clear") return true;
  // STN-170, STN-230: str() is a copy of the buffer of any string stream;
  // str(value) replaces the buffer (it changes the stream, not its state
  // flags); view() is a std::string_view of the buffer, which the loan
  // model makes borrow the stream ([stringbuf.members]).
  bool anyString = kind == "std::ostringstream" || kind == "std::stringstream" || kind == "std::istringstream";
  if (anyString && n == "str" && md.getNumParams() == 0) return false;
  if (anyString && n == "str" && md.getNumParams() == 1) return true;
  if (anyString && n == "view" && md.getNumParams() == 0) return false;
  bool out = kind.find("std::o") == 0 || kind == "std::stringstream" || kind == "std::fstream" || kind == "std::iostream&";
  if (((n == "flush" || n == "put") && out) || (file && n == "close")) return true;
  return std::nullopt;
}

// STN-170 del 1, STN-171: en lokal ström som strömreglerna gäller för
// (typen är inte en värdetyp genom en trust-fil, se declStmt).
bool Checker::streamRule(const Expr* e) {
  if (localAnyStream(e).empty()) return false;
  const auto* vd = cast<VarDecl>(cast<DeclRefExpr>(e->IgnoreParenImpCasts())->getDecl());
  return types_.whyNotValue(vd->getType()).has_value();
}

// STN-21, STN-171: hela villkoret i if och while får vara en inläsning, eller
// (STN-171, tillägg) operander till &&, || och ! där någon är en inläsning.
Reason Checker::condition(const Expr* e) {
  if (auto in = inputExpr(e)) return inputStatement(*in);
  if (hasInputOperand(e)) return inputOperands(e);
  return effectAllowed(e, false);
}

const Expr* Checker::logicalOperand(const Expr* e) {
  e = e->IgnoreParenImpCasts();
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParenImpCasts();
  return e;
}

// STN-171 (tillägg): är någon operand till &&, || och ! (genom parenteser)
// en inläsning?
bool Checker::hasInputOperand(const Expr* e) {
  if (e == nullptr) return false;
  const Expr* x = logicalOperand(e);
  if (inputExpr(x)) return true;
  if (const auto* b = dyn_cast<BinaryOperator>(x); b != nullptr && b->isLogicalOp())
    return hasInputOperand(b->getLHS()) || hasInputOperand(b->getRHS());
  if (const auto* u = dyn_cast<UnaryOperator>(x); u != nullptr && u->getOpcode() == UO_LNot)
    return hasInputOperand(u->getSubExpr());
  return false;
}

// STN-171 (tillägg): varje operand till &&, || och ! är en inläsning (som en
// sats) eller ett uttryck utan sidoeffekter. && och || sekvenserar sina
// operander, och flödesanalyserna följer vägarna genom dem (en operand per
// block i CFG:n): ett mål läses i en senare operand bara efter inläsningen.
Reason Checker::inputOperands(const Expr* e) {
  const Expr* x = logicalOperand(e);
  if (auto in = inputExpr(x)) return inputStatement(*in);
  if (const auto* b = dyn_cast<BinaryOperator>(x); b != nullptr && b->isLogicalOp()) {
    if (auto r = inputOperands(b->getLHS())) return r;
    return inputOperands(b->getRHS());
  }
  if (const auto* u = dyn_cast<UnaryOperator>(x); u != nullptr && u->getOpcode() == UO_LNot)
    return inputOperands(u->getSubExpr());
  return expr(e);
}

// En manipulator för inläsning utan argument (`std::ws`, `std::hex`).
bool Checker::inputManipulator(const Expr* e) {
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* fd = dr != nullptr ? dyn_cast<FunctionDecl>(dr->getDecl()) : nullptr;
  if (fd == nullptr || !inSystemHeader(*fd)) return false;
  static const std::set<std::string> names = {"std::ws",  "std::skipws", "std::noskipws", "std::hex",
                                              "std::dec", "std::oct",    "std::boolalpha", "std::noboolalpha"};
  return names.contains(fd->getQualifiedNameAsString());
}

// STN-171: ett mål för inläsning: en skalär (inte pekare eller
// uppräkning) eller en std::string av char; för getline bara strängen.
bool Checker::readable(QualType t, bool getline) {
  t = t.getNonReferenceType().getCanonicalType();
  if (t.isConstQualified()) return false;
  t = t.getUnqualifiedType();
  if (!getline && (t->isBooleanType() || t->isRealFloatingType() || (t->isIntegerType() && !t->isEnumeralType())))
    return true;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::basic_string") return false;
  const TemplateArgument& ch = spec->getTemplateArgs()[0];
  return ch.getKind() == TemplateArgument::Type && isPlainChar(ch.getAsType());
}

// STN-171: `in >> a >> b`, `std::getline(in, s[, c])` som sats eller som
// hela villkoret. Varje mål skrivs som genom `T&` (det kan också bli kvar
// som det var, om läsningen misslyckas): det läses och skrivs.
Reason Checker::inputStatement(const InputExpr& in) {
  std::string what = in.getline ? "std::getline" : ">>";
  for (const Expr* t : in.targets) {
    if (!in.getline && inputManipulator(t)) continue;
    if (!readable(t->getType(), in.getline))
      return "reads a value of type " + t->getType().getNonReferenceType().getAsString() + " from " + in.stream +
             (in.getline ? " (STN-171: std::getline reads only into a std::string)"
                         : " (STN-171: only scalars other than pointers and enumerations, and std::string)");
    if (!t->isGLValue()) return "reads into a temporary from " + in.stream + " (STN-171)";
    if (auto r = written(t)) return r;
    noteWrites(t);
    if (const auto* dr = dyn_cast<DeclRefExpr>(t->IgnoreParenImpCasts()))
      if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && unassigned_.contains(vd)) {
        if (!inputAssigned_.contains(vd))
          return "local variable '" + localName(*vd) +
                 "' is read into before it is assigned, and used where the read may have failed (STN-171: a "
                 "failed read leaves it as it was)";
        // A read that succeeded assigned it: std's std::num_get stores the
        // value it reads ([facet.num.get.virtuals]); a facet of the
        // program's in the stream's locale could do otherwise.
        callees_.emplace("std::num_get", Callee{"std::num_get", "std::num_get", true, ""});
      }
  }
  if (in.delimiter != nullptr) {
    markRead(in.delimiter);
    if (auto r = expr(in.delimiter)) return r;
  }
  // The temporary stream's text is read when the stream is constructed,
  // before the read ([expr.call]/8); the stream ends with the statement.
  if (in.source != nullptr) {
    markRead(in.source);
    if (auto r = expr(in.source)) return r;
    // As a local std::istringstream (localStreamDecl): a std type only.
    callees_.emplace("type:std::istringstream",
                     Callee{"std::istringstream", "type std::basic_istringstream", true, ""});
  }
  if (in.stream == "std::cin" || in.stream == "std::istream&" || in.stream == "std::iostream&")
    callees_.emplace("input:" + in.stream, Callee{in.stream, "input " + in.stream, true, ""});
  return std::nullopt;
}

// STN-170: `out.precision(n)`, `width`, `fill`, `setf`, `unsetf` and
// `flags` as a statement, on an output stream STN-170 allows: they set the
// stream's format state as the manipulators do ([ios.base], [basic.ios]).
// nullopt: not such a call.
std::optional<Reason> Checker::formatStateCall(const Expr* e) {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
  const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
  if (md == nullptr || !inSystemHeader(*md)) return std::nullopt;
  static const std::set<std::string> names = {"precision", "width", "fill", "setf", "unsetf", "flags"};
  std::string owner = md->getParent()->getQualifiedNameAsString();
  if (!names.contains(md->getNameAsString()) || (owner != "std::ios_base" && owner != "std::basic_ios"))
    return std::nullopt;
  const Expr* root = mc->getImplicitObjectArgument()->IgnoreParenImpCasts();
  std::string stream = standardStream(root);
  if (stream == "std::cin") return std::nullopt;
  if (stream.empty()) stream = streamParameter(root);
  if (stream.empty()) stream = localStream(root);
  if (stream.empty() || stream.find("istream") != std::string::npos || stream.find("ifstream") != std::string::npos)
    return std::nullopt;
  for (const Expr* a : mc->arguments()) {
    markRead(a);
    if (auto r = expr(a)) return Reason(r);
  }
  if (stream != "std::ostringstream" && stream != "std::stringstream")
    callees_.emplace("output:" + stream, Callee{stream, "output " + stream, true, ""});
  return Reason(std::nullopt);
}

// as in oneEffectCall, an accessor whose result is only
// read (`v.begin()` handed to std::accumulate) is a read of its object
// in an inserted value too.
void Checker::markReadAccesses(const Expr* e) {
  std::function<void(const Stmt*)> find = [&](const Stmt* s) {
    if (s == nullptr || isa<LambdaExpr>(s)) return;
    if (const auto* c = dyn_cast<CallExpr>(s); c != nullptr && mayHaveEffect(c->getDirectCallee()) && readAccess(*c))
      readCalls_.insert(c);
    for (const Stmt* k : s->children()) find(k);
  };
  find(e);
}

// STN-170: the result of the built-in comma is the second operand.
// Recognise just one update, in either arm, between two static texts.
static const BinaryOperator* separatorComma(const ConditionalOperator& choice) {
  auto comma = [](const Expr* e) -> const BinaryOperator* {
    const auto* b = dyn_cast<BinaryOperator>(e->IgnoreParenImpCasts());
    return b && b->getOpcode() == BO_Comma ? b : nullptr;
  };
  auto literal = [](const Expr* e) {
    const auto* s = dyn_cast<StringLiteral>(e->IgnoreParenImpCasts());
    return s && s->isOrdinary();
  };
  const auto* b = comma(choice.getTrueExpr());
  const Expr* other = choice.getFalseExpr();
  if (!b) {
    b = comma(choice.getFalseExpr());
    other = choice.getTrueExpr();
  }
  return b && literal(b->getRHS()) && literal(other) ? b : nullptr;
}

static bool flagLiteral(const Expr* value) {
  value = value->IgnoreParenImpCasts();
  if (const auto* n = dyn_cast<IntegerLiteral>(value)) return n->getValue().isZero() || n->getValue().isOne();
  return isa<CXXBoolLiteralExpr>(value);
}

Reason Checker::outputStatement(const OutputChain& c) {
  const bool wide = c.stream == "std::wcout" || c.stream == "std::wcerr" || c.stream == "std::wclog";
  for (const OutputStep& step : c.steps) {
    const Expr* a = step.inserted;
    markReadAccesses(a);
    // STN-171 (2b): `out << in.rdbuf();` kopierar resten av en lokal
    // inström. Bara som enda insättning, och pekaren lämnar aldrig
    // uttrycket. `in` är en lokal av en annan typ än varje utström, så
    // de är olika objekt.
    if (const Expr* in = step.userInserter == nullptr ? rdbufSource(a) : nullptr; in != nullptr && streamRule(in)) {
      if (c.steps.size() != 1)
        return std::string("inserts in.rdbuf() together with other values (STN-171: only as the only insertion)");
      const auto* inRef = cast<DeclRefExpr>(in->IgnoreParenImpCasts());
      const auto* outRef = dyn_cast<DeclRefExpr>(c.root->IgnoreParenImpCasts());
      if (outRef != nullptr && outRef->getDecl() == inRef->getDecl())
        return "inserts the buffer of '" + inRef->getDecl()->getNameAsString() +
               "' into itself (STN-171: it would read what it writes)";
      markWrite(in);  // läspositionen flyttas
      continue;
    }
    if (step.userInserter != nullptr) {
      // En egen inserterare (STN-170): ett vanligt anrop som läser värdet;
      // anroparen är Stone bara om inserteraren är det.
      if (auto r = recordCallee(*step.userInserter)) return r;
      markRead(a);
      if (auto r = expr(a)) return r;
      continue;
    }
    if (manipulator(a)) continue;
    if (const CallExpr* m = manipulatorCall(a)) {
      if (auto r = expr(m->getArg(0))) return r;
      continue;
    }
    if (const CallExpr* q = quotedCall(a)) {
      for (const Expr* arg : q->arguments()) {
        if (literalChoice(arg)) {
          if (auto r = choiceConditions(arg)) return r;
          continue;
        }
        markRead(arg);
        if (auto r = expr(arg)) return r;
      }
      continue;
    }
    if (const CallExpr* q = quotedCString(a)) {
      for (unsigned i = 0; i < q->getNumArgs(); ++i) {
        const Expr* arg = q->getArg(i);
        markRead(arg);
        // the text: a char array read through its decay is the array itself.
        const Expr* used = arg;
        if (const auto* ic = dyn_cast<ImplicitCastExpr>(arg->IgnoreParens());
            i == 0 && ic != nullptr && ic->getCastKind() == CK_ArrayToPointerDecay)
          used = ic->getSubExpr();
        if (auto r = expr(used)) return r;
      }
      continue;
    }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(a->IgnoreParenImpCasts());
        mc != nullptr && mc->getMethodDecl() != nullptr && mc->getMethodDecl()->getNameAsString() == "rdbuf")
      return std::string("inserts the buffer of a stream that is not a local input stream (STN-171: its buffer may be "
                         "the program's own, or the same as the output's)");
    // STN-187: argv[k] where the flow shows k < argc (argvReadsOf): a
    // terminated string that lives while main runs, only printed.
    if (argvRead(a)) continue;
    // [expr.cond] sequences the test before the selected arm. The
    // assignment result is discarded and cannot lend out the flag.
    if (const auto* choice = dyn_cast<ConditionalOperator>(a->IgnoreParenImpCasts());
        choice && !wide && localStream(c.root).empty()) {
      if (const auto* comma = separatorComma(*choice)) {
        const auto* store = dyn_cast<BinaryOperator>(comma->getLHS()->IgnoreParens());
        const auto* lhs = store ? dyn_cast<DeclRefExpr>(store->getLHS()->IgnoreParens()) : nullptr;
        const auto* flag = lhs ? dyn_cast<VarDecl>(lhs->getDecl()) : nullptr;
        const Expr* test = choice->getCond();
        const Expr* variable = test->IgnoreParenImpCasts();
        if (!flag || !flag->getType()->isBooleanType() || flag->getType().isVolatileQualified() ||
            lhs->refersToEnclosingVariableOrCapture() || store->getOpcode() != BO_Assign ||
            !flagLiteral(store->getRHS()) || !isa<DeclRefExpr>(variable) || !variable->getType()->isBooleanType() ||
            !unreachedBy(*flag, {}) || insideTry(*store, flag->getASTContext().getParentMapContext()))
          return "side effect in a literal separator (STN-20: assign true, false, 0 or 1 to an unborrowed local bool "
                 "under a bool test outside a try block)";
        markRead(test);
        if (auto r = expr(test)) return r;
        if (auto r = assignment(store->getLHS(), store->getRHS())) return r;
        continue;
      }
    }
    if (const Expr* offset = literalSuffixOffset(a)) {
      markRead(offset);
      if (auto r = expr(offset)) return r;
      continue;
    }
    if (!insertable(a, wide) && cStringSource(a)) {
      // a `const char*` whose text is known to be terminated and
      // alive (cStringSource); the loan model follows c_str().
      markRead(a);
      // a char array read through its decay (literalArray, a
      // `const char (&)[N]` parameter): the array itself is what is used.
      const Expr* used = a;
      for (;;) {
        const auto* ic = dyn_cast<ImplicitCastExpr>(used->IgnoreParens());
        if (ic == nullptr || (ic->getCastKind() != CK_NoOp && ic->getCastKind() != CK_ArrayToPointerDecay)) break;
        used = ic->getSubExpr();
        if (ic->getCastKind() == CK_ArrayToPointerDecay) break;
      }
      if (auto r = expr(used)) return r;
      continue;
    }
    if (!insertable(a, wide))
      return "inserts a value of type " + a->getType().getNonReferenceType().getAsString() + " into " + c.stream +
             " (STN-170: only scalars, std::string, std::string_view, literals, manipulators, std::filesystem::path, "
             "std::bitset and std::complex of a floating-point type)";
    if (literalChoice(a)) {
      if (auto r = choiceConditions(a)) return r;
      continue;
    }
    // a sys_time near the minimum of a 64-bit count overflows in
    // the library; an assumption in the verdict, as a view's bounds are.
    if (const auto* tp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
            a->getType().getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl())) {
      bool pre = false;
      if (tp->getSpecializedTemplate()->getQualifiedNameAsString() == "std::chrono::time_point" &&
          outputTimePoint(*tp, pre) && pre) {
        const std::string what = "operator<<(sys_time) with the start of its day in range";
        callees_.emplace("precondition:" + what, Callee{what, "precondition " + what, true, ""});
      }
    }
    // a wide string literal into a wide stream, static text like
    // an ordinary one.
    if (const auto* lit = dyn_cast<StringLiteral>(a->IgnoreParenImpCasts()); wide && lit != nullptr && lit->isWide())
      continue;
    markRead(a);
    if (auto r = expr(a)) return r;
  }
  if (c.stream != "std::ostringstream" && c.stream != "std::stringstream")  // en sträng: typen redovisas vid deklarationen
    callees_.emplace("output:" + c.stream, Callee{c.stream, "output " + c.stream, true, ""});
  return std::nullopt;
}

// STN-17 (memset över hela objektet): varje skalär i t (fält, baser,
// element) är ett heltal, tecken, flyttal, bool eller enum. `wide`: någon
// av dem är bool, enum eller flyttal (där bara byten 0 ger ett giltigt
// värde). Annars skälet.
std::optional<std::string> Checker::memsetScalars(QualType t, bool& wide) const {
  t = t.getCanonicalType().getUnqualifiedType();
  if (const auto* a = dyn_cast<ConstantArrayType>(t.getTypePtr())) return memsetScalars(a->getElementType(), wide);
  if (t->isBooleanType() || t->isEnumeralType() || t->isRealFloatingType()) {
    wide = true;
    return std::nullopt;
  }
  if (t->isIntegerType()) return std::nullopt;
  if (t->isPointerType() || t->isMemberPointerType() || t->isNullPtrType())
    return "a pointer (" + t.getAsString() + ")";
  if (t->isReferenceType()) return "a reference";
  // STN-260: a struct of C, field by field.
  if (const RecordDecl* c = t->getAsRecordDecl();
      c != nullptr && !isa<CXXRecordDecl>(c) && !c->isUnion() && c->getDefinition() != nullptr) {
    for (const FieldDecl* f : c->getDefinition()->fields())
      if (auto r = memsetScalars(f->getType(), wide)) return r;
    return std::nullopt;
  }
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return "a value of type " + t.getAsString();
  for (const CXXBaseSpecifier& b : rd->getDefinition()->bases())
    if (auto r = memsetScalars(b.getType(), wide)) return r;
  for (const FieldDecl* f : rd->getDefinition()->fields())
    if (auto r = memsetScalars(f->getType(), wide)) return r;
  return std::nullopt;
}

// STN-17, the out-pointer form: `memset(out, 0, sizeof *out)` (or
// `sizeof(T)`) with out a `T *` parameter is not followed as a write of
// *out. The reason names the assignment that writes the same zeros and
// is followed: `*out = T{}` in C++ (a trivial class, an enum), `*out =
// (T){0}` in C, `*out = 0` for an arithmetic scalar (or a C enum). Another
// form or type: nullopt.
Reason Checker::memsetThroughPointer(const CallExpr& c) const {
  const ASTContext& ctx = types_.context();
  const auto* d = dyn_cast<DeclRefExpr>(c.getArg(0)->IgnoreParenImpCasts());
  const auto* p = d != nullptr ? dyn_cast<ParmVarDecl>(d->getDecl()) : nullptr;
  const auto* n = dyn_cast<UnaryExprOrTypeTraitExpr>(c.getArg(2)->IgnoreParenImpCasts());
  if (p == nullptr || !p->getType()->isPointerType() || n == nullptr || n->getKind() != UETT_SizeOf)
    return std::nullopt;
  QualType t = p->getType()->getPointeeType();
  if (t.isConstQualified() || t->isVoidType() || t->isIncompleteType() || t->isPointerType()) return std::nullopt;
  bool whole = false;
  if (n->isArgumentType()) {
    whole = ctx.hasSameUnqualifiedType(n->getArgumentType(), t);
  } else if (const auto* u = dyn_cast<UnaryOperator>(n->getArgumentExpr()->IgnoreParens());
             u != nullptr && u->getOpcode() == UO_Deref) {
    const auto* r = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParenImpCasts());
    whole = r != nullptr && r->getDecl() == p;
  }
  std::optional<llvm::APSInt> v = c.getArg(1)->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx);
  if (!whole || !v || *v != 0) return std::nullopt;
  const std::string name = p->getNameAsString();
  const std::string type = types_.typeName(t.getUnqualifiedType());
  // Only a form that compiles and sets the same zeros: no array (not
  // assignable), in C++ an enum as T{} (0 does not convert) and a class
  // only when trivial (no default member initializer, no constructor).
  std::string zero;
  if (t->isArrayType()) return std::nullopt;
  if (!ctx.getLangOpts().CPlusPlus) {
    if (t->isScalarType()) zero = "0";
    else if (t->isStructureType()) zero = "(" + type + "){0}";
  } else if (t->isEnumeralType()) {
    zero = type + "{}";
  } else if (t->isArithmeticType()) {
    zero = "0";
  } else if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
             rd != nullptr && rd->hasDefinition() && !rd->isUnion() && rd->isTrivial()) {
    zero = type + "{}";
  }
  if (zero.empty()) return std::nullopt;
  return "memset through the pointer '" + name + "' is not followed as a write of *" + name + ": write '*" + name +
         " = " + zero + "', which sets the same zeros (STN-17, the out-pointer form)";
}

// STN-17 (memset över hela objektet), som egen sats: `std::memset(&x, c,
// sizeof x)` skriver hela x. Formen (memsetWhole), en trivialt kopierbar typ
// utan pekare, och byten 0 om något i x är bool, enum eller flyttal.
Reason Checker::memsetStmt(const CallExpr& c) {
  const ASTContext& ctx = types_.context();
  auto m = memsetWhole(c);
  if (!m)
    if (auto w = bufferWrite(c)) return bufferWriteStmt(c, *w);
  if (!m)
    if (auto hint = memsetThroughPointer(c)) return hint;
  if (!m)
    return std::string("memset over something other than a whole local or reference parameter: the first argument "
                       "shall be &x (or an array x), the size sizeof x or sizeof(T) (STN-17, memset of a whole object)");
  const VarDecl* x = m->first;
  std::string name = "'" + x->getNameAsString() + "'";
  QualType t = x->getType().getNonReferenceType();
  if (t.isConstQualified()) return "memset over " + name + ", which is const (STN-17, memset of a whole object)";
  if (!t.isTriviallyCopyableType(ctx))
    return "memset over " + name + " of type " + types_.typeName(t) +
           ", which is not trivially copyable (STN-17, memset of a whole object)";
  bool wide = false;
  if (auto r = memsetScalars(t, wide))
    return "memset over " + name + ", which holds " + *r +
           (r->starts_with("a pointer") ? ": all bits zero is not surely null" : "") + " (STN-17, memset of a whole object)";
  const Expr* value = c.getArg(1);
  std::optional<llvm::APSInt> v = value->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx);
  if (wide && (!v || *v != 0))
    return "memset over " + name + " with a byte that may not be 0, while it holds a bool, an enumeration or a "
           "floating-point value (STN-17, memset of a whole object: only 0 is valid there)";
  markRead(value);
  if (auto r = expr(value)) return r;
  if (auto r = written(m->second)) return r;
  noteWrites(m->second);
  unassigned_.erase(x);
  return recordCallee(*libraryDeclaration(*memsetFunction(c)));  // betrodd via std.trust (std::memset)
}

// STN-39 (omtolkning av bitar): källans skalärer har inga utfyllnadsbitar.
// Källan och målet: heltal, tecken, bool, enum eller flyttal utom long
// double, eller arrayer av dem. Att bitarna är ett värde av målet (bool,
// enum utan fast typ) prövar Silver (SLV-11). Flyttal ger antagandet
// `iec559 T`.
std::optional<QualType> Checker::punScalar(QualType t) {
  t = t.getCanonicalType().getUnqualifiedType();
  while (const auto* a = dyn_cast<ConstantArrayType>(t.getTypePtr()))
    t = a->getElementType().getCanonicalType().getUnqualifiedType();
  if (t->isIntegralOrEnumerationType() ||
      (t->isRealFloatingType() && !t->isSpecificBuiltinType(BuiltinType::LongDouble)))
    return t;
  return std::nullopt;
}

// STN-39: a class whose every bit is a bit of an integer: a struct (not a
// union, not polymorphic, trivially copyable, not from std) whose bases and
// fields are integer or character types other than bool, arrays of them or
// such classes, no bit-fields and no reference, and without padding
// ([meta.unary.prop] has_unique_object_representations). Every bit pattern
// of it is a value, so bytes can be reinterpreted as it, and it as bytes.
std::optional<std::string> Checker::whyNotPunRecord(QualType t, unsigned depth) {
  const ASTContext& ctx = types_.context();
  t = t.getCanonicalType().getUnqualifiedType();
  while (const auto* a = dyn_cast<ConstantArrayType>(t.getTypePtr()))
    t = a->getElementType().getCanonicalType().getUnqualifiedType();
  if (t->isBooleanType()) return std::string("holds a bool");
  if (t->isEnumeralType()) return std::string("holds an enumeration");
  if (t->isIntegerType()) return std::nullopt;
  if (t->isRealFloatingType()) return std::string("holds a floating-point value");
  // STN-260: the bytes of a struct of C are not read for now, padded or not.
  if (const RecordDecl* c = t->getAsRecordDecl(); c != nullptr && !isa<CXXRecordDecl>(c))
    return std::string("is or holds a struct of C, whose bytes are not read for now (STN-260)");
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return "holds a " + types_.typeName(t);
  if (depth > 6) return std::string("is nested too deeply");
  if (rd->isUnion()) return std::string("is or holds a union");
  if (rd->isPolymorphic()) return std::string("is or holds a polymorphic class");
  if (pork::library::systemDeclaration(*rd)) return "holds a " + types_.typeName(t);
  if (!t.isTriviallyCopyableType(ctx)) return std::string("is not trivially copyable");
  for (const CXXBaseSpecifier& b : rd->bases()) {
    if (b.isVirtual()) return std::string("has a virtual base");
    if (auto w = whyNotPunRecord(b.getType(), depth + 1)) return w;
  }
  for (const FieldDecl* f : rd->fields()) {
    if (f->isBitField()) return "has the bit-field '" + f->getNameAsString() + "'";
    if (f->getType()->isReferenceType()) return "has the reference field '" + f->getNameAsString() + "'";
    if (auto w = whyNotPunRecord(f->getType(), depth + 1)) return w;
  }
  if (depth == 0 && !ctx.hasUniqueObjectRepresentations(t)) return std::string("has padding");
  return std::nullopt;
}

Reason Checker::punTypes(QualType to, QualType from, const std::string& what) {
  const ASTContext& ctx = types_.context();
  from = from.getUnqualifiedType();
  to = to.getUnqualifiedType();
  // A class on either side: a struct of integers without padding.
  for (QualType side : {from, to}) {
    QualType c = side.getCanonicalType();
    if (!c->isRecordType() || pork::library::systemDeclaration(*c->getAsRecordDecl())) continue;
    if (auto w = whyNotPunRecord(side); w && w->ends_with("(STN-260)"))
      return what + (side == from ? " reinterprets" : " gives") + " a value of type " + types_.typeName(side) +
             ", which " + *w;
    if (auto w = whyNotPunRecord(side))
      return what + (side == from ? " reinterprets" : " gives") + " a value of type " + types_.typeName(side) + ", which " +
             *w + ": a class shall have only integer and character fields (not bool), arrays of them or such classes, "
             "and no padding (STN-39, reinterpreting bits)";
  }
  bool fromRecord = from.getCanonicalType()->isRecordType() && !whyNotPunRecord(from);
  bool toRecord = to.getCanonicalType()->isRecordType() && !whyNotPunRecord(to);
  if (fromRecord || toRecord) {
    // The scalar side may be any type punScalar allows: the bits of the
    // record are all value bits, and a bool or enum target is SLV-11's.
    std::optional<QualType> f = fromRecord ? std::optional<QualType>(from) : punScalar(from);
    std::optional<QualType> t = toRecord ? std::optional<QualType>(to) : punScalar(to);
    if (f && t) {
      if (ctx.getTypeSizeInChars(to) != ctx.getTypeSizeInChars(from))
        return what + " between " + types_.typeName(from) + " and " + types_.typeName(to) +
               " of different sizes (STN-39, reinterpreting bits)";
      for (QualType q : {*f, *t})
        if (!q->isRecordType() && punScalar(q) && (*punScalar(q))->isRealFloatingType()) {
          QualType e = *punScalar(q);
          std::string n = "iec559 " + e.getAsString(ctx.getPrintingPolicy());
          callees_.emplace("iec559:" + n, Callee{n, n, true, ""});
        }
      return std::nullopt;
    }
  }
  std::optional<QualType> f = punScalar(from);
  if (!f)
    return what + " reinterprets a value of type " + types_.typeName(from) +
           ": the source shall be an integer, character, bool, enumeration or floating-point type (not long double), "
           "or an array of them, or a struct of integers without padding (STN-39, reinterpreting bits)";
  // bool och en enum utan fast typ har bitmönster som inte är värden; vilka
  // bitar som kommer beror på värdet, så Silver prövar det (SLV-11), som för
  // static_cast till en enum.
  std::optional<QualType> t = punScalar(to);
  if (!t)
    return what + " gives a value of type " + types_.typeName(to) +
           ": the target shall be an integer, character, bool, enumeration or floating-point type (not long "
           "double), or an array of them, or a struct of integers without padding (STN-39, reinterpreting bits)";
  if (ctx.getTypeSizeInChars(to) != ctx.getTypeSizeInChars(from))
    return what + " between " + types_.typeName(from) + " and " + types_.typeName(to) +
           " of different sizes (STN-39, reinterpreting bits)";
  for (QualType q : {*f, *t})
    if (q->isRealFloatingType()) {
      std::string n = "iec559 " + q.getAsString(ctx.getPrintingPolicy());
      callees_.emplace("iec559:" + n, Callee{n, n, true, ""});
    }
  return std::nullopt;
}

// STN-17, STN-39 (memcpy och memmove över hela objekt), som egen sats:
// `std::memcpy(&x, &y, sizeof x)` är `x = y`. Samma trivialt kopierbara typ
// utan pekare, eller en omtolkning (punTypes). memcpy: x och y är inte
// samma objekt.
Reason Checker::memcpyStmt(const CallExpr& c) {
  const ASTContext& ctx = types_.context();
  std::string fn = c.getDirectCallee()->getName().str();
  std::string rule = " (STN-17, " + fn + " of a whole object)";
  auto m = memcpyWhole(c);
  if (!m)
    if (auto w = bufferWrite(c)) return bufferWriteStmt(c, *w);
  if (!m)
    return fn + " other than between whole objects: the first argument shall be &x (or an array x) for a local or "
                "reference parameter x, the second &y (or an array y, or a string literal), the size sizeof of "
                "one of them or of their type" + rule;
  std::string name = "'" + m->x->getNameAsString() + "'";
  QualType tx = m->x->getType().getNonReferenceType();
  if (tx.isConstQualified()) return fn + " into " + name + ", which is const" + rule;
  if (m->from || m->fromVla) {
    // STN-253, STN-254: sizeof x bytes of a span of bytes into all of x, a
    // reinterpretation of those bytes as x (punTypes); Silver proves the
    // bytes are inside the span. The span is read as s[k] would be.
    QualType bytes = ctx.getConstantArrayType(ctx.UnsignedCharTy, llvm::APInt(64, ctx.getTypeSizeInChars(tx).getQuantity()),
                                              nullptr, ArraySizeModifier::Normal, 0);
    if (auto r = punTypes(tx, bytes, fn + " into " + name)) return *r;
    const Expr* source = m->from ? static_cast<const Expr*>(m->from->spanRef) : m->fromVla->array;
    const Expr* offset = m->from ? m->from->offset : m->fromVla->offset;
    markRead(source);
    if (auto r = expr(source)) return r;
    if (offset != nullptr) {
      markRead(offset);
      if (auto r = expr(offset)) return r;
    }
    if (auto r = written(m->xRef)) return r;
    noteWrites(m->xRef);
    unassigned_.erase(m->x);
    return recordCallee(*libraryDeclaration(*memcpyFunction(c)));
  }
  QualType ty = m->y != nullptr ? m->y->getType().getNonReferenceType() : m->literal->getType();
  if (!m->move && m->y == m->x)
    return fn + " from " + name + " to itself: the objects shall not overlap (memmove allows it)" + rule;
  bool same = ctx.hasSameUnqualifiedType(tx, ty);
  if (!same && m->literal != nullptr) {
    const auto* a = dyn_cast<ConstantArrayType>(tx.getCanonicalType().getTypePtr());
    same = a != nullptr && a->getElementType().getCanonicalType().getUnqualifiedType() == ctx.CharTy &&
           ctx.getTypeSizeInChars(tx) == ctx.getTypeSizeInChars(ty);
    if (!same) return fn + " into " + name + " from a string literal of another size or type" + rule;
  }
  if (same) {
    if (!tx.isTriviallyCopyableType(ctx))
      return fn + " into " + name + " of type " + types_.typeName(tx) + ", which is not trivially copyable" + rule;
    bool wide = false;
    if (auto r = memsetScalars(tx, wide))
      return fn + " into " + name + ", which holds " + *r +
             (r->starts_with("a pointer") ? ": a byte copy of a pointer is a loan the loan model does not follow" : "") +
             rule;
  } else if (auto r = punTypes(tx, ty, fn + " into " + name)) {
    return r;
  }
  if (m->yRef != nullptr) markRead(m->yRef);
  if (auto r = written(m->xRef)) return r;
  noteWrites(m->xRef);
  unassigned_.erase(m->x);
  return recordCallee(*libraryDeclaration(*memcpyFunction(c)));  // betrodd via std.trust
}

// STN-255: a write into a buffer of bytes, as its own statement. The
// target is writable; what is stored is bytes (a whole object without
// padding or pointers, a byte value, bytes of another buffer). The buffers
// and the expressions are read as s[k] would be; Silver proves the bytes are
// inside and, for memcpy between buffers, that they do not overlap.
Reason Checker::bufferWriteStmt(const CallExpr& c, const BufferWrite& w) {
  const ASTContext& ctx = types_.context();
  std::string fn = c.getDirectCallee()->getName().str();
  const std::string rule = " (STN-255, " + fn + " into a buffer of bytes)";
  std::string target = "'" + w.to.ref->getDecl()->getNameAsString() + "'";
  if (!w.to.writable) return fn + " into " + target + ", whose elements are const" + rule;
  if (w.kind == BufferWrite::Kind::store) {
    QualType tx = w.x->getType().getNonReferenceType();
    QualType bytes = ctx.getConstantArrayType(ctx.UnsignedCharTy, llvm::APInt(64, ctx.getTypeSizeInChars(tx).getQuantity()),
                                              nullptr, ArraySizeModifier::Normal, 0);
    if (auto r = punTypes(bytes, tx, fn + " from '" + w.x->getNameAsString() + "'")) return *r;
    markRead(w.xRef);
    if (auto r = expr(w.xRef)) return r;
  }
  std::vector<const Expr*> reads{w.to.ref, w.to.offset, w.value, w.count};
  if (w.from) {
    reads.push_back(w.from->ref);
    reads.push_back(w.from->offset);
  }
  for (const Expr* e : reads) {
    if (e == nullptr) continue;
    markRead(e);
    if (auto r = expr(e)) return r;
  }
  if (w.value != nullptr && !w.value->getType()->isIntegerType()) return fn + " with a value that is not an integer" + rule;
  if (w.count != nullptr && !w.count->getType()->isIntegerType()) return fn + " with a size that is not an integer" + rule;
  return recordCallee(*libraryDeclaration(*c.getDirectCallee()));  // betrodd via std.trust
}

}  // namespace pork::localcheck
