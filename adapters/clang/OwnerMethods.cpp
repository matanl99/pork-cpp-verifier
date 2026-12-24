#include "OwningField.hpp"
#include "OwnerSlot.hpp"
#include "LocalCheck.hpp"
#include "PureExchange.hpp"

#include <clang/Basic/SourceManager.h>
#include <functional>

namespace pork {
namespace {
using namespace clang;
using namespace owning_detail;

const ValueDecl* variable(const Expr* e) {
  const auto* ref = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  return ref ? ref->getDecl() : nullptr;
}

std::string location(const FieldDecl& f, SourceLocation at) {
  const auto& sm = f.getASTContext().getSourceManager();
  return "line " + std::to_string(sm.getExpansionLineNumber(at)) + ": ";
}

struct Path {
  OwnerSlot receiver, argument = OwnerSlot::entry(), temporary;
  const VarDecl* local = nullptr;
  bool live = true;
};

std::string state(OwnerSlot slot) {
  if (slot.mayBeReleased()) return "possibly released";
  if (slot.mayBeUninitialized()) return "possibly uninitialized";
  if (slot.canDereference()) return "owned";
  if (slot.canDiscard()) return "empty";
  return "possibly owned";
}

// Interpret the ownership-changing subset only. Read-only uses still go
// through UseScan and the normal non-empty obligations of LoanChecker.
class Method {
  const FieldDecl& field;
  const CXXMethodDecl& method;
  const ParmVarDecl* peer;
  bool same;
  std::optional<std::string> failure;
  OwningUses* evidence;
  std::optional<Path> normal;
  std::optional<OwnerTransition::Slots> entry, exceptional;
  std::optional<OwnerSlot> returned;

  void permit(const Expr* e) {
    if (evidence) evidence->sanctioned.insert(e);
  }

  bool fail(const Stmt* s, std::string why) {
    if (!failure)
      failure = location(field, s ? s->getBeginLoc() : method.getLocation()) +
                method.getQualifiedNameAsString() + ": " + why;
    return false;
  }

  // The form to write instead of handing out the pointer or comparing two
  // owners' pointers (the owner stays a value container).
  std::string returnHint(const Stmt* s) const {
    auto isField = [&](const Expr* x) {
      const auto* m = dyn_cast<MemberExpr>(x->IgnoreParenImpCasts());
      return m != nullptr && m->getMemberDecl() == &field;
    };
    std::function<bool(const Stmt*)> compares = [&](const Stmt* x) {
      if (x == nullptr) return false;
      if (const auto* b = dyn_cast<BinaryOperator>(x);
          b != nullptr && b->isEqualityOp() && isField(b->getLHS()) && isField(b->getRHS()))
        return true;
      for (const Stmt* c : x->children())
        if (compares(c)) return true;
      return false;
    };
    if (compares(s))
      return "; two owners' pointers are equal only for the same owner or two empty ones: test their presence "
             "for the empty case; comparing the owned values asks another question (equal contents, not the same "
             "owner)";
    if (method.getReturnType()->isPointerType() && mentionsField(s, field))
      return "; a pointer out of an owner is not followed: return a const reference into the owned value "
             "(`const T& operator*() const`) or a copy instead";
    return "";
  }

  OwnerSlot* slot(Path& p, const Expr* e) const {
    e = e->IgnoreParenImpCasts();
    if (isThisField(e, field)) return &p.receiver;
    const auto* m = dyn_cast<MemberExpr>(e);
    if (peer && m && !m->isArrow() && m->getMemberDecl() == &field && variable(m->getBase()) == peer)
      return same ? &p.receiver : &p.argument;
    return nullptr;
  }

