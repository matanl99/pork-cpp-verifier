// Checker's rules for statements, try and throw, constant tables, views, range for, paths and writes, returned references.
#include "Checker.hpp"
#include "CObservingArray.hpp"
#include "ProofCondition.hpp"
#include "PlainChar.hpp"
#include "JoinLoop.hpp"
#include "Lookup.hpp"
#include "LibraryOrigin.hpp"

using namespace clang;

namespace pork::localcheck {

// Skalärer i `fd` som får deklareras utan initierare: clangs analys av
// oinitierade värden har körts, och `maybe` är de som kan läsas otilldelade.
void Checker::allowUnassigned(const FunctionDecl& fd, std::set<const VarDecl*> maybe,
                     std::set<const UnaryOperator*> early, std::set<const DeclRefExpr*> assigned) {
  analysed_ = &fd;
  maybeUnassigned_ = std::move(maybe);
  addressBeforeAssigned_ = std::move(early);
  assignedRefs_ = std::move(assigned);
}

// `++p` on a local pointer that starts in an array: the reason names STN-191.
bool Checker::localPointerFromArray(const Expr* e) const {
  const VarDecl* v = array_positions::localRef(e);
  return v != nullptr && v->getInit() != nullptr && array_positions::intoArray(v->getInit(), types_.context());
}

// STN-188: locals that compositionRoots has judged as composition roots.
// STN-188: the name of a composition root (as the object of a call, or an
// argument); its class was judged by compositionRoots.
bool Checker::rootName(const Expr* e) const {
  const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParens());
  return d != nullptr && roots_.contains(dyn_cast<VarDecl>(d->getDecl()));
}

void Checker::allowRoots(std::set<const VarDecl*> roots) {
  roots_ = std::move(roots);
  for (const VarDecl* v : roots_) {
    const Expr* init = v->getInit();
    // a temporary among the arguments (a value parameter) wraps the
    // construction in its cleanups; the wrapper is the root's too.
    rootConstructs_.insert(init);
    if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr();
    rootConstructs_.insert(init->IgnoreImplicit());
  }
}

// STN-173: en medlem i en vytyp U (`view U S`) med samma namn och
// form som en i S: U:s eget pekarfält får indexeras och flyttas.
void Checker::allowViewField(const CXXMethodDecl& m, const ViewInfo& v) {
  viewRecord_ = m.getParent();
  viewMethod_ = &m;
  viewInfo_ = v;
  viewLabel_ = v.label;
}

// `data_` eller `this->data_`: ett pekarfält i vytypen, läst ur *this.
bool Checker::ownViewField(const Expr* e) const {
  if (viewRecord_ == nullptr) return false;
  const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
  if (m == nullptr || !isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts())) return false;
  const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
  return f != nullptr && f->getParent()->getCanonicalDecl() == viewRecord_->getCanonicalDecl() &&
         f->getType()->isPointerType();
}

// STN-173: bara S:s egna uttryck på vyns pekarfält, med S:s
// parameter oförändrad (viewMemberProblem): `data_[i]` i operator[](i),
// `data_[0]` i front(), `data_[size_ - 1]` i back(), `data_ += n` i
// remove_prefix(n). Då är antagandet `view U S` exakt S:s förvillkor.
bool Checker::viewFieldStep(const Expr* pointer, const Expr* offset, bool compound) {
  if (!ownViewField(pointer) || !offset->getType()->isIntegerType() || viewMethod_ == nullptr) return false;
  const CXXMethodDecl& m = *viewMethod_;
  std::string name = m.isOverloadedOperator() ? (m.getOverloadedOperator() == OO_Subscript ? "[]" : "")
                                              : m.getNameAsString();
  const Expr* o = offset->IgnoreParenImpCasts();
  auto literal = [&](const Expr* e, unsigned k) {
    const auto* l = dyn_cast<IntegerLiteral>(e->IgnoreParenImpCasts());
    return l != nullptr && l->getValue() == k;
  };
  bool ok = false;
  if (compound) {
    ok = name == "remove_prefix" && view_detail::paramRef(o) == m.getParamDecl(0);
  } else if (name == "[]") {
    ok = view_detail::paramRef(o) == m.getParamDecl(0);
  } else if (name == "front") {
    ok = literal(o, 0);
  } else if (name == "back") {
    const auto* b = dyn_cast<BinaryOperator>(o);
    ok = b != nullptr && b->getOpcode() == BO_Sub && view_detail::ownField(b->getLHS(), viewInfo_) == viewInfo_.size &&
         literal(b->getRHS(), 1);
  }
  if (!ok) return false;
  types_.assume(viewLabel_);
  return true;
}

// Levande variabler efter varje uttryck i funktionens CFG (STN-57, std::move).
// Undantaget (STN-17): `&x` till en lokal pekare och `[&x]` i en lambda som
// initierar x (localInitialization har följt dem).
void Checker::allowAliasInit(const std::set<const UnaryOperator*>& addresses,
                    std::set<std::pair<const LambdaExpr*, const VarDecl*>> captures) {
  for (const UnaryOperator* u : addresses) addressBeforeAssigned_.erase(u);
  aliasCaptures_ = std::move(captures);
}

void Checker::allowOutInit(std::set<const VarDecl*> structs, std::set<const Expr*> outArgs,
                  std::map<const VarDecl*, std::string> why) {
  outInitStructs_ = std::move(structs);
  outArgs_ = std::move(outArgs);
  outInitWhy_ = std::move(why);
}

// "local variable 'a' is not initialized", med var analysen såg en läsning.
std::string Checker::notInitialized(const VarDecl& vd) const {
  std::string out = "local variable '" + localName(vd) + "' is not initialized";
  if (auto it = outInitWhy_.find(&vd); it != outInitWhy_.end()) out += ": the function " + it->second;
  return out;
}

void Checker::setLiveness(const FunctionDecl& fd, std::map<const Stmt*, std::set<const VarDecl*>> live) {
  liveAfter_ = std::move(live);
  moveFunction_ = &fd;
}

// Funktionskroppen: inledande PORK_PRE/PORK_POST är rena villkor, sedan
// vanliga satser. `fd` = funktionen (nullptr för en lambdakropp: där finns
// inga kontrakt).
// STN-66: initieringslistan i en konstruktor, före kroppen. Objektet är inte
// färdigt, så ingen initierare får använda *this; när kroppen börjar ska
// alla fält vara initierade.
Reason Checker::ctorInits(const CXXConstructorDecl& ctor) {
  const CXXRecordDecl& rd = *ctor.getParent();
  std::set<const FieldDecl*> done;
  std::set<const Type*> bases;
  for (const CXXCtorInitializer* init : ctor.inits()) {
    const Expr* e = init->getInit();
    if (init->isBaseInitializer() && isa<InitListExpr>(e->IgnoreImplicit())) {
      // Aggregatbas: `Coordinates{a, b}` (STN-2), granskas som en egen initiering.
      if (usesThis(e)) return "initializer of base " + types_.typeName(QualType(init->getBaseClass(), 0)) +
                              " uses *this";
      if (auto r = effectAllowed(e)) return r;
      bases.insert(init->getBaseClass()->getCanonicalTypeUnqualified().getTypePtr());
      continue;
    }
    // STN-217: an inherited constructor passes its own parameters on to the
    // base's constructor ([class.inhctor.init]/1); the caller's arguments
    // were checked at the call, with the same parameter types.
    if (const auto* ih = dyn_cast<CXXInheritedCtorInitExpr>(e->IgnoreImplicit());
        ih != nullptr && init->isBaseInitializer()) {
      const CXXConstructorDecl* base = ih->getConstructor();
      if (pork::library::systemDeclaration(*base))
        return "constructor inherited from " + types_.typeName(QualType(init->getBaseClass(), 0)) +
               ", a library class (STN-217)";
      // The loan model sees no arguments here: only parameters through
      // which the base's constructor can neither borrow nor write, of a base
      // that bears no loans.
      std::string baseName = types_.typeName(QualType(init->getBaseClass(), 0));
      if (types_.borrows(QualType(init->getBaseClass(), 0)))
        return "constructor inherited from " + baseName + ", which may hold loans (STN-217)";
      for (const ParmVarDecl* prm : base->parameters()) {
        QualType t = prm->getType();
        bool ok = t->isReferenceType() ? t->getPointeeType().isConstQualified() && types_.isValueType(t.getNonReferenceType()) &&
                                             !types_.borrows(t.getNonReferenceType())
                                       : types_.isValueType(t) && !types_.borrows(t);
        if (!ok)
          return "constructor inherited from " + baseName + " with parameter '" + prm->getNameAsString() +
                 "' of type " + types_.typeName(t) + ": only values, by value or const& (STN-217)";
      }
      if (auto r = recordUserCode(*base)) return r;
      bases.insert(init->getBaseClass()->getCanonicalTypeUnqualified().getTypePtr());
      continue;
    }
    if (init->isBaseInitializer() || init->isDelegatingInitializer()) {
      const auto* ce = dyn_cast<CXXConstructExpr>(e->IgnoreImplicit());
      if (ce == nullptr) return std::string("unsupported base initializer");
      if (init->isBaseInitializer()) {
        // En trivial standardkonstruktor lämnar basens fält oinitierade
        // (som ett fält, STN-66); en tom bas har inget att initiera.
        if (isUninitializedConstruct(ce) && hasFields(QualType(init->getBaseClass(), 0)))
          return "base " + types_.typeName(QualType(init->getBaseClass(), 0)) + " of " + recordName(rd) +
                 " is not initialized by the constructor";
        bases.insert(init->getBaseClass()->getCanonicalTypeUnqualified().getTypePtr());
      }
      if (usesThis(ce))  // LocalCheck 7: en delegerande initierare har ingen bas
        return init->isDelegatingInitializer()
                   ? std::string("delegating initializer uses *this")
                   : "initializer of base " + types_.typeName(QualType(init->getBaseClass(), 0)) + " uses *this";
      if (auto r = constructorCall(*ce)) return r;
      if (init->isDelegatingInitializer()) return std::nullopt;  // målet initierar alla fält
      continue;
    }
    // STN-268: `: i(a)` with i a member of an anonymous scalar union of the
    // class initialises that union, a field of the class, with i active.
    if (const IndirectFieldDecl* ind = init->getIndirectMember();
        ind != nullptr && ind->getChainingSize() == 2) {
      const auto* anon = dyn_cast<FieldDecl>(*ind->chain_begin());
      if (anon != nullptr && anon->getType()->isUnionType() && anon->getParent() == &rd &&
          !types_.whyNotValue(anon->getType())) {
        if (const auto* d = dyn_cast<CXXDefaultInitExpr>(e)) e = d->getExpr();
        if (usesThisExceptInitialized(e, rd, done))
          return "initializer of '" + ind->getNameAsString() + "' uses *this";
        if (auto r = effectAllowed(e)) return r;
        done.insert(anon);
        continue;
      }
    }
    const FieldDecl* f = init->getMember();
    if (f == nullptr || init->isIndirectMemberInitializer())
      return std::string("member initializer of an anonymous struct or union");
    std::string name = "'" + f->getNameAsString() + "'";
    // En standardinitierare som konstruktorn använder granskas här, i
    // konstruktorns sammanhang, inte som CXXDefaultInitExpr i expr().
    if (const auto* d = dyn_cast<CXXDefaultInitExpr>(e)) e = d->getExpr();
    if (usesThisExceptInitialized(e, rd, done)) return "initializer of " + name + " uses *this";
    if (f->getType()->isReferenceType()) {
      const auto* ref = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
      const auto* p = ref == nullptr ? nullptr : dyn_cast<ParmVarDecl>(ref->getDecl());
      if (p == nullptr || !p->getType()->isReferenceType())
        return "reference field " + name + " must be bound to a reference parameter";
      markRead(e);
    } else if (types_.isOwnedArray(f->getType())) {
      if (auto r = arrayElements(e)) return r;
    } else if (staticStringInit(e, f->getType())) {
    } else if (types_.isPortArray(f->getType())) {
      // STN-51: a port array, like a port reference, is set only from a
      // parameter of the same type: a copy of the caller's references.
      const Expr* src = e;
      if (const auto* ce = dyn_cast<CXXConstructExpr>(src->IgnoreParenImpCasts());
          ce != nullptr && ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor())
        src = ce->getArg(0);
      const auto* ref = dyn_cast<DeclRefExpr>(src->IgnoreParenImpCasts());
      const auto* p = ref == nullptr ? nullptr : dyn_cast<ParmVarDecl>(ref->getDecl());
      if (p == nullptr || !types_.isPortArray(p->getType().getNonReferenceType()))
        return "port array " + name + " must be copied from a parameter of its type";
    } else if (auto r = effectAllowed(e)) {  // en egen initiering, som `T x = f(y);`
      return r;
    }
    done.insert(f);
  }
  // STN-183: arrays of scalars that the start of the body fills.
  std::set<const FieldDecl*> filled = bodyFills(ctor);
  // En bas utan initierare (trivial standardkonstruktor) lämnar sina fält
  // oinitierade, som ett fält utan initierare.
  for (const Subobject& o : subobjects(rd)) {
    if (o.field != nullptr && !done.contains(o.field) && !filled.contains(o.field))
      return "field '" + o.field->getNameAsString() + "' of " + recordName(rd) + " is not initialized by the constructor";
    if (o.base != nullptr && !bases.contains(o.type()->getCanonicalTypeUnqualified().getTypePtr()) &&
        hasFields(o.type()))
      return "base " + types_.typeName(o.type()) + " of " + recordName(rd) + " is not initialized by the constructor";
  }
  return std::nullopt;
}

