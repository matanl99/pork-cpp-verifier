#include "OwnerComparison.hpp"
#include "OwnerSlot.hpp"
#include "LocalCheck.hpp"
#include "PureExchange.hpp"

#include <clang/Basic/SourceManager.h>

#include <cstdlib>
#include <iostream>
#include <string_view>
#include <syncstream>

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

  bool fail(const Stmt* s, std::string why) {
    if (!failure)
      failure = location(field, s ? s->getBeginLoc() : method.getLocation()) +
                method.getQualifiedNameAsString() + ": " + why;
    return false;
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
      if (isa<CXXConstructorDecl>(method) || destroying || p.receiver.valid()) return true;
      return fail(at, "exceptional exit: " + state(p.receiver));
    }
    if (!p.temporary.canDiscard()) return fail(at, "temporary still owns an allocation");
    if (destroying ? p.receiver.destructorExit() : p.receiver.valid()) return true;
    return fail(at, "exit: " + state(p.receiver));
  }

  bool transfer(Path& p, OwnerSlot& dest, const Expr* rhs) {
    const Expr* e = skipParens(rhs)->IgnoreParenImpCasts();
    if (isa<CXXNullPtrLiteralExpr>(e) || (isa<IntegerLiteral>(e) && nullConstant(e, field.getASTContext())))
      return dest.clear() || fail(e, "overwrite of " + state(dest));
    if (const auto* n = plainNew(e, field.getType()->getPointeeType(), field.getASTContext())) {
      if (!exit(p, n, true)) return false;
      if (mentionsField(n, field)) return fail(n, "field in allocation expression");
      return dest.acquire() || fail(e, "overwrite of " + state(dest));
    }
    OwnerSlot* source = nullptr;
    if (literalExchange(e)) source = slot(p, cast<CallExpr>(e)->getArg(0));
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
    if (peer && selfGuard(cond, *peer))
      return walk(p, same ? test.getElse() : test.getThen());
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
    if (!tested) return fail(cond, "unsupported ownership condition");
    if (!tested->valid()) return fail(cond, "test of " + state(*tested));
    Path other = p;
    using Edge = OwnerSlot::Edge;
    if (tested->refine(nonnull) == Edge::impossible) p.live = false;
    if (slot(other, operand)->refine(!nonnull) == Edge::impossible) other.live = false;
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

  bool walk(Path& p, const Stmt* s) {
    if (!s || !p.live || isa<NullStmt>(s)) return true;
    if (const auto* block = dyn_cast<CompoundStmt>(s)) {
      for (const auto* child : block->body())
        if (!walk(p, child)) return false;
      return true;
    }
    if (postCondition(s) || preCondition(s)) {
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
        } else {
          const auto* u = dyn_cast<UnaryOperator>(e);
          if (!u || u->getOpcode() != UO_Deref || !isa<CXXThisExpr>(u->getSubExpr()->IgnoreParenImpCasts()) ||
              !method.getReturnType()->isReferenceType())
            return fail(e, "untracked return from " + state(p.receiver));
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
      if (isa<CXXDestructorDecl>(method) && sibling(d->getArgument())) return true;
      auto* target = slot(p, d->getArgument());
      if (!target || d->isArrayForm() || !globalAllocation(d->getOperatorDelete()))
        return fail(d, "unsupported deletion");
      return target->erase() || fail(d, "delete of " + state(*target));
    }
    if (const auto* b = dyn_cast<BinaryOperator>(s); b && b->getOpcode() == BO_Assign)
      if (auto* target = slot(p, b->getLHS())) return transfer(p, *target, b->getRHS());
    if (const auto* call = dyn_cast<CallExpr>(s); call && call->getNumArgs() == 2 &&
        call->getDirectCallee() && call->getDirectCallee()->getQualifiedNameAsString() == "std::swap" &&
        isa<DeclRefExpr>(call->getCallee()->IgnoreParenImpCasts())) {
      auto* a = slot(p, call->getArg(0));
      auto* b = slot(p, call->getArg(1));
      if (a && b) return a->swapWith(*b) || fail(call, "swap of invalid fields");
    }
    if (const auto* b = dyn_cast<BinaryOperator>(s); b && b->getOpcode() == BO_Assign &&
        sibling(b->getLHS()) && b->getLHS()->getType()->isArithmeticType() &&
        !mentionsField(b->getRHS(), field) && !b->getRHS()->HasSideEffects(field.getASTContext()))
      return true;
    return fail(s, "unsupported operation on " + state(p.receiver));
  }

 public:
  Method(const FieldDecl& f, const CXXMethodDecl& m, const ParmVarDecl* arg, bool alias)
      : field(f), method(m), peer(arg), same(alias) {}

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
          } else if (init->HasSideEffects(field.getASTContext())) {
            return location(field, init->getBeginLoc()) + "unsupported sibling initializer";
          }
          continue;
        }
        if (!nulledByHand(*ctor, init, field, peer, field.getASTContext()).empty()) {
          if (!p.receiver.takeFrom(p.argument)) return "invalid constructor transfer";
        } else if (!transfer(p, p.receiver, init)) return failure;
      }
      if (p.receiver.mayBeUninitialized())
        return location(field, ctor->getLocation()) + "uninitialized field";
      // As for ordinary methods, a body with no ownership changes keeps
      // its existing STN-89 obligations, including a known-null dereference.
      OwningUses uses;
      UseScan scan(field, field.getASTContext(), uses);
      if (!scan.body(method, method.getBody())) return std::nullopt;
    } else p.receiver = OwnerSlot::entry();
    if (!walk(p, method.getBody())) return failure;
    if (p.live) exit(p, method.getBody());
    return failure;
  }
};

std::optional<std::string> analyze(const CXXRecordDecl& rd, const FieldDecl& f) {
  if (auto why = ownerStructureProblem(f)) return why;
  if (rd.getNumBases()) return "unsupported base class";
  for (const auto* m : rd.methods()) {
    if (m->isDeleted()) continue;
    const auto* ctor = dyn_cast<CXXConstructorDecl>(m);
    if (m->isCopyAssignmentOperator() || (ctor && ctor->isCopyConstructor())) return "copyable class";
    if (ctor && ctor->isDefaultConstructor() && ctor->isExplicitlyDefaulted() &&
        !ctor->isOutOfLine() && f.getInClassInitializer()) continue;
    if (!m->isUserProvided() || !m->doesThisDeclarationHaveABody()) return "missing method body";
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
    if (auto why = Method(f, *m, peer, false).run()) return why;
    if (peer && !ctor)
      if (auto why = Method(f, *m, peer, true).run()) return why;
  }
  return std::nullopt;
}
}  // namespace

bool compareOwnersEnabled() {
  static const bool enabled = [] {
    const char* mode = std::getenv("PORK_COMPARE_OWNERS");
    return mode && std::string_view(mode) == "1";
  }();
  return enabled;
}

void compareOwners(const clang::CXXRecordDecl& rd) {
  for (const auto* f : rd.fields()) {
    if (!f->getType()->isPointerType()) continue;
    OwningUses isolated;
    const auto old = ownedFieldProblem(*f, isolated);
    const auto flow = analyze(rd, *f);
    if (old && flow && !rd.hasUserDeclaredDestructor()) continue;
    std::osyncstream(std::cerr) << "owner comparison " << f->getQualifiedNameAsString()
        << " old=" << (old ? "reject" : "accept") << " flow=" << (flow ? "reject" : "accept")
        << (flow ? " " + *flow : "") << '\n';
  }
}
}  // namespace pork