  bool exit(const Path& p, const Stmt* at, bool throwing = false) {
    if (!p.argument.valid()) return fail(at, "source " + state(p.argument));
    const bool destroying = isa<CXXDestructorDecl>(method);
    if (throwing) {
      // Only surviving objects need a valid field. Unwinding may lose
      // storage, but must never leave a dangling pointer for a destructor.
      if (isa<CXXConstructorDecl>(method) || destroying) {
        // A failed constructor has no surviving receiver. Its peer does
        // survive and must not silently lose its entry occupancy.
        if (peer && p.argument != OwnerSlot::entry())
          return fail(at, "exceptional exit changes source occupancy");
        return true;
      }
      if (!p.receiver.valid()) return fail(at, "exceptional exit: " + state(p.receiver));
      const OwnerTransition::Slots slots{p.receiver, same ? p.receiver : p.argument};
      if (exceptional) exceptional->join(slots);
      else exceptional = slots;
      // Require stable occupancy at each throwing edge of the method.
      // STN-175 separately propagates losses between calls in wrappers.
      if (entry && *entry != slots)
        return fail(at, "exceptional exit changes owner occupancy");
      return true;
    }
    if (!p.temporary.canDiscard()) return fail(at, "temporary still owns an allocation");
    if (destroying ? p.receiver.destructorExit() : p.receiver.valid()) {
      if (!normal) normal = p;
      else {
        normal->receiver.join(p.receiver);
        normal->argument.join(p.argument);
      }
      return true;
    }
    return fail(at, "exit: " + state(p.receiver));
  }

  bool transfer(Path& p, OwnerSlot& dest, const Expr* rhs) {
    const Expr* e = skipParens(rhs)->IgnoreParenImpCasts();
    if (isa<CXXNullPtrLiteralExpr>(e) || (isa<IntegerLiteral>(e) && nullConstant(e, field.getASTContext())))
      return dest.clear() || fail(e, "overwrite of " + state(dest));
    if (const auto* n = plainNew(e, field.getType()->getPointeeType(), field.getASTContext())) {
      if (!exit(p, n, true)) return false;
      if (mentionsField(n, field)) return fail(n, "field in allocation expression");
      if (evidence && !isa<CXXConstructorDecl>(method) && n->getInitializer() &&
          n->getInitializer()->HasSideEffects(field.getASTContext()))
        return fail(n, "allocation initializer with effects");
      permit(n);
      return dest.acquire() || fail(e, "overwrite of " + state(dest));
    }
    OwnerSlot* source = nullptr;
    if (literalExchange(e)) {
      const auto* call = cast<CallExpr>(e);
      if (evidence && !field.getASTContext().getSourceManager().isInSystemHeader(call->getDirectCallee()->getLocation()))
        return fail(e, "non-library exchange");
      source = slot(p, call->getArg(0));
      permit(call->getArg(0)->IgnoreParenImpCasts());
    }
    if (p.local && variable(e) == p.local) {
      source = &p.temporary;
      p.local = nullptr;
    }
    if (!source) return fail(e, "untracked ownership transfer into " + state(dest));
    if (!source->valid()) return fail(e, "transfer from " + state(*source) + (same ? " on self-move" : ""));
    return dest.takeFrom(*source) || fail(e, "overwrite of " + state(dest));
  }

  bool branch(Path& p, const IfStmt& test) {
    if (test.isConsteval() || test.isConstexpr() || test.getInit() || test.getConditionVariable())
      return fail(&test, "unsupported conditional");
    const auto* cond = test.getCond();
    if (peer && selfGuard(cond, *peer)) {
      permit(cond->IgnoreParens());
      return walk(p, same ? test.getElse() : test.getThen());
    }
    const Expr* operand = cond->IgnoreParenImpCasts();
    bool nonnull = true;
    if (const auto* op = dyn_cast<BinaryOperator>(operand); op && op->isEqualityOp()) {
      if (nullConstant(op->getRHS(), field.getASTContext())) operand = op->getLHS();
      else if (nullConstant(op->getLHS(), field.getASTContext())) operand = op->getRHS();
      nonnull = op->getOpcode() == BO_NE;
    } else if (const auto* u = dyn_cast<UnaryOperator>(operand); u && u->getOpcode() == UO_LNot) {
      operand = u->getSubExpr();
      nonnull = false;
    }
    auto* tested = slot(p, operand);
    Path other = p;
    if (tested) {
      if (!tested->valid()) return fail(cond, "test of " + state(*tested));
      using Edge = OwnerSlot::Edge;
      if (tested->refine(nonnull) == Edge::impossible) p.live = false;
      if (slot(other, operand)->refine(!nonnull) == Edge::impossible) other.live = false;
    } else {
      // A test of scalar metadata cannot refine the owner's state.
      // Follow both branches. STN-108 separately checks metadata transfer.
      const auto* op = dyn_cast<BinaryOperator>(cond->IgnoreParenImpCasts());
      if (!op || !op->isComparisonOp() || !sibling(op->getLHS()) ||
          !op->getLHS()->getType()->isArithmeticType() ||
          !isa<IntegerLiteral>(op->getRHS()->IgnoreParenImpCasts()) ||
          op->HasSideEffects(field.getASTContext()))
        return fail(cond, "unsupported ownership condition" + returnHint(cond));
    }
    if (!walk(p, test.getThen()) || !walk(other, test.getElse())) return false;
    if (!p.live) p = other;
    else if (other.live) {
      if (p.local != other.local) return fail(cond, "inconsistent temporary ownership");
      p.receiver.join(other.receiver);
      p.argument.join(other.argument);
      p.temporary.join(other.temporary);
    }
    return true;
  }

