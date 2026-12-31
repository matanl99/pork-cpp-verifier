// The translation to C: search rounds, loops, range for, element addresses, copies, locals, havoc, dispatch, returned values.
#include "LibraryOrigin.hpp"
#include "LocalOwner.hpp"
#include "StaticExtrema.hpp"
#include "Translator.hpp"
#include "PlainChar.hpp"
#include "FunctionPointer.hpp"
#include "StdFunction.hpp"
#include "PureExchange.hpp"
#include "Lookup.hpp"
#include "TypeRules.hpp"

using namespace clang;

namespace pork::ctranslate {

Translator::Root Translator::writeRoot(const Expr* e, const std::set<const VarDecl*>& local,
                                       const VarDecl** outer) const {
  // A temporary is the round's own, unless it can reach something else
  // (`this`, a pointer, a span over outer data).
  auto temporary = [&](const Expr* t) {
    return t->isPRValue() && !t->getType()->isPointerType() && roundLocalType(t->getType()) ? Root::local
                                                                                              : Root::outer;
  };
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (isa<CXXThisExpr>(e)) return Root::outer;
    if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
      const auto* v = dyn_cast<VarDecl>(d->getDecl());
      if (v != nullptr && local.contains(v)) return Root::local;
      if (outer != nullptr) *outer = v;
      return Root::outer;
    }
    if (const auto* m = dyn_cast<MemberExpr>(e)) {
      if (m->isArrow()) return Root::outer;
      e = m->getBase();
      continue;
    }
    if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
      if (!a->getBase()->IgnoreParenImpCasts()->getType()->isArrayType() &&
          !isa<ImplicitCastExpr>(a->getBase()->IgnoreParens()))
        return Root::outer;
      const auto* decay = dyn_cast<ImplicitCastExpr>(a->getBase()->IgnoreParens());
      if (decay == nullptr || decay->getCastKind() != CK_ArrayToPointerDecay) return Root::outer;
      e = decay->getSubExpr();
      continue;
    }
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e)) {
      OverloadedOperatorKind k = oc->getOperator();
      if ((k == OO_Subscript || k == OO_Star || k == OO_Arrow) && oc->getNumArgs() >= 1) {
        e = oc->getArg(0);
        continue;
      }
      return temporary(e);
    }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
      const CXXMethodDecl* md = mc->getMethodDecl();
      if (md != nullptr && library::inStdNamespace(*md->getParent()) && accessorName(memberName(*md))) {
        e = mc->getImplicitObjectArgument();
        continue;
      }
      return temporary(e);
    }
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return temporary(m->getSubExpr()->IgnoreImplicit());
    return temporary(e);
  }
}

bool Translator::accessorName(const std::string& name) {
  return name == "operator[]" || name == "at" || name == "front" || name == "back" || name == "value" ||
         name == "operator*" || name == "operator->";
}

// A type a variable of the round may have: it cannot reach anything outside
// the round that it could write.
bool Translator::roundLocalType(QualType t, unsigned depth) const {
  if (depth > 8) return false;
  if (t->isReferenceType() || t->isPointerType())
    return t->getPointeeType().isConstQualified() && roundLocalType(t->getPointeeType().getUnqualifiedType(), depth + 1);
  t = t.getCanonicalType();
  if (t->isScalarType()) return true;
  if (const auto* at = dyn_cast<ConstantArrayType>(t.getTypePtr())) return roundLocalType(at->getElementType(), depth + 1);
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  if (library::inStdNamespace(*rd)) {
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    if (viewSpec(t) != nullptr) return true;
    if (silverSpanSpec(t) != nullptr)
      return spec != nullptr && spec->getTemplateArgs().size() >= 1 &&
             spec->getTemplateArgs()[0].getKind() == TemplateArgument::Type &&
             spec->getTemplateArgs()[0].getAsType().isConstQualified();
    if (spec == nullptr) return false;
    static const std::set<std::string> owning = {"optional", "vector", "basic_string", "array", "pair",
                                                 "tuple",    "variant", "deque",       "list",  "forward_list"};
    if (!owning.contains(spec->getName().str())) return false;
    for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
      if (a.getKind() == TemplateArgument::Pack) {
        for (const TemplateArgument& p : a.pack_elements())
          if (p.getKind() == TemplateArgument::Type && !roundLocalType(p.getAsType(), depth + 1)) return false;
        continue;
      }
      if (a.getKind() != TemplateArgument::Type) continue;
      QualType at = a.getAsType();
      // the allocator of a container
      if (const CXXRecordDecl* ad = at->getAsCXXRecordDecl(); ad != nullptr && library::inStdNamespace(*ad) &&
                                                               (ad->getName() == "allocator" || ad->getName() == "char_traits"))
        continue;
      if (!roundLocalType(at, depth + 1)) return false;
    }
    return true;
  }
  for (const CXXBaseSpecifier& b : rd->bases())
    if (!roundLocalType(b.getType(), depth + 1)) return false;
  for (const FieldDecl* f : rd->fields())
    if (f->isMutable() || !roundLocalType(f->getType(), depth + 1)) return false;
  return true;
}

// The round (the body) of a search loop; element: the variable of a
// range-for, declared anew in every round.
const DeclRefExpr* Translator::writableIntegerSpan(const Expr* e) const {
  const auto* d = dyn_cast_or_null<DeclRefExpr>(e != nullptr ? e->IgnoreParenImpCasts() : nullptr);
  const auto* p = d != nullptr ? dyn_cast<ParmVarDecl>(d->getDecl()) : nullptr;
  if (p == nullptr || p->getDeclContext() != &fd_) return nullptr;
  const auto* spec = silverSpanSpec(p->getType().getNonReferenceType());
  // Dynamic extent: havocSpan then gives every element a new value, also
  // beyond the model's capacity.
  if (spec == nullptr || spanExtent(*spec) || spec->getTemplateArgs()[0].getAsType().isConstQualified())
    return nullptr;
  return everyBitPatternIsAValue(spanElement(*spec)) ? d : nullptr;
}

bool Translator::searchRound(const Stmt* body, const VarDecl* element, std::set<const VarDecl*>* outerWrites,
                             std::vector<const DeclRefExpr*>* spanWrites) const {
  std::set<const VarDecl*> local;
  if (element != nullptr) local.insert(element);
  bool ok = true;
  // SLV-156: a std stream holds nothing of the program's data.
  auto stream = [&](const Expr* e) {
    if (outerWrites == nullptr) return false;
    QualType t = e->getType().getNonReferenceType();
    if (t->isPointerType()) return false;
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || pork::library::projectDeclaration(*rd)) return false;
    static const std::set<std::string> streams = {
        "std::basic_ostream",  "std::basic_istream",       "std::basic_iostream",      "std::basic_ios",
        "std::basic_ofstream", "std::basic_ifstream",      "std::basic_fstream",       "std::basic_ostringstream",
        "std::basic_istringstream", "std::basic_stringstream", "std::ios_base"};
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    return streams.contains(spec != nullptr ? spec->getSpecializedTemplate()->getQualifiedNameAsString()
                                            : rd->getQualifiedNameAsString());
  };
  // A write whose target starts from e: the round's own, or (SLV-156) a
  // local of the function outside the round, collected.
  auto write = [&](const Expr* e) {
    const VarDecl* v = nullptr;
    if (writeRoot(e, local, &v) == Root::local) return true;
    // SLV-125: an element of a std::span<T> parameter of integers
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e->IgnoreParenImpCasts());
        spanWrites != nullptr && oc != nullptr && oc->getOperator() == OO_Subscript && oc->getNumArgs() == 2)
      if (const DeclRefExpr* d = writableIntegerSpan(oc->getArg(0))) {
        if (std::ranges::none_of(*spanWrites, [&](const DeclRefExpr* w) { return w->getDecl() == d->getDecl(); }))
          spanWrites->push_back(d);
        return true;
      }
    if (outerWrites == nullptr || v == nullptr || !v->hasLocalStorage() || v->getType()->isReferenceType() ||
        !roundLocalType(v->getType()))
      return false;
    outerWrites->insert(v);
    return true;
  };
  // A write of the argument a to a parameter of type pt (or as the object
  // of a member function).
  auto argumentWrite = [&](QualType pt, const Expr* a) {
    if (stream(a)) return;
    // Nothing reached through the argument may be written: a callee could
    // write through a pointer held in a const object.
    if (!roundLocalType(a->getType().getNonReferenceType().getUnqualifiedType())) {
      ok = false;
      return;
    }
    if (pt->isPointerType()) {
      if (pt->getPointeeType().isConstQualified()) return;
      const Expr* x = a->IgnoreParenImpCasts();
      if (isa<CXXNullPtrLiteralExpr, GNUNullExpr>(x) || x->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNull))
        return;
      const auto* addr = dyn_cast<UnaryOperator>(x);
      if (addr == nullptr || addr->getOpcode() != UO_AddrOf || writeRoot(addr->getSubExpr(), local) != Root::local)
        ok = false;
      return;
    }
    if (pt->isRValueReferenceType() || (pt->isLValueReferenceType() && !pt->getPointeeType().isConstQualified()))
      if (!write(a)) ok = false;
  };
  // depth: loops and switches inside the round (a break there does not
  // leave this loop); loops: the loops alone (for continue).
  std::function<void(const Stmt*, unsigned, unsigned, bool)> walk;
  // Does s (outside nested loops) continue this loop?
  std::function<bool(const Stmt*, unsigned)> continues = [&](const Stmt* s, unsigned loops) -> bool {
    if (s == nullptr) return false;
    if (isa<ContinueStmt>(s)) return loops == 0;
    bool inner = isa<ForStmt, WhileStmt, DoStmt, CXXForRangeStmt>(s);
    for (const Stmt* c : s->children())
      if (continues(c, loops + (inner ? 1 : 0))) return true;
    return false;
  };
  auto leaves = [&](const Stmt* last, unsigned depth) {
    if (last == nullptr) return false;
    if (isa<ReturnStmt>(last)) return true;
    if (isa<BreakStmt>(last)) return depth == 0;
    if (const auto* e = dyn_cast<Expr>(last)) {
      const Expr* inner = e;
      if (const auto* fe = dyn_cast<FullExpr>(inner)) inner = fe->getSubExpr();
      return isa<CXXThrowExpr>(inner->IgnoreParens());
    }
    return false;
  };
  walk = [&](const Stmt* s, unsigned depth, unsigned loops, bool leaving) {
    if (s == nullptr || !ok) return;
    if (isa<LambdaExpr, GotoStmt, IndirectGotoStmt, LabelStmt, AsmStmt, CoreturnStmt, CoroutineBodyStmt,
            CoawaitExpr, CoyieldExpr, CXXTryStmt, StmtExpr, CXXNewExpr, CXXDeleteExpr, CXXConstCastExpr>(s)) {
      ok = false;
      return;
    }
    if (const auto* ds = dyn_cast<DeclStmt>(s)) {
      for (const Decl* d : ds->decls()) {
        const auto* v = dyn_cast<VarDecl>(d);
        if (v == nullptr) continue;
        if (!v->hasLocalStorage() || !roundLocalType(v->getType())) {
          ok = false;
          return;
        }
        local.insert(v);
      }
      for (const Stmt* c : s->children()) walk(c, depth, loops, leaving);
      return;
    }
    if (const auto* cs = dyn_cast<CompoundStmt>(s)) {
      bool here = leaving || (cs->size() > 0 && leaves(cs->body_back(), depth) && !continues(cs, 0));
      for (const Stmt* c : cs->body()) walk(c, depth, loops, here);
      return;
    }
    if (const auto* r = dyn_cast<ReturnStmt>(s)) {
      walk(r->getRetValue(), depth, loops, true);
      return;
    }
    if (isa<ForStmt, WhileStmt, DoStmt, CXXForRangeStmt>(s)) {
      for (const Stmt* c : s->children()) walk(c, depth + 1, loops + 1, leaving);
      return;
    }
    if (isa<SwitchStmt>(s)) {
      for (const Stmt* c : s->children()) walk(c, depth + 1, loops, leaving);
      return;
    }
    if (const auto* is = dyn_cast<IfStmt>(s)) {
      // `if (c) return e;` without a block: the branch leaves.
      walk(is->getInit(), depth, loops, leaving);
      walk(is->getConditionVariableDeclStmt(), depth, loops, leaving);
      walk(is->getCond(), depth, loops, leaving);
      walk(is->getThen(), depth, loops, leaving || leaves(is->getThen(), depth));
      walk(is->getElse(), depth, loops, leaving || leaves(is->getElse(), depth));
      return;
    }
    if (!leaving) {
      if (const auto* u = dyn_cast<UnaryOperator>(s)) {
        if (u->isIncrementDecrementOp() && !write(u->getSubExpr())) ok = false;
        if (u->getOpcode() == UO_AddrOf && !u->getType()->getPointeeType().isConstQualified() &&
            writeRoot(u->getSubExpr(), local) != Root::local)
          ok = false;
      }
      if (const auto* b = dyn_cast<BinaryOperator>(s); b != nullptr && b->isAssignmentOp() && !write(b->getLHS()))
        ok = false;
      if (const auto* c = dyn_cast<CallExpr>(s)) {
        const FunctionDecl* fd = c->getDirectCallee();
        if (fd == nullptr) {
          ok = false;
          return;
        }
        unsigned first = 0;
        const auto* md = dyn_cast<CXXMethodDecl>(fd);
        if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) {
          const Expr* object = mc->getImplicitObjectArgument();
          QualType ot = object->getType();
          if (ot->isPointerType()) ot = ot->getPointeeType();
          if (!stream(object)) {
            if (!roundLocalType(ot.getNonReferenceType().getUnqualifiedType())) ok = false;
            if (md != nullptr && !md->isConst() && !md->isStatic() &&
                !(library::inStdNamespace(*md->getParent()) && accessorName(memberName(*md))) &&
                (object->getType()->isPointerType() || !write(object)))
              ok = false;
          }
        } else if (md != nullptr && isa<CXXOperatorCallExpr>(c) && objectMember(md)) {
          // a member operator: the object is the first argument
          first = 1;
          // A call operator (a lambda that captures by reference, a
          // std::function) or an operator of a class of the program may
          // write through what its object holds, even when it is const.
          if ((memberName(*md) == "operator()" || !library::inStdNamespace(*md->getParent())) && c->getNumArgs() > 0 &&
              !stream(c->getArg(0)) &&
              !roundLocalType(c->getArg(0)->getType().getNonReferenceType().getUnqualifiedType()))
            ok = false;
          if (!md->isConst() && !(library::inStdNamespace(*md->getParent()) && accessorName(memberName(*md))) &&
              c->getNumArgs() > 0 && !stream(c->getArg(0)) && !write(c->getArg(0)))
            ok = false;
        }
        for (unsigned i = first; i < c->getNumArgs(); ++i) {
          unsigned p = i - first;
          if (p < fd->getNumParams()) {
            argumentWrite(fd->getParamDecl(p)->getType(), c->getArg(i));
          } else {
            QualType at = c->getArg(i)->getType();
            if (at->isPointerType() && !at->getPointeeType().isConstQualified()) ok = false;
          }
        }
      }
      if (const auto* ce = dyn_cast<CXXConstructExpr>(s)) {
        const CXXConstructorDecl* cd = ce->getConstructor();
        for (unsigned i = 0; i < ce->getNumArgs() && cd != nullptr; ++i)
          if (i < cd->getNumParams()) argumentWrite(cd->getParamDecl(i)->getType(), ce->getArg(i));
      }
    }
    for (const Stmt* c : s->children()) walk(c, depth, loops, leaving);
  };
  walk(body, 0, 0, false);
  return ok;
}

// SLV-127: a range-for search loop: the round at any element i < n, or
// every round went on. A round that goes on is the end of that path (the
// pass counter is 1 after it); one that leaves by break goes on after the
// loop, with pass 0.
Text Translator::searchRange(const CXXForRangeStmt& rf, const std::string& at, const std::string& i, const std::string& decl,
                 const std::string& n) {
  TRY(b, branch(rf.getBody()));
  std::string pass = i + "__pass";
  std::string out = "{\n" + at + "unsigned long " + i + ";\nunsigned long " + pass + ";\n";
  out += "if (" + nondet("_Bool") + ") {\n" + i + " = " + nondet("unsigned long") + ";\n";
  out += at + "__CPROVER_assume(" + i + " < " + n + ");\n";
  out += "for (" + pass + " = 0ul; " + pass + " < 1ul; " + pass + "++)\n{\n" + decl + b + "}\n";
  out += "__CPROVER_assume(" + pass + " == 0ul);\n}\n}\n";
  return out;
}