// STN-183: the fields of the constructor's class that are arrays of
// scalars without an initializer and that the start of the body fills
// before anything uses *this: statements without `this` and without jumps,
// then for each such array `a[0] = e; ... a[k-1] = e;` with constant
// indices in order and `for (int i = k; i < N; ++i) a[i] = e;` up to its
// size, where no e uses *this. A use of *this (a read, a call, `this` as an
// argument) or anything else ends the start.
std::set<const FieldDecl*> Checker::bodyFills(const CXXConstructorDecl& ctor) const {
  std::set<const FieldDecl*> out;
  const auto* body = dyn_cast_or_null<CompoundStmt>(ctor.getBody());
  if (body == nullptr) return out;
  ASTContext& ctx = ctor.getASTContext();
  const CXXRecordDecl* rd = ctor.getParent();
  std::function<bool(const Stmt*)> usesThis = [&](const Stmt* x) {
    if (x == nullptr) return false;
    if (isa<CXXThisExpr>(x)) return true;
    return std::ranges::any_of(x->children(), [&](const Stmt* k) { return usesThis(k); });
  };
  std::function<bool(const Stmt*)> jumps = [&](const Stmt* x) {
    if (x == nullptr || isa<LambdaExpr>(x)) return false;
    if (isa<BreakStmt, ContinueStmt, ReturnStmt, GotoStmt, IndirectGotoStmt, CXXThrowExpr, CoreturnStmt>(x)) return true;
    return std::ranges::any_of(x->children(), [&](const Stmt* k) { return jumps(k); });
  };
  // `this->a[idx]` for an array field a of scalars without an initializer.
  auto element = [&](const Expr* l, const Expr*& idx) -> const FieldDecl* {
    const auto* as = dyn_cast<ArraySubscriptExpr>(l->IgnoreParens());
    if (as == nullptr) return nullptr;
    const auto* me = dyn_cast<MemberExpr>(as->getBase()->IgnoreParenImpCasts());
    const auto* f = me != nullptr ? dyn_cast<FieldDecl>(me->getMemberDecl()) : nullptr;
    if (f == nullptr || f->getParent() != rd || f->hasInClassInitializer() ||
        !isa<CXXThisExpr>(me->getBase()->IgnoreParenImpCasts()))
      return nullptr;
    const auto* at = ctx.getAsConstantArrayType(f->getType());
    if (at == nullptr || !at->getElementType()->isScalarType()) return nullptr;
    idx = as->getIdx()->IgnoreParenImpCasts();
    return f;
  };
  auto size = [&](const FieldDecl* f) {
    return static_cast<int64_t>(ctx.getAsConstantArrayType(f->getType())->getSize().getZExtValue());
  };
  // `a[idx] = e` with e not using *this.
  auto assignment = [&](const Stmt* st, const Expr*& idx) -> const FieldDecl* {
    const auto* e = dyn_cast_or_null<Expr>(st);
    const auto* bo = e != nullptr ? dyn_cast<BinaryOperator>(e->IgnoreParens()) : nullptr;
    if (bo == nullptr || bo->getOpcode() != BO_Assign || usesThis(bo->getRHS())) return nullptr;
    return element(bo->getLHS(), idx);
  };
  std::map<const FieldDecl*, int64_t> next;  // the next element to fill
  bool fillsStarted = false;
  for (const Stmt* st : body->body()) {
    const Expr* idx = nullptr;
    if (const FieldDecl* f = assignment(st, idx)) {
      std::optional<llvm::APSInt> c = idx->getIntegerConstantExpr(ctx);
      if (!c || c->getExtValue() != next[f]) break;
      ++next[f];
      fillsStarted = true;
      continue;
    }
    if (const auto* fs = dyn_cast<ForStmt>(st)) {
      // for (int i = c0; i < c1; ++i) a[i] = e;
      const auto* ds = dyn_cast_or_null<DeclStmt>(fs->getInit());
      const auto* i = ds != nullptr && ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
      const auto* cond =
          dyn_cast_or_null<BinaryOperator>(fs->getCond() != nullptr ? fs->getCond()->IgnoreParenImpCasts() : nullptr);
      const auto* inc = dyn_cast_or_null<UnaryOperator>(fs->getInc() != nullptr ? fs->getInc()->IgnoreParens() : nullptr);
      const Stmt* one = fs->getBody();
      if (const auto* cs = dyn_cast_or_null<CompoundStmt>(one)) one = cs->size() == 1 ? cs->body_front() : nullptr;
      const Expr* at = nullptr;
      const FieldDecl* f = one != nullptr ? assignment(one, at) : nullptr;
      const auto* atVar = at != nullptr ? dyn_cast<DeclRefExpr>(at) : nullptr;
      if (i == nullptr || !i->getType()->isIntegerType() || i->getInit() == nullptr || cond == nullptr ||
          (cond->getOpcode() != BO_LT && cond->getOpcode() != BO_LE) || inc == nullptr || !inc->isIncrementOp() ||
          f == nullptr || atVar == nullptr || atVar->getDecl() != i || fs->getConditionVariable() != nullptr)
        break;
      const auto* lhs = dyn_cast<DeclRefExpr>(cond->getLHS()->IgnoreParenImpCasts());
      const auto* incVar = dyn_cast<DeclRefExpr>(inc->getSubExpr()->IgnoreParens());
      std::optional<llvm::APSInt> c0 = i->getInit()->getIntegerConstantExpr(ctx);
      std::optional<llvm::APSInt> c1 = cond->getRHS()->getIntegerConstantExpr(ctx);
      if (lhs == nullptr || lhs->getDecl() != i || incVar == nullptr || incVar->getDecl() != i || !c0 || !c1 ||
          usesThis(cond) || jumps(fs->getBody()))
        break;
      // i is only read in the body: no write to it besides the increment.
      bool written = false;
      std::function<void(const Stmt*)> w = [&](const Stmt* x) {
        if (x == nullptr) return;
        if (const auto* u = dyn_cast<UnaryOperator>(x); u != nullptr && (u->isIncrementDecrementOp() || u->getOpcode() == UO_AddrOf))
          if (const auto* d = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParens()); d != nullptr && d->getDecl() == i)
            written = true;
        if (const auto* b = dyn_cast<BinaryOperator>(x); b != nullptr && b->isAssignmentOp())
          if (const auto* d = dyn_cast<DeclRefExpr>(b->getLHS()->IgnoreParens()); d != nullptr && d->getDecl() == i)
            written = true;
        for (const Stmt* k : x->children()) w(k);
      };
      w(fs->getBody());
      int64_t lo = c0->getExtValue(), end = c1->getExtValue() + (cond->getOpcode() == BO_LE ? 1 : 0);
      if (written || lo != next[f] || end != size(f) || lo >= end) break;
      next[f] = end;
      fillsStarted = true;
      continue;
    }
    // Before the fills: a statement that neither uses *this nor jumps.
    if (fillsStarted || usesThis(st) || jumps(st)) break;
  }
  for (const auto& [f, n] : next)
    if (n == size(f)) out.insert(f);
  return out;
}

namespace {
bool standardThrowName(const std::string& type) {
  static const std::set<std::string> allowed = {
      "std::logic_error",  "std::domain_error", "std::invalid_argument", "std::length_error",
      "std::out_of_range", "std::runtime_error", "std::range_error",     "std::overflow_error",
      "std::underflow_error"};
  return allowed.contains(type);
}

// SLV-244: a field a guard may read: of integer or bool type, not enum.
bool guardFieldType(QualType t) {
  return !t.isVolatileQualified() && !t->isEnumeralType() && !t->isReferenceType() && t->isIntegerType();
}

// SLV-244: a const method's class: no union, template, base, mutable,
// volatile or reference field, bit-field or anonymous union.
bool plainExitClass(const CXXRecordDecl& rd) {
  if (rd.isUnion() || rd.getDescribedClassTemplate() != nullptr || isa<ClassTemplateSpecializationDecl>(rd) ||
      rd.isDependentContext() || rd.getNumBases() != 0 || rd.getNumVBases() != 0)
    return false;
  for (const DeclContext* c = rd.getDeclContext(); c != nullptr; c = c->getParent())
    if (const auto* outer = dyn_cast<CXXRecordDecl>(c);
        outer != nullptr && (outer->getDescribedClassTemplate() != nullptr ||
                             isa<ClassTemplateSpecializationDecl>(outer)))
      return false;
  for (const FieldDecl* f : rd.fields()) {
    const QualType t = f->getType();
    if (f->isMutable() || f->isBitField() || f->isAnonymousStructOrUnion() || t.isVolatileQualified() ||
        t->isReferenceType())
      return false;
  }
  return true;
}

// SLV-244: the guard can observe only integral entry values and constants.
// Check the syntax even on a short-circuited path. Constant folding could
// otherwise hide calls or writes in a declaration that no build evaluates.
bool entryGuard(const Expr* e, const FunctionDecl& fd) {
  e = e->IgnoreParens();
  if (e->getType().isVolatileQualified() || !e->getType()->isIntegralOrEnumerationType()) return false;
  if (const auto* ref = dyn_cast<DeclRefExpr>(e)) {
    if (const auto* param = dyn_cast<ParmVarDecl>(ref->getDecl())) return param->getDeclContext() == &fd;
    if (const auto* var = dyn_cast<VarDecl>(ref->getDecl()))
      return !var->getType()->isReferenceType() && var->isUsableInConstantExpressions(fd.getASTContext());
    return isa<EnumConstantDecl>(ref->getDecl());
  }
  // SLV-244: a const method's own integer or bool field, by name or
  // through this, as the receiver holds it at entry.
  if (const auto* m = dyn_cast<MemberExpr>(e)) {
    const auto* md = dyn_cast<CXXMethodDecl>(&fd);
    const auto* field = dyn_cast<FieldDecl>(m->getMemberDecl());
    const auto* self = dyn_cast<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts());
    return md != nullptr && md->isConst() && !md->isStatic() && field != nullptr && self != nullptr &&
           field->getParent()->getCanonicalDecl() == md->getParent()->getCanonicalDecl() &&
           guardFieldType(field->getType());
  }
  if (const auto* c = dyn_cast<CastExpr>(e))
    return (c->getCastKind() == CK_LValueToRValue || c->getCastKind() == CK_IntegralCast ||
            c->getCastKind() == CK_IntegralToBoolean || c->getCastKind() == CK_NoOp) && entryGuard(c->getSubExpr(), fd);
  if (const auto* op = dyn_cast<BinaryOperator>(e))
    return !op->isAssignmentOp() && op->getOpcode() != BO_Comma &&
           entryGuard(op->getLHS(), fd) && entryGuard(op->getRHS(), fd);
  if (const auto* op = dyn_cast<UnaryOperator>(e))
    return !op->isIncrementDecrementOp() && entryGuard(op->getSubExpr(), fd);
  if (const auto* cond = dyn_cast<ConditionalOperator>(e))
    return entryGuard(cond->getCond(), fd) && entryGuard(cond->getTrueExpr(), fd) &&
           entryGuard(cond->getFalseExpr(), fd);
  return isa<IntegerLiteral, CXXBoolLiteralExpr, CharacterLiteral>(e);
}

Reason throwsIfReason(const FunctionDecl* fd, const ExceptionalExit& exit) {
  if (!fd || fd->isMain()) return "PORK_THROWS_IF requires a function other than main";
  // SLV-244: a static member function as a free one; a const method on
  // narrow conditions. A non-const method stays outside.
  if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && !md->isStatic()) {
    if (!md->isConst() || md->isVirtual() || isa<CXXConstructorDecl, CXXDestructorDecl, CXXConversionDecl>(md) ||
        md->isOverloadedOperator() || md->getDescribedFunctionTemplate() != nullptr ||
        md->getTemplatedKind() != FunctionDecl::TK_NonTemplate || md->isExplicitObjectMemberFunction() ||
        md->getRefQualifier() == RQ_RValue || md->getMethodQualifiers().hasVolatile())
      return "PORK_THROWS_IF requires a free function, a static member function or a const non-virtual method";
    if (!plainExitClass(*md->getParent()))
      return "PORK_THROWS_IF on a method requires a class without bases, templates, unions, bit-fields and "
             "mutable, volatile or reference fields";
  } else if (const auto* sm = dyn_cast<CXXMethodDecl>(fd);
             sm != nullptr && (sm->isOverloadedOperator() || sm->getTemplatedKind() != FunctionDecl::TK_NonTemplate)) {
    return "PORK_THROWS_IF requires a free function, a static member function or a const non-virtual method";
  }
  const auto* proto = fd->getType()->getAs<FunctionProtoType>();
  if (!proto || proto->hasDependentExceptionSpec() || proto->isNothrow())
    return "PORK_THROWS_IF requires a potentially throwing function";
  for (const ParmVarDecl* p : fd->parameters())
    if (!p->getType()->isIntegerType() || p->getType().isVolatileQualified())
      return "PORK_THROWS_IF requires integer or bool parameters by value";
  if (!fd->getReturnType()->isIntegerType() && !fd->getReturnType()->isVoidType())
    return "PORK_THROWS_IF requires an integer, bool or void return";
  const auto* type = exit.type.isNull() ? nullptr : exit.type->getAsCXXRecordDecl();
  if (!type || !library::systemDeclaration(*type) || !standardThrowName(type->getQualifiedNameAsString()))
    return "PORK_THROWS_IF requires a standard exception type from <stdexcept>";
  if (!exit.guard->IgnoreParenImpCasts()->getType()->isBooleanType() || !entryGuard(exit.guard, *fd))
    return "PORK_THROWS_IF requires a pure boolean guard over entry parameters, the receiver's fields and constants";
  return std::nullopt;
}
}  // namespace

Reason Checker::body(const Stmt* s, const FunctionDecl* fd) {
  // A function-try-block of a function that is not a constructor or a
  // destructor is a try block around the body ([except.pre]/4,
  // [except.handle]/16): its handlers see the parameters, and flowing off
  // one is flowing off the function. A constructor's or destructor's
  // handler rethrows: rejected.
  if (const auto* ts = dyn_cast_or_null<CXXTryStmt>(s)) {
    if (fd == nullptr || isa<CXXConstructorDecl, CXXDestructorDecl>(fd))
      return std::string("a function-try-block (STN-175: only a try block in the body)");
    return stmt(ts);
  }
  const auto* cs = dyn_cast_or_null<CompoundStmt>(s);
  if (cs == nullptr) return stmt(s);
  auto it = cs->body_begin();
  bool sawExit = false;
  for (; it != cs->body_end(); ++it) {
    if (auto exit = exceptionalExit(*it)) {
      if (sawExit) return "only one PORK_THROWS_IF per function";
      sawExit = true;
      if (auto r = throwsIfReason(fd, *exit)) return r;
      if (auto r = expr(exit->guard)) return r;
    } else if (const Expr* bound = proofCondition(*it)) {
      if (!fd) return std::string("PORK_PROVED_FOR in a lambda");
      // The runtime macro uses sizeof. An unsupported proof domain is
      // diagnosed separately and supplies no assumptions to Silver.
      if (!ctranslate::validProofCondition(bound, types_.context(), !isa<CXXConstructorDecl>(fd))) continue;
      pureCondition_ = true;
      markReadAccessors(bound);
      Reason r = expr(bound);
      pureCondition_ = false;
      if (r) return r;
    } else if (const Expr* cond = preCondition(*it)) {
      if (fd == nullptr) return std::string("PORK_PRE in a lambda");
      markReadAccessors(cond);
      if (auto r = expr(cond)) return r;
    } else if (auto a = fd == nullptr ? std::nullopt
                                      : assertMacro(*it, types_.context().getSourceManager(),
                                                    types_.context().getLangOpts())) {
      pureCondition_ = true;  // STN-20: ingen sidoeffekt i villkoret
      markReadAccessors(a->condition);
      Reason r = expr(a->condition);  // förvillkor (se CTranslate)
      pureCondition_ = false;
      if (r) return r;
    } else if (fd != nullptr && disabledAssert(*it, types_.context().getSourceManager(),
                                               types_.context().getLangOpts())) {
      // assert med NDEBUG: samma plats i inledningen, inget att granska.
    } else if (std::optional<Postcondition> post = postCondition(*it)) {
      if (fd == nullptr) return std::string("PORK_POST in a lambda");
      if (auto r = postReason(*fd, *post)) return r;
    } else if (const Expr* value = unchangedValue(*it)) {
      // SLV-49: ett heltal, bool eller enum, ett rent uttryck över
      // parametrarna och *this (inga lokala finns ännu: inledningen).
      if (fd == nullptr) return std::string("PORK_UNCHANGED in a lambda");
      if (isa<CXXConstructorDecl>(fd) || isa<CXXDestructorDecl>(fd))
        return std::string("PORK_UNCHANGED in a constructor or destructor");
      if (!value->getType()->isIntegralOrEnumerationType())
        return std::string("PORK_UNCHANGED needs an integer, bool or enum value");
      markRead(value);  // STN-144: som PORK_OLD
      if (auto r = expr(value)) return r;
    } else if (flowRequirement(*it) != nullptr) {
      // BRZ-1: the places are checked against the flow (FlowBuild); nothing
      // runs. In a lambda it does not hold (BRZ-6), which Bronze reports for
      // the enclosing function; the Stone verdict is not changed (BRZ-4).
    } else {
      break;
    }
  }
  Reason first;
  for (; it != cs->body_end(); ++it)
    if (note(first, stmt(*it))) return first;
  return first;
}