  // Sibling fields have their own proof. Only ignore operations known
  // to touch the sibling alone.
  bool sibling(const Expr* e) const {
    e = e->IgnoreParenImpCasts();
    const auto* m = dyn_cast<MemberExpr>(e);
    const auto* other = m ? dyn_cast<FieldDecl>(m->getMemberDecl()) : nullptr;
    return other && other != &field && other->getParent() == field.getParent() && isThisField(e, *other);
  }

  bool metadataExchange(const FieldDecl* member, const Expr* rhs) const {
    if (!peer || !member->getType()->isArithmeticType() || !literalExchange(rhs, true)) return false;
    const auto* call = cast<CallExpr>(skipParens(rhs));
    const auto* source = dyn_cast<MemberExpr>(call->getArg(0)->IgnoreParenImpCasts());
    return source && !source->isArrow() && source->getMemberDecl() == member &&
           variable(source->getBase()) == peer &&
           field.getASTContext().getSourceManager().isInSystemHeader(call->getDirectCallee()->getLocation());
  }

  bool walk(Path& p, const Stmt* s) {
    if (!s || !p.live || isa<NullStmt>(s)) return true;
    if (const auto* block = dyn_cast<CompoundStmt>(s)) {
      for (const auto* child : block->body())
        if (!walk(p, child)) return false;
      return true;
    }
    if (proofCondition(s) || postCondition(s) || preCondition(s)) {
      OwningUses uses;
      UseScan scan(field, field.getASTContext(), uses);
      if (auto why = scan.body(method, s)) return fail(s, *why);
      return true;
    }
    if (const auto* test = dyn_cast<IfStmt>(s)) return branch(p, *test);
    if (const auto* ret = dyn_cast<ReturnStmt>(s)) {
      if (const auto* value = ret->getRetValue()) {
        const auto* e = skipParens(value)->IgnoreParenImpCasts();
        if (literalExchange(e) && method.getReturnType()->isPointerType()) {
          OwnerSlot result;
          if (!transfer(p, result, e)) return false;
          if (returned) returned->join(result);
          else returned = result;
        } else {
          const auto* u = dyn_cast<UnaryOperator>(e);
          if (!u || u->getOpcode() != UO_Deref || !isa<CXXThisExpr>(u->getSubExpr()->IgnoreParenImpCasts()) ||
              !method.getReturnType()->isReferenceType())
            return fail(e, "untracked return from " + state(p.receiver) + returnHint(e));
        }
      }
      p.live = false;
      return exit(p, ret);
    }
    if (const auto* d = dyn_cast<DeclStmt>(s); d && d->isSingleDecl()) {
      const auto* v = dyn_cast<VarDecl>(d->getSingleDecl());
      if (v && v->hasLocalStorage() && v->hasInit() && !p.local &&
          field.getASTContext().hasSameType(v->getType(), field.getType())) {
        if (!transfer(p, p.temporary, v->getInit())) return false;
        p.local = v;
        return true;
      }
    }
    if (const auto* expr = dyn_cast<Expr>(s)) s = skipParens(expr);
    if (const auto* t = dyn_cast<CXXThrowExpr>(s)) {
      if (t->getSubExpr() && !isa<IntegerLiteral>(t->getSubExpr()->IgnoreParenImpCasts()))
        return fail(t, "unsupported throw expression");
      p.live = false;
      return exit(p, t, true);
    }
    if (const auto* d = dyn_cast<CXXDeleteExpr>(s)) {
      if (sibling(d->getArgument()) && (isa<CXXDestructorDecl>(method) ||
          method.isMoveAssignmentOperator())) return true;
      auto* target = slot(p, d->getArgument());
      if (!target || d->isArrayForm() || !globalAllocation(d->getOperatorDelete()))
        return fail(d, "unsupported deletion");
      permit(d);
      return target->erase() || fail(d, "delete of " + state(*target));
    }
    // A disjoint sibling transfer is checked in the sibling's own pass.
    // No calls or reads crossing between fields can be skipped here.
    if (const auto* b = dyn_cast<BinaryOperator>(s); b && b->getOpcode() == BO_Assign &&
        method.isMoveAssignmentOperator() && sibling(b->getLHS()) &&
        b->getLHS()->getType()->isPointerType() && literalExchange(b->getRHS())) {
      const auto* lhs = cast<MemberExpr>(b->getLHS()->IgnoreParenImpCasts());
      const auto* other = cast<FieldDecl>(lhs->getMemberDecl());
      if (exchangeFrom(b->getRHS(), *other, peer, field.getASTContext())) return true;
    }
    if (const auto* b = dyn_cast<BinaryOperator>(s); b && b->getOpcode() == BO_Assign)
      if (auto* target = slot(p, b->getLHS())) {
        if (evidence && target != &p.receiver) return fail(b, "write to peer");
        permit(b);
        return transfer(p, *target, b->getRHS());
      }
    if (const auto* call = dyn_cast<CallExpr>(s); call && call->getNumArgs() == 2 &&
        call->getDirectCallee() && call->getDirectCallee()->getQualifiedNameAsString() == "std::swap" &&
        isa<DeclRefExpr>(call->getCallee()->IgnoreParenImpCasts())) {
      auto* a = slot(p, call->getArg(0));
      auto* b = slot(p, call->getArg(1));
      if (a && b) {
        if (evidence && !field.getASTContext().getSourceManager().isInSystemHeader(call->getDirectCallee()->getLocation()))
          return fail(call, "non-library swap");
        return a->swapWith(*b) || fail(call, "swap of invalid fields");
      }
    }
    if (const auto* b = dyn_cast<BinaryOperator>(s); b && b->getOpcode() == BO_Assign &&
        sibling(b->getLHS()) && b->getLHS()->getType()->isArithmeticType()) {
      const auto* lhs = cast<MemberExpr>(b->getLHS()->IgnoreParenImpCasts());
      if (metadataExchange(cast<FieldDecl>(lhs->getMemberDecl()), b->getRHS())) return true;
      if (!mentionsField(b->getRHS(), field) && !b->getRHS()->HasSideEffects(field.getASTContext())) return true;
    }
    if (const auto* u = dyn_cast<UnaryOperator>(s); u && u->isIncrementDecrementOp() &&
        sibling(u->getSubExpr()) && u->getSubExpr()->getType()->isArithmeticType())
      return true;
    return fail(s, "unsupported operation on " + state(p.receiver) + returnHint(s));
  }