std::optional<Translator::SearchFor> Translator::searchFor(const ForStmt& f) const {
  const auto* ds = dyn_cast_or_null<DeclStmt>(f.getInit());
  if (ds == nullptr || !ds->isSingleDecl()) return std::nullopt;
  const auto* k = dyn_cast<VarDecl>(ds->getSingleDecl());
  if (k == nullptr || k->getInit() == nullptr || k->getType().isVolatileQualified() ||
      k->getType()->isReferenceType() || !k->getType()->isIntegerType() || k->getType()->isBooleanType())
    return std::nullopt;
  const auto* cond = dyn_cast_or_null<BinaryOperator>(f.getCond() ? f.getCond()->IgnoreParenImpCasts() : nullptr);
  if (cond == nullptr || refTo(cond->getLHS(), k) == nullptr) return std::nullopt;
  if (cond->getOpcode() != BO_LT) {
    // An inclusive search must be able to increment even on the last round.
    // Require plain int operands so promotions cannot change the comparison.
    if (options_.loopGenerator == "off" || cond->getOpcode() != BO_LE ||
        !ctx_.hasSameUnqualifiedType(k->getType(), ctx_.IntTy) ||
        !ctx_.hasSameUnqualifiedType(cond->getLHS()->getType(), ctx_.IntTy) ||
        !ctx_.hasSameUnqualifiedType(cond->getRHS()->getType(), ctx_.IntTy))
      return std::nullopt;
    auto last = cond->getRHS()->getIntegerConstantExpr(ctx_);
    const auto* inc = dyn_cast_or_null<UnaryOperator>(f.getInc() ? f.getInc()->IgnoreParens() : nullptr);
    if (!last || last->isMaxSignedValue() || !inc || !inc->isIncrementOp()) return std::nullopt;
  }
  const Expr* limit = cond->getRHS()->IgnoreParenImpCasts();
  if (!ctx_.hasSameUnqualifiedType(k->getType(), limit->getType())) return std::nullopt;
  bool plain = limit->isIntegerConstantExpr(ctx_);
  if (const auto* d = dyn_cast<DeclRefExpr>(limit); d != nullptr && isa<VarDecl>(d->getDecl()) && d->getDecl() != k)
    plain = true;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(limit);
      mc != nullptr && mc->getNumArgs() == 0 && mc->getMethodDecl() != nullptr &&
      memberName(*mc->getMethodDecl()) == "size" && mc->getMethodDecl()->isConst() &&
      isPath(mc->getImplicitObjectArgument()))
    plain = true;
  if (!plain) return std::nullopt;
  std::optional<std::uint64_t> step = counterStep(f.getInc(), *k);
  if (!step || *step != 1) return std::nullopt;
  if (!searchRound(f.getBody(), nullptr)) return std::nullopt;
  return SearchFor{k};
}

// The round at any k in [K0, E), or every round went on (k is gone after
// the loop: it is declared in it).
Text Translator::searchLoop(const ForStmt& f, const SearchFor& s, const std::string& at) {
  TRY(init, stmt(f.getInit()));
  TRY(c, expr(f.getCond()));
  TRY(b, branch(f.getBody()));
  TRY(kt, cType(s.counter->getType()));
  std::string k = varName(*s.counter);
  std::string k0 = k + "__0", pass = k + "__pass";
  std::string out = "{\n" + init + kt + " " + k0 + " = " + k + ";\nunsigned long " + pass + ";\n";
  out += "if (" + nondet("_Bool") + ") {\n" + k + " = " + nondet(kt) + ";\n";
  out += at + "__CPROVER_assume(" + k + " >= " + k0 + " && (" + c + "));\n";
  out += "for (" + pass + " = 0ul; " + pass + " < 1ul; " + pass + "++)\n" + b;
  out += "__CPROVER_assume(" + pass + " == 0ul);\n}\n}\n";
  return out;
}

// En heltalskonstant eller `a.size()` av en std::array. Inte std::size(a):
// Silver modellerar inte dess resultat exakt.
std::optional<llvm::APSInt> Translator::constantBound(const Expr* e) const {
  if (auto c = e->getIntegerConstantExpr(ctx_)) return c;
  const Expr* of = nullptr;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e); mc != nullptr && mc->getNumArgs() == 0 &&
                                                        hasName(mc->getMethodDecl(), "size") &&
                                                        stdArraySpec(mc->getImplicitObjectArgument()->getType()) != nullptr)
    of = mc->getImplicitObjectArgument();
  if (of == nullptr) return std::nullopt;
  const ConstantArrayType* arr = ownedArray(of->getType());
  if (arr == nullptr) return std::nullopt;
  return llvm::APSInt(arr->getSize(), true);
}

// Varje förekomst av v i kroppen läses bara (en lvalue-till-rvalue-omvandling).
bool Translator::onlyRead(const VarDecl& v, const Stmt* body) {
  if (body == nullptr) return true;
  ParentMap pm(const_cast<Stmt*>(body));
  std::function<bool(const Stmt*)> ok = [&](const Stmt* s) {
    if (s == nullptr) return true;
    if (const auto* le = dyn_cast<LambdaExpr>(s))  // en fångst med referens kan skriva
      for (const LambdaCapture& c : le->captures())
        if (c.capturesVariable() && c.getCapturedVar() == &v && c.getCaptureKind() == LCK_ByRef) return false;
    if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && dr->getDecl() == &v) {
      // `c ? v : w` as an lvalue: a branch of the conditional, read when the
      // conditional is.
      const Stmt* at = dr;
      for (const Stmt* up = pm.getParentIgnoreParens(const_cast<Stmt*>(at));; up = pm.getParentIgnoreParens(const_cast<Stmt*>(at))) {
        const auto* co = dyn_cast_or_null<ConditionalOperator>(up);
        if (co == nullptr || co->getCond()->IgnoreParens() == at || !co->isGLValue()) break;
        at = co;
      }
      const auto* ic = dyn_cast_or_null<ImplicitCastExpr>(pm.getParentIgnoreParens(const_cast<Stmt*>(at)));
      // `return i;` moves implicitly ([class.copy.elision]): an xvalue
      // NoOp cast between the name and the read.
      if (ic != nullptr && ic->getCastKind() == CK_NoOp && ic->isXValue())
        ic = dyn_cast_or_null<ImplicitCastExpr>(pm.getParentIgnoreParens(const_cast<ImplicitCastExpr*>(ic)));
      if (ic == nullptr || ic->getCastKind() != CK_LValueToRValue) return false;
    }
    return std::ranges::all_of(s->children(), ok);
  };
  return ok(body);
}

// Does the condition use an iterator of a sequence or an associative
// container (`it != v.end()`)?
bool Translator::iteratorCondition(const Stmt* s) {
  if (s == nullptr) return false;
  if (const auto* e = dyn_cast<Expr>(s); e != nullptr && iterSpec(e->getType()) != nullptr) return true;
  for (const Stmt* k : s->children())
    if (iteratorCondition(k)) return true;
  return false;
}

// `check` står först i kroppen (continue hoppar inte över den), med
// loopens #line. Gränsen är kroppens antal varv hos cbmc: --unwind - 1
// för while, for och range-for, --unwind för do.
//
// En loop vars antal varv K står i koden (fixedTrips, range-for över
// en ägd array) får gränsen K i stället för --unwind - 1, upp till
// --max-array-unwind. Räknaren finns kvar: räknar pork fel och loopen går
// fler varv blir det fyndet, aldrig ett bevis. Bevisaren behöver K + 1 varv
// (markören, programRounds).
//
// A loop over a container (container: a range-for over a sequence or an
// associative container, or a for or while whose condition uses an
// iterator of one) gets the limit N + G + 1 (PORK_CAP + 1, so it follows
// the second proof's bound, SLV-119) when that is below --unwind - 1,
// with an assumption after the check: the prover stops there instead of
// unwinding to --unwind. The check stays, so a loop that needs more is a
// finding of the model, never a proof.
Translator::LoopCounter Translator::loopCounter(const std::string& at, bool doLoop, std::optional<std::uint64_t> trips,
                        SourceLocation loc, bool container, bool atMost, bool sized) {
  std::string n = "pork_ln" + std::to_string(++loops_);
  unsigned k = options_.unwind;
  std::uint64_t body = doLoop ? k : (k == 0 ? 0 : k - 1);
  // A loop over a container (or, with a raised --vector-bound, over a span)
  // ends within the model's sizes: its counter's limit is the largest size
  // + 1, PORK_LIM + 1, whether that is below --unwind or above it; above it
  // the program asks the prover for that many rounds. Only a container's
  // size is assumed below the limit: a span may view an array of any size.
  if (!trips && !doLoop && (container || (sized && capacity() + 1 >= body))) {
    std::string marker = capacity() + 1 < body ? std::string()
                                               : std::string(kRoundsMarker) + std::to_string(capacity() + 2) + " */\n";
    std::string cond = n + " < " + bound() + " + 1ul";
    std::string msg = std::string(kLoopBoundFailure) + std::to_string(capacity() + 1) +
                      (container ? " steps (a loop over a container; raise --vector-growth)"
                                 : " steps (a loop over a span; raise --vector-bound)");
    std::string assume = container ? " __CPROVER_assume(" + cond + ");" : std::string();
    return {marker + "unsigned long " + n + " = 0;\n",
            at + "__CPROVER_assert(" + cond + ", " + quoted(msg) + ");" + assume + " " + n + " = " + n + " + 1;\n"};
  }
  std::string msg = loopBoundFailure(options_.unwind);
  std::string marker;
  if (trips && *trips > body) {
    if (*trips <= options_.maxArrayUnwind) {
      body = *trips;
      msg = loopBoundFailure(static_cast<unsigned>(*trips + 1));
      marker = std::string(kRoundsMarker) + std::to_string(*trips + 1) + " */\n";
      unsigned line = loc.isValid() ? sm_.getPresumedLineNumber(sm_.getExpansionLoc(loc)) : 0;
      out_.assumptions.insert("loop at line " + std::to_string(line) + ": " + (atMost ? "at most " : "") +
                              std::to_string(*trips) + " iterations");
    } else {
      msg = std::string(kLoopBoundFailure) + std::to_string(options_.unwind) +
            " steps (raise --unwind or --max-array-unwind)";
    }
  }
  // SLV-16: a loop over a container or a span ends within the model's
  // sizes, so its count is no input to bound by a precondition.
  if (!trips && !container && !sized) openRound("the loop", at);
  std::string limit = std::to_string(body) + "ul";
  std::string cond = n + " < " + limit;
  return {marker + "unsigned long " + n + " = 0;\n",
          at + "__CPROVER_assert(" + cond + ", " + quoted(msg) + "); " + n + " = " + n + " + 1;\n"};
}

// SLV-16: a loop or a recursive call that runs as often as the inputs say
// (CFunction::openRounds); `at` is its #line.
void Translator::openRound(const std::string& what, const std::string& at) {
  std::size_t p = at.find("#line ");
  if (p == std::string::npos) return;
  std::size_t e = at.find(' ', p + 6);
  out_.openRounds.insert(what + " at line " + at.substr(p + 6, e == std::string::npos ? e : e - p - 6));
}

// SLV-16: cbmc och ESBMC gör en loop utan satser (`while (k != 0) {}`) till
// ett antagande (cbmc: self-loops-to-assumptions), så att en loop som aldrig
// slutar blev Silver. En deklaration i kroppen gör den till en vanlig loop.
std::string Translator::loopBody(const std::string& body) {
  return "{\n_Bool pork_loop = 1;\n(void)pork_loop;\n" + body + "}\n";
}

// for (T& x : v) -> indexloop till v.size. Stone garanterar att v är en väg
// som inte ändras i loopen; x är en pekare till elementet eller en kopia.
// STN-191: `for (T* p = s; p != e; ++p)` over an array or data(), as Stone
// permits it: an index loop from s to e with p the address of the element,
// an observing pointer (the body uses only `*p` and `p->m`). For data()
// the end is the size (bounded by PORK_CAP, as in a range-for).
Text Translator::positionLoop(const ForStmt& f, const array_positions::Loop& loop, const std::string& at) {
  const VarDecl& p = *loop.pointer;
  std::string x = varName(p);
  std::string i = x + "__i";
  TRY(element, positionElement(loop.start, i));
  QualType pointee = p.getType()->getPointeeType();
  TRY(ct, cType(pointee.getUnqualifiedType()));
  std::string decl = std::string(pointee.isConstQualified() ? "const " : "") + ct + " *" + x + " = &" + element + ";\n";
  observing_.insert(&p);
  std::string from = loop.start.runTimeLength() ? std::string("0ul") : std::to_string(loop.start.at) + "ul";
  std::string to;
  std::optional<std::uint64_t> trips;
  if (loop.start.runTimeLength()) {
    TRY(a, expr(loop.start.array));
    to = !loop.end.atEnd() ? std::string("0ul") : a + ".size";
  } else {
    to = std::to_string(loop.end.at) + "ul";
    trips = loop.end.at - loop.start.at;
  }
  std::string cond = i + " < " + to + (loop.start.runTimeLength() ? " && " + i + " < " + bound() : std::string());
  TRY(b, branch(f.getBody()));
  LoopCounter c = loopCounter(at, false, trips, f.getBeginLoc(), loop.start.runTimeLength());
  std::string hint = trips ? unrollHint(*trips) : std::string();
  return "{\n" + at + "unsigned long " + i + ";\n" + c.decl + hint + at + "for (" + i + " = " + from + "; " + cond +
         "; " + i + "++)\n{\n" + c.check + decl + b + "}\n}\n";
}

// SLV-234: a range-for over a class of the program whose begin() and end()
// only return begin() and end() of the same field (STN-222's form,
// `return v.begin();`) goes over that field: the member expression
// `range.field`, built here with the constness of the range. Otherwise
// nullptr. A temporary of the class whose destruction runs no
// user-provided destructor is bound once to the loop's range variable
// ([stmt.ranged]), returned in `bound`, and the member expression is
// over that variable.
const Expr* Translator::forwardedRange(const CXXForRangeStmt& rf, const VarDecl** bound) {
  const Expr* range = rf.getRangeInit();
  QualType rt = range->getType().getNonReferenceType();
  const CXXRecordDecl* rd = rt->getAsCXXRecordDecl();
  if (rd == nullptr || !pork::library::projectDeclaration(*rd)) return nullptr;
  const VarDecl* temporary = nullptr;
  if (!isPath(range)) {
    const auto* ds = dyn_cast_or_null<DeclStmt>(rf.getRangeStmt());
    const auto* rv = ds != nullptr && ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
    const bool fresh = range->IgnoreImplicit()->isPRValue();  // a temporary, not a reference
    if (rv == nullptr || !fresh || destroys(rt)) return nullptr;
    temporary = rv;
  }
  auto field = [](const Stmt* s) -> const FieldDecl* {
    const auto* ds = dyn_cast_or_null<DeclStmt>(s);
    const auto* v = ds != nullptr && ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
    const auto* mc = v != nullptr && v->getInit() != nullptr
                         ? dyn_cast<CXXMemberCallExpr>(v->getInit()->IgnoreImplicit())
                         : nullptr;
    const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
    return md != nullptr && md->hasBody() ? localcheck::TypeRules::forwardingIterator(*md) : nullptr;
  };
  const FieldDecl* f = field(rf.getBeginStmt());
  if (f == nullptr || f != field(rf.getEndStmt()) || f->getParent()->getCanonicalDecl() != rd->getCanonicalDecl())
    return nullptr;
  QualType ft = f->getType();
  if (rt.isConstQualified()) ft.addConst();
  Expr* base = const_cast<Expr*>(range);
  if (temporary != nullptr) {
    base = DeclRefExpr::Create(ctx_, NestedNameSpecifierLoc(), SourceLocation(), const_cast<VarDecl*>(temporary), false,
                               SourceLocation(), rt.getUnqualifiedType(), VK_LValue);
    if (bound != nullptr) *bound = temporary;
  }
  return MemberExpr::CreateImplicit(ctx_, base, false, const_cast<FieldDecl*>(f), ft, VK_LValue, OK_Ordinary);
}

Text Translator::rangeFor(const CXXForRangeStmt& rf, const std::string& at) {
  if (auto v = viewRangeFor(rf, at)) return *v;  // SLV-166
  const VarDecl* bound = nullptr;
  const Expr* forwarded = forwardedRange(rf, &bound);  // SLV-234
  if (bound == nullptr)
    return rangeForOver(rf, at, forwarded != nullptr ? forwarded : rf.getRangeInit(), forwarded != nullptr);
  // A temporary: evaluated once into the range variable, then the loop
  // goes over its field.
  TRY(init, expr(rf.getRangeInit()));
  TRY(ct, cType(bound->getType().getNonReferenceType().getUnqualifiedType()));
  TRY(loop, rangeForOver(rf, at, forwarded, true));
  return "{\n" + at + ct + " " + varName(*bound) + " = " + init + ";\n" + loop + "}\n";
}