// The first reason is kept and returned; with collect_ the later ones are
// recorded and the caller goes on. True: stop here (no collection).
bool Checker::note(Reason& first, Reason r) {
  if (!r) return false;
  if (!first) {
    first = std::move(r);
    return collect_ == nullptr;
  }
  collect_->push_back(*r);
  return false;
}

Reason Checker::stmtImpl(const Stmt* s) {
  if (s == nullptr) return std::nullopt;

  // assert(c): bara villkoret är koden (se Assert.hpp), och det är rent.
  if (auto a = assertMacro(s, types_.context().getSourceManager(), types_.context().getLangOpts())) {
    pureCondition_ = true;  // STN-20: ingen sidoeffekt i villkoret (NDEBUG tar bort det)
    markReadAccessors(a->condition);
    Reason r = expr(a->condition);
    pureCondition_ = false;
    return r;
  }

  // STN-221: `[[assume(e)]];` is not evaluated, but an assumption that does
  // not hold is undefined: e is checked as an assert's condition, pure.
  if (std::vector<const Expr*> as = assumptions(s); !as.empty()) {
    for (const Expr* a : as) {
      pureCondition_ = inAssumption_ = true;
      markReadAccessors(a);
      Reason r = expr(a);
      pureCondition_ = inAssumption_ = false;
      if (r) return r;
    }
    return std::nullopt;
  }

  if (const auto* e = dyn_cast<Expr>(s)) {
    const Expr* inner = e;
    if (const auto* fe = dyn_cast<FullExpr>(inner)) inner = fe->getSubExpr();
    if (const auto* te = dyn_cast<CXXThrowExpr>(inner->IgnoreParens())) return throwStmt(*te);
    return exprStmt(e);
  }

  if (const auto* cs = dyn_cast<CompoundStmt>(s)) {
    Reason first;
    for (const Stmt* child : cs->body())
      if (note(first, stmt(child))) return first;
    return first;
  }
  if (isa<NullStmt, BreakStmt, ContinueStmt>(s)) return std::nullopt;
  if (const auto* rs = dyn_cast<ReturnStmt>(s)) {
    if (thisReturn_) {  // STN-73
      const auto* u = rs->getRetValue() ? dyn_cast<UnaryOperator>(stripNoOp(rs->getRetValue())) : nullptr;
      if (u == nullptr || u->getOpcode() != UO_Deref || !isa<CXXThisExpr>(stripNoOp(u->getSubExpr())))
        return std::string("a method returning its own class by reference may only return *this");
      return std::nullopt;
    }
    if (memberRef_) {  // STN-76
      if (auto r = memberRefSource(rs->getRetValue())) return r;
      return effectAllowedInBranches(rs->getRetValue());
    }
    // STN-10, STN-11: a writable result; each branch of `c ? a : b` may call
    // a function that changes the parameter, as the whole result may.
    if (pointerReturn_ && types_.owning().releases(analysed_))
      return effectAllowed(rs->getRetValue());
    if (pointerReturn_ && ownership_ && ownership_->produces()) return expr(rs->getRetValue());
    if (pointerReturn_ && mutableReturn_) return mutablePointerSource(rs->getRetValue());
    if (pointerReturn_) return pointerReturnSource(rs->getRetValue());
    if (streamReturn_) return streamReturnSource(rs->getRetValue());
    if (refReturn_ && mutableReturn_) {
      if (auto r = refReturnSource(rs->getRetValue())) return r;
      return effectAllowedInBranches(rs->getRetValue());
    }
    if (refReturn_) {
      if (auto r = refReturnSource(rs->getRetValue())) return r;
      markRead(rs->getRetValue());  // const T& till behållaren: en const-läsning
      return expr(rs->getRetValue());
    }
    return effectAllowed(rs->getRetValue());
  }
  if (const auto* ds = dyn_cast<DeclStmt>(s)) return declStmt(ds);
  // I källordning: villkorsvariabler och init-satser deklarerar lån och
  // get_if-pekare som villkor och kropp använder.
  if (const auto* is = dyn_cast<IfStmt>(s)) {
    // STN-143: `if consteval` har inget villkor; båda grenarna granskas.
    if (is->isConsteval())
      return inOrder([&] { return stmt(is->getThen()); }, [&] { return stmt(is->getElse()); });
    return inOrder([&] { return decls(is->getInit()); },
                   [&] { return decls(is->getConditionVariableDeclStmt()); },
                   // Hela villkoret får vara ett anrop med sidoeffekt: det
                   // utvärderas en gång, före grenarna, som en sats.
                   [&] { return condition(is->getCond()); }, [&] { return stmt(is->getThen()); },
                   [&] { return stmt(is->getElse()); });
  }
  // Som i if får hela villkoret vara ett anrop med sidoeffekt. Det
  // utvärderas helt före varje varv, som en sats först i loopen.
  if (const auto* ws = dyn_cast<WhileStmt>(s))
    return inOrder([&] { return decls(ws->getConditionVariableDeclStmt()); },
                   [&] { return condition(ws->getCond()); }, [&] { return stmt(ws->getBody()); });
  // The condition of do-while and for is evaluated whole before the next
  // iteration starts, as a while condition is: one call with a side effect
  // may stand there (STN-21). Input in a do-while condition is not among
  // STN-171's forms: it stays an expression as before.
  if (const auto* d = dyn_cast<DoStmt>(s))
    return inOrder([&] { return stmt(d->getBody()); },
                   [&] {
                     const Expr* c = d->getCond();
                     if (inputExpr(c) || hasInputOperand(c)) return expr(c);
                     return effectAllowed(c, false);
                   });
  if (const auto* fs = dyn_cast<ForStmt>(s))
    return inOrder([&] { return decls(fs->getInit()); },
                   [&] { return decls(fs->getConditionVariableDeclStmt()); },
                   [&] { return fs->getCond() != nullptr ? condition(fs->getCond()) : Reason{}; },
                   [&] { return exprStmt(fs->getInc()); },
                   [&] { return stmt(fs->getBody()); });
  if (const auto* ss = dyn_cast<SwitchStmt>(s))
    return inOrder([&] { return decls(ss->getInit()); },
                   [&] { return decls(ss->getConditionVariableDeclStmt()); },
                   [&] { return expr(ss->getCond()); }, [&] { return stmt(ss->getBody()); });
  if (const auto* c = dyn_cast<CaseStmt>(s))
    return inOrder([&] { return expr(c->getLHS()); }, [&] { return expr(c->getRHS()); },
                   [&] { return stmt(c->getSubStmt()); });
  if (const auto* d = dyn_cast<DefaultStmt>(s)) return stmt(d->getSubStmt());
  if (const auto* rf = dyn_cast<CXXForRangeStmt>(s)) return rangeFor(*rf);
  if (const auto* ts = dyn_cast<CXXTryStmt>(s)) return tryStmt(*ts);

  return std::string("unsupported statement: ") + s->getStmtClassName();
}

// STN-175: en undantagstyp som en hanterare får fånga.
bool Checker::catchableType(const CXXRecordDecl& rd) {
  static const std::set<std::string> allowed = {
      "std::exception",    "std::bad_alloc",     "std::logic_error",      "std::domain_error",
      "std::invalid_argument", "std::length_error", "std::out_of_range", "std::runtime_error",
      "std::range_error",  "std::overflow_error", "std::underflow_error",
      // [optional.bad.access], [variant.bad.access], [expected.bad],
      // [expected.bad.void], [any.bad.any.cast], [bad.cast]: what value(),
      // get, any_cast and std::expected::value throw; all derive from
      // std::exception.
      "std::bad_optional_access", "std::bad_variant_access", "std::bad_expected_access", "std::bad_any_cast",
      "std::bad_cast",
      // [syserr.syserr], [fs.class.filesystem.error]: what the <system_error>
      // and <filesystem> functions without an error_code& throw; a
      // filesystem_error is a system_error, which is a runtime_error.
      "std::system_error", "std::filesystem::filesystem_error"};
  if (pork::library::systemDeclaration(rd) && allowed.contains(rd.getQualifiedNameAsString()))
    return true;
  return ownException(&rd);  // the thrower checked the class
}

// STN-175: std::exception i översättningsenheten (för catch (...)), eller
// basen std::exception till en fångad typ.
const CXXRecordDecl* Checker::stdException(const CXXRecordDecl* rd, const ASTContext& ctx) {
  if (rd != nullptr) {
    std::vector<const CXXRecordDecl*> todo{rd};
    while (!todo.empty()) {
      const CXXRecordDecl* r = todo.back();
      todo.pop_back();
      if (r->getQualifiedNameAsString() == "std::exception") return r->getDefinition();
      if (r->hasDefinition())
        for (const CXXBaseSpecifier& b : r->getDefinition()->bases())
          if (const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl()) todo.push_back(base);
    }
    return nullptr;
  }
  auto& c = const_cast<ASTContext&>(ctx);
  for (const NamedDecl* ns : c.getTranslationUnitDecl()->lookup(&c.Idents.get("std")))
    if (const auto* n = dyn_cast<NamespaceDecl>(ns))
      for (const NamedDecl* d : n->lookup(&c.Idents.get("exception")))
        if (const auto* r = dyn_cast<CXXRecordDecl>(d); r != nullptr && r->getDefinition() != nullptr)
          return r->getDefinition();
  return nullptr;
}

// STN-175: `e.what()` på en hanterares undantagsobjekt. Anropet är
// virtuellt och objektet kan vara av en egen klass som betrodd kod kastat:
// dispatch till std::exception::what (varje override i källorna ska vara
// Stone). Det läser bara objektet (const, noexcept). nullopt: inte ett sådant anrop.
std::optional<Reason> Checker::caughtWhat(const Expr* e) {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
  const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
  if (md == nullptr || md->getNameAsString() != "what" || mc->getNumArgs() != 0) return std::nullopt;
  const auto* dr = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || !caughtNames_.contains(vd)) return std::nullopt;
  const CXXRecordDecl* ex = stdException(md->getParent(), types_.context());
  const CXXMethodDecl* what = nullptr;
  if (ex != nullptr)
    for (const CXXMethodDecl* m : ex->methods())
      if (m->getNameAsString() == "what") what = m;
  if (what == nullptr) return Reason("calls what() on the caught exception, whose base std::exception is not known (STN-175)");
  return recordCallee(*what, true);
}

// STN-175: ett try-block med hanterare för std:s undantag.
Reason Checker::tryStmt(const CXXTryStmt& ts) {
  for (unsigned i = 0; i < ts.getNumHandlers(); ++i) {
    const CXXCatchStmt* h = ts.getHandler(i);
    const VarDecl* ev = h->getExceptionDecl();
    const CXXRecordDecl* caught = nullptr;
    if (ev != nullptr) {
      QualType t = ev->getType();
      const auto* ref = t->getAs<LValueReferenceType>();
      QualType e = ref != nullptr ? ref->getPointeeType() : t;
      caught = e->getAsCXXRecordDecl();
      std::string name = e.getUnqualifiedType().getAsString();
      if (caught == nullptr || !catchableType(*caught))
        return "catches " + name + " (STN-175: only std::exception, the <stdexcept> types, std::bad_alloc, the "
               "vocabulary types' exceptions and classes derived from them)";
      if (ref == nullptr) return "catches " + name + " by value (STN-175: catch (const E&) or catch (...))";
      if (!e.isConstQualified() || e.isVolatileQualified())
        return "catches " + name + " by non-const reference (STN-175: catch (const E&) or catch (...))";
    }
    // Undantagsobjektet förstörs när hanteraren slutar, och e.what() är
    // virtuell: objektet kan vara av en egen klass som betrodd kod kastat.
    // Det är dispatch, som genom en port (STN-55).
    if (const CXXRecordDecl* ex = stdException(caught, types_.context()))
      if (const CXXDestructorDecl* d = ex->getDestructor())
        if (auto r = recordCallee(*d, true)) return r;
  }
  if (auto r = unassignedAcrossTry(ts)) return r;
  if (auto r = stmt(ts.getTryBlock())) return r;
  for (unsigned i = 0; i < ts.getNumHandlers(); ++i) {
    const CXXCatchStmt* h = ts.getHandler(i);
    if (const VarDecl* ev = h->getExceptionDecl()) caughtNames_.insert(ev);
    if (auto r = stmt(h->getHandlerBlock())) return r;
  }
  return std::nullopt;
}

// STN-175: `v = e;` as a whole statement in the block that holds the try
// statement, before it, gives v a value on every path into the try block,
// unless a label or a case between them lets a jump in skip the assignment.
// Only that form: other ways of assigning before the try are not looked at.
bool Checker::assignedBeforeTry(const CXXTryStmt& ts, const VarDecl& vd) const {
  auto parents = const_cast<ASTContext&>(types_.context()).getParents(ts);
  if (parents.size() != 1) return false;
  const auto* block = parents[0].get<CompoundStmt>();
  if (block == nullptr) return false;
  std::function<bool(const Stmt*)> hasLabel = [&](const Stmt* x) {
    if (x == nullptr) return false;
    if (isa<LabelStmt>(x) || isa<SwitchCase>(x)) return true;
    for (const Stmt* c : x->children())
      if (hasLabel(c)) return true;
    return false;
  };
  bool assigned = false;
  for (const Stmt* s : block->body()) {
    if (s == &ts) return assigned;
    if (hasLabel(s)) {
      assigned = false;  // a jump to the label skips what came before it
      continue;
    }
    const auto* bo = dyn_cast<BinaryOperator>(s);
    if (bo != nullptr && bo->getOpcode() == BO_Assign)
      if (const auto* dr = dyn_cast<DeclRefExpr>(bo->getLHS()->IgnoreParens()); dr != nullptr && dr->getDecl() == &vd)
        assigned = true;
  }
  return false;
}