 public:
  Method(const FieldDecl& f, const CXXMethodDecl& m, const ParmVarDecl* arg, bool alias, OwningUses* uses = nullptr)
      : field(f), method(m), peer(arg), same(alias), evidence(uses) {}

  // Determine occupancy on one concrete entry. No transition is inferred
  // from a method name or just from the presence of a swap or exchange.
  std::optional<std::string> evaluate(OwnerSlot self, OwnerSlot arg, OwnerTransition::Exit& out,
                                      std::optional<OwnerSlot>& result) {
    Path p;
    p.receiver = self;
    p.argument = arg;
    entry = OwnerTransition::Slots{self, arg};
    if (!walk(p, method.getBody()) || (p.live && !exit(p, method.getBody()))) return failure;
    if (!normal) return "no normal owner exit";
    out.normal = {normal->receiver, same ? normal->receiver : normal->argument};
    out.exceptional = exceptional;
    result = returned;
    return std::nullopt;
  }

  std::optional<std::string> run() {
    Path p;
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&method)) {
      for (const auto* i : ctor->inits()) {
        const auto* member = i->getMember();
        if (!member) return "unsupported initializer";
        const Expr* init = i->isWritten() ? i->getInit() : member->getInClassInitializer();
        if (!init) return "missing initializer";
        if (member != &field) {
          if (mentionsField(init, field))
            return location(field, init->getBeginLoc()) + "field in sibling initializer";
          if (member->getType()->isPointerType() &&
              plainNew(init, member->getType()->getPointeeType(), field.getASTContext())) {
            if (!exit(p, init, true)) return failure;
          } else if (!metadataExchange(member, init) && init->HasSideEffects(field.getASTContext())) {
            return location(field, init->getBeginLoc()) + "unsupported sibling initializer";
          }
          continue;
        }
        if (auto hand = nulledByHand(*ctor, init, field, peer, field.getASTContext()); !hand.empty()) {
          if (!ctor->isMoveConstructor()) return "manual transfer outside move constructor";
          for (const auto* e : hand) permit(e);
          if (!p.receiver.takeFrom(p.argument)) return "invalid constructor transfer";
        } else if (!transfer(p, p.receiver, init)) return failure;
      }
      if (p.receiver.mayBeUninitialized())
        return location(field, ctor->getLocation()) + "uninitialized field";
      // As for ordinary methods, a body with no ownership changes keeps
      // its existing STN-89 obligations, including a known-null dereference.
      OwningUses uses;
      if (evidence) uses.sanctioned = evidence->sanctioned;
      UseScan scan(field, field.getASTContext(), uses);
      if (!scan.body(method, method.getBody())) return std::nullopt;
    } else p.receiver = OwnerSlot::entry();
    if (!walk(p, method.getBody())) return failure;
    if (p.live) exit(p, method.getBody());
    return failure;
  }
};