Text Translator::rangeForOver(const CXXForRangeStmt& rf, const std::string& at, const Expr* range, bool forwarded) {
  if (QualType lt = rf.getLoopVariable()->getType(); !lt->isReferenceType() && destroys(lt))  // SLV-74
    return fail("range-for variable whose destruction runs a user-provided destructor (not translated yet)");
  // SLV-44: en ägd array (variabel, parameter, fält, konstant tabell, rad i
  // en nästlad array). Antalet varv är N ur typen.
  if (const ConstantArrayType* arr = ownedArray(range->getType())) {
    if (!isPath(range)) return fail("range-for over this expression");
    TRY(v, expr(range));
    const VarDecl& var = *rf.getLoopVariable();
    std::string x = varName(var);
    std::string i = x + "__i";
    std::string element = v + ".v[" + i + "]";
    std::string decl;
    if (const auto* ref = var.getType()->getAs<ReferenceType>()) {
      TRY(ct, cType(ref->getPointeeType()));
      decl = std::string(ref->getPointeeType().isConstant(ctx_) ? "const " : "") + ct + " *" + x + " = &" + element +
             ";\n";
      pointers_.insert(&var);
    } else {
      TRY(ct, cType(var.getType()));
      decl = ct + " " + x + " = " + element + ";\n";
    }
    std::string n = llvm::toString(arr->getSize(), 10, false) + "ul";
    if (!unrolling_ && !forwarded) {
      if (std::optional<Induction> ind = induction(rf)) {  // SLV-125
        TRY(proof, inductionRange(rf, *ind, at, i, decl, n));
        return orUnrolled(proof, rf);
      }
      if (roundLocalType(var.getType()) && searchRound(rf.getBody(), &var)) {  // SLV-127
        TRY(proof, searchRange(rf, at, i, decl, n));
        return orUnrolled(proof, rf, true);
      }
    }
    TRY(b, branch(rf.getBody()));
    LoopCounter c = loopCounter(at, false, arr->getSize().getZExtValue(), rf.getBeginLoc());
    return "{\n" + at + "unsigned long " + i + ";\n" + c.decl + unrollHint(arr->getSize().getZExtValue()) + at +
           "for (" + i + " = 0; " + i + " < " + n + "; " + i + "++)\n{\n" + c.check + decl + b + "}\n}\n";
  }
  // SLV-187: a pointer reference is only read, so its value suffices.
  // Construct strings on their own iteration. A break must not reach
  // a capacity check for a later literal.
  if (auto literals = literalListRange(rf)) {
    const VarDecl& var = *rf.getLoopVariable();
    std::string x = varName(var), i = x + "__i";
    const auto* str = stringSpec(var.getType());
    if (!str && !isConstCharPointer(var.getType().getNonReferenceType()))
      return fail("conversion in range-for over a list of literals");
    std::string type = "const char *";
    if (str) {
      TRY(ct, cType(var.getType()));
      type = ct;
    }
    std::string decl = type + " " + x + ";\nswitch (" + i + ") {\n";
    unsigned index = 0;
    for (const Expr* item : *literals) {
      TRY(value, str ? stringLiteral(*str, *cast<StringLiteral>(item->IgnoreParenImpCasts())) : expr(item));
      decl += "case " + std::to_string(index++) + ": " + x + " = " + value + "; break;\n";
    }
    decl += "}\n";
    TRY(b, branch(rf.getBody()));
    LoopCounter c = loopCounter(at, false, literals->size(), rf.getBeginLoc());
    return "{\n" + at + "unsigned long " + i + ";\n" + c.decl + unrollHint(literals->size()) + at +
           "for (" + i + " = 0; " + i + " < " + std::to_string(literals->size()) + "ul; " + i + "++)\n{\n" +
           c.check + decl + b + "}\n}\n";
  }
  // SLV-187: over a local std::initializer_list, its elements in order.
  if (initListSpec(range->getType()) != nullptr && isa<DeclRefExpr>(range->IgnoreParenImpCasts())) {
    TRY(v, expr(range));
    const VarDecl& var = *rf.getLoopVariable();
    std::string x = varName(var);
    std::string i = x + "__i";
    std::string element = "(" + v + ").data[" + i + "]";
    std::string decl;
    if (const auto* ref = var.getType()->getAs<ReferenceType>()) {
      TRY(ct, cType(ref->getPointeeType()));
      decl = "const " + ct + " *" + x + " = &" + element + ";\n";
      pointers_.insert(&var);
    } else {
      TRY(ct, cType(var.getType()));
      decl = ct + " " + x + " = " + element + ";\n";
    }
    TRY(b, branch(rf.getBody()));
    LoopCounter c = loopCounter(at, false, std::nullopt, rf.getBeginLoc());
    return "{\n" + at + "unsigned long " + i + ";\n" + c.decl + at + "for (" + i + " = 0; " + i + " < (" + v +
           ").size; " + i + "++)\n{\n" + c.check + decl + b + "}\n}\n";
  }
  // `*p` with p a pointer variable (STN-151): the range is bound once
  // ([stmt.ranged]: `auto&& __range = *p;`), so the C pointer is copied
  // before the loop and the loop goes over what it points to then; *p is
  // checked there (null: a finding of the prover).
  std::string rangeAt;
  std::optional<std::string> derefRange;
  if (const auto* u = dyn_cast<UnaryOperator>(range->IgnoreParens()); u != nullptr && u->getOpcode() == UO_Deref)
    if (const auto* dr = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParenImpCasts());
        dr != nullptr && isa<VarDecl>(dr->getDecl()) && dr->getType()->isPointerType() &&
        (assocSpec(range->getType()) != nullptr || sequenceSpec(range->getType()) != nullptr)) {
      TRY(pv, expr(u->getSubExpr()));
      QualType pointee = dr->getType()->getPointeeType();
      TRY(ct, cType(pointee.getUnqualifiedType()));
      std::string name = "pork_range" + std::to_string(++loops_);
      rangeAt = at + std::string(pointee.isConstQualified() ? "const " : "") + ct + " *" + name + " = " + pv + ";\n" +
                at + "(void)(*" + name + ").size;\n";
      derefRange = "(*" + name + ")";
    }
  auto inBlock = [&](const std::string& loop) { return rangeAt.empty() ? loop : "{\n" + rangeAt + loop + "}\n"; };
  if (const auto* as = assocSpec(range->getType())) {  // SLV-58: i nyckelordning
    if (!derefRange && !stablePath(range)) return fail("range-for over this expression");
    std::string v;
    if (derefRange) {
      v = *derefRange;
    } else {
      TRY(rv, expr(range));
      v = rv;
    }
    TRY(name, cType(range->getType().getNonReferenceType().getUnqualifiedType()));
    std::string h = optionalHelper(name);
    const VarDecl& var = *rf.getLoopVariable();
    std::string x = varName(var);
    std::string i = x + "__i";
    std::string element = v + ".data[" + i + "]";
    std::string decl;
    if (const auto* ref = var.getType()->getAs<ReferenceType>()) {
      TRY(ct, cType(ref->getPointeeType()));
      decl = std::string(ref->getPointeeType().isConstant(ctx_) ? "const " : "") + ct + " *" + x + " = &" +
             element + ";\n";
      pointers_.insert(&var);
    } else {
      TRY(ct, cType(var.getType()));
      decl = ct + " " + x + " = " + element + ";\n";
    }
    TRY(b, branch(rf.getBody()));
    // Varvräknaren ändrar inget (nycklarna växer strikt, högst size <= N
    // varv) men låter cbmc se gränsen.
    std::string cnt = x + "__n";
    LoopCounter c = loopCounter(at, false, std::nullopt, {}, true);
    if (!assocOrdered(*as)) {
      // SLV-58: the order of an unordered container is unspecified: each
      // round takes any element not visited yet, so the proof covers every
      // order. The loop ends when every element was visited.
      std::string seen = x + "__seen", j = x + "__j", any = x + "__any";
      return inBlock("{\n" + at + "unsigned long " + i + ", " + cnt + ", " + j + ";\n" + at + "_Bool " + seen +
                     "[" + arrayCap() + "];\n" + at + "for (" + j + " = 0; " + j + " < " + bound() + "; ++" + j + ") " +
                     seen + "[" + j + "] = 0;\n" + c.decl + at + "for (" + cnt + " = 0; " + cnt + " < " + bound() +
                     "; ++" + cnt + ")\n{\n" + at + "_Bool " + any + " = 0;\n" + at + "for (" + j + " = 0; " + j +
                     " < " + bound() + "; ++" + j + ") if (" + v + ".used[" + j + "] && !" + seen + "[" + j + "]) " +
                     any + " = 1;\n" + at + "if (!" + any + ") break;\n" + c.check + at + i + " = " +
                     nondet("unsigned long") + ";\n" + at + "__CPROVER_assume(" + i + " < " + bound() + " && " + v +
                     ".used[" + i + "] && !" + seen + "[" + i + "]);\n" + at + seen + "[" + i + "] = 1;\n" + decl + b +
                     "}\n}\n");
    }
    return inBlock("{\n" + at + "unsigned long " + i + ", " + cnt + ";\n" + c.decl + at + "for (" + i + " = " + h +
                   "__after(" + v + ", " + bound() + "), " + cnt + " = 0; " + i + " < " + bound() + " && " + cnt +
                   " < " + bound() + "; " + i + " = " + h + "__after(" + v + ", " + i + "), ++" + cnt + ")\n{\n" +
                   c.check + decl + b + "}\n}\n");
  }
  if (!derefRange && (!sequenceSpec(range->getType()) || !isPath(range)) && silverSpanParam(range) == nullptr &&
      silverSpanLocal(range) == nullptr &&
      (viewSpec(range->getType()) == nullptr || !isPath(range)))
    return fail("range-for over this expression");
  std::string v;
  if (derefRange) {
    v = *derefRange;
  } else {
    TRY(rv, expr(range));
    v = rv;
  }
  // [stmt.ranged] captures begin and end before the first iteration.
  // Rebinding a span in the body changes later uses of the span, while
  // the current traversal keeps its original data pointer and size.
  if (silverSpanSpec(range->getType())) {
    TRY(ct, cType(range->getType().getUnqualifiedType()));
    std::string name = "pork_range" + std::to_string(++loops_);
    rangeAt += at + ct + " " + name + " = " + v + ";\n";
    v = name;
  }
  const VarDecl& var = *rf.getLoopVariable();
  std::string x = varName(var);
  std::string i = x + "__i";
  std::string element = v + ".data[" + i + "]";
  std::string decl;
  if (const auto* ref = var.getType()->getAs<ReferenceType>()) {
    TRY(ct, cType(ref->getPointeeType()));
    decl = std::string(ref->getPointeeType().isConstant(ctx_) ? "const " : "") + ct + " *" + x + " = &" + element + ";\n";
    pointers_.insert(&var);
  } else {
    TRY(ct, cType(var.getType()));
    decl = ct + " " + x + " = " + element + ";\n";
  }
  // SLV-159: an element of a vector of futures has its shared state until
  // get() in this turn empties it.
  if (taskElements_.contains(&var) &&
      var.getType().getNonReferenceType()->getAsCXXRecordDecl()->getName() == "future")
    decl += "_Bool " + x + "__valid = 1;\n";
  if (!unrolling_ && !derefRange && !forwarded) {
    if (std::optional<Induction> ind = induction(rf)) {  // SLV-125
      TRY(proof, inductionRange(rf, *ind, at, i, decl, v + ".size"));
      return orUnrolled(inBlock(proof), rf);
    }
    if (roundLocalType(var.getType()) && searchRound(rf.getBody(), &var)) {  // SLV-127
      TRY(proof, searchRange(rf, at, i, decl, v + ".size"));
      return orUnrolled(inBlock(proof), rf, true);
    }
    if (std::optional<GenericRange> g = genericRange(rf)) {  // SLV-125, a round of statements
      CFunction saved = out_;
      std::set<const VarDecl*> savedPointers = pointers_;
      if (Text proof = genericRangeLoop(rf, *g, at, i, decl, v + ".size")) return orUnrolled(inBlock(*proof), rf);
      out_ = std::move(saved);
      pointers_ = std::move(savedPointers);
    }
  }
  TRY(b, branch(rf.getBody()));
  LoopCounter c = loopCounter(at, false, std::nullopt, {}, sequenceSpec(range->getType()) != nullptr, false, true);
  return inBlock("{\n" + at + "unsigned long " + i + ";\n" + c.decl + at + "for (" + i + " = 0; " + i + " < " + v +
                 ".size && " + i + " < " + bound() + "; " + i + "++)\n{\n" + c.check + decl + b + "}\n}\n");
}

// Loopvillkor. `i < v.size()` (i size_t) får tillägget `&& i < N`
// (N = --vector-bound). Det följer av v.size <= N och ändrar inget, men
// när i är känt i varje varv ser cbmc att loopen slutar efter N varv.
// Annars rullas den ut till --unwind, eftersom storleken är okänd.
Text Translator::loopCondition(const Expr* cond) {
  TRY(c, expr(cond));
  const auto* b = dyn_cast<BinaryOperator>(cond->IgnoreParens());
  if (b == nullptr || (b->getOpcode() != BO_LT && b->getOpcode() != BO_GT)) return c;
  const Expr* counter = b->getOpcode() == BO_LT ? b->getLHS() : b->getRHS();
  const Expr* limit = b->getOpcode() == BO_LT ? b->getRHS() : b->getLHS();
  if (!isa<DeclRefExpr>(counter->IgnoreParenImpCasts()) || !isVectorSize(limit->IgnoreParenImpCasts())) return c;
  auto unsignedLong = [&](const Expr* e) {
    return e->getType().getCanonicalType().getUnqualifiedType() == ctx_.UnsignedLongTy;
  };
  if (!unsignedLong(counter) || !unsignedLong(limit)) return c;
  TRY(i, expr(counter));
  return "(" + c + ") && (" + i + ") < " + bound();
}

bool Translator::isVectorSize(const Expr* e) const {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
  if (mc == nullptr || mc->getNumArgs() != 0) return false;
  const CXXMethodDecl* md = mc->getMethodDecl();
  QualType t = mc->getImplicitObjectArgument()->getType();
  return hasName(md, "size") &&
         (vectorSpec(t) || dequeSpec(t) || silverSpanSpec(t) || viewSpec(t));
}