// STN-17, STN-175: en lokal utan värde som tilldelas i try-blocket kan
// vara otilldelad i hanteraren och efter try-satsen (ett undantag kan komma
// före tilldelningen). Den får inte användas där.
Reason Checker::unassignedAcrossTry(const CXXTryStmt& ts) const {
  std::set<const VarDecl*> inTry;
  std::function<void(const Stmt*)> refs = [&](const Stmt* x) {
    if (x == nullptr) return;
    if (const auto* dr = dyn_cast<DeclRefExpr>(x))
      if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
          vd != nullptr && vd->hasLocalStorage() && !isa<ParmVarDecl>(vd) && !isInitialized(*vd))
        inTry.insert(vd);
    for (const Stmt* c : x->children()) refs(c);
  };
  refs(ts.getTryBlock());
  std::erase_if(inTry, [&](const VarDecl* vd) {  // deklarerade i try-blocket
    const SourceManager& sm = types_.context().getSourceManager();
    return !sm.isBeforeInTranslationUnit(vd->getLocation(), ts.getBeginLoc());
  });
  std::erase_if(inTry, [&](const VarDecl* vd) { return assignedBeforeTry(ts, *vd); });
  if (inTry.empty() || analysed_ == nullptr || analysed_->getBody() == nullptr) return std::nullopt;
  const SourceManager& sm = types_.context().getSourceManager();
  std::optional<std::string> found;
  std::function<void(const Stmt*)> after = [&](const Stmt* x) {
    if (x == nullptr || found) return;
    if (const auto* dr = dyn_cast<DeclRefExpr>(x))
      if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && inTry.contains(vd) &&
                                                              (sm.isBeforeInTranslationUnit(ts.getTryBlock()->getEndLoc(),
                                                                                            dr->getLocation())))
        found = "local variable '" + localName(*vd) +
                "' may be read before it is assigned: it is assigned in the try block at line " +
                std::to_string(sm.getSpellingLineNumber(ts.getBeginLoc())) +
                ", and an exception may come first (STN-17, STN-175)";
    for (const Stmt* c : x->children()) after(c);
  };
  after(analysed_->getBody());
  return found;
}

// STN-83: `throw std::length_error("...");` som egen sats: funktionen
// avslutas utan att returnera. Bara undantagstyperna i <stdexcept> med en
// strängliteral; konstruktorn registreras som antagandet "throws <typ>".
// `throw` i ett uttryck, omkastning och egna typer avvisas (STN-13).
// std::string (std::basic_string of char) from a system header, cv ignored.
bool Checker::stdString(QualType t) {
  t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::basic_string" ||
      pork::library::projectDeclaration(*spec))
    return false;
  const TemplateArgument& ch = spec->getTemplateArgs()[0];
  return ch.getKind() == TemplateArgument::Type && isPlainChar(ch.getAsType());
}

// The argument of a <stdexcept> constructor: a string literal, or a
// std::string when the parameter is one (the message is copied).
Reason Checker::messageArgument(const CXXConstructorDecl& ctor, const Expr* arg, const std::string& type) {
  if (isa<StringLiteral>(arg->IgnoreParenImpCasts())) return std::nullopt;
  QualType param = ctor.getParamDecl(0)->getType().getNonReferenceType();
  if (!stdString(param) || !stdString(arg->getType()))
    return "the argument of " + type + " must be a string literal or a std::string";
  markRead(arg);
  return expr(arg);
}

// `throw E(args);` with E an exception class of the program's own
// (OwnException.hpp). Its fields are value types; its constructor,
// destructor and what() are calls (Stone only if they are); an inherited
// <stdexcept> constructor takes a message as above.
Reason Checker::throwOwn(const CXXConstructExpr& ce, const CXXRecordDecl& rd) {
  std::string type = rd.getQualifiedNameAsString();
  Reason bad;
  forOwnClasses(&rd, [&](const CXXRecordDecl& c) {
    if (bad) return;
    for (const FieldDecl* f : c.fields())
      if (auto w = types_.whyNotValue(f->getType())) {
        bad = "throws " + type + ", whose field '" + f->getNameAsString() + "' is not a value type" + *w;
        return;
      }
    for (const CXXMethodDecl* m : c.methods())
      if (m->getNameAsString() == "what" && m->isUserProvided())
        if (auto r = recordCallee(*m)) {
          bad = r;
          return;
        }
  });
  if (bad) return bad;
  const CXXConstructorDecl* ctor = ce.getConstructor();
  if (ctor->isInheritingConstructor()) {
    const CXXConstructorDecl* base = ctor->getInheritedConstructor().getConstructor();
    if (base == nullptr || !stdExceptionType(*base->getParent()) || ce.getNumArgs() != 1)
      return "throws " + type + " with an inherited constructor that does not take a message (STN-83)";
    if (auto r = messageArgument(*base, ce.getArg(0), type)) return r;
    for (const CXXConstructorDecl* c : {base, ctor})
      if (std::string usr = usrOf(*c); !usr.empty())
        callees_.emplace(usr, Callee{displayName(*c), "throws " + type, true, ""});
    if (auto r = recordUserCode(*ctor)) return r;  // default member initialisers
  } else {
    if (ctor->isCopyOrMoveConstructor()) return "throws a copy of " + type + " (STN-83: construct it in the throw)";
    if (auto r = recordCallee(*ctor)) return r;
    for (const Expr* arg : ce.arguments()) {
      markRead(arg);
      if (auto r = expr(arg)) return r;
    }
  }
  if (const CXXDestructorDecl* d = rd.getDestructor()) {
    if (d->isUserProvided()) {
      if (auto r = recordCallee(*d)) return r;
    } else {
      if (std::string usr = usrOf(*d); !usr.empty()) callees_.emplace(usr, Callee{displayName(*d), "throws " + type, true, ""});
      if (auto r = recordUserCode(*d)) return r;  // the fields' destructors
    }
  }
  callees_.emplace("throws:" + type, Callee{type, "throws " + type, true, ""});
  return std::nullopt;
}

Reason Checker::throwStmt(const CXXThrowExpr& te) {
  // The owner grammar admits only literal throws and cleanup rethrows.
  if (ownership_ && (ownership_->owner() || ownership_->consumes()) &&
      (!te.getSubExpr() || isa<IntegerLiteral>(te.getSubExpr()->IgnoreParens()))) return {};
  const Expr* op = te.getSubExpr();
  if (op == nullptr) return std::string("rethrow (throw;) (STN-175: a handler may throw a <stdexcept> type, not rethrow)");
  for (;;) {
    op = op->IgnoreParens();
    if (const auto* x = dyn_cast<MaterializeTemporaryExpr>(op)) op = x->getSubExpr();
    else if (const auto* x = dyn_cast<CXXBindTemporaryExpr>(op)) op = x->getSubExpr();
    else if (const auto* x = dyn_cast<CXXFunctionalCastExpr>(op)) op = x->getSubExpr();
    else if (const auto* x = dyn_cast<ImplicitCastExpr>(op)) op = x->getSubExpr();
    else break;
  }
  const auto* ce = dyn_cast<CXXConstructExpr>(op);
  const CXXRecordDecl* rd = ce != nullptr ? ce->getConstructor()->getParent() : nullptr;
  std::string type = rd != nullptr ? rd->getQualifiedNameAsString() : "";
  if (rd != nullptr && ownException(rd)) return throwOwn(*ce, *rd);
  if (!standardThrowName(type))
    return std::string("throws something other than a <stdexcept> type with a string literal");
  if (ce->getNumArgs() != 1) return "the argument of " + type + " must be a string literal or a std::string";
  // [std.exceptions]: the constructor from const string& copies the
  // message; building or copying it may throw std::bad_alloc, as any string
  // operation. The argument is an ordinary expression.
  if (auto r = messageArgument(*ce->getConstructor(), ce->getArg(0), type)) return r;
  std::string usr = usrOf(*ce->getConstructor());
  if (usr.empty()) return std::string("throws (no USR)");
  callees_.emplace(usr, Callee{type + "::" + rd->getNameAsString(), "throws " + type, true, ""});
  if (const CXXDestructorDecl* d = rd->getDestructor())
    if (std::string du = usrOf(*d); !du.empty()) callees_.emplace(du, Callee{displayName(*d), "throws " + type, true, ""});
  return std::nullopt;
}

// for (T& x : v): v är en std::vector som är en väg. Behållaren är lånad
// under hela loopen (iteratorerna får inte ogiltigförklaras); x är ett
// element (öppen väg via x) eller en kopia.
// En variabel med statisk lagring som staticVariable godtar (constexpr
// eller const med konstant initiering).
bool Checker::constantTable(const Expr* e) const {
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParens());
  const auto* vd = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  return vd != nullptr && !vd->hasLocalStorage() && !staticVariable(*vd);
}

// Ett anrop (inte en operator på en vy) vars resultat är en const T&.
bool Checker::returnsConstRef(const Expr* e) {
  const auto* call = dyn_cast<CallExpr>(e->IgnoreImplicit()->IgnoreParens());
  const FunctionDecl* f = call ? call->getDirectCallee() : nullptr;
  if (f == nullptr || !call->isLValue()) return false;
  const auto* ref = f->getReturnType()->getAs<LValueReferenceType>();
  return ref != nullptr && ref->getPointeeType().isConstQualified();
}

// Ett intervall som är en temporär: ett prvalue, eller ett fält (.) i en.
bool Checker::temporaryRange(const Expr* e) {
  for (;;) {
    e = e->IgnoreParens();
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_NoOp)
      e = c->getSubExpr();
    else break;
  }
  if (e->isPRValue()) return true;
  const auto* m = dyn_cast<MemberExpr>(e);
  return m != nullptr && !m->isArrow() && isa<FieldDecl>(m->getMemberDecl()) && temporaryRange(m->getBase());
}

// STN-174: std::filesystem::directory_iterator
// och recursive_directory_iterator. Kopior delar position
// ([fs.class.directory.iterator]), så de godtas bara som intervallet i en
// range-for, byggda i intervalluttrycket och aldrig namngivna.
bool Checker::directoryIterator(const CXXRecordDecl& rd) {
  std::string n = rd.getQualifiedNameAsString();
  return n == "std::filesystem::directory_iterator" || n == "std::filesystem::recursive_directory_iterator" ||
         n == "std::filesystem::__cxx11::directory_iterator" ||
         n == "std::filesystem::__cxx11::recursive_directory_iterator";
}

Reason Checker::directoryLoop(const CXXForRangeStmt& rf, const CXXRecordDecl& rd) {
  const Expr* range = rf.getRangeInit()->IgnoreImplicit();
  if (const auto* fc = dyn_cast<CXXFunctionalCastExpr>(range)) range = fc->getSubExpr()->IgnoreImplicit();
  if (!isa<CXXConstructExpr>(range) || !inSystemHeader(*cast<CXXConstructExpr>(range)->getConstructor()))
    return "range-for over a " + rd.getNameAsString() +
           " that is not constructed in the range expression (copies share their position, STN-174)";
  for (const Expr* arg : cast<CXXConstructExpr>(range)->arguments())
    if (auto r = expr(arg)) return r;
  if (auto r = recordCallee(*cast<CXXConstructExpr>(range)->getConstructor())) return r;
  // begin(it), end(it), it != end, ++it och *it: betrodda std-anrop.
  for (const Stmt* part : {static_cast<const Stmt*>(rf.getBeginStmt()), static_cast<const Stmt*>(rf.getEndStmt()),
                           static_cast<const Stmt*>(rf.getCond()), static_cast<const Stmt*>(rf.getInc()),
                           static_cast<const Stmt*>(rf.getLoopVarStmt())}) {
    std::vector<const FunctionDecl*> calls;
    std::function<void(const Stmt*)> find = [&](const Stmt* st) {
      if (st == nullptr) return;
      if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && c->getDirectCallee() != nullptr)
        calls.push_back(c->getDirectCallee());
      if (const auto* c = dyn_cast<CXXConstructExpr>(st); c != nullptr && !c->getConstructor()->isTrivial())
        calls.push_back(c->getConstructor());
      if (const auto* ds = dyn_cast<DeclStmt>(st))
        for (const Decl* d : ds->decls())
          if (const auto* v = dyn_cast<VarDecl>(d)) find(v->getInit());
      for (const Stmt* k : st->children()) find(k);
    };
    find(part);
    for (const FunctionDecl* f : calls) {
      if (!inSystemHeader(*f)) return "range-for over a " + rd.getNameAsString() + " calls the program's code";
      if (auto r = recordCallee(*f)) return r;
    }
  }
  const VarDecl* var = rf.getLoopVariable();
  QualType vt = var->getType();
  const auto* ref = vt->getAs<LValueReferenceType>();
  if (vt->isRValueReferenceType()) return "range-for variable '" + var->getNameAsString() + "' is T&&";
  if (ref != nullptr && !ref->getPointeeType().isConstQualified())
    return "range-for variable '" + var->getNameAsString() + "' is a non-const reference";
  if (auto w = types_.whyNotValue(ref ? ref->getPointeeType() : vt))
    return "range-for variable '" + var->getNameAsString() + "' has type " + types_.typeName(vt) + *w;
  return stmt(rf.getBody());
}

const Expr* Checker::peel(const Expr* e) {
  for (;;) {
    e = e->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else return e;
  }
}

// The std::ranges::views object an expression names (`std::views::filter`).
std::string Checker::viewObject(const Expr* e) {
  const auto* dr = dyn_cast<DeclRefExpr>(peel(e));
  const auto* vd = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || pork::library::projectDeclaration(*vd)) return "";
  std::string n = vd->getQualifiedNameAsString();
  return n.starts_with("std::ranges::views::") ? n.substr(20) : "";
}