std::optional<std::string> summarize(const FieldDecl& f, const CXXMethodDecl& m, const ParmVarDecl* peer,
                                     OwnerTransition& table) {
  if (m.isStatic() || m.isConst() || m.isVirtual() || m.isTemplated()) return "unsupported owner method";
  if (peer && m.getNumParams() != 1) return "extra parameters beside owner";
  if (!peer)
    for (const auto* param : m.parameters())
      if (!param->getType()->isArithmeticType()) {
        // A by-value copy of the loan-free pointee cannot alias the slot.
        const auto t = param->getType();
        if (!t->isRecordType() || !f.getASTContext().hasSameUnqualifiedType(t, f.getType()->getPointeeType()) ||
            !t.isTriviallyCopyableType(f.getASTContext()))
          return "non-scalar owner method parameter";
      }
  // Only disjoint move operations can be composed. The walk checks
  // every sibling operation, including the same-object path.
  for (const auto* sibling : m.getParent()->fields())
    if (sibling != &f && sibling->getType()->isPointerType() && mentionsField(m.getBody(), *sibling) &&
        !m.isMoveAssignmentOperator())
      return "method also accesses a sibling pointer";
  const auto pointee = f.getType()->getPointeeType();
  if (pointee.isDestructedType() != QualType::DK_none)
    return "owner transition requires trivial destruction";
  table.field = &f;
  table.hasPeer = peer != nullptr;
  table.releases = !peer && !m.getNumParams() && f.getASTContext().hasSameType(m.getReturnType(), f.getType());
  if (!table.releases && !m.getReturnType()->isVoidType() && !m.getReturnType()->isReferenceType())
    return "unsupported owner return";
  for (bool full : {false, true}) {
    for (bool other : {false, true}) {
      auto a = OwnerSlot::entry(), b = OwnerSlot::entry();
      if (a.refine(full) != OwnerSlot::Edge::reachable || b.refine(other) != OwnerSlot::Edge::reachable)
        return "invalid owner input";
      auto& row = table.distinct[full][other];
      std::optional<OwnerSlot> result;
      if (auto why = Method(f, m, peer, false).evaluate(a, b, row, result)) return why;
      if (table.releases) {
        if (result != a || !row.normal.receiver.canDiscard()) return "unproved release result";
      } else if (result) return "untracked ownership result";
      if (!peer) break;
    }
    if (peer) {
      auto a = OwnerSlot::entry();
      if (a.refine(full) != OwnerSlot::Edge::reachable) return "invalid self input";
      std::optional<OwnerSlot> result;
      auto& row = table.same[full];
      if (auto why = Method(f, m, peer, true).evaluate(a, a, row, result)) return why;
      if (result || row.normal.receiver != a) return "self-operation changes occupancy";
    }
  }
  return std::nullopt;
}