// Referens till ett element: (kontrollsats, adress). v[i], v.at(i), front,
// back i en std::vector, *o / o.value() i en std::optional. Objektet är en
// väg (Stones lån), så adressen är stabil så länge referensen lever.
std::expected<std::pair<std::string, std::string>, std::string> Translator::elementAddress(const Expr* e) {
  // SLV-44: `int& r = a[i]` i en ägd array; kontrollen sitter i indexet.
  if (const auto* sub = dyn_cast<ArraySubscriptExpr>(e)) {
    const auto* decay = dyn_cast<ImplicitCastExpr>(sub->getBase()->IgnoreParens());
    if (decay == nullptr || !isPath(decay->getSubExpr())) return fail("local reference into a temporary");
    TRY(x, subscript(*sub));
    return std::pair{std::string(), "&" + x};
  }
  const auto* c = dyn_cast<CallExpr>(e);
  const auto* md = c ? dyn_cast_or_null<CXXMethodDecl>(c->getDirectCallee()) : nullptr;
  if (md == nullptr || !objectMember(md)) return fail("local reference to this expression is not supported");
  const Expr* object = nullptr;
  unsigned first = 0;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) {
    object = mc->getImplicitObjectArgument();
  } else {
    object = c->getArg(0);
    first = 1;
  }
  if (!isPath(object)) return fail("local reference into a temporary");
  TRY(o, expr(object));
  std::string member = memberName(*md);
  unsigned nargs = c->getNumArgs() - first;
  if (optionalSpec(md->getParent()) && (member == "operator*" || member == "value") && nargs == 0)
    return std::pair{optionalCheck(o + ".has", member) + "; ", "&" + o + ".v"};
  // SLV-113: a reference to the value or the error of a std::expected.
  if (const auto* xs = expectedSpec(ctx_.getCanonicalTagType(md->getParent())); xs != nullptr && nargs == 0) {
    bool hasValue = !expectedValue(*xs)->isVoidType();
    if (hasValue && member == "operator*")
      return std::pair{check(o + ".has", "precondition of 'std::expected::operator*': has_value()") + "; ",
                       "&" + o + ".v"};
    if (hasValue && member == "value")
      return std::pair{check(o + ".has", "std::expected::value throws std::bad_expected_access: !has_value()",
                             "std::bad_expected_access") +
                           "; ",
                       "&" + o + ".v"};
    if (member == "error")
      return std::pair{check("!" + o + ".has", "precondition of 'std::expected::error': !has_value()") + "; ",
                       "&" + o + ".e"};
  }
  if (stdArraySpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr &&
      (member == "operator[]" || member == "at" || member == "front" || member == "back")) {
    TRY(x, arrayCall(*c, *md, object, first));
    return std::pair{std::string(), "&" + x};
  }
  // SLV-58: m[k], m.at(k): platsen flyttas aldrig, så adressen är stabil.
  if (const auto* as = assocOfMember(*md, object);
      as != nullptr && (member == "operator[]" || member == "at") && nargs == 1) {
    TRY(x, assocCall(*c, *md, flatObject(*md, object), first, *as));
    return std::pair{std::string(), "&" + x};
  }
  if (const auto* seqSpec = sequenceSpec(md->getParent())) {
    const std::string seq = sequenceName(*seqSpec);
    if (member == "emplace_back" && (seq == "std::deque" || seq == "std::list")) {
      TRY(x, expr(c));
      return std::pair{std::string(), "&" + x};
    }
    if ((member == "front" || member == "back") && nargs == 0)
      return std::pair{"__CPROVER_assert(" + o + ".size > 0, " + quoted(vectorMessage(seq, member)) + "); ",
                       "&" + o + ".data[" + (member == "front" ? "0" : o + ".size - 1") + "]"};
    if ((member == "operator[]" || member == "at") && nargs == 1) {
      TRY(i, expr(c->getArg(first)));
      return std::pair{check("(" + i + ") < " + o + ".size", vectorMessage(seq, member),
                             member == "at" ? "std::out_of_range" : "") + "; ",
                       "&" + o + ".data[" + i + "]"};
    }
  }
  if (returnsPath(*md)) {  // SLV-163: the place the method returns
    TRY(x, expr(c));
    return std::pair{std::string(), "&" + x};
  }
  // [optional.assign], [variant.mod], [expected.object.emplace]: the
  // reference emplace returns is the new value in the object, the lvalue
  // its translation gives.
  if (member == "emplace" && (optionalSpec(md->getParent()) != nullptr || variantSpec(md->getParent()) != nullptr ||
                              expectedSpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr)) {
    TRY(x, expr(c));
    return std::pair{std::string(), "&" + x};
  }
  return fail("local reference to " + displayName(*md) + " is not supported");
}

// SLV-42: kan det `ref` (bunden till `call`) refererar ändras mellan
// bindningen och en senare användning av `ref`? Konservativt, i källordning:
// en skrivning (tilldelning, ++/--, icke-const metod, icke-const
// referens- eller pekarargument, lambda som fångar med referens) av en rot
// i anropets objekt eller referensargument; ett anrop av en lambda; och,
// när en rot ligger utanför funktionen (parameter, *this, referens), varje
// anrop av användarkod (en port eller kontextreferens kan nå den). En
// skrivning i en loop som inte innehåller bindningen räknas om ref används
// någonstans i loopen. Svar: orsaken, eller inget om kopian är samma sak.
// `const Base& b = d;` som en kopia av basdelen: samma fråga, med d
// som enda rot.
std::optional<std::string> Translator::copyChangesMeaning(const VarDecl& ref, const Expr& object) {
  return copyChangesMeaning(ref, nullptr, &object);
}

std::optional<std::string> Translator::copyChangesMeaning(const VarDecl& ref, const CallExpr& call) {
  return copyChangesMeaning(ref, &call, nullptr);
}

std::optional<std::string> Translator::copyChangesMeaning(const VarDecl& ref, const CallExpr* callp, const Expr* object) {
  struct Root {
    const Decl* decl;  // nullptr: *this
    bool outside;
  };
  auto rootOf = [](const Expr* e) -> std::optional<Root> {
    for (;;) {
      e = e->IgnoreParenImpCasts();
      // A << or >> of the standard library on a stream gives back that
      // stream: `(std::cout << a) << b`. Not a project operator, even a
      // trusted one.
      if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
          oc != nullptr && oc->getNumArgs() > 0 &&
          (oc->getOperator() == OO_LessLess || oc->getOperator() == OO_GreaterGreater) &&
          oc->getDirectCallee() != nullptr &&
          oc->getDirectCallee()->getQualifiedNameAsString().starts_with("std::") &&
          oc->getArg(0)->getType()->getAsCXXRecordDecl() != nullptr &&
          oc->getArg(0)->getType()->getAsCXXRecordDecl()->getQualifiedNameAsString().starts_with("std::")) {
        e = oc->getArg(0);
        continue;
      }
      if (const auto* m = dyn_cast<MemberExpr>(e)) {
        e = m->getBase();
        continue;
      }
      if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e); oc != nullptr && oc->getNumArgs() > 0 &&
                                                              (oc->getOperator() == OO_Subscript || oc->getOperator() == OO_Star ||
                                                               oc->getOperator() == OO_Arrow)) {
        e = oc->getArg(0);
        continue;
      }
      if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_Deref) {
        e = u->getSubExpr();
        continue;
      }
      if (isa<CXXThisExpr>(e)) return Root{nullptr, true};
      if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
        if (const auto* v = dyn_cast<VarDecl>(dr->getDecl()); v != nullptr && v->hasLocalStorage())
          return Root{v, v->getType()->isReferenceType() || v->getType()->isPointerType()};
        // A standard stream object is its own root: it refers to no
        // variable of the program ([iostream.objects]).
        static const std::set<std::string> streams{"std::cout", "std::cerr",  "std::clog",  "std::cin",
                                                    "std::wcout", "std::wcerr", "std::wclog", "std::wcin"};
        if (const auto* v = dyn_cast<VarDecl>(dr->getDecl());
            v != nullptr && !v->hasLocalStorage() && streams.contains(v->getQualifiedNameAsString()))
          return Root{v, false};
      }
      return std::nullopt;
    }
  };
  std::vector<Root> roots;
  auto addRoot = [&](const Expr* e) -> bool {
    auto r = rootOf(e);
    if (!r) return false;
    roots.push_back(*r);
    return true;
  };
  if (object != nullptr && !addRoot(object)) return "and it is not a variable or *this";
  const FunctionDecl* callee = callp != nullptr ? callp->getDirectCallee() : nullptr;
  if (const auto* mc = dyn_cast_or_null<CXXMemberCallExpr>(callp)) {
    if (!addRoot(mc->getImplicitObjectArgument())) return "and its object is not a variable or *this";
  }
  for (unsigned i = 0; callp != nullptr && i < callp->getNumArgs() && callee != nullptr; ++i) {
    const CallExpr& call = *callp;
    unsigned pi = objectBeforeParameters(call, callee) ? i - 1 : i;
    if (objectBeforeParameters(call, callee) && i == 0) {
      if (!addRoot(call.getArg(0))) return "and its object is not a variable or *this";
      continue;
    }
    if (pi < callee->getNumParams() && callee->getParamDecl(pi)->getType()->isReferenceType() &&
        !isa<MaterializeTemporaryExpr>(call.getArg(i)->IgnoreParenImpCasts()) && !addRoot(call.getArg(i)))
      return "and an argument is not a variable";
  }
  bool anyOutside = std::ranges::any_of(roots, [](const Root& r) { return r.outside; });
  auto hits = [&](const Expr* e) {
    auto r = rootOf(e);
    if (!r) return true;  // okänt mål: försiktigt
    return std::ranges::any_of(roots, [&](const Root& x) { return x.decl == r->decl || (x.outside && r->outside); });
  };
  struct Event {
    const Stmt* at;
    std::vector<const Stmt*> loops;
    std::string what;
  };
  std::vector<Event> writes;
  std::vector<std::pair<const Stmt*, std::vector<const Stmt*>>> uses;
  std::vector<const Stmt*> loops;
  std::vector<const Stmt*> declLoops;
  bool afterDecl = false;
  auto userCode = [&](const FunctionDecl* f) { return f == nullptr || !isTrustedCallee(*f); };
  std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
    if (st == nullptr) return;
    if (const auto* ds = dyn_cast<DeclStmt>(st))
      for (const Decl* d : ds->decls())
        if (d == &ref) {
          afterDecl = true;
          declLoops = loops;
        }
    bool loop = isa<ForStmt, WhileStmt, DoStmt, CXXForRangeStmt>(st);
    if (loop) loops.push_back(st);
    for (const Stmt* c : st->children()) walk(c);
    if (loop) loops.pop_back();
    auto write = [&](std::string what) { writes.push_back({st, loops, std::move(what)}); };
    if (const auto* dr = dyn_cast<DeclRefExpr>(st); dr != nullptr && dr->getDecl() == &ref) uses.push_back({st, loops});
    if (const auto* b = dyn_cast<BinaryOperator>(st); b != nullptr && b->isAssignmentOp() && hits(b->getLHS()))
      write("and an assignment may change what it refers to");
    if (const auto* u = dyn_cast<UnaryOperator>(st); u != nullptr && u->isIncrementDecrementOp() && hits(u->getSubExpr()))
      write("and an increment may change what it refers to");
    if (const auto* le = dyn_cast<LambdaExpr>(st))
      for (const LambdaCapture& c : le->captures())
        if (c.capturesThis() || (c.capturesVariable() && c.getCaptureKind() == LCK_ByRef))
          write("and a lambda captures what it refers to");
    const FunctionDecl* f = nullptr;
    if (const auto* c = dyn_cast<CallExpr>(st)) {
      f = c->getDirectCallee();
      if (const auto* md = dyn_cast_or_null<CXXMethodDecl>(f); md != nullptr && md->getParent()->isLambda())
        write("and a lambda call may change what it refers to");
      if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c))
        if (const auto* md = mc->getMethodDecl(); md != nullptr && !md->isConst() && hits(mc->getImplicitObjectArgument()))
          write("and '" + md->getNameAsString() + "' may change what it refers to");
      if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c))
        if (const auto* md = dyn_cast_or_null<CXXMethodDecl>(f);
            md != nullptr && objectMember(md) && !md->isConst() && oc->getNumArgs() > 0 && hits(oc->getArg(0)))
          write("and '" + md->getNameAsString() + "' may change what it refers to");
      for (unsigned i = 0; i < c->getNumArgs() && f != nullptr; ++i) {
        unsigned pi = objectBeforeParameters(c, f) ? i - 1 : i;
        if (objectBeforeParameters(c, f) && i == 0) continue;
        if (pi >= f->getNumParams()) continue;
        QualType pt = f->getParamDecl(pi)->getType();
        bool mut = (pt->isReferenceType() || pt->isPointerType()) && !pt->getPointeeType().isConstant(ctx_);
        if (mut && hits(c->getArg(i))) write("and a call may change what it refers to");
      }
      if (anyOutside && userCode(f) && c != callp) write("and a call to user code may change what it refers to");
    }
    if (const auto* ce = dyn_cast<CXXConstructExpr>(st); ce != nullptr && anyOutside && userCode(ce->getConstructor()))
      write("and a constructor may change what it refers to");
  };
  walk(fd_.getBody());
  SourceLocation declAt = ref.getBeginLoc();
  auto before = [&](const Stmt* a, const Stmt* b) {
    return sm_.isBeforeInTranslationUnit(a->getBeginLoc(), b->getBeginLoc());
  };
  auto atOrAfterDecl = [&](const Stmt* a) { return !sm_.isBeforeInTranslationUnit(a->getBeginLoc(), declAt); };
  auto line = [&](const Stmt* a) { return std::to_string(sm_.getPresumedLineNumber(sm_.getExpansionLoc(a->getBeginLoc()))); };
  // The lines of the change and of the use, as in the loan reasons.
  auto lines = [&](const Stmt* w, const Stmt* u, const char* tail) {
    return " (changed at line " + line(w) + ", used at line " + line(u) + tail + ")";
  };
  for (const Event& w : writes) {
    bool afterBinding = atOrAfterDecl(w.at);
    for (const auto& [u, uloops] : uses) {
      if (afterBinding && before(w.at, u)) return w.what + " while it is used later" + lines(w.at, u, "");
      // En loop som innehåller skrivningen och en användning men inte
      // bindningen: nästa varv använder referensen efter skrivningen.
      for (const Stmt* l : w.loops)
        if (std::ranges::find(declLoops, l) == declLoops.end() && std::ranges::find(uloops, l) != uloops.end())
          return w.what + " in a loop that uses it" + lines(w.at, u, " in the next iteration");
    }
  }
  return std::nullopt;
}