bool Checker::viewChain(const Expr* e, ViewChain& vc) {
  e = peel(e);
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
  if (oc == nullptr) return false;
  // An adaptor with its argument, if any (`take` and 2 in `views::take(2)`
  // and in `views::take(r, 2)`): checked the same in both spellings.
  auto adapt = [&](const std::string& what, const Expr* arg) {
    if (what == "reverse") return arg == nullptr;
    if (arg == nullptr) return false;
    if (what == "filter" || what == "transform") {
      vc.callables.push_back(arg);
      vc.filter = vc.filter || what == "filter";
      return true;
    }
    if ((what == "take" || what == "drop") && integral(arg)) {
      vc.counts.push_back(arg);
      vc.preconditions.push_back({"views::" + what + "(n) with n >= 0", nullptr, arg});
      return true;
    }
    return false;
  };
  const Expr* left = nullptr;
  if (oc->getOperator() == OO_Call) {
    std::string what = viewObject(oc->getArg(0));
    if (what == "iota") {
      if (oc->getNumArgs() != 3 || !integral(oc->getArg(1)) || !integral(oc->getArg(2))) return false;
      vc.counts.push_back(oc->getArg(1));
      vc.counts.push_back(oc->getArg(2));
      vc.preconditions.push_back({"views::iota(a, b) with a <= b", oc->getArg(1), oc->getArg(2)});
      return true;
    }
    // [range.adaptor.object]: `views::reverse(r)` is `r | views::reverse`,
    // `views::take(r, n)` is `r | views::take(n)`.
    if (oc->getDirectCallee() == nullptr || !inSystemHeader(*oc->getDirectCallee()) || oc->getNumArgs() < 2 ||
        oc->getNumArgs() > 3 || !adapt(what, oc->getNumArgs() == 3 ? oc->getArg(2) : nullptr))
      return false;
    left = oc->getArg(1);
  } else {
    if (oc->getOperator() != OO_Pipe || oc->getNumArgs() != 2 || oc->getDirectCallee() == nullptr ||
        !inSystemHeader(*oc->getDirectCallee()))
      return false;
    const Expr* adaptor = peel(oc->getArg(1));
    if (viewObject(adaptor) == "reverse") {
      // nothing to check
    } else if (const auto* call = dyn_cast<CXXOperatorCallExpr>(adaptor);
               call == nullptr || call->getOperator() != OO_Call || call->getNumArgs() != 2 ||
               !adapt(viewObject(call->getArg(0)), call->getArg(1))) {
      return false;
    }
    left = oc->getArg(0);
  }
  if (viewChain(left, vc)) return vc.base != nullptr;
  left = left->IgnoreParenImpCasts();
  if (!left->isGLValue() || !pathOf(left)) return false;
  vc.base = left;
  return true;
}

// the callables of a view: a lambda (or a local lambda) that takes its
// parameters by value or const&, satisfies STN-40, and writes nothing it
// captures by reference. The loop calls it while it runs.
Reason Checker::viewCallables(const ViewChain& vc) {
  for (const Expr* a : vc.callables) {
    const LambdaExpr* le = lambdaArgument(a);
    if (le == nullptr) {
      // a function name (`views::transform(twice)`), as for the
      // algorithms: the function is a callee, and it takes its parameters
      // by value or const& (it only reads the elements).
      const Expr* bare = peel(a);
      const FunctionDecl* named = nullptr;
      if (const auto* dr = dyn_cast<DeclRefExpr>(bare)) named = dyn_cast<FunctionDecl>(dr->getDecl());
      else named = functionName(bare);
      if (named != nullptr && !(isa<CXXMethodDecl>(named) && objectMember(cast<CXXMethodDecl>(named)))) {
        for (const ParmVarDecl* p : named->parameters()) {
          const auto* ref = p->getType()->getAs<LValueReferenceType>();
          if (p->getType()->isRValueReferenceType() || (ref != nullptr && !ref->getPointeeType().isConstQualified()))
            return "function '" + named->getNameAsString() + "' of a view takes a parameter by non-const reference";
        }
        if (auto r = recordCallee(*named)) return r;
        continue;
      }
      const VarDecl* f = lambdaVar(peel(a)->IgnoreImplicit());
      if (const auto* ce = dyn_cast<CXXConstructExpr>(peel(a)); f == nullptr && ce != nullptr && ce->getNumArgs() == 1)
        f = lambdaVar(ce->getArg(0));
      if (f == nullptr) return std::string("view argument that is not a lambda");
      le = lambdas_.at(f);
    } else if (auto r = captures(*le)) {
      return r;
    }
    if (!readingLambda(a)) return std::string("lambda of a view takes a parameter by non-const reference");
    std::vector<const CXXMethodDecl*> ops;
    const CXXRecordDecl* cls = le->getLambdaClass();
    if (const FunctionTemplateDecl* t = cls->getDependentLambdaCallOperator()) {
      for (const FunctionDecl* sp : t->specializations())
        if (const auto* m = dyn_cast<CXXMethodDecl>(sp)) ops.push_back(m);
    } else if (const CXXMethodDecl* m = cls->getLambdaCallOperator()) {
      ops.push_back(m);
    }
    if (ops.empty()) return std::string("lambda of a view without an instantiated call operator");
    for (const CXXMethodDecl* op : ops) {
      const LambdaBody& body = lambdaBody(*op);
      if (body.reason) return "in lambda of a view: " + *body.reason;
      for (const VarDecl* w : body.written)
        return "lambda of a view writes '" + w->getNameAsString() + "', captured by reference";
    }
  }
  for (const Expr* n : vc.counts) {
    markRead(n);
    if (auto r = expr(n)) return r;
  }
  return std::nullopt;
}

// The std calls and non-trivial constructions in s, outside lambdas: the
// view's own code.
void Checker::viewCalls(const Stmt* st, std::vector<const FunctionDecl*>& calls) {
  if (st == nullptr || isa<LambdaExpr>(st)) return;
  if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && c->getDirectCallee() != nullptr)
    calls.push_back(c->getDirectCallee());
  if (const auto* c = dyn_cast<CXXConstructExpr>(st); c != nullptr && !c->getConstructor()->isTrivial())
    calls.push_back(c->getConstructor());
  if (const auto* ds = dyn_cast<DeclStmt>(st))
    for (const Decl* d : ds->decls())
      if (const auto* v = dyn_cast<VarDecl>(d)) viewCalls(v->getInit(), calls);
  for (const Stmt* k : st->children()) viewCalls(k, calls);
}

// the preconditions of a view, checked when both sides are constants;
// otherwise an assumption in the verdict, left to Silver as an index is.
Reason Checker::viewPreconditions(const ViewChain& vc, const std::string& where) {
  for (const ViewChain::Precondition& p : vc.preconditions) {
    Expr::EvalResult lo, hi;
    bool known = p.hi->EvaluateAsInt(hi, types_.context()) &&
                 (p.lo == nullptr || p.lo->EvaluateAsInt(lo, types_.context()));
    if (known) {
      llvm::APSInt low = p.lo != nullptr ? lo.Val.getInt() : llvm::APSInt::get(0);
      if (llvm::APSInt::compareValues(low, hi.Val.getInt()) > 0) return where + " against " + p.what;
      continue;
    }
    callees_.emplace("precondition:" + p.what, Callee{p.what, "precondition " + p.what, true, ""});
  }
  return std::nullopt;
}

// a view built as an argument of a std call whose result is a
// number or a bool (`std::ranges::distance(v | std::views::filter(even))`,
// `std::ranges::count_if(v | std::views::take(3), odd)`). The view is a
// temporary that lives for the call, as in a range-for: its callables,
// preconditions and own code are checked as there, with the trust prefix
// view-argument:. Nothing the call returns can point into the view. The
// arguments accepted here are skipped by expr.
Reason Checker::viewArguments(const Expr* e) {
  const auto* call = dyn_cast<CallExpr>(e);
  const FunctionDecl* callee = call != nullptr ? call->getDirectCallee() : nullptr;
  if (callee == nullptr || !inSystemHeader(*callee)) return std::nullopt;
  QualType rt = call->getType().getCanonicalType();
  if (!(rt->isIntegerType() || rt->isBooleanType()) || rt->isEnumeralType()) return std::nullopt;
  for (const Expr* a : call->arguments()) {
    const auto* temp = dyn_cast<MaterializeTemporaryExpr>(a->IgnoreImpCasts());
    if (temp == nullptr) continue;
    ViewChain vc;
    if (!viewChain(temp, vc)) continue;
    if (auto r = viewCallables(vc)) return r;
    if (auto r = viewPreconditions(vc, "a view argument")) return r;
    // As the range-for variable: the call's own code-running arguments
    // only read what the view gives them (a filter_view must not be
    // written through, [range.filter.iterator]).
    // (A niebloid's object, `std::ranges::distance` itself, is no argument.)
    unsigned first = objectBeforeParameters(call, callee) ? 1 : 0;
    for (unsigned i = first; i < call->getNumArgs(); ++i)
      if (const Expr* other = call->getArg(i); other != a && !isa<CXXDefaultArgExpr>(other->IgnoreImplicit()) && callable(other) &&
          !readingCallable(other))
        return "a view argument with a callable that may write its elements" +
               std::string(vc.filter ? ": writes through a filter_view (the predicate must keep holding, "
                                       "[range.filter.iterator])"
                                     : "");
    std::vector<const FunctionDecl*> calls;
    viewCalls(temp, calls);
    viewArgument_ = true;
    for (const FunctionDecl* f : calls) {
      if (!inSystemHeader(*f)) {
        viewArgument_ = false;
        return std::string("a view argument calls the program's code");
      }
      if (auto r = recordCallee(*f)) {
        viewArgument_ = false;
        return r;
      }
    }
    viewArgument_ = false;
    if (vc.base != nullptr) {
      markRead(vc.base);
      if (auto r = expr(vc.base)) return r;
    }
    viewArgs_.insert(temp);
  }
  return std::nullopt;
}

// A std sequence container that a range-for traverses by its own
// iterators.
static bool sequenceContainer(const ClassTemplateSpecializationDecl* spec) {
  if (spec == nullptr) return false;
  std::string tmpl = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  return tmpl == "std::vector" || tmpl == "std::array" || tmpl == "std::list" || tmpl == "std::deque" ||
         tmpl == "std::forward_list" || tmpl == "std::inplace_vector" ||
         (tmpl == "std::basic_string" && spec->getTemplateArgs()[0].getAsType()->isCharType()) ||
         // [valarray.range]: std::begin and std::end of a valarray
         // are pointers into its own array of scalars (no
         // expression template: a valarray object only).
         (tmpl == "std::valarray" && spec->getTemplateArgs()[0].getAsType()->isScalarType() &&
          !spec->getTemplateArgs()[0].getAsType()->isPointerType());
}

// STN-35: `views::zip(a, b)`, `views::enumerate(v)` or `v | views::enumerate`
// with named ranges as arguments.
std::optional<Checker::TupleView> Checker::tupleView(const Expr* e) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(peel(e));
  if (oc == nullptr || oc->getDirectCallee() == nullptr || !inSystemHeader(*oc->getDirectCallee())) return std::nullopt;
  TupleView tv;
  if (oc->getOperator() == OO_Call && oc->getNumArgs() >= 2) {
    tv.what = viewObject(oc->getArg(0));
    if (tv.what != "zip" && !(tv.what == "enumerate" && oc->getNumArgs() == 2)) return std::nullopt;
    for (unsigned i = 1; i < oc->getNumArgs(); ++i) tv.bases.push_back(oc->getArg(i));
  } else if (oc->getOperator() == OO_Pipe && oc->getNumArgs() == 2 && viewObject(oc->getArg(1)) == "enumerate") {
    tv.what = "enumerate";
    tv.bases.push_back(oc->getArg(0));
  } else {
    return std::nullopt;
  }
  for (const Expr*& b : tv.bases) b = b->IgnoreParenImpCasts();
  return tv;
}

// STN-35: a range-for over views::zip or views::enumerate. Each range is a
// named const std sequence container, so every element of the view is a
// tuple of an index and const references into them: the loop only reads.
// The view runs to the end of the shortest range ([range.zip.view]); the
// loan model keeps every range borrowed while the loop runs (the view
// borrows all its arguments). The loop variable is a structured binding,
// by value or const&, each part through std::get.
Reason Checker::tupleViewFor(const CXXForRangeStmt& rf, const TupleView& tv) {
  const std::string view = "views::" + tv.what;
  for (const Expr* b : tv.bases) {
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(b->getType()->getAsCXXRecordDecl());
    if (!b->isGLValue() || !pathOf(b) || !sequenceContainer(spec))
      return "range-for over " + view + " of " + types_.typeName(b->getType()) +
             " (expected a named std::vector, std::array, std::list, std::deque, std::forward_list, "
             "std::inplace_vector, std::string or std::valarray of scalars)";
    if (!b->getType().isConstQualified())
      return "range-for over " + view + " of a non-const range: its elements are references that can write "
             "(only const ranges)";
    if (auto r = effectAllowed(b)) return r;
    if (auto w = types_.whyNotValue(b->getType())) return "range-for over a non-value type" + *w;
  }
  // The view's code: building it, begin, end, ++, != and *. Each is a std
  // call that the trust list must name.
  std::vector<const FunctionDecl*> calls;
  for (const Stmt* part : {static_cast<const Stmt*>(rf.getRangeStmt()), static_cast<const Stmt*>(rf.getBeginStmt()),
                           static_cast<const Stmt*>(rf.getEndStmt()), static_cast<const Stmt*>(rf.getCond()),
                           static_cast<const Stmt*>(rf.getInc()), static_cast<const Stmt*>(rf.getLoopVarStmt())})
    viewCalls(part, calls);
  viewRangeFor_ = true;
  for (const FunctionDecl* f : calls) {
    if (!inSystemHeader(*f)) {
      viewRangeFor_ = false;
      return "range-for over " + view + " calls the program's code";
    }
    if (auto r = recordCallee(*f)) {
      viewRangeFor_ = false;
      return r;
    }
  }
  viewRangeFor_ = false;
  const VarDecl* var = rf.getLoopVariable();
  const auto* bindings = dyn_cast<DecompositionDecl>(var);
  QualType vt = var->getType();
  const auto* ref = vt->getAs<LValueReferenceType>();
  if (bindings == nullptr || vt->isRValueReferenceType() || (ref != nullptr && !ref->getPointeeType().isConstQualified()))
    return "range-for over " + view + " requires a structured binding, `auto [a, b]` or `const auto& [a, b]`";
  for (const BindingDecl* binding : bindings->bindings()) {
    QualType bt = binding->getType().getNonReferenceType();
    if (auto w = types_.whyNotValue(bt))
      return "range-for binding '" + binding->getNameAsString() + "' has type " + types_.typeName(bt) + *w;
    const VarDecl* holding = binding->getHoldingVar();
    const Expr* init = holding != nullptr ? holding->getInit() : nullptr;
    const auto* get = dyn_cast_or_null<CallExpr>(init ? init->IgnoreImplicit() : nullptr);
    const FunctionDecl* callee = get ? get->getDirectCallee() : nullptr;
    if (callee == nullptr || !inSystemHeader(*callee) || callee->getQualifiedNameAsString() != "std::get")
      return "range-for structured binding does not use std::get";
    if (auto r = recordCallee(*callee)) return r;
  }
  // The element is a std::tuple of an index (a value) and const references
  // into the ranges: a part that is a value is the loop's own copy.
  const auto* tuple = dyn_cast_or_null<ClassTemplateSpecializationDecl>(vt.getNonReferenceType()->getAsCXXRecordDecl());
  if (tuple == nullptr || !library::systemDeclaration(*tuple) ||
      tuple->getSpecializedTemplate()->getQualifiedNameAsString() != "std::tuple")
    return "range-for over " + view + " with an element that is not a std::tuple";
  for (const TemplateArgument& a : tuple->getTemplateArgs()[0].pack_elements()) {
    QualType part = a.getAsType();
    if (part->isReferenceType() && !part.getNonReferenceType().isConstQualified())
      return "range-for over " + view + " with an element part " + types_.typeName(part) + " that can write";
  }
  for (const BindingDecl* binding : bindings->bindings()) bindingPaths_.emplace(binding, Path{var, {}, "", true});
  Reason r = stmt(rf.getBody());
  for (const BindingDecl* binding : bindings->bindings()) bindingPaths_.erase(binding);
  return r;
}