std::optional<std::string> analyze(const CXXRecordDecl& rd, const FieldDecl& f, OwnerProof& proof) {
  if (auto why = ownerStructureProblem(f)) return why;
  if (rd.getNumBases()) return "unsupported base class";
  for (const auto* m : rd.methods()) {
    if (m->isDeleted()) continue;
    const auto* ctor = dyn_cast<CXXConstructorDecl>(m);
    if (m->isCopyAssignmentOperator() || (ctor && ctor->isCopyConstructor())) return "copyable class";
    if (ctor && ctor->isDefaultConstructor() && ctor->isExplicitlyDefaulted() &&
        !ctor->isOutOfLine() && f.getInClassInitializer()) continue;
    if (!m->isUserProvided() || !m->doesThisDeclarationHaveABody()) {
      if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd)) {
        std::string why = "missing method body for " + m->getQualifiedNameAsString();
        const auto* pattern = m->getTemplateInstantiationPattern();
        if (spec->getSpecializationKind() == TSK_ImplicitInstantiation && pattern &&
            pattern->doesThisDeclarationHaveABody())
          why += ". Try an explicit instantiation after the class definition, e.g. `template " +
                 std::string(rd.isStruct() ? "struct " : "class ") + recordName(rd) + ";`";
        return why;
      }
      return "missing method body";
    }
    if (!ctor && !isa<CXXDestructorDecl>(m) && !m->isMoveAssignmentOperator()) {
      OwningUses uses;
      UseScan scan(f, f.getASTContext(), uses);
      if (!scan.body(*m, m->getBody())) continue;
    }
    const ParmVarDecl* peer = nullptr;
    for (const auto* arg : m->parameters()) {
      const auto t = arg->getType();
      if (t->isReferenceType() && t.getNonReferenceType()->getAsCXXRecordDecl() == &rd) {
        if (peer) return "multiple peer parameters";
        peer = arg;
      }
    }
    auto* uses = &proof.uses;
    if (auto why = Method(f, *m, peer, false, uses).run()) return why;
    if (peer && !ctor)
      if (auto why = Method(f, *m, peer, true, uses).run()) return why;
    if (!ctor && !isa<CXXDestructorDecl>(m)) {
      if (auto why = summarize(f, *m, peer, proof.effects[m->getCanonicalDecl()])) return why;
    }
  }
  return std::nullopt;
}
}  // namespace

std::expected<OwnerProof, std::string> proveOwnerMethods(const clang::FieldDecl& f) {
  const auto* rd = clang::dyn_cast<clang::CXXRecordDecl>(f.getParent());
  if (!rd || !rd->isCompleteDefinition() || rd->isPolymorphic())
    return std::unexpected("unsupported class");
  const auto pointee = f.getType()->getPointeeType();
  if (!pointee->isObjectType() || pointee->isArrayType() || pointee->isIncompleteType())
    return std::unexpected("incomplete or non-scalar allocation");
  OwnerProof proof;
  if (auto why = analyze(*rd, f, proof)) return std::unexpected(*why);
  return proof;
}
}  // namespace pork