Text Translator::local(const VarDecl& vd) {
  std::string name = varName(vd);
  const Expr* init = vd.getInit();
  // SLV-152: a device holds no program data. No user expression
  // may disappear with its construction, even in a token argument.
  if (localcheck::randomDevice(vd.getType())) {
    const auto* ctor = init ? dyn_cast<CXXConstructExpr>(init->IgnoreImplicit()) : nullptr;
    if (ctor && library::systemDeclaration(*ctor->getConstructor())) {
      if (ctor->getNumArgs() == 0 && ctor->getConstructor()->isDefaultConstructor()) return ";\n";
      if (ctor->getNumArgs() == 1) {
        const auto* token = dyn_cast<CXXConstructExpr>(ctor->getArg(0)->IgnoreImplicit());
        if (token && library::systemDeclaration(*token->getConstructor()) && token->getNumArgs() == 2 &&
            isa<CXXDefaultArgExpr>(token->getArg(1)) &&
            stringLiteralArg(token->getArg(0), token->getConstructor()->getParamDecl(0)->getType()))
          return ";\n";
      }
    }
    return fail("unsupported std::random_device construction (SLV-152)");
  }
  // SLV-190: an owner whose object is known to be a D keeps the D in a
  // variable of its own, for the calls through it (knownDynamicCall).
  if (const CallExpr* make = knownDynamicMake(vd)) {
    const auto* callee = make->getDirectCallee();
    std::string object = name + "__dyn";
    TRY(built, polymorphicObject(*make, *callee, object));
    TRY(ct, uniqueStruct(*uniqueSpec(vd.getType())));
    const CXXRecordDecl* d = uniqueSpec(make->getType())->getTemplateArgs()[0].getAsType()->getAsCXXRecordDecl();
    knownDynamic_[&vd] = {d->getDefinition(), object};
    return built + "\n" + ct + " " + name + " = (" + ct + "){1};\n";
  }
  // An STN-106 replacement first owns a fresh allocation locally.
  // Evaluate the allocation here, before any deletion or length write.
  if (const auto* n = init ? dyn_cast<CXXNewExpr>(init->IgnoreParenImpCasts()) : nullptr;
      n && owning_.sanctioned(n)) {
    const auto* method = dyn_cast<CXXMethodDecl>(&fd_);
    if (method) {
      for (const auto* f : method->getParent()->fields()) {
        if (!ctx_.hasSameType(vd.getType(), f->getType()) || !owning_.owning(f) ||
            n->isArray() != (arrayLength(*f) != nullptr)) continue;
        TRY(type, ownedStruct(*f));
        TRY(value, ownedValue(*f, n));
        return type + " " + name + " = " + value + ";\n";
      }
    }
  }
  // STN-106: `T* t = std::exchange(o.f, nullptr);` takes over what o.f
  // owns; the field proof checked that t is consumed.
  if (const auto* method = dyn_cast<CXXMethodDecl>(&fd_); method && init)
    if (const auto* call = dyn_cast<CallExpr>(init->IgnoreParenImpCasts());
        call && call->getNumArgs() == 2 && owning_detail::literalExchange(call) &&
        owning_.sanctioned(call->getArg(0)->IgnoreParenImpCasts()))
      if (const FieldDecl* f = owningField(call->getArg(0));
          f && !arrayLength(*f) && ctx_.hasSameType(vd.getType(), f->getType())) {
        TRY(type, ownedStruct(*f));
        TRY(value, ownedValue(*f, call));
        return type + " " + name + " = " + value + ";\n";
      }
  if (auto it = tasks_.find(&vd); it != tasks_.end()) return taskLocal(vd, it->second);  // SLV-159
  // En statisk lokal konstant (STN-75) läses genom sitt värde (constantVar).
  if (localcheck::staticExtrema(vd)) return std::string();
  const auto* staticList = staticListArray(vd);
  if (vd.isStaticLocal() && !staticList) {
    if (vd.getType().isConstant(ctx_) && vd.evaluateValue() != nullptr) return std::string();
    return fail("static local '" + name + "'");
  }
  // SLV-155: a local std::ofstream or std::ostringstream is a variable of
  // the output stream struct, a std::ifstream or std::istringstream one of
  // the input stream struct. The constructor's path or text is evaluated
  // (and proved); a literal and an open mode (a constant) give nothing.
  if (knownStream(vd)) return knownStreamLocal(vd);  // SLV-176
  // SLV-187, [dcl.init.list]/5-6: the backing array of a local
  // std::initializer_list lives as long as the list; a C array of exactly
  // its elements, so a read past them is out of bounds.
  if (const auto* spec = initListSpec(vd.getType())) {
    const auto* sl = init != nullptr ? dyn_cast<CXXStdInitializerListExpr>(init->IgnoreImplicit()) : nullptr;
    const auto* il = sl != nullptr ? dyn_cast<InitListExpr>(sl->getSubExpr()->IgnoreImplicit()) : nullptr;
    if (il == nullptr) return fail("std::initializer_list '" + name + "' not made from a list (not translated yet)");
    TRY(ct, cType(vd.getType().getUnqualifiedType()));
    TRY(et, cType(spec->getTemplateArgs()[0].getAsType()));
    const unsigned n = il->getNumInits();
    std::string arr = name + "__il", elems;
    // STN-71 allows no observation of a static list's addresses. Use
    // the constant values, never runtime calls to rebuild the elements.
    auto element = [&](const Expr* init) -> Text {
      if (!staticList) return expr(init);
      Expr::EvalResult value;
      if (!init->EvaluateAsRValue(value, ctx_, /*InConstantContext=*/true) || value.HasSideEffects)
        return fail("nonconstant element of a static initializer_list");
      return constant(value.Val, init->getType());
    };
    for (unsigned k = 0; k < n; ++k) {
      TRY(e, element(il->getInit(k)));
      elems += (k == 0 ? "" : ", ") + e;
    }
    if (n == 0) return std::string(vd.getType().isConstQualified() ? "const " : "") + ct + " " + name + " = {0ul, 0};\n";
    return "const " + et + " " + arr + "[" + std::to_string(n) + "] = {" + elems + "};\n" +
           std::string(vd.getType().isConstQualified() ? "const " : "") + ct + " " + name + " = {" + std::to_string(n) +
           "ul, " + arr + "};\n";
  }
  // SLV-179: a local vector whose capacity is followed has a second
  // variable, its capacity: any value at least its size to begin with.
  if (!capacityFloorDecl_.contains(&vd) && capacityFloor(vd)) {
    capacityFloorDecl_.insert(&vd);
    Text d = local(vd);
    capacityFloorDecl_.erase(&vd);
    if (!d) return d;
    std::string cap = name + "__cap";
    return *d + "unsigned long " + cap + " = " + nondet("unsigned long") + ";\n__CPROVER_assume(" + cap + " >= " +
           name + ".size);\n";
  }
  // SLV-182: a local unordered container whose bucket count is followed
  // has a second variable, that count.
  if (!bucketStateDecl_.contains(&vd) && bucketState(vd)) {
    bucketStateDecl_.insert(&vd);
    Text d = local(vd);
    bucketStateDecl_.erase(&vd);
    if (!d) return d;
    std::string b = name + "__bc";
    return *d + "unsigned long " + b + " = " + nondet("unsigned long") + ";\n__CPROVER_assume(" + b + " >= " +
           bucketLeast(name) + ");\n";
  }
  if (std::string k = localStreamType(vd.getType()); !k.empty()) {
    bool output = k == "std::ofstream" || k == "std::ostringstream";
    if (!output && k != "std::ifstream" && k != "std::istringstream")
      return fail("a local " + k + " is not translated yet (SLV-155)");
    const auto* ce = init != nullptr ? dyn_cast<CXXConstructExpr>(init->IgnoreImplicit()) : nullptr;
    if (ce == nullptr) return fail("local " + k + " '" + name + "' that std does not construct (not translated yet)");
    std::string out;
    for (const Expr* a : ce->arguments()) {
      if (isa<CXXDefaultArgExpr>(a) || isa<StringLiteral>(a->IgnoreParenImpCasts()) || a->isCXX11ConstantExpr(ctx_))
        continue;
      TRY(x, expr(a));
      out += discarded(a, x) + ";\n";
    }
    TRY(st, output ? streamStruct() : inputStreamStruct());
    return out + st + " " + name + " = {0};\n";
  }
  if (stdFunctionClass(vd.getType()->getAsCXXRecordDecl()) != nullptr && !vd.getType()->isReferenceType())
    return stdFunctionLocal(vd);  // SLV-174
  if (vd.getType()->isFunctionPointerType()) return functionPointerLocal(vd);  // SLV-160
  if (init == nullptr) {
    // Skalär utan initierare: Stone har visat att den tilldelas före varje
    // läsning (clangs analys), så värdet i C (godtyckligt för cbmc) läses aldrig.
    QualType t = vd.getType();
    // SLV-97: en array av skalärer som Stone har visat skrivs helt
    // före varje läsning (en loop som fyller den, en utparameter) börjar med
    // ett godtyckligt värde, aldrig ett oinitierat C-objekt.
    if (const auto* at = ctx_.getAsConstantArrayType(t);
        at != nullptr && (at->getElementType()->isIntegralOrEnumerationType() || at->getElementType()->isRealFloatingType())) {
      TRY(ct, cType(t));
      return ct + " " + name + " = " + nondet(ct) + ";\n";
    }
    // SLV-200: a struct of C whose fields Stone has shown are written
    // before they are read (STN-260): an arbitrary value, as the array.
    if (const RecordDecl* rd = t.getCanonicalType()->getAsRecordDecl();
        rd != nullptr && !isa<CXXRecordDecl>(rd) && !rd->isUnion()) {
      TRY(ct, cType(t));
      return ct + " " + name + " = " + nondet(ct) + ";\n";
    }
    // SLV-50: a plain local pointer that Stone has shown is assigned before
    // every read (STN-17) starts as a null pointer: no read sees it, and a
    // read that did would fail the proof rather than see a target.
    if (t->isPointerType() && !t->isFunctionPointerType() && !t->getPointeeType()->isPointerType()) {
      TRY(pt, pointerCType(t));
      observing_.insert(&vd);
      return pt + name + " = 0;\n";
    }
    if (t->isReferenceType() || t->isPointerType() || !(t->isIntegralOrEnumerationType() || t->isRealFloatingType()))
      return fail("uninitialized local '" + name + "'");
    TRY(ct, cType(t));
    return ct + " " + name + ";\n";
  }
  if (const CXXRecordDecl* rd = vd.getType()->getAsCXXRecordDecl(); rd != nullptr && rd->isLambda()) {
    const auto* le = dyn_cast<LambdaExpr>(init->IgnoreImplicit());
    if (le == nullptr) return fail("lambda variable '" + name + "'");
    if (capturesStarThis(*le->getLambdaClass())) return fail(starThisReason);
    lambdaVars_[&vd] = le;
    std::string out;  // kopiorna tas nu
    auto captureInit = le->capture_init_begin();
    for (const LambdaCapture& cap : le->captures()) {
      const Expr* copyInit = *captureInit++;
      if (cap.getCaptureKind() == LCK_ByRef) continue;
      const auto* cv = llvm::cast<VarDecl>(cap.getCapturedVar());
      if (!cv->isInitCapture() && userMove(cv->getType()) && copyInit != nullptr) {
        // SLV-40: the copy runs a user-provided copy constructor.
        TRY(ct, cType(cv->getType().getNonReferenceType()));
        TRY(v, expr(copyInit));
        out += ct + " " + name + "__" + varName(*cv) + " = " + v + ";\n";
        continue;
      }
      TRY(ct, cType(cv->getType().getNonReferenceType()));
      std::string n = varName(*cv);
      if (cv->isInitCapture()) {  // STN-219: [x = expr], evaluated now
        if (cv->getInit() == nullptr) return fail("lambda init capture without an initializer");
        TRY(v, expr(cv->getInit()));
        out += ct + " " + name + "__" + n + " = " + v + ";\n";
        continue;
      }
      out += ct + " " + name + "__" + n + " = " + (pointers_.contains(cv) ? "(*" + n + ")" : n) + ";\n";
    }
    return out;
  }
  if (const auto* call = dyn_cast<CXXOperatorCallExpr>(init->IgnoreImplicit());
      call && call->getDirectCallee() && trustName(*call->getDirectCallee()).starts_with("std::ranges::find_last")) {
    auto scanResult = scan(*call);
    if (!scanResult || !*scanResult) return fail(scanResult ? scanResult->error() : "unsupported search");
    const Scan& sc = **scanResult;
    if (!sc.container || !sequenceSpec(sc.container->getType()) || sc.stateful || vd.getType()->isReferenceType())
      return fail("find_last with this subrange or predicate");
    searchRanges_[&vd] = sc.container;
    std::string hit = sc.algo == "find_last_if_not" ? "(!" + sc.match + ")" : sc.match;
    // Search from the end. Include every predicate call permitted after
    // a match: such a call could still violate a precondition.
    std::string body = name + "__end = pork_fe; unsigned long pork_fw = pork_fe; "
                       "while (pork_fs < pork_fe) { --pork_fe; unsigned long pork_fb = pork_fs; pork_fs = pork_fe; "
                       "if (" + hit + " && pork_fw == " + name + "__end) pork_fw = pork_fs; pork_fs = pork_fb; } pork_fw;";
    return "unsigned long " + name + "__end; unsigned long " + name + "__begin = " + scanText(sc, body) + ";\n";
  }
  if (!vd.getType()->isReferenceType())
    if (const auto* call = dyn_cast<CallExpr>(init->IgnoreImplicit()))
      if (auto result = extremaCall(*call, &vd)) return *result;
  if (auto t = arrayIterLocal(vd)) return *t;  // SLV-134
  if (vd.getType()->isPointerType()) return getIf(vd);
  if (!vd.getType()->isReferenceType())
    if (const auto* call = dyn_cast<CXXOperatorCallExpr>(init->IgnoreImplicit()))
      if (auto result = foldCall(*call, &vd)) return *result;
  // SLV-58: retain both parts of a unique-key insertion result.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(init->IgnoreImplicit());
      mc && mc->getMethodDecl() && !vd.getType()->isReferenceType() && tupleSpec(vd.getType())) {
    const auto* md = mc->getMethodDecl();
    const auto* spec = assocSpec(ctx_.getCanonicalTagType(md->getParent()));
    std::string op = memberName(*md);
    if (spec && !assocMulti(*spec) && (op == "insert" || op == "emplace" || op == "try_emplace" ||
                                      op == "insert_or_assign")) {
      auto parts = tupleElements(*tupleSpec(vd.getType()));
      const Expr* object = mc->getImplicitObjectArgument();
      if (parts.size() != 2 || !assocIterType(parts[0]) || !parts[1]->isBooleanType() || !stablePath(object))
        return fail("unsupported associative insertion result");
      TRY(added, assocCall(*mc, *md, object, 0, *spec, name + "__first"));
      rangePairs_[&vd] = object;
      return "unsigned long " + name + "__first; _Bool " + name + "__second = " + added + ";\n";
    }
  }
  // SLV-180: `auto r = m.equal_range(k)` on an ordered container: the two
  // bounds as indices, k evaluated once.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(init->IgnoreImplicit());
      mc != nullptr && mc->getMethodDecl() != nullptr && memberName(*mc->getMethodDecl()) == "equal_range" &&
      mc->getNumArgs() == 1 && !vd.getType()->isReferenceType())
    if (const auto* spec = assocSpec(ctx_.getCanonicalTagType(mc->getMethodDecl()->getParent()))) {
      std::string n = assocName(*spec);
      if (!assocOrdered(*spec)) return fail(n + "::equal_range (not translated yet)");
      const Expr* object = mc->getImplicitObjectArgument();
      if (!stablePath(object)) return fail("iterator into a container that is not a variable or field (not translated yet)");
      TRY(cn, cType(ctx_.getCanonicalTagType(spec)));
      TRY(kt, cType(assocKey(*spec)));
      TRY(o, expr(object));
      TRY(x, assocArg(mc->getArg(0), assocKey(*spec)));
      rangePairs_[&vd] = object;
      std::string h = optionalHelper(cn);
      return kt + " " + name + "__key = " + x + ";\nunsigned long " + name + "__first = " + h + "__bound(" + o + ", " +
             name + "__key, 0);\nunsigned long " + name + "__second = " + h + "__bound(" + o + ", " + name +
             "__key, 1);\n";
    }
  if (reverseIterType(vd.getType()) && !vd.getType()->isReferenceType()) {  // SLV-181: the base's index
    auto it = revIterOf(init);
    if (!it || !*it) return std::unexpected(it ? it->error() : std::string("reverse iterator (not translated yet)"));
    revIters_[&vd] = (*it)->container;
    return "unsigned long " + name + " = " + (*it)->index + ";\n";
  }
  if (iterSpec(vd.getType()) != nullptr) {  // SLV-48: ett index
    auto it = iterOf(init);
    if (!it) return std::unexpected(it.error());
    iters_[&vd] = it->container;
    return "unsigned long " + name + " = " + it->index + ";\n";
  }
  if (const auto* ref = vd.getType()->getAs<ReferenceType>()) {
    QualType t = ref->getPointeeType();
    TRY(ct, cType(t));
    const Expr* target = strip(init);
    if (isa<MaterializeTemporaryExpr>(target)) {  // livslängden förlängs: ett värde
      TRY(x, expr(target));
      return ct + " " + name + " = " + x + ";\n";
    }
    std::string decl = std::string(t.isConstant(ctx_) ? "const " : "") + ct + " *" + name + " = ";
    // Egen funktion som returnerar const T&: C-funktionen ger värdet, så
    // referensen blir en kopia. Det är samma program bara om det den
    // refererar inte kan ändras mellan bindningen och en senare användning
    // (SLV-42; Stone kräver det inte, lånemodellen ser bara döda lån).
    if (const auto* call = dyn_cast<CallExpr>(target)) {
      const FunctionDecl* callee = call->getDirectCallee();
      if (callee != nullptr && t.isConstant(ctx_) && callee->getReturnType()->isLValueReferenceType() &&
          !isTrustedCallee(*callee)) {
        if (auto why = copyChangesMeaning(vd, *call))
          return fail("const reference '" + vd.getNameAsString() + "' to the result of '" +
                      callee->getNameAsString() + "' when it requires a copy, " + *why);
        TRY(x, expr(target));
        return "const " + ct + " " + name + " = " + x + ";\n";
      }
    }
    // `const Base& b = d;` med d av en härledd klass: en kopia av
    // basdelen (SLV-46, som ett const Base&-argument). Det är samma program
    // bara om inget kan ändra d medan b används; lånemodellen kräver det
    // inte (`d.n = 3; return b.n;` är Stone), så som för SLV-42.
    if (const auto* bc = dyn_cast<ImplicitCastExpr>(target);
        bc != nullptr && t.isConstant(ctx_) &&
        (bc->getCastKind() == CK_UncheckedDerivedToBase || bc->getCastKind() == CK_DerivedToBase)) {
      if (auto why = copyChangesMeaning(vd, *bc->getSubExpr()))
        return fail("const reference '" + vd.getNameAsString() + "' to a base when it requires a copy, " + *why);
      TRY(x, baseCopy(*bc, *bc->getSubExpr(), true));
      return "const " + ct + " " + name + " = " + x + ";\n";
    }
    if (!isa<DeclRefExpr, MemberExpr, UnaryOperator>(target)) {
      auto e = elementAddress(target);
      if (!e) return std::unexpected(e.error());
      pointers_.insert(&vd);
      return e->first + decl + e->second + ";\n";
    }
    TRY(a, address(target));
    pointers_.insert(&vd);
    return decl + a + ";\n";
  }
  TRY(ct, cType(vd.getType()));
  TRY(x, expr(init));
  return ct + " " + name + " = " + x + ";\n";
}

// T* x = std::get_if<A>(&v) -> T *x = v.index == k ? &v.u.ak : 0;
// Returtypen i C: `const T&` som värde, `const T*` som nullableStruct.
// Nya godtyckliga (giltiga) värden för det ett anrop kan ändra i `target`
// (ett C-lvalue av typen t). `writable`: värdena själva; kontextreferensernas
// mål alltid (utom const T&), pekarna i structen aldrig.
// Ett godtyckligt värde av C-typen ct: ett anrop av en funktion utan kropp
// med prefixet __VERIFIER_nondet_. cbmc och ESBMC ger ett eget godtyckligt
// värde per anrop, fast mellan läsningar av variabeln, utan varningen
// "no body". Indata är aldrig oinitierade variabler: att läsa en sådan är
// odefinierat beteende i C.
std::string Translator::nondet(const std::string& ct) {
  std::string type = ct;
  for (std::string::size_type at; (at = type.find("const ")) != std::string::npos;) type.erase(at, 6);
  std::string fn = "__VERIFIER_nondet_pork_" + mangled(type);
  out_.decls.emplace_back(fn, type + " " + fn + "(void);\n");
  return fn + "()";
}