Reason Checker::rangeFor(const CXXForRangeStmt& rf) {
  // STN-190: over a local vector of futures (futureVectorLocal).
  if (const auto* dr = dyn_cast<DeclRefExpr>(rf.getRangeInit()->IgnoreParens());
      dr != nullptr && isa<VarDecl>(dr->getDecl()) &&
      !futureVectorElement(cast<VarDecl>(dr->getDecl())->getType()).isNull())
    return futureLoop(rf);
  // STN-210: `for (std::jthread& t : v) t.join();` over an approved local
  // vector of std::jthread; the loop variable is only joined.
  if (const VarDecl* v = joinLoopVector(rf)) {
    if (auto r = jthreadVectorLocal(*v)) return r;
    jthreadLocals_.insert(rf.getLoopVariable());
    return stmt(rf.getBody());
  }
  // STN-35: the init statement (`for (auto v = make(); int x : v)`) runs
  // once before the loop, as a statement of its own in a block around it.
  if (const Stmt* init = rf.getInit())
    if (auto r = stmt(init)) return r;
  if (stackReads_.contains(&rf)) return stmt(rf.getBody());
  if (auto r = destroyed(rf.getLoopVariable()->getType())) return r;  // STN-68: varje varv
  if (std::optional<TupleView> tv = tupleView(rf.getRangeInit())) return tupleViewFor(rf, *tv);
  const Expr* range = rf.getRangeInit();
  if (ViewChain vc; viewChain(range, vc)) {
    if (auto r = viewCallables(vc)) return r;
    // a precondition of a view is checked when both sides are
    // constants; otherwise it is an assumption in the verdict, left to
    // Silver as an index is.
    for (const ViewChain::Precondition& p : vc.preconditions) {
      Expr::EvalResult lo, hi;
      bool known = p.hi->EvaluateAsInt(hi, types_.context()) &&
                   (p.lo == nullptr || p.lo->EvaluateAsInt(lo, types_.context()));
      if (known) {
        llvm::APSInt low = p.lo != nullptr ? lo.Val.getInt() : llvm::APSInt::get(0);
        if (llvm::APSInt::compareValues(low, hi.Val.getInt()) > 0) return "range-for over a view against " + p.what;
        continue;
      }
      callees_.emplace("precondition:" + p.what, Callee{p.what, "precondition " + p.what, true, ""});
    }
    // The view's code: building it, begin, end, ++, != and * on its
    // iterators. Each is a std call that the trust list must name.
    std::vector<const FunctionDecl*> calls;
    std::function<void(const Stmt*)> find = [&](const Stmt* st) {
      if (st == nullptr || isa<LambdaExpr>(st)) return;
      if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && c->getDirectCallee() != nullptr)
        calls.push_back(c->getDirectCallee());
      if (const auto* c = dyn_cast<CXXConstructExpr>(st); c != nullptr && !c->getConstructor()->isTrivial())
        calls.push_back(c->getConstructor());
      if (const auto* ds = dyn_cast<DeclStmt>(st))
        for (const Decl* d : ds->decls())
          if (const auto* v = dyn_cast<VarDecl>(d)) find(v->getInit());
      for (const Stmt* k : st->children()) find(k);
    };
    for (const Stmt* part : {static_cast<const Stmt*>(rf.getRangeStmt()), static_cast<const Stmt*>(rf.getBeginStmt()),
                             static_cast<const Stmt*>(rf.getEndStmt()), static_cast<const Stmt*>(rf.getCond()),
                             static_cast<const Stmt*>(rf.getInc()), static_cast<const Stmt*>(rf.getLoopVarStmt())})
      find(part);
    viewRangeFor_ = true;
    for (const FunctionDecl* f : calls) {
      if (!inSystemHeader(*f)) {
        viewRangeFor_ = false;
        return std::string("range-for over a view calls the program's code");
      }
      if (auto r = recordCallee(*f)) {
        viewRangeFor_ = false;
        return r;
      }
    }
    viewRangeFor_ = false;
    const VarDecl* var = rf.getLoopVariable();
    QualType vt = var->getType();
    const auto* ref = vt->getAs<LValueReferenceType>();
    if (vt->isRValueReferenceType() || (ref != nullptr && !ref->getPointeeType().isConstQualified()))
      return "range-for variable '" + var->getNameAsString() + "' over a view is not a value or const&" +
             std::string(vc.filter ? ": writes through a filter_view (the predicate must keep holding, "
                                     "[range.filter.iterator])"
                                   : "");
    if (auto w = types_.whyNotValue(ref ? ref->getPointeeType() : vt))
      return "range-for variable '" + var->getNameAsString() + "' has type " + types_.typeName(vt) + *w;
    if (vc.base == nullptr) return stmt(rf.getBody());
    range = vc.base;
  }
  // STN-222: over a class of the program whose begin() and end() return
  // the begin and end of the same field F: the loop goes over F.
  const FieldDecl* forwarded = nullptr;
  if (const CXXRecordDecl* own = range->getType()->getAsCXXRecordDecl();
      own != nullptr && pork::library::projectDeclaration(*own)) {
    auto rangeCall = [](const DeclStmt* ds) -> const CXXMethodDecl* {
      const auto* v = ds ? dyn_cast_or_null<VarDecl>(ds->getSingleDecl()) : nullptr;
      const Expr* init = v ? v->getInit() : nullptr;
      const auto* mc = init ? dyn_cast<CXXMemberCallExpr>(init->IgnoreImplicit()) : nullptr;
      return mc ? mc->getMethodDecl() : nullptr;
    };
    const CXXMethodDecl* first = rangeCall(rf.getBeginStmt());
    const CXXMethodDecl* last = rangeCall(rf.getEndStmt());
    const FieldDecl* f = first ? TypeRules::forwardingIterator(*first) : nullptr;
    if (first != nullptr && last != nullptr && f != nullptr && f == TypeRules::forwardingIterator(*last)) {
      forwarded = f;
      if (auto r = recordCallee(*first)) return r;
      if (auto r = recordCallee(*last)) return r;
    } else if (first != nullptr || last != nullptr) {
      return "range-for over " + types_.typeName(range->getType()) +
             ": its begin() and end() must be `return F.begin();` and `return F.end();` for the same field F of a "
             "std container (STN-222)";
    }
  }
  QualType rangeType = range->getType();
  if (forwarded != nullptr) {
    rangeType = forwarded->getType();
    if (range->getType().isConstQualified()) rangeType.addConst();
  }
  const CXXRecordDecl* rd = rangeType->getAsCXXRecordDecl();
  if (rd != nullptr && directoryIterator(*rd)) return directoryLoop(rf, *rd);
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  // En vy (lånevärde, t.ex. std::span): lånemodellen håller det den lånar
  // levande genom loopen.
  // En betrodd std::string_view är både värdetyp (trust-filen) och vy
  // ([[gsl::Pointer]]): loopen går över det den lånar.
  auto literals = literalListRange(rf);
  bool span = forwarded == nullptr && types_.isLoanValue(range->getType()) &&
              (!types_.isValueType(range->getType()) || (rd != nullptr && TypeRules::isGslPointerRecord(*rd)));
  std::string tmpl = spec ? spec->getSpecializedTemplate()->getQualifiedNameAsString() : "";
  bool sequence = sequenceContainer(spec);
  // the multi and unordered variants as map and set (elements are
  // pair<const K, V> or K; no element moves while the loop runs).
  bool mapLike = tmpl == "std::map" || tmpl == "std::multimap" || tmpl == "std::unordered_map" ||
                 tmpl == "std::unordered_multimap";
  // a flat_set keeps its keys in a sorted container; the loop reads
  // them through const iterators. (Not flat_map: its elements are pairs of
  // references, made on the fly.)
  bool associative = mapLike || tmpl == "std::set" || tmpl == "std::multiset" || tmpl == "std::unordered_set" ||
                     tmpl == "std::unordered_multiset" || tmpl == "std::flat_set" || tmpl == "std::flat_multiset" ||
                     tmpl == "std::flat_map" || tmpl == "std::flat_multimap";
  // STN-75: en ägd array som namnges direkt; loopen går över dess element
  // (inga anrop: början och slut är adresser i arrayen).
  bool array = isOwnedArrayName(range);
  if (!literals && !span && !sequence && !associative && !array)
    return "range-for over " + types_.typeName(range->getType()) +
           " (expected std::vector, std::inplace_vector, std::array, std::list, std::forward_list, std::deque, std::string, "
           "std::valarray of scalars, std::map, std::set, a view or an array)";
  std::optional<Path> container = pathOf(range);
  if (container && forwarded != nullptr) {
    container->fields.push_back(forwarded);
    container->text += "." + forwarded->getNameAsString();
  }
  // En konstant tabell (statisk lagring, const) har ingen väg, men ändras aldrig.
  bool table = array && !container && constantTable(range);
  // A const container with static storage built by the library's code
  // (dynamicConstGlobal, a static local in constantStatics_): read-only.
  if (!table && !container)
    if (const auto* dr = dyn_cast<DeclRefExpr>(range->IgnoreParens()))
      if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
          vd != nullptr && (dynamicConstGlobal(*vd) || constantStatics_.contains(vd)))
        table = true;
  // STN-98: ett anrop som returnerar const T& är ingen temporär. Det lånade
  // (och i C++23 temporärer i intervallet, P2718) håller lånemodellen levande.
  bool returned = !container && !table && returnsConstRef(range);
  // STN-151: en temporär (ett värde, eller ett fält i ett), som __range
  // förlänger till loopens slut; temporärer inuti förlänger C++23 (P2718).
  // Om något dinglar avgör lånemodellen, som ser vilka clang förlänger.
  bool temporary = !container && !table && !returned && temporaryRange(range);
  // `*p` with p a pointer variable (an observing pointer, STN-112): an
  // lvalue, as `const auto& r = *p; for (... : r)`; the loan model requires
  // p non-null where the range is made (STN-160).
  bool deref = false;
  if (const auto* u = dyn_cast<UnaryOperator>(range->IgnoreParens()); u != nullptr && u->getOpcode() == UO_Deref)
    if (const auto* dr = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParenImpCasts()))
      deref = isa<VarDecl>(dr->getDecl()) && dr->getType()->isPointerType();
  if (!literals && !container && !table && !returned && !temporary && !deref) {
    const Expr* base = range->IgnoreParenImpCasts();
    while (const auto* member = dyn_cast<MemberExpr>(base)) {
      if (member->isArrow()) break;
      base = member->getBase()->IgnoreParenImpCasts();
    }
    if (isa<CallExpr>(base) && base->isLValue())
      return "range-for over the result of a call (bind it to a local reference first)";
    return "range-for over a temporary (needs a variable or field)";
  }
  // STN-21: the range is the initializer of a declaration of its
  // own, `auto&& __range = range;` ([stmt.ranged]/1), evaluated whole
  // before begin(), end() and the body: a place for one call with a side
  // effect, as in `auto& e = v[0];`.
  if (literals) {
    if (literals->empty()) {
      const auto* empty = dyn_cast<CXXTemporaryObjectExpr>(range->IgnoreImplicit());
      if (!empty) return "unsupported empty initializer_list in range-for";
      if (auto r = recordCallee(*empty->getConstructor())) return r;
    }
    for (const Expr* item : *literals)
      if (auto r = expr(item)) return r;
  } else if (auto r = effectAllowed(range)) return r;
  if (!literals && !span && !array)
    if (auto w = types_.whyNotValue(range->getType())) return "range-for over a non-value type" + *w;
  if (span || literals)  // begin() and end() are trusted calls
    for (const DeclStmt* ds : {rf.getBeginStmt(), rf.getEndStmt()}) {
      const auto* it = ds ? dyn_cast_or_null<VarDecl>(ds->getSingleDecl()) : nullptr;
      const Expr* init = it ? it->getInit() : nullptr;
      if (const auto* mc = init ? dyn_cast<CXXMemberCallExpr>(init->IgnoreImplicit()) : nullptr)
        if (auto r = recordCallee(*mc->getMethodDecl())) return r;
    }

  const VarDecl* var = rf.getLoopVariable();
  QualType vt = var->getType();
  const auto* ref = vt->getAs<LValueReferenceType>();
  // [flat.map.overview]: a flat_map's reference is a pair of references
  // into its key and value containers, made on each iteration; even a copy
  // of it (`auto [k, v]`) writes through. Only its value_type,
  // std::pair<K, V>, by value: a copy of both, holding no reference.
  if (tmpl == "std::flat_map" || tmpl == "std::flat_multimap") {
    const auto& ctx = types_.context();
    const auto& args = spec->getTemplateArgs();
    const auto* pair = dyn_cast_or_null<ClassTemplateSpecializationDecl>(vt->getAsCXXRecordDecl());
    // The key and value containers (template arguments 3 and 4) are the
    // standard library's: a container of the program would run its own
    // iterator code inside the loop's hidden begin, end and ++.
    bool storage = args.size() >= 5;
    for (unsigned i = 3; storage && i < 5; ++i) {
      const CXXRecordDecl* c = args[i].getAsType()->getAsCXXRecordDecl();
      storage = c != nullptr && pork::library::systemDeclaration(*c);
    }
    if (!storage)
      return "range-for over " + types_.typeName(range->getType()) +
             " with key or value containers that are not the standard library's";
    bool copy = ref == nullptr && !isa<DecompositionDecl>(var) && pair != nullptr &&
                pair->getSpecializedTemplate()->getQualifiedNameAsString() == "std::pair" &&
                ctx.hasSameType(pair->getTemplateArgs()[0].getAsType(), args[0].getAsType()) &&
                ctx.hasSameType(pair->getTemplateArgs()[1].getAsType(), args[1].getAsType());
    if (!copy)
      return "range-for over " + types_.typeName(range->getType()) +
             " requires a copy of its value_type, std::pair<K, V> (its elements are pairs of references into the "
             "container, [flat.map.overview])";
  }
  if (vt->isRValueReferenceType()) return "range-for variable '" + var->getNameAsString() + "' is T&&";
  // STN-123: över en const vy med skrivbara element bara läsande: const T&
  // eller en kopia som inte själv är en skrivbar vy.
  if (std::optional<QualType> t = span ? constView(range) : std::nullopt) {
    bool reads = ref != nullptr ? ref->getPointeeType().isConstQualified()
                                : vt.isConstQualified() || !types_.writableView(vt);
    if (!reads)
      return "range-for variable '" + var->getNameAsString() + "' gives write access through a const " +
             types_.typeName(*t) + " (its const is shallow; only reads are allowed)";
  }
  if (literals) {
    // No implicit conversion to a user type, even for an empty range.
    QualType element = vt.getNonReferenceType();
    if (element.isVolatileQualified()) return "volatile loop variable over a list of literals";
    if (isConstCharPointer(element)) {
      if ((ref && !element.isConstQualified()) || !onlyStringReads(var, false, rf.getBody()))
        return "a pointer from a list of literals must only be read (STN-35)";
      literalLoopVariables_.insert(var);
    } else if (const CXXConstructExpr* path =
                   ref == nullptr && var->getInit() != nullptr
                       ? dyn_cast<CXXConstructExpr>(var->getInit()->IgnoreImplicit())
                       : nullptr;
               path != nullptr && path->getNumArgs() > 0 && pathFromText(path->getArg(0)) == path) {
      // A std::filesystem::path made from each literal by std's
      // constructor (pathFromText): a copy of the characters.
      if (auto r = recordCallee(*path->getConstructor())) return r;
    } else {
      const auto* str = dyn_cast_or_null<ClassTemplateSpecializationDecl>(vt->getAsCXXRecordDecl());
      const auto* init = dyn_cast<CXXConstructExpr>(var->getInit()->IgnoreImplicit());
      if (ref || !stdString(vt) || !str || str->getTemplateArgs().size() != 3 ||
          !systemStdClass(str->getTemplateArgs()[1].getAsType()->getAsCXXRecordDecl(), "std::char_traits") ||
          !systemStdClass(str->getTemplateArgs()[2].getAsType()->getAsCXXRecordDecl(), "std::allocator") ||
          !init || !library::systemDeclaration(*init->getConstructor()) || init->getNumArgs() != 2 ||
          !isConstCharPointer(init->getConstructor()->getParamDecl(0)->getType()) ||
          !isa<CXXDefaultArgExpr>(init->getArg(1)))
        return "range-for over a list of literals requires a const char pointer, std::string or std::filesystem::path "
               "(STN-35)";
      if (auto r = recordCallee(*init->getConstructor())) return r;
    }
  }
  // STN-72: en loopvariabel som kopia kopieras varje varv.
  if (auto r = copiedBy(var->getInit())) return r;
  // STN-71: över nästlade listor är elementet en inre lista, en vy som
  // lever lika länge som den yttre; bara som const&.
  bool innerList = span && ref != nullptr && ref->getPointeeType().isConstQualified() &&
                   types_.initializerListElement(ref->getPointeeType()).has_value();
  if (innerList) {
    if (auto w = types_.whyNotListElement(ref->getPointeeType()))
      return "range-for variable '" + var->getNameAsString() + "' has type " + types_.typeName(vt) + *w;
  } else if (types_.observingPointer(ref ? ref->getPointeeType() : vt)) {
    // STN-160: elementet är en pekare (`for (const Pass* p : positive)`).
  } else if (auto w = ref != nullptr && ref->getPointeeType()->isConstantArrayType()
                          ? types_.whyNotOwnedArray(ref->getPointeeType())  // en rad i m[N][M]
                          : types_.whyNotValue(ref ? ref->getPointeeType() : vt)) {
    return "range-for variable '" + var->getNameAsString() + "' has type " + types_.typeName(vt) + *w;
  }

  // STN-35: a reference to an element of a map or a set: the key is const
  // in the element (std::pair<const K, V>, a set's element is const), so
  // only a map's value can be written, as through `it->second`. What the
  // body may change while the reference lives is the loan model's (STN-62).

  if (associative) {
    // Bara behållarens egen elementtyp: en implicit konvertering skulle
    // kunna anropa användarkod som den syntetiska loopinitieraren döljer.
    QualType element = ref ? ref->getPointeeType() : vt;
    const auto& ctx = types_.context();
    const auto& args = spec->getTemplateArgs();
    bool exact = ctx.hasSameUnqualifiedType(element, args[0].getAsType());
    if (mapLike) {
      const auto* pair = dyn_cast_or_null<ClassTemplateSpecializationDecl>(element->getAsCXXRecordDecl());
      exact = pair != nullptr && pair->getSpecializedTemplate()->getQualifiedNameAsString() == "std::pair" &&
              ctx.hasSameType(pair->getTemplateArgs()[0].getAsType(), args[0].getAsType().withConst()) &&
              ctx.hasSameType(pair->getTemplateArgs()[1].getAsType(), args[1].getAsType());
    }
    if (tmpl == "std::flat_map" || tmpl == "std::flat_multimap") exact = true;  // checked above
    if (!exact) return "range-for over std::map or std::set requires the container's element type";
  }

  const auto* bindings = dyn_cast<DecompositionDecl>(var);
  if (bindings != nullptr) {
    // `const auto& [a, b]` or `auto& [a, b]` over any range: the element is
    // a std::pair or std::tuple (std::get) or an aggregate (its fields), and
    // the bindings name parts of the element.
    // `auto& [k, v]` names parts of the element as `auto& e` names the
    // element: writes go to the element, and the loan model sees them.
    if (ref == nullptr) return std::string("range-for structured bindings require auto& or const auto&");
    for (const BindingDecl* binding : bindings->bindings()) {
      if (auto w = types_.whyNotValue(binding->getType()))
        return "range-for binding '" + binding->getNameAsString() + "' has type " +
               types_.typeName(binding->getType()) + *w;
      const VarDecl* holding = binding->getHoldingVar();
      if (holding == nullptr) {
        const Expr* e = binding->getBinding();
        const auto* field = e != nullptr ? dyn_cast<MemberExpr>(stripNoOp(e)) : nullptr;
        if (field == nullptr || !isa<FieldDecl>(field->getMemberDecl()))
          return "range-for structured binding '" + binding->getNameAsString() + "' is not a field or a std::get element";
        continue;
      }
      const Expr* init = holding->getInit();
      const auto* get = dyn_cast_or_null<CallExpr>(init ? init->IgnoreImplicit() : nullptr);
      const FunctionDecl* callee = get ? get->getDirectCallee() : nullptr;
      if (callee == nullptr || !inSystemHeader(*callee) || callee->getQualifiedNameAsString() != "std::get")
        return "range-for structured binding does not use std::get";
      if (auto r = recordCallee(*callee)) return r;
    }
  }

  if (ref != nullptr && container) {
    Path element = *container;
    element.open = true;
    refs_[var] = element;
  }
  if (bindings != nullptr)  // över en temporär: en okänd del av loopvariabeln
    for (const BindingDecl* binding : bindings->bindings())
      bindingPaths_.emplace(binding, refs_.contains(var) ? refs_.at(var) : Path{var, {}, "", true});
  Reason r = stmt(rf.getBody());
  if (bindings != nullptr)
    for (const BindingDecl* binding : bindings->bindings()) bindingPaths_.erase(binding);
  return r;
}