// A free choice of a model that the standard leaves to the implementation
// (the order of equivalent elements after an unstable sort): arbitrary in
// a proof. The flow oracle (PORK_FLOW_ORACLE) runs the function twice with
// the same inputs and takes any difference in the outputs for a
// dependence, so there the choice is fixed: one implementation (the
// stable insertion sort, a valid std::sort), deterministic as a real one.
std::string Translator::freeOrder(const std::string& type) {
  out_.decls.emplace_back("macro:pork_free_order",
                          "#ifdef PORK_FLOW_ORACLE\n#define pork_free_order(x) 0\n#else\n#define pork_free_order(x) (x)\n"
                          "#endif\n");
  return "pork_free_order(" + nondet(type) + ")";
}

// An input of the harness: a variable of C type ct with an arbitrary value.
// SLV-59: an object of at least kLargeObjectBytes is a static, assigned
// its value: a local initialized from the call made cbmc keep the call's
// result and the local as two objects of the size, and a 1 MiB array
// needed 7.5 GB; as a static it needs 1.5 GB. The harness runs once per
// program, so the static holds one input as the local did.
std::string Translator::input(QualType t, const std::string& ct, const std::string& name) {
  if (!largeObject(t)) return "  " + ct + " " + name + " = " + nondet(ct) + ";\n";
  std::string type = ct;
  for (std::string::size_type at; (at = type.find("const ")) != std::string::npos;) type.erase(at, 6);
  // SLV-59: the marker tells the prover (cbmc: arrays as uninterpreted
  // functions, its built-in solver).
  t = t.getCanonicalType().getNonReferenceType();
  std::string mark = ctx_.getTypeSizeInChars(t).getQuantity() >= kHugeInputBytes ? "  /* PORK_LARGE_INPUT */\n" : "";
  return mark + "  static " + type + " " + name + ";\n  " + name + " = " + nondet(type) + ";\n";
}

std::string Translator::mangled(const std::string& ct) {
  std::string out;
  for (char c : ct) out += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
  return out;
}

// Har en egen klass ett referensfält, direkt eller i ett fält som är en egen
// klass? En referens byter aldrig mål: ett nytt värde för hela objektet
// (och assumeValid, som pekar referensen på ett eget objekt i blocket)
// vore fel och dinglar efter blocket.
bool Translator::hasRefFields(const CXXRecordDecl* rd, int depth) {
  if (rd == nullptr || !rd->hasDefinition() || depth > 16 || sequenceSpec(rd) || optionalSpec(rd) || variantSpec(rd))
    return false;
  // Ett fält av std-typ: dess C-struct är porks modell, inte fälten i libstdc++.
  if (depth > 0 && pork::library::systemDeclaration(*rd->getDefinition())) return false;
  for (const FieldDecl* f : allFields(*rd->getDefinition()))
    if (f->getType()->isReferenceType() ||
        hasRefFields(f->getType().getCanonicalType()->getAsCXXRecordDecl(), depth + 1))
      return true;
  return false;
}

// new values for the elements of a std::span<T> (at most the model's
// capacity of them: a span has at most that many, SLV-67).
Text Translator::havocSpan(const ClassTemplateSpecializationDecl& spec, const std::string& target) {
  QualType et = spanElement(spec);
  TRY(ect, cType(et));
  std::string k = "pork_hk" + std::to_string(++loops_), h = "pork_h" + std::to_string(loops_);
  std::string check;
  // SLV-68: a span of integers larger than the capacity (from a large
  // owned array, largeSpanArgument, or from a std::vector in model B, where
  // PORK_LIM has no limit) gets new bytes at once from a local array of any
  // contents; every bit pattern is a value there.
  if (!spanExtent(spec) && everyBitPatternIsAValue(et)) {
    byteDecls();
    std::string b = "pork_hb" + std::to_string(loops_);
    // ESBMC expands libc memcpy into a loop over an unbounded byte count.
    // Use whole-object havoc for complete storage and typed writes for slices.
    check = "if (" + target + ".size > PORK_CAP) {\n"
            "#ifdef PORK_ESBMC_HAVOC_SPAN\n"
            "  PORK_ESBMC_HAVOC_SPAN(" + target + ".data, " + target + ".size, " + nondet(ect) + ");\n"
            "#else\n"
            "  unsigned char " + b + "[" + target + ".size * sizeof(" + ect + ")];\n"
            "  memcpy(" + target + ".data, " + b + ", " + target + ".size * sizeof(" + ect + "));\n"
            "#endif\n"
            "} else\n";
  } else if (!spanExtent(spec)) {
    check = "PORK_LIMIT(" + target + ".size <= " + bound() + ", " +
            quoted("a std::span<T> whose elements get new values has at most --vector-bound + --vector-growth elements") +
            ");\n";
  }
  return check + "for (unsigned long " + k + " = 0; " + k + " < " + target + ".size && " + k + " < " + bound() + "; ++" + k +
         ") {\n  " + ect + " " + h + " = " + nondet(ect) + ";\n" + assumeValid(et, h) + "  " + target + ".data[" + k +
         "] = " + h + ";\n}\n";
}

Text Translator::havocInto(QualType t, const std::string& target, bool writable, bool assumeInvariants) {
  t = t.getCanonicalType().getUnqualifiedType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  bool hasRefs = hasRefFields(rd);
  // SLV-19: the new value keeps the invariants of the object and of
  // what is inside it, which every function that may write it checks on exit.
  auto kept = [&](const std::string& v) {
    if (!assumeInvariants) return std::string();
    std::string c = invariantCondition(t, v);
    return c.empty() ? std::string() : "  __CPROVER_assume(" + c + ");\n";
  };
  if (!hasRefs) {
    if (!writable) return std::string();
    TRY(ct, cType(t));
    // SLV-59: an object of at least kLargeObjectBytes gets its value in
    // place: a local copy is a second object of the size in the proof.
    if (largeObject(t))
      return "{\n  " + target + " = " + nondet(ct) + ";\n" + assumeValid(t, "(" + target + ")") + kept(target) + "}\n";
    std::string h = "pork_h" + std::to_string(++loops_);
    return "{\n  " + ct + " " + h + " = " + nondet(ct) + ";\n" + assumeValid(t, h) + "  " + target + " = " + h +
           ";\n" + kept(target) + "}\n";
  }
  std::string out;
  for (const FieldDecl* f : allFields(*rd->getDefinition())) {
    std::string field = target + "." + f->getNameAsString();
    if (const auto* ref = f->getType()->getAs<LValueReferenceType>()) {
      QualType pt = ref->getPointeeType();
      const CXXRecordDecl* prd = pt->getAsCXXRecordDecl();
      if (prd != nullptr && prd->hasDefinition() && prd->getDefinition()->isPolymorphic()) continue;  // port
      TRY(h, havocInto(pt, "(*" + field + ")", !pt.isConstant(ctx_), assumeInvariants));
      out += h;
    } else if (writable) {
      TRY(h, havocInto(f->getType(), field, true, assumeInvariants));
      out += h;
    }
  }
  // the object's own invariant, after its fields and what they reach
  if (writable) out += kept(target);
  return out;
}

// Ett dispatchande anrop (SLV-34): gränssnittskontraktets kontraktsversion
// (förvillkoret kontrolleras, eftervillkoret antas, T&-argument får nya
// värden), sedan nya värden för allt utanför funktionen som implementationen
// kan nå (STN-54): *this, kontexten och referensparametrarna. Saknas
// kontraktet: "no contract for 'I::f (interface contract)'".
Text Translator::dispatchCall(const CallExpr& c, const CXXMethodDecl& md, unsigned first) {
  std::string name = interfaceContractName(md);
  out_.contracts.emplace(name, displayName(md) + " (interface contract)");
  out_.externals.emplace(name, std::string());
  TRY(it, cType(ctx_.getCanonicalTagType(md.getParent())));
  std::string ret = "void";
  if (!md.getReturnType()->isVoidType()) {
    if (md.getReturnType()->isPointerType()) return fail("dispatching call returning a pointer");
    TRY(r, cType(md.getReturnType().getNonReferenceType()));
    ret = r;
  }
  std::string plist = md.isConst() ? it : it + "*";
  for (const ParmVarDecl* p : md.parameters()) {
    QualType t = p->getType();
    // the implementation may write through a std::span<T>; the havoc
    // below covers references only.
    if (const auto* ss = silverSpanSpec(t.getNonReferenceType()); ss != nullptr && writableSpan(*ss))
      return fail("dispatching call with a std::span<T> parameter (not translated yet)");
    bool pointer = viaPointer(t, &md);
    if (const auto* ref = t->getAs<LValueReferenceType>()) t = ref->getPointeeType();
    TRY(ct, cType(t));
    plist += ", " + ct + (pointer ? "*" : "");
  }
  out_.decls.emplace_back("proto:" + name, ret + " " + name + "(" + plist + ");\n");

  std::string k = std::to_string(++loops_);
  std::string selfArg = md.isConst() ? "((" + it + "){0})" : "&pork_if" + k;
  std::string args = selfArg;
  for (unsigned i = first; i < c.getNumArgs(); ++i) {
    unsigned pi = i - first;
    if (pi >= md.getNumParams()) return fail("variadic call");
    QualType pt = md.getParamDecl(pi)->getType();
    if (const StringLiteral* lit = stringLiteralArg(c.getArg(i), pt)) {
      args += ", " + cStringLiteral(*lit);
    } else if (viaPointer(pt, &md)) {
      TRY(a, pointerArgument(pt, c.getArg(i)));
      args += ", " + a;
    } else {
      TRY(a, expr(c.getArg(i)));
      args += ", " + a;
    }
  }
  std::string havoc;
  if (self_ == Self::constPointer) {  // som const std::string& nedan (SLV-59)
    QualType st = ctx_.getCanonicalTagType(llvm::cast<CXXMethodDecl>(fd_).getParent());
    TRY(ct, cType(st));
    shadows_.emplace("pork_sh_self", "  " + ct + " pork_sh_self = *self;\n");
    TRY(h, havocInto(st, "pork_sh_self", true, true));
    havoc += h + "  self = &pork_sh_self;\n";
  } else if (self_ != Self::none) {
    TRY(h, havocInto(ctx_.getCanonicalTagType(llvm::cast<CXXMethodDecl>(fd_).getParent()),
                     self_ == Self::pointer ? "(*self)" : "self", true, true));
    havoc += h;
  }
  for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
    const ParmVarDecl* p = fd_.getParamDecl(i);
    if (!p->getType()->isReferenceType()) continue;
    bool pointer = pointers_.contains(p);
    QualType pt = p->getType().getNonReferenceType();
    if (pointer && pt.isConstant(ctx_)) {
      // const std::string& (SLV-59): anroparens objekt ändras inte, som när
      // parametern var en kopia; parametern pekar efteråt på en egen
      // godtycklig kopia. Ingen vy in i den lever över anropet (Stone, STN-54).
      std::string n = varName(*p, i), sh = "pork_sh_" + n;
      TRY(ct, cType(pt.getUnqualifiedType()));
      shadows_.emplace(sh, "  " + ct + " " + sh + " = *" + n + ";\n");
      TRY(h, havocInto(pt, sh, true, true));
      havoc += h + "  " + n + " = &" + sh + ";\n";
      continue;
    }
    TRY(h, havocInto(pt, pointer ? "(*" + varName(*p, i) + ")" : varName(*p, i), true, true));
    havoc += h;
  }
  std::string pre = md.isConst() ? "" : it + " pork_if" + k + " = {0}; ";
  std::string call = name + "(" + args + ")";
  // På en rad, så att resten av uttrycket (`s.scale(x) + 1`) behåller
  // sin #line (havoc har inga #line-rader).
  std::ranges::replace(havoc, '\n', ' ');
  if (ret == "void") return "({ " + pre + call + "; " + havoc + " })";
  return "({ " + pre + ret + " pork_dr" + k + " = " + call + "; " + havoc + " pork_dr" + k + "; })";
}

bool Translator::returnsOwnClass(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr) return false;
  const ASTContext& ctx = md->getASTContext();
  return ctx.hasSameType(md->getReturnType().getNonReferenceType().getUnqualifiedType().getCanonicalType(),
                         ctx.getCanonicalTagType(md->getParent()));
}

// SLV-28: a function whose result is `const char*` and whose every return
// is an ordinary literal, a literal choice (STN-29, STN-170) or a call of
// such a function returns a pointer to static storage. It is translated as
// a C `const char *` to the literal's constant array, never null.
namespace {
bool literalChoiceExpr(const Expr* e) {
  e = e->IgnoreParenImpCasts();
  if (const auto* lit = dyn_cast<StringLiteral>(e)) return lit->isOrdinary();
  if (const auto* c = dyn_cast<ConditionalOperator>(e))
    return literalChoiceExpr(c->getTrueExpr()) && literalChoiceExpr(c->getFalseExpr());
  return false;
}

bool literalFunction(const FunctionDecl& fd, int depth);

// Every return in s (not in a lambda) gives such text; `any` is set by one.
bool literalReturns(const Stmt* s, int depth, bool& any) {
  if (s == nullptr || isa<LambdaExpr>(s)) return true;
  if (const auto* r = dyn_cast<ReturnStmt>(s)) {
    const Expr* v = r->getRetValue();
    if (v == nullptr) return false;
    any = true;
    if (literalChoiceExpr(v)) return true;
    const auto* c = dyn_cast<CallExpr>(v->IgnoreParenImpCasts());
    return c != nullptr && c->getNumArgs() == 0 && c->getDirectCallee() != nullptr &&
           literalFunction(*c->getDirectCallee(), depth + 1);
  }
  for (const Stmt* c : s->children())
    if (!literalReturns(c, depth, any)) return false;
  return true;
}

bool literalFunction(const FunctionDecl& fd, int depth) {
  QualType rt = fd.getReturnType().getCanonicalType();
  if (depth > 8 || !rt->isPointerType()) return false;
  QualType pointee = rt->getPointeeType();
  if (!pointee.isConstQualified() || !isPlainChar(pointee)) return false;
  const FunctionDecl* def = nullptr;
  if (!fd.hasBody(def) || def == nullptr || isa<CXXMethodDecl>(def) || def->isTemplateInstantiation()) return false;
  bool any = false;
  return literalReturns(def->getBody(), depth, any) && any;
}
}  // namespace

bool Translator::returnsLiteral(const FunctionDecl& fd, int depth) { return literalFunction(fd, depth); }

// SLV-163: a function whose result is a non-const `T&` and whose every
// return is a place in *this or behind a `T&` parameter returns that
// place's address; a call of it is the place.
namespace {
bool placeOf(const Expr* e, int depth);
bool pathFunction(const FunctionDecl& fd, int depth);

bool returnsPlace(const Stmt* s, int depth, bool& any) {
  if (s == nullptr || isa<LambdaExpr>(s)) return true;
  if (const auto* r = dyn_cast<ReturnStmt>(s)) {
    any = true;
    return r->getRetValue() != nullptr && placeOf(r->getRetValue(), depth);
  }
  for (const Stmt* c : s->children())
    if (!returnsPlace(c, depth, any)) return false;
  return true;
}

bool stdArrayRecord(const CXXRecordDecl* rd) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  return spec != nullptr && spec->getSpecializedTemplate()->getQualifiedNameAsString() == "std::array";
}

// A place in *this or behind a T& parameter: fields (not references, not
// bit-fields), elements of arrays and std::arrays, a call of such a method
// on *this.
bool placeOf(const Expr* e, int depth) {
  if (const auto* a = dyn_cast<ArraySubscriptExpr>(e))
    if (const auto* m = dyn_cast<MemberExpr>(a->getBase()->IgnoreParenImpCasts()))
      if (const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl()); f && arrayLength(*f))
        return isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts());
  for (;;) {
    if (const auto* p = dyn_cast<ParenExpr>(e)) e = p->getSubExpr();
    else if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_NoOp)
      e = c->getSubExpr();
    else break;
  }
  if (const auto* u = dyn_cast<UnaryOperator>(e))
    return u->getOpcode() == UO_Deref && isa<CXXThisExpr>(u->getSubExpr()->IgnoreParenImpCasts());
  if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
    const auto* p = dyn_cast<ParmVarDecl>(d->getDecl());
    return p != nullptr && p->getType()->isLValueReferenceType() && !p->getType()->getPointeeType().isConstQualified();
  }
  if (const auto* m = dyn_cast<MemberExpr>(e)) {
    const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
    if (f == nullptr || f->isBitField() || f->getType()->isReferenceType() || f->isMutable()) return false;
    if (m->isArrow()) return isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts());
    return placeOf(m->getBase(), depth);
  }
  if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
    const auto* decay = dyn_cast<ImplicitCastExpr>(a->getBase()->IgnoreParens());
    return decay != nullptr && decay->getCastKind() == CK_ArrayToPointerDecay && placeOf(decay->getSubExpr(), depth);
  }
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e)) {
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
    if (md == nullptr || oc->getNumArgs() == 0 || !placeOf(oc->getArg(0), depth)) return false;
    if (stdArrayRecord(md->getParent()))
      return oc->getOperator() == OO_Subscript && oc->getNumArgs() == 2 && !md->isConst();
    return pathFunction(*md, depth + 1);  // a user operator that returns such a place
  }
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
    const auto* md = mc->getMethodDecl();
    const Expr* obj = mc->getImplicitObjectArgument();
    return md != nullptr && obj != nullptr &&
           (isa<CXXThisExpr>(obj->IgnoreParenImpCasts()) ||
            (isa<MemberExpr>(mc->getCallee()->IgnoreParens()) &&
             !cast<MemberExpr>(mc->getCallee()->IgnoreParens())->isArrow() && placeOf(obj, depth))) &&
           pathFunction(*md, depth + 1);
  }
  return false;
}

bool returnsOwn(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr) return false;
  const ASTContext& ctx = md->getASTContext();
  return ctx.hasSameType(md->getReturnType().getNonReferenceType().getUnqualifiedType().getCanonicalType(),
                         ctx.getCanonicalTagType(md->getParent()));
}

bool pathFunction(const FunctionDecl& fd, int depth) {
  QualType rt = fd.getReturnType();
  if (depth > 8 || !rt->isLValueReferenceType() || rt->getPointeeType().isConstQualified()) return false;
  if (returnsOwn(fd)) return false;
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd); md != nullptr && (md->isVirtual() || md->isConst()))
    return false;
  const FunctionDecl* def = nullptr;
  if (!fd.hasBody(def) || def == nullptr) return false;
  bool any = false;
  return returnsPlace(def->getBody(), depth, any) && any;
}
}  // namespace

bool Translator::returnsPath(const FunctionDecl& fd, int depth) { return pathFunction(fd, depth); }

namespace {
bool castsThisTo(const Stmt* s, const CXXRecordDecl* d) {
  if (s == nullptr || isa<LambdaExpr>(s)) return false;
  if (const auto* c = dyn_cast<CXXStaticCastExpr>(s); c != nullptr && c->getCastKind() == CK_BaseToDerived) {
    const Expr* sub = c->getSubExpr()->IgnoreParenImpCasts();
    if (const auto* u = dyn_cast<UnaryOperator>(sub); u != nullptr && u->getOpcode() == UO_Deref)
      sub = u->getSubExpr()->IgnoreParenImpCasts();
    QualType to = c->getType()->isPointerType() ? c->getType()->getPointeeType() : c->getType();
    const CXXRecordDecl* target = to.getNonReferenceType()->getAsCXXRecordDecl();
    if (isa<CXXThisExpr>(sub) && target != nullptr && target->getCanonicalDecl() == d->getCanonicalDecl()) return true;
  }
  for (const Stmt* c : s->children())
    if (castsThisTo(c, d)) return true;
  return false;
}
}  // namespace

const CXXRecordDecl* Translator::crtpDerived(const CXXMethodDecl& md) {
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(md.getParent());
  if (spec == nullptr || md.isStatic() || !md.hasBody() || !allFields(*spec).empty()) return nullptr;
  for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
    if (a.getKind() != TemplateArgument::Type) continue;
    const CXXRecordDecl* d = a.getAsType()->getAsCXXRecordDecl();
    if (d == nullptr || (d = d->getDefinition()) == nullptr || !d->isDerivedFrom(spec)) continue;
    if (castsThisTo(md.getBody(), d)) return d;
  }
  return nullptr;
}

QualType Translator::selfTypeOf(const CXXMethodDecl& md) const {
  if (const CXXRecordDecl* d = crtpDerived(md)) return ctx_.getCanonicalTagType(d);
  return ctx_.getCanonicalTagType(md.getParent());
}

// SLV-50: C-typen för en observerande pekare, "const struct T *".
Text Translator::pointerCType(QualType t) {
  QualType pointee = t->getPointeeType();
  TRY(ct, cType(pointee.getUnqualifiedType()));
  return std::string(pointee.isConstQualified() ? "const " : "") + ct + " *";
}

Text Translator::returnCType() {
  QualType rt = returnOf_->getReturnType();
  // SLV-75: release() returns the owned value it hands over.
  if (returnOf_ == &fd_)
    if (const FieldDecl* f = releasedField(fd_)) return ownedStruct(*f);
  // SLV-41: `T*` (not const) is a loan the caller writes through (STN-11);
  // a copy of the value, as for `const T*`, would not be the same program.
  // SLV-242: a factory (STN-244) returns the owner it allocated.
  if (returnOf_ == &fd_ && options_.localOwnership != nullptr && options_.localOwnership->produces()) {
    TRY(ct, cType(rt->getPointeeType().getUnqualifiedType()));
    return ct + " *";
  }
  if (rt->isPointerType() && !rt->getPointeeType().isConstant(ctx_))
    return fail("return type " + rt.getAsString() + " (a writable pointer, not translated yet)");
  if (rt->isPointerType() && returnOf_ == &fd_ && returnsLiteral(fd_)) return std::string("const char *");  // SLV-28
  if (rt->isPointerType()) return nullableStruct(rt->getPointeeType());
  if (isOutputStreamRef(rt)) {  // SLV-138: the stream it was given
    TRY(st, streamStruct());
    return st + " *";
  }
  // SLV-41: T& in i *this (STN-76) är en väg som anroparen skriver genom;
  // ett returnerat värde vore inte samma program. (`return *this` som C&,
  // STN-73, översätts redan.)
  if (returnOf_ == &fd_ && returnsPath(fd_)) {  // SLV-163: the place's address
    TRY(ct, cType(rt.getNonReferenceType()));
    return ct + " *";
  }
  if (const auto* ref = rt->getAs<LValueReferenceType>(); ref != nullptr && !ref->getPointeeType().isConstant(ctx_) &&
      !returnsOwnClass(*returnOf_))
    return fail("return type " + rt.getAsString() + " (a non-const reference, not translated yet)");
  return cType(rt.getNonReferenceType());
}

// `const T*` som returvärde (Stone: null eller ett lån in i *this/en
// const&-parameter): `struct { _Bool has; T v; }`. En const&-parameter är
// en kopia i C, så en C-pekare in i den skulle hänga; värdet är detsamma
// eftersom lånet hindrar ändringar medan anroparen använder pekaren.
Text Translator::nullableStruct(QualType pointee) {
  TRY(vt, cType(pointee));
  std::string name = "struct np_" + ident(vt) + "_" + hash8(pointee.getCanonicalType().getUnqualifiedType().getAsString());
  if (types_.insert(name).second) out_.decls.emplace_back(name, name + " {\n  _Bool has;\n  " + vt + " v;\n};\n");
  return name;
}

Text Translator::returnValue(const Expr* e) {
  QualType rt = returnOf_->getReturnType();
  if (returnOf_ == &fd_)
    if (const FieldDecl* f = releasedField(fd_)) return ownedValue(*f, e);  // SLV-75
  if (isOutputStreamRef(rt)) return streamPointer(e);  // SLV-138
  if (returnOf_ == &fd_ && returnsPath(fd_)) {  // SLV-163
    TRY(x, expr(e));
    return "&(" + x + ")";
  }
  if (!rt->isPointerType()) return expr(e);
  if (returnOf_ != &fd_) return fail("pointer returned from a lambda (not translated yet)");
  // SLV-242: a factory (STN-244) returns its fresh owner.
  if (options_.localOwnership != nullptr && options_.localOwnership->produces()) return expr(e);
  if (returnsLiteral(fd_)) return expr(e);  // SLV-28: the literal's array, or a call of such a function
  TRY(st, nullableStruct(rt->getPointeeType()));
  std::string none = "((" + st + "){0})";
  if (e->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull) != Expr::NPCK_NotNull) return none;
  const Expr* x = e->IgnoreParenImpCasts();
  if (const auto* w = dyn_cast<ExprWithCleanups>(x)) x = w->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* dr = dyn_cast<DeclRefExpr>(x)) {
    const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
    if (vd == nullptr || (!nullables_.contains(vd) && !observing_.contains(vd)))
      return fail("a returned pointer other than a get_if pointer");
    std::string n = varName(*vd);
    return "(" + n + " ? ((" + st + "){1, *" + n + "}) : " + none + ")";
  }
  if (const auto* c = dyn_cast<CallExpr>(x); c != nullptr && c->getDirectCallee() != nullptr) {
    if (c->getDirectCallee()->getQualifiedNameAsString() == "std::get_if") {
      auto slot = getIfSlot(*c, rt->getPointeeType());
      if (!slot) return std::unexpected(slot.error());
      return "(" + slot->first + " ? ((" + st + "){1, " + slot->second + "}) : " + none + ")";
    }
    return expr(c);  // en annan funktion som returnerar samma struct
  }
  return fail("returned pointer");
}

// std::get_if<A>(&v): (villkor, alternativets lvalue).
std::expected<std::pair<std::string, std::string>, std::string> Translator::getIfSlot(const CallExpr& c, QualType pointee) {
  const auto* u = c.getNumArgs() == 1 ? dyn_cast<UnaryOperator>(c.getArg(0)->IgnoreParenImpCasts()) : nullptr;
  if (u == nullptr || u->getOpcode() != UO_AddrOf) return fail("std::get_if without &");
  const Expr* object = u->getSubExpr();
  const auto* spec = variantSpec(object->getType());
  if (spec == nullptr || !isPath(object)) return fail("std::get_if on this expression");
  auto k = altIndex(*spec, pointee);
  if (!k) return std::unexpected(k.error());
  TRY(v, expr(object));
  std::string slot = std::to_string(*k);
  return std::pair{v + ".index == " + slot + "ul", v + ".u.a" + slot};
}

Text Translator::getIf(const VarDecl& vd) {
  // `const T* x = f(...)`, f returnerar const T* (nullableStruct): värdet i
  // en dold lokal, x pekar in i den (eller är null), som en get_if-pekare.
  // STN-175: `const char* w = e.what();` is an observing pointer.
  if (!caught_.empty() && caughtWhat(vd.getInit()->IgnoreParenImpCasts()) != nullptr) {
    TRY(pt, pointerCType(vd.getType()));
    TRY(x, expr(vd.getInit()));
    observing_.insert(&vd);
    return pt + varName(vd) + " = " + x + ";\n";
  }
  // SLV-187: begin/end already yield pointers into the backing array,
  // not a nullable copy of a single element. SLV-45, SLV-198: a pointer to text.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(vd.getInit()->IgnoreParenImpCasts());
      mc != nullptr && mc->getMethodDecl() != nullptr &&
      (localcheck::typeIndexName(*mc) || isSourceLocation(*mc->getMethodDecl()->getParent()) ||
       initListSpec(ctx_.getCanonicalTagType(mc->getMethodDecl()->getParent())) != nullptr)) {
    TRY(pt, pointerCType(vd.getType()));
    TRY(x, expr(mc));
    observing_.insert(&vd);
    return pt + varName(vd) + " = " + x + ";\n";
  }
  const auto* uget = dyn_cast<CXXMemberCallExpr>(vd.getInit()->IgnoreParenImpCasts());
  if (uget != nullptr && uget->getMethodDecl() != nullptr &&
      uniqueSpec(ctx_.getCanonicalTagType(uget->getMethodDecl()->getParent())) != nullptr) {
    // SLV-57: p.get() är en observerande pekare in i p (eller null).
    TRY(pt, pointerCType(vd.getType()));
    TRY(x, expr(vd.getInit()));
    observing_.insert(&vd);
    return pt + varName(vd) + " = " + x + ";\n";
  }
  if (const auto* call = dyn_cast<CallExpr>(vd.getInit()->IgnoreParenImpCasts());
      call != nullptr && call->getDirectCallee() != nullptr && returnsLiteral(*call->getDirectCallee())) {
    // SLV-28: a pointer to a literal's static array, as `const char* p = "abc";`.
    TRY(pt, pointerCType(vd.getType()));
    TRY(x, expr(call));
    observing_.insert(&vd);
    return pt + varName(vd) + " = " + x + ";\n";
  }
  // SLV-242: a local owner taken from a factory (STN-244) is the pointer
  // the factory returns.
  if (localOwned(vd.getInit()->IgnoreParenImpCasts())) {
    TRY(pt, pointerCType(vd.getType()));
    TRY(x, expr(vd.getInit()));
    observing_.insert(&vd);
    // SLV-242: an array owner's length, set by its new-expression.
    std::string storage;
    if (const auto* n = dyn_cast<CXXNewExpr>(vd.getInit()->IgnoreParenImpCasts()); n && n->isArray()) {
      TRY(s, localArrayStorage(*n));
      storage = s;
    }
    return storage + pt + varName(vd) + " = " + x + ";\n";
  }
  if (const auto* call = dyn_cast<CallExpr>(vd.getInit()->IgnoreParenImpCasts());
      call != nullptr && call->getDirectCallee() != nullptr &&
      call->getDirectCallee()->getQualifiedNameAsString() != "std::get_if") {
    QualType pointee = vd.getType()->getPointeeType();
    TRY(st, nullableStruct(pointee));
    TRY(ct, cType(pointee));
    TRY(x, expr(call));
    std::string n = varName(vd), hidden = "pork_np_" + n;
    nullables_.insert(&vd);
    return st + " " + hidden + " = " + x + ";\nconst " + ct + " *" + n + " = " + hidden + ".has ? &" + hidden +
           ".v : 0;\n";
  }
  const auto* c = dyn_cast<CallExpr>(vd.getInit()->IgnoreImplicit());
  // SLV-50: en observerande lokal pekare (&x, nullptr, en annan pekare, ?:).
  if (c == nullptr) {
    TRY(pt, pointerCType(vd.getType()));
    TRY(x, expr(vd.getInit()));
    observing_.insert(&vd);
    return pt + varName(vd) + " = " + x + ";\n";
  }
  const auto* u = c && c->getNumArgs() == 1 ? dyn_cast<UnaryOperator>(c->getArg(0)->IgnoreParenImpCasts()) : nullptr;
  if (u == nullptr || u->getOpcode() != UO_AddrOf) return fail("pointer variable '" + varName(vd) + "'");
  const Expr* object = u->getSubExpr();
  const auto* spec = variantSpec(object->getType());
  if (spec == nullptr || !isPath(object)) return fail("std::get_if on this expression");
  QualType pointee = vd.getType()->getPointeeType();
  auto k = altIndex(*spec, pointee);
  if (!k) return std::unexpected(k.error());
  TRY(ct, cType(pointee));
  TRY(v, expr(object));
  nullables_.insert(&vd);
  std::string slot = std::to_string(*k);
  return std::string(pointee.isConstant(ctx_) ? "const " : "") + ct + " *" + varName(vd) + " = " + v +
         ".index == " + slot + "ul ? &" + v + ".u.a" + slot + " : 0;\n";
}

}  // namespace pork::ctranslate

namespace pork::ctranslate {

namespace {
// `f` or `&f`, the name of a function (STN-203).
const FunctionDecl* namedFunction(const Expr* e) {
  e = e->IgnoreParenImpCasts();
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_AddrOf)
    e = u->getSubExpr()->IgnoreParenImpCasts();
  const auto* dr = dyn_cast<DeclRefExpr>(e);
  const auto* f = dr != nullptr ? dyn_cast<FunctionDecl>(dr->getDecl()) : nullptr;
  return f != nullptr ? f->getCanonicalDecl() : nullptr;
}

// Every `vd = g;` in s.
bool collectTargets(const Stmt* s, const VarDecl& vd, std::vector<const FunctionDecl*>& out) {
  if (s == nullptr) return true;
  if (const auto* b = dyn_cast<BinaryOperator>(s); b != nullptr && b->getOpcode() == BO_Assign) {
    const auto* dr = dyn_cast<DeclRefExpr>(b->getLHS()->IgnoreParenImpCasts());
    if (dr != nullptr && dr->getDecl() == &vd) {
      const FunctionDecl* f = namedFunction(b->getRHS());
      if (f == nullptr) return false;
      if (std::ranges::find(out, f) == out.end()) out.push_back(f);
    }
  }
  for (const Stmt* c : s->children())
    if (!collectTargets(c, vd, out)) return false;
  return true;
}
}  // namespace