// STN-75: arrayen i a[i], när a är en ägd array som namnges direkt: ett
// fält, en variabel (lokal, referensparameter eller konstant tabell) eller
// ett element i en ägd array (m[i][j]). Konverteringen till pekare godtas
// bara här, som en del av indexeringen.
const Expr* Checker::ownedArrayBase(const ArraySubscriptExpr& subscript) const {
  if (const auto* m = dyn_cast<MemberExpr>(subscript.getBase()->IgnoreParenImpCasts()))
    if (const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl()); f && (arrayLength(*f) || cObservingArray(*f)))
      return m;  // STN-260: also `r.p[k]` with `const T *p[N]`
  const auto* cast = dyn_cast<ImplicitCastExpr>(stripNoOp(subscript.getBase()));
  if (cast == nullptr || cast->getCastKind() != CK_ArrayToPointerDecay) return nullptr;
  const Expr* array = stripNoOp(cast->getSubExpr());
  return isOwnedArrayName(array) ? array : nullptr;
}

const Expr* Checker::constTableBase(const ArraySubscriptExpr& subscript) const {
  const auto* cast = dyn_cast<ImplicitCastExpr>(stripNoOp(subscript.getBase()));
  if (cast == nullptr || cast->getCastKind() != CK_ArrayToPointerDecay) return nullptr;
  const Expr* array = cast->getSubExpr()->IgnoreParens();
  if (const auto* lit = dyn_cast<StringLiteral>(array)) return lit->isOrdinary() ? lit : nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(stripNoOp(array));
  const auto* vd = dr == nullptr ? nullptr : dyn_cast<VarDecl>(dr->getDecl());
  if (vd == nullptr || !vd->getASTContext().getAsConstantArrayType(vd->getType())) return nullptr;
  return dynamicConstGlobal(*vd) ? dr : nullptr;
}

bool Checker::isOwnedArrayName(const Expr* e) const {
  e = stripNoOp(e);
  // std::as_const(a): the same array as a const lvalue ([utility.as.const]).
  if (const Expr* x = library::asConstOperand(e)) return isOwnedArrayName(x);
  // STN-254: `*a` for a parameter a that points to an array of variable
  // length (`size_t n, const T (*a)[n]`), named directly.
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_Deref)
    if (const auto* dr = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParenImpCasts()))
      if (isa<ParmVarDecl>(dr->getDecl()) && dr->getType()->isPointerType() &&
          dr->getType()->getPointeeType()->isVariableArrayType())
        return types_.isLoanValue(dr->getType());
  // STN-260: `r.p` for a field `const T *p[N]` of a struct of C.
  if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && e->isGLValue())
    if (const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl()); f != nullptr && cObservingArray(*f)) return true;
  if (!e->isGLValue() || !types_.isOwnedArray(e->getType())) return false;
  if (const auto* m = dyn_cast<MemberExpr>(e)) return isa<FieldDecl>(m->getMemberDecl());
  if (const auto* dr = dyn_cast<DeclRefExpr>(e)) return isa<VarDecl>(dr->getDecl());
  if (const auto* inner = dyn_cast<ArraySubscriptExpr>(e)) return ownedArrayBase(*inner) != nullptr;
  // STN-252: `*a` for a pointer a to an array whose length is in its type
  // (`const int (*a)[8]`, C's form of `const int (&a)[8]`), named directly.
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_Deref)
    if (const auto* dr = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParenImpCasts()))
      return isa<VarDecl>(dr->getDecl()) && dr->getType()->isPointerType() &&
             dr->getType()->getPointeeType()->isConstantArrayType();
  return false;
}

std::optional<Path> Checker::pathOf(const Expr* e) const {
  e = stripNoOp(e);
  // Clang builds static_cast<X&&>(rhs).field in a defaulted move
  // assignment. The cast changes the value category, not the source path.
  if (const auto* c = dyn_cast<CXXStaticCastExpr>(e); c && c->getCastKind() == CK_NoOp && c->isXValue()) {
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(moveFunction_);
    const auto* dr = dyn_cast<DeclRefExpr>(c->getSubExpr()->IgnoreParens());
    if (md && md->isDefaulted() && md->isMoveAssignmentOperator() && dr && dr->getDecl() == md->getParamDecl(0))
      return pathOf(dr);
  }
  // STN-2: en bas (icke-virtuell) är en del av objektet; vägen är hela
  // objektet (överlappar allt i det).
  if (const auto* c = dyn_cast<ImplicitCastExpr>(e);
      c != nullptr && (c->getCastKind() == CK_UncheckedDerivedToBase || c->getCastKind() == CK_DerivedToBase))
    return pathOf(c->getSubExpr());
  if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
    if (const auto* binding = dyn_cast<BindingDecl>(dr->getDecl())) {
      auto it = bindingPaths_.find(binding);
      if (it == bindingPaths_.end()) return std::nullopt;
      Path p = it->second;
      p.text = binding->getNameAsString();
      return p;
    }
    const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
    if (vd == nullptr || !vd->hasLocalStorage()) return std::nullopt;
    if (refTargets_.contains(vd)) return std::nullopt;  // several targets: pathsOfCall
    if (auto it = refs_.find(vd); it != refs_.end()) {  // lokal referens: dess mål
      Path p = it->second;
      p.text = vd->getNameAsString();
      return p;
    }
    return Path{vd, {}, vd->getNameAsString()};
  }
  if (isa<CXXThisExpr>(e)) return Path{nullptr, {}, "*this"};
  // STN-73: (a = b), (a += b): objektet själv.
  if (const auto* call = dyn_cast<CallExpr>(e)) {
    const FunctionDecl* f = call->getDirectCallee();
    const Expr* object = nullptr;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(call)) object = mc->getImplicitObjectArgument();
    else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(call); oc != nullptr && oc->getNumArgs() > 0 &&
             objectBeforeParameters(oc, f))
      object = oc->getArg(0);
    // STN-76: s[1] med en egen int& operator[]: en väg till hela objektet.
    if (f != nullptr && object != nullptr && (returnsThisChecked(*f) || returnsMemberRefChecked(*f)))
      return pathOf(object);
    // STN-10: first(v) with `int& first(std::vector<int>& v)`: a path to v.
    if (f != nullptr && object == nullptr)
      if (std::optional<unsigned> i = returnsParamRefChecked(*f); i && *i < call->getNumArgs())
        return pathOf(call->getArg(*i));
    // STN-133: m[k] = en okänd del av m (öppen väg), som v[i].
    if (f != nullptr && object != nullptr && types_.libraryInsertingAccessor(*f)) {
      std::optional<Path> p = pathOf(object);
      if (!p) return std::nullopt;
      p->open = true;
      p->text = exprText(e, p->text);
      return p;
    }
  }
  if (const auto* u = dyn_cast<UnaryOperator>(e);  // *this
      u != nullptr && u->getOpcode() == UO_Deref && isa<CXXThisExpr>(stripNoOp(u->getSubExpr())))
    return Path{nullptr, {}, "*this"};
  if (std::optional<Path> owned = owningObjectPath(e, false)) return owned;  // *f (STN-106)
  if (std::optional<Path> target = pointerTargetPath(e, false)) return target;  // *f
  if (const auto* subscript = dyn_cast<ArraySubscriptExpr>(e)) {
    if (const Expr* base = ownedArrayBase(*subscript)) {
      auto p = pathOf(base);
      if (p) {
        p->open = true;
        p->text = exprText(e, p->text);
      }
      return p;
    }
  }
  // *c.begin(), *c.find(k): avrefererad iterator direkt ur ett std-anrop
  // som bara läser (access): en okänd del av c, som c.front() och v[i].
  if (const Expr* source = dereferencedIteratorSource(e)) {
    std::optional<Path> p = pathOf(cast<CXXMemberCallExpr>(source)->getImplicitObjectArgument());
    if (!p) return std::nullopt;
    p->open = true;
    p->text = "*" + p->text + "." + cast<CXXMemberCallExpr>(source)->getMethodDecl()->getNameAsString() + "(...)";
    return p;
  }
  // v[i], *o, o.value(): en okänd del av behållaren (öppen väg).
  if (const Expr* object = accessorObject(e)) {
    std::optional<Path> p = pathOf(object);
    if (!p) return std::nullopt;
    p->open = true;
    p->text = exprText(e, p->text);
    return p;
  }
  // `it->second`, `(*it).first` on a flat_map iterator: an unknown
  // part of what the iterator points into, as `it->second` on a std::map
  // iterator (or of c, for `c.find(k)->second`).
  if (const auto* m = dyn_cast<MemberExpr>(e))
    if (const CXXOperatorCallExpr* deref = flatMapElementAccess(*m)) {
      const Expr* object = deref->getArg(0);
      if (const Expr* source = dereferencedIteratorSource(deref))
        object = cast<CXXMemberCallExpr>(source)->getImplicitObjectArgument();
      std::optional<Path> p = pathOf(object);
      if (!p) return std::nullopt;
      p->open = true;
      p->text += "->" + m->getMemberDecl()->getNameAsString();
      return p;
    }
  if (const auto* m = dyn_cast<MemberExpr>(e)) {
    const auto* field = dyn_cast<FieldDecl>(m->getMemberDecl());
    if (field == nullptr) return std::nullopt;
    const Expr* base = stripNoOp(m->getBase());
    // o.f där f ligger i en bas: samma objekt, fältet i basen (fältet är
    // en egen FieldDecl, så ett dolt namn är ett annat fält).
    while (const auto* c = dyn_cast<ImplicitCastExpr>(base)) {
      if (c->getCastKind() != CK_UncheckedDerivedToBase && c->getCastKind() != CK_DerivedToBase) break;
      base = stripNoOp(c->getSubExpr());
    }
    std::optional<Path> p;
    if (isa<CXXThisExpr>(base)) {
      p = Path{nullptr, {}, ""};
    } else if (std::optional<Path> owned = m->isArrow() ? owningObjectPath(base, true) : std::nullopt) {
      p = owned;  // f->m för ett ägande fält (STN-106): det f äger
      p->text = p->text.substr(1) + "->";
    } else if (m->isArrow()) {  // o->f: bara genom en accessor (operator->)
      // c.find(k)->f: iteratorn direkt ur ett std-anrop som bara läser;
      // vägen går till c (iteratorns operator-> är annars accessorn, med
      // iteratortemporären som objekt, som ingen väg har).
      const Expr* object = nullptr;
      if (const Expr* source = dereferencedIteratorSource(base))
        object = cast<CXXMemberCallExpr>(source)->getImplicitObjectArgument();
      else
        object = accessorObject(base);
      if (object == nullptr) return std::nullopt;
      p = pathOf(object);
      if (!p) return std::nullopt;
      p->open = true;
      p->text += "->";
    } else {
      p = pathOf(base);
      if (!p) return std::nullopt;
      p->text += ".";
    }
    if (!p->open) p->fields.push_back(field);
    p->text += field->getNameAsString();
    return p;
  }
  return std::nullopt;
}

// `p` skrivs: roten noteras (G4, fångster i lambdakroppar). Om ett lån in
// i p lever avgör lånemodellen (LoanCheck, G2).
void Checker::noteWrite(const Path& p) const {
  if (const auto* vd = dyn_cast_or_null<VarDecl>(p.root)) written_.insert(vd);
  if (effects_ != nullptr && !visibleWrite(p, 0)) effects_->writesHidden = true;
}

// En skrivning vars mål inte är en väg: målet är okänt.
void Checker::noteUnknownWrite() const {
  if (effects_ != nullptr) effects_->writesHidden = true;
}

// STN-109: syns skrivningen för anroparen som ett argument? Målet är en väg
// utan referens- och pekarfält, rotad i *this, en parameter eller en lokal
// (en lokal referens om det den binds till också är det). Annars kan den nå
// något genom en kontextreferens.
bool Checker::visibleWrite(const Path& p, int depth) const {
  if (depth > 8) return false;
  // An element of a std view with writable element access (std::span<int>,
  // `s[1] = 7`) is an object the view borrows, not part of its value: the
  // caller does not see that write as one to its argument.
  auto writableView = [](QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    return rd != nullptr && rd->hasDefinition() && TypeRules::isGslPointerRecord(*rd->getDefinition()) &&
           pork::library::systemDeclaration(*rd) && !TypeRules::constElementAccess(*rd->getDefinition());
  };
  for (std::size_t i = 0; i < p.fields.size(); ++i) {  // ett ägande fält (STN-106) är en del av värdet
    const FieldDecl* f = p.fields[i];
    if (f->getType()->isReferenceType() || (f->getType()->isPointerType() && !types_.owning().owning(f)))
      return false;
    if ((p.open || i + 1 < p.fields.size()) && writableView(f->getType())) return false;
  }
  if (p.root == nullptr) return true;  // *this
  const auto* vd = dyn_cast<VarDecl>(p.root);
  if (vd == nullptr) return false;
  if (p.open && p.fields.empty() && writableView(vd->getType())) return false;
  if (isa<ParmVarDecl>(vd)) return !vd->getType()->isPointerType();
  if (!vd->hasLocalStorage() || vd->getType()->isPointerType()) return false;
  if (!vd->getType()->isReferenceType()) return true;
  const Expr* init = vd->getInit();
  if (init == nullptr) return false;
  std::optional<Path> q = pathOf(init);
  return q && visibleWrite(*q, depth + 1);
}

// Returvärdet i en funktion som returnerar `const T&`: en väg rotad i
// *this eller i en const&-parameter (som överlever anropet), eller `c ? a : b`
// där båda är det. Anroparen lånar objektet/argumentet (se declStmt).
Reason Checker::refReturnSource(const Expr* e) const {
  if (e == nullptr) return std::string("return without value");
  e = stripNoOp(e);
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = stripNoOp(w->getSubExpr());
  if (const auto* c = dyn_cast<ConditionalOperator>(e)) {
    if (auto r = refReturnSource(c->getTrueExpr())) return r;
    return refReturnSource(c->getFalseExpr());
  }
  if (isTemporary(e) || e->isPRValue()) return std::string("returns a reference to a temporary");
  // STN-10: a value field of a borrowed result lives as long as that
  // result's owner. Keep the original path for all other field accesses.
  const Expr* owner = e;
  while (const auto* member = dyn_cast<MemberExpr>(owner)) {
    const auto* field = dyn_cast<FieldDecl>(member->getMemberDecl());
    if (member->isArrow() || !field || field->getType()->isReferenceType() || field->isBitField()) break;
    owner = stripNoOp(member->getBase());
  }
  // `return at_index(i);`: en egen const-metod utan referensparametrar
  // pekar in i sitt objekt (bara här; som lokal referens är den ett lån, STN-33).
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(owner);
      mc != nullptr && mc->getMethodDecl() != nullptr && returnsConstRefIntoThis(*mc->getMethodDecl()))
    e = mc->getImplicitObjectArgument();
  else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(owner);
           oc != nullptr && oc->getNumArgs() > 0 && oc->getDirectCallee() != nullptr &&
           returnsConstRefIntoThis(*oc->getDirectCallee()))
    e = oc->getArg(0);
  // STN-99: en statisk lokal konstant lever till programmets slut.
  if (const auto* dr = dyn_cast<DeclRefExpr>(stripNoOp(e));
      dr != nullptr && constantStatics_.contains(dyn_cast<VarDecl>(dr->getDecl())))
    return std::nullopt;
  // STN-173: `return data_[i];` i en vytyps S-medlem (front, back,
  // operator[]): en referens till ett element som vyn lånar. Vad den lever
  // längre än avgör lånemodellen.
  if (const auto* sub = dyn_cast<ArraySubscriptExpr>(e); sub != nullptr && ownViewField(sub->getBase()))
    return std::nullopt;
  // STN-10: `return pick(x, y, c);`, the result is one of the arguments:
  // each of them shall be a source.
  if (const auto* call = dyn_cast<CallExpr>(e); call != nullptr && call->getDirectCallee() != nullptr &&
                                                !isa<CXXMemberCallExpr>(call) && !pathOf(e)) {
    std::vector<unsigned> all = returnsParamsRefChecked(*call->getDirectCallee());
    if (all.size() > 1) {
      for (unsigned i : all) {
        if (i >= call->getNumArgs()) return std::string("returns a reference that is not a field of *this or a const& parameter");
        if (auto r = refReturnSource(call->getArg(i))) return r;
      }
      return std::nullopt;
    }
    // STN-10: `return id(x);`, `return pick(x, y);` with a function of the
    // program that returns `const T&`: its result is a path into *this of
    // nothing and into its reference parameters, as its own returns were
    // checked. Which argument it borrows, and whether that outlives the
    // call, is decided by the loan model (`pick(x, y)` with y local is
    // rejected there, naming y).
    if (returnsConstRefOfProgram(*call->getDirectCallee())) return std::nullopt;
  }
  std::optional<Path> p = pathOf(e);
  if (!p) return std::string("returns a reference that is not a field of *this or a const& parameter");
  // STN-103: genom en lokal iterator (`it->second`, `*it`): vad den pekar in
  // i, och om det lever efter anropet, avgör lånemodellen.
  if (const auto* vd = dyn_cast_or_null<VarDecl>(p->root);
      vd != nullptr && !isa<ParmVarDecl>(vd) && vd->hasLocalStorage() && !vd->getType()->isReferenceType() &&
      types_.isLoanValue(vd->getType()) && !vd->getType()->isPointerType())
    return std::nullopt;
  // STN-158: genom ett lånefält (`h.s` med h ett rent dataaggregat): vad
  // fältet lånar, och om det lever efter anropet, avgör lånemodellen.
  for (const FieldDecl* f : p->fields)
    if (f != nullptr && f->getType()->isLValueReferenceType())
      if (const auto* rd = dyn_cast<CXXRecordDecl>(f->getParent()); rd != nullptr && plainAggregate(*rd))
        return std::nullopt;
  return outlivesCall(*p, "a reference");
}

// STN-76: returvärdet i en icke-const metod som ger T&: en väg in i *this,
// eller `c ? a : b` där båda är det.
Reason Checker::memberRefSource(const Expr* e) const {
  static const std::string kOnly = "a method returning a non-const reference may only return a reference into *this";
  if (e == nullptr) return std::string("return without value");
  e = stripNoOp(e);
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = stripNoOp(w->getSubExpr());
  if (const auto* c = dyn_cast<ConditionalOperator>(e)) {
    if (auto r = memberRefSource(c->getTrueExpr())) return r;
    return memberRefSource(c->getFalseExpr());
  }
  if (isTemporary(e) || e->isPRValue()) return std::string("returns a reference to a temporary");
  std::optional<Path> p = pathOf(e);
  if (!p || p->root != nullptr) return kOnly;
  // Genom ett referensfält (Ctx& ctx) är det ett annat objekt: en skrivning
  // genom resultatet syns inte i anroparens väg (G4).
  for (const FieldDecl* f : p->fields)
    if (f->getType()->isReferenceType())
      return "returns a reference through reference member '" + f->getNameAsString() + "'";
  return std::nullopt;
}

// Överlever det `p` pekar in i anropet? *this (bara const-metoder, se
// checkFunction) och referensparametrar gör det; lokala variabler och
// värdeparametrar inte.
Reason Checker::outlivesCall(const Path& p, const std::string& what) {
  if (p.root == nullptr) return std::nullopt;
  const auto* pv = dyn_cast<ParmVarDecl>(p.root);
  // A reference parameter, const or not: its object is the caller's.
  if (pv != nullptr && pv->getType()->isLValueReferenceType()) return std::nullopt;
  const auto* nd = dyn_cast<NamedDecl>(p.root);
  std::string into = what == "a reference" ? "a reference to '" : "a pointer into '";
  return "returns " + into + (nd != nullptr ? nd->getNameAsString() : p.text) +
         "', which does not outlive the call";
}

// STN-11: the result of a function that returns `T*` (not const): each
// branch of `c ? a : b` is checked as a statement of its own, and so is the
// operand of `&` (`return &v[i];` calls the writable operator[] of v, as the
// whole result may write v). What the pointer borrows, and that it outlives
// the call, is the loan model's.
Reason Checker::mutablePointerSource(const Expr* e) {
  if (e == nullptr) return std::string("return without value");
  const Expr* inner = stripNoOp(e);
  if (const auto* w = dyn_cast<ExprWithCleanups>(inner)) inner = stripNoOp(w->getSubExpr());
  if (const auto* c = dyn_cast<ConditionalOperator>(inner)) {
    if (auto r = expr(c->getCond())) return r;
    if (auto r = mutablePointerSource(c->getTrueExpr())) return r;
    return mutablePointerSource(c->getFalseExpr());
  }
  if (const auto* u = dyn_cast<UnaryOperator>(inner); u != nullptr && u->getOpcode() == UO_AddrOf)
    return effectAllowed(u->getSubExpr());
  return effectAllowed(e);
}

// Returvärdet i en funktion som returnerar `const T*`: ett uttryck som
// klarar de vanliga reglerna. Vad pekaren lånar och att det överlever
// anropet kontrolleras av lånemodellen (retur av lån av lokala variabler,
// värdeparametrar och temporärer avvisas).
Reason Checker::pointerReturnSource(const Expr* e) {
  if (e == nullptr) return std::string("return without value");
  return expr(e);
}

// Tilldelning av en värdetyp som är en ren kopia av värden: trivial, eller
// implicit/defaulted (medlemsvis kopia av värdetyper).
bool Checker::isMemberwiseAssign(const CXXOperatorCallExpr* oc) {
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
  return md != nullptr && (md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator()) &&
         (md->isTrivial() || !md->isUserProvided());
}

// Kopierings-/flyttkonstruktor som är en ren kopia av värden.
bool Checker::isMemberwiseCopy(const CXXConstructorDecl& c) {
  return c.isCopyOrMoveConstructor() && (c.isTrivial() || !c.isUserProvided());
}

}  // namespace pork::localcheck