// SLV-160: the pointer's value is the index of its target among the
// functions it is given (its initializer first), so a call through it is a
// direct call of one of them: the same calls Stone saw (STN-203).
Text Translator::functionPointerLocal(const VarDecl& vd) {
  const Expr* init = vd.getInit();
  const FunctionDecl* first = init != nullptr ? namedFunction(init) : nullptr;
  if (first == nullptr) return fail("function pointer '" + varName(vd) + "' not given the name of a function");
  std::vector<const FunctionDecl*> targets{first};
  if (!collectTargets(fd_.getBody(), vd, targets))
    return fail("function pointer '" + varName(vd) + "' given something other than the name of a function");
  fnPointers_[&vd] = targets;
  return "int " + varName(vd) + " = 0;\n";
}

const std::vector<const FunctionDecl*>* Translator::functionPointerVar(const Expr* e) const {
  e = e->IgnoreParenImpCasts();
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_Deref)
    e = u->getSubExpr()->IgnoreParenImpCasts();
  const auto* dr = dyn_cast<DeclRefExpr>(e);
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  auto it = vd != nullptr ? fnPointers_.find(vd) : fnPointers_.end();
  return it == fnPointers_.end() ? nullptr : &it->second;
}

std::optional<Text> Translator::functionPointerAssign(const BinaryOperator& b) {
  if (b.getOpcode() != BO_Assign) return std::nullopt;
  const auto* targets = functionPointerVar(b.getLHS());
  if (targets == nullptr) return std::nullopt;
  const FunctionDecl* f = namedFunction(b.getRHS());
  auto it = f != nullptr ? std::ranges::find(*targets, f) : targets->end();
  if (it == targets->end()) return fail("assignment to a function pointer");
  TRY(l, expr(b.getLHS()));
  return "(" + l + " = " + std::to_string(it - targets->begin()) + ")";
}

// SLV-160: a call of the target that sel (an index) names, as a direct
// call of each: the callee's own C function, or its contract.
Text Translator::targetsCall(const std::vector<const FunctionDecl*>& targets, const std::string& sel,
                             const std::string& args, SourceLocation at) {
  std::string chain;
  for (std::size_t j = targets.size(); j-- > 0;) {
    const FunctionDecl& callee = *targets[j];
    if (callee.getCanonicalDecl() == fd_.getCanonicalDecl() && at.isValid())
      openRound("the recursive call", lineOf(at));
    std::string name;
    if (isTrustedCallee(callee)) {
      TRY(n, contractFor(callee));
      name = n;
    } else {
      name = cFunctionName(callee);
      if (inContract_) out_.contractCallees.insert(usrOf(callee));
      if (!callee.isDefined()) externalCall(callee, name);
    }
    std::string one = name + "(" + args + ")";
    chain = chain.empty() ? one : "(" + sel + " == " + std::to_string(j) + " ? " + one + " : " + chain + ")";
  }
  return chain;
}

// SLV-173: an argument for a function pointer parameter: the index of the
// function among the parameter's targets. A local pointer or a parameter
// passed on gives the index of its own target, mapped.
Text Translator::functionPointerArgument(const ParmVarDecl& param, const Expr* arg) {
  auto targets = pointerTargets(param);
  if (!targets) return fail("function pointer parameter '" + param.getNameAsString() + "': " + targets.error());
  auto indexOf = [&](const FunctionDecl* f) -> std::optional<std::size_t> {
    auto it = std::ranges::find(*targets, f->getCanonicalDecl());
    if (it == targets->end()) return std::nullopt;
    return static_cast<std::size_t>(it - targets->begin());
  };
  const Expr* a = arg->IgnoreParenImpCasts();
  if (const FunctionDecl* f = namedFunction(a)) {
    auto k = indexOf(f);
    if (!k) return fail("'" + f->getNameAsString() + "' outside the known targets of '" + param.getNameAsString() + "'");
    return std::to_string(*k);
  }
  const auto* own = functionPointerVar(a);
  if (own == nullptr) return fail("argument for function pointer parameter '" + param.getNameAsString() + "'");
  TRY(sel, expr(a));
  std::string chain;
  for (std::size_t j = own->size(); j-- > 0;) {
    auto k = indexOf((*own)[j]);
    if (!k) return fail("'" + (*own)[j]->getNameAsString() + "' outside the known targets of '" + param.getNameAsString() + "'");
    chain = chain.empty() ? std::to_string(*k)
                          : "(" + sel + " == " + std::to_string(j) + " ? " + std::to_string(*k) + " : " + chain + ")";
  }
  return chain;
}

// SLV-172: the callable argument of a std algorithm when it is the name of
// a function (`f`, `&f`) or a local function pointer (SLV-160): its targets
// and the index of the one it holds. nullopt: neither.
std::optional<Translator::Callable> Translator::functionCallable(const Expr* e) {
  const Expr* p = e->IgnoreParenImpCasts();
  if (const FunctionDecl* f = namedFunction(p); f != nullptr && !isa<CXXMethodDecl>(f))
    return Callable{{f}, "0"};
  if (const auto* targets = functionPointerVar(p); targets != nullptr && !isa<UnaryOperator>(p)) {
    auto sel = expr(p);
    if (!sel) return std::nullopt;
    return Callable{*targets, *sel};
  }
  return std::nullopt;
}

std::optional<Text> Translator::functionPointerCall(const CallExpr& c) {
  const auto* targets = functionPointerVar(c.getCallee());
  if (targets == nullptr) return std::nullopt;
  const auto* proto = c.getCallee()->IgnoreParenImpCasts()->getType()->getPointeeOrArrayElementType()->getAs<FunctionProtoType>();
  if (const auto* u = dyn_cast<UnaryOperator>(c.getCallee()->IgnoreParenImpCasts()))
    proto = u->getType()->getAs<FunctionProtoType>();
  if (proto == nullptr || proto->isVariadic() || proto->getNumParams() != c.getNumArgs())
    return fail("call through a function pointer of this type");
  const Expr* var = c.getCallee()->IgnoreParenImpCasts();
  if (const auto* u = dyn_cast<UnaryOperator>(var); u != nullptr && u->getOpcode() == UO_Deref)
    var = u->getSubExpr()->IgnoreParenImpCasts();
  TRY(p, expr(var));
  std::string k = std::to_string(++loops_);
  // The arguments once, in order, as values (STN-203: value parameters only).
  std::string before, args;
  for (unsigned i = 0; i < c.getNumArgs(); ++i) {
    TRY(ct, cType(proto->getParamType(i)));
    TRY(a, expr(c.getArg(i)));
    std::string n = "pork_fa" + k + "_" + std::to_string(i);
    before += ct + " " + n + " = " + a + "; ";
    args += (args.empty() ? "" : ", ") + n;
  }
  std::string sel = "pork_fp" + k;
  before = "int " + sel + " = " + p + "; " + before;
  TRY(chain, targetsCall(*targets, sel, args, c.getBeginLoc()));
  if (c.getType()->isVoidType()) return "({ " + before + "(void)" + chain + "; })";
  return "({ " + before + chain + "; })";
}

}  // namespace pork::ctranslate

namespace pork::ctranslate {

namespace {
const Expr* peelView(const Expr* e) {
  for (;;) {
    e = e->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* p = dyn_cast<ParenExpr>(e)) e = p->getSubExpr();
    else return e;
  }
}

// The std::ranges::views object an expression names ("filter").
std::string viewName(const Expr* e) {
  const auto* dr = dyn_cast<DeclRefExpr>(peelView(e));
  const auto* vd = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || pork::library::projectDeclaration(*vd)) return "";
  std::string n = vd->getQualifiedNameAsString();
  return n.starts_with("std::ranges::views::") ? n.substr(20) : "";
}
}  // namespace

// SLV-166: the function of a view (filter, transform) called with one
// element: a lambda without copies of its own (or a local lambda variable,
// whose copies were taken when it was made), or the name of a function of
// the program.
Text Translator::viewCallable(const Expr* callable, const std::string& element, QualType elementType) {
  const Expr* c = peelView(callable);
  if (const auto* ce = dyn_cast<CXXConstructExpr>(c); ce != nullptr && ce->getNumArgs() == 1) c = peelView(ce->getArg(0));
  auto argumentFor = [&](const FunctionDecl& f) -> Text {
    if (f.getNumParams() != 1) return fail("function of a view with other than one parameter");
    QualType pt = f.getParamDecl(0)->getType();
    if (userMove(pt.getNonReferenceType()))
      return fail("function of a view whose parameter runs a user-provided copy constructor (not translated yet)");
    if (!ctx_.hasSameType(pt.getNonReferenceType().getUnqualifiedType().getCanonicalType(),
                          elementType.getUnqualifiedType().getCanonicalType()))
      return fail("function of a view whose parameter is not of the element type (not translated yet)");
    if (viaPointer(pt, &f)) return "&(" + element + ")";
    return element;
  };
  const LambdaExpr* le = dyn_cast<LambdaExpr>(c);
  const VarDecl* lambdaVar = nullptr;
  if (le == nullptr)
    if (const auto* dr = dyn_cast<DeclRefExpr>(c))
      if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && lambdaVars_.contains(vd)) {
        lambdaVar = vd;
        le = lambdaVars_.at(vd);
      }
  if (le != nullptr) {
    if (le->isGenericLambda()) return fail("generic lambda in a view (not translated yet)");
    if (lambdaVar == nullptr)
      for (const LambdaCapture& cap : le->captures())
        if (cap.getCaptureKind() != LCK_ByRef)
          return fail("lambda in a view that captures by copy (name it in a local variable)");
    const CXXMethodDecl* op = le->getCallOperator();
    if (op == nullptr || op->isExplicitObjectMemberFunction()) return fail("lambda in a view of this form");
    TRY(a, argumentFor(*op));
    return lambdaCall(*op, *le, lambdaVar, {a});
  }
  const Expr* named = c;
  if (const auto* u = dyn_cast<UnaryOperator>(named); u != nullptr && u->getOpcode() == UO_AddrOf)
    named = u->getSubExpr()->IgnoreParenImpCasts();
  const auto* dr = dyn_cast<DeclRefExpr>(named);
  const auto* f = dr != nullptr ? dyn_cast<FunctionDecl>(dr->getDecl()) : nullptr;
  if (f == nullptr || isTrustedCallee(*f) ||
      (isa<CXXMethodDecl>(f) && objectMember(cast<CXXMethodDecl>(f))))
    return fail("function of a view that is neither a lambda nor a function of the program (not translated yet)");
  std::string name = cFunctionName(*f);
  if (!f->isDefined()) externalCall(*f, name);
  TRY(a, argumentFor(*f));
  return name + "(" + a + ")";
}

// SLV-166: a range-for over a view built in its range (STN-97):
// std::views::iota(a, b), or a container named by a path followed by
// views::filter or views::transform.
std::optional<Text> Translator::viewRangeFor(const CXXForRangeStmt& rf, const std::string& at) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(peelView(rf.getRangeInit()));
  if (oc == nullptr) return std::nullopt;
  bool iota = oc->getOperator() == OO_Call && oc->getNumArgs() == 3 && viewName(oc->getArg(0)) == "iota";
  bool pipe = oc->getOperator() == OO_Pipe && oc->getNumArgs() == 2 && oc->getDirectCallee() != nullptr &&
              pork::library::systemDeclaration(*oc->getDirectCallee());
  if (!iota && !pipe) return std::nullopt;
  const VarDecl& var = *rf.getLoopVariable();
  std::string x = varName(var);
  std::string i = x + "__i";
  // The loop variable from a C value of type t.
  auto declare = [&](const std::string& value, QualType t) -> Text {
    TRY(ct, cType(t.getUnqualifiedType()));
    if (var.getType()->isReferenceType()) {
      if (!var.getType()->getPointeeType().isConstQualified())
        return fail("range-for variable over a view that is a non-const reference");
      pointers_.insert(&var);
      return ct + " " + x + "__v = " + value + ";\nconst " + ct + " *" + x + " = &" + x + "__v;\n";
    }
    return ct + " " + x + " = " + value + ";\n";
  };
  if (iota) {
    const Expr* a = oc->getArg(1);
    const Expr* b = oc->getArg(2);
    QualType wt = a->IgnoreParenImpCasts()->getType().getCanonicalType().getUnqualifiedType();
    if (!wt->isIntegerType() || wt->isBooleanType() ||
        !ctx_.hasSameType(wt, b->IgnoreParenImpCasts()->getType().getCanonicalType().getUnqualifiedType()))
      return fail("views::iota over bounds of different or non-integer types (not translated yet)");
    TRY(ct, cType(wt));
    TRY(av, expr(a->IgnoreParenImpCasts()));
    TRY(bv, expr(b->IgnoreParenImpCasts()));
    std::string lo = x + "__lo", hi = x + "__hi";
    TRY(d, declare(i, wt));
    TRY(body, branch(rf.getBody()));
    std::optional<std::uint64_t> trips;
    Expr::EvalResult ra, rb;
    if (a->EvaluateAsInt(ra, ctx_) && b->EvaluateAsInt(rb, ctx_) && ra.Val.getInt().sle(rb.Val.getInt()))
      trips = (rb.Val.getInt() - ra.Val.getInt()).getZExtValue();
    LoopCounter c = loopCounter(at, false, trips, rf.getBeginLoc());
    std::string hint = trips ? unrollHint(*trips) : std::string();
    return Text("{\n" + at + ct + " " + lo + " = " + av + ";\n" + at + ct + " " + hi + " = " + bv + ";\n" + at +
                "__CPROVER_assert(" + lo + " <= " + hi + ", \"precondition of 'std::views::iota': a <= b\");\n" +
                c.decl + hint + at + ct + " " + i + ";\n" + at + "for (" + i + " = " + lo + "; " + i + " < " + hi +
                "; " + i + "++)\n{\n" + c.check + d + body + "}\n}\n");
  }
  const auto* adaptor = dyn_cast<CXXOperatorCallExpr>(peelView(oc->getArg(1)));
  std::string what = adaptor != nullptr && adaptor->getOperator() == OO_Call && adaptor->getNumArgs() == 2
                         ? viewName(adaptor->getArg(0))
                         : "";
  if (what != "filter" && what != "transform")
    return Text(fail("range-for over a view other than iota, filter or transform of a container (not translated yet)"));
  const Expr* base = oc->getArg(0)->IgnoreParenImpCasts();
  if (!isPath(base)) return Text(fail("range-for over a view of a chain of views (not translated yet)"));
  QualType bt = base->getType().getNonReferenceType();
  std::string element, size;
  QualType et;
  bool container = false;
  std::optional<std::uint64_t> trips;
  TRY(v, expr(base));
  if (const ConstantArrayType* arr = ownedArray(bt)) {
    element = v + ".v[" + i + "]";
    size = llvm::toString(arr->getSize(), 10, false) + "ul";
    et = arr->getElementType();
    trips = arr->getSize().getZExtValue();
  } else if (const auto* spec = sequenceSpec(bt)) {
    element = v + ".data[" + i + "]";
    size = v + ".size && " + i + " < " + bound();
    et = spec->getTemplateArgs()[0].getAsType();
    container = true;
  } else {
    return Text(fail("range-for over a view of this container (not translated yet)"));
  }
  TRY(call, viewCallable(adaptor->getArg(1), element, et));
  std::string inner;
  if (what == "filter") {
    TRY(d, declare(element, et));
    TRY(body, branch(rf.getBody()));
    inner = "if (" + call + ")\n{\n" + d + body + "}\n";
  } else {
    QualType rt = rf.getLoopVariable()->getType().getNonReferenceType();
    const Expr* init = rf.getLoopVariable()->getInit();
    QualType produced = init != nullptr ? peelView(init)->getType() : QualType();
    if (produced.isNull() || !ctx_.hasSameType(produced.getCanonicalType().getUnqualifiedType(),
                                               rt.getCanonicalType().getUnqualifiedType()))
      return Text(fail("range-for variable of another type than the transform's result (not translated yet)"));
    TRY(d, declare(call, rt));
    TRY(body, branch(rf.getBody()));
    inner = d + body;
  }
  LoopCounter c = loopCounter(at, false, trips, rf.getBeginLoc(), container);
  std::string hint = trips ? unrollHint(*trips) : std::string();
  return Text("{\n" + at + "unsigned long " + i + ";\n" + c.decl + hint + at + "for (" + i + " = 0; " + i + " < " +
              size + "; " + i + "++)\n{\n" + c.check + inner + "}\n}\n");
}

}  // namespace pork::ctranslate
