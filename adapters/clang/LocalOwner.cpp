#include "LocalOwner.hpp"
#include "OwningField.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/ExprCXX.h>
#include <clang/Basic/SourceManager.h>

#include <string_view>

using namespace clang;

namespace pork {
namespace {

// STN-244: lifetime errors in a covered form (Ownership::lifetime).
constexpr std::string_view kOverwrite = "owner overwrite at line ";
constexpr std::string_view kWrongRelease = "delete requires the original base and matching allocation form at line ";

const VarDecl* variable(const Expr* e) {
  if (!e) return nullptr;
  const auto* ref = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  return ref ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
}

const VarDecl* declaration(const Stmt* s) {
  const auto* decl = dyn_cast<DeclStmt>(s);
  if (!decl || !decl->isSingleDecl()) return nullptr;
  const auto* v = dyn_cast<VarDecl>(decl->getSingleDecl());
  return v && v->hasLocalStorage() && !v->hasAttrs() && v->hasInit() ? v : nullptr;
}

bool scalar(QualType t) {
  return t->isArithmeticType() && !t.isVolatileQualified();
}

// Entry transfers the owner. Any exceptional exit must follow the release.
const Stmt* consumer(const FunctionDecl& f, unsigned depth = 0) {
  if (depth == 16) return nullptr;
  const auto* def = f.getDefinition();
  if (!def || isa<CXXMethodDecl>(def) || def->isTemplated() || def->isVariadic() ||
      !def->getReturnType()->isVoidType() || (def->getNumParams() != 1 && def->getNumParams() != 2)) return nullptr;
  const auto* p = def->getParamDecl(0);
  if (!p->getType()->isPointerType() || !scalar(p->getType()->getPointeeType())) return nullptr;
  const auto* body = dyn_cast_or_null<CompoundStmt>(def->getBody());
  if (!body) return nullptr;
  if (def->getNumParams() == 2) {
    if (body->size() != 2 || !def->getParamDecl(1)->getType()->isBooleanType()) return nullptr;
    const auto* d = dyn_cast<CXXDeleteExpr>(body->body_front());
    const auto* test = dyn_cast<IfStmt>(body->body_back());
    if (!d || d->isArrayForm() || variable(d->getArgument()) != p || !test ||
        test->getInit() || test->getConditionVariable() || test->getElse() || test->isConsteval() ||
        variable(test->getCond()) != def->getParamDecl(1)) return nullptr;
    const auto* t = dyn_cast<CXXThrowExpr>(test->getThen());
    return t && t->getSubExpr() && isa<IntegerLiteral>(t->getSubExpr()->IgnoreParens()) ? d : nullptr;
  }
  if (body->size() != 1) return nullptr;
  if (const auto* next = dyn_cast<CallExpr>(body->body_front())) {
    if (!next->getDirectCallee() || next->getNumArgs() != 1 || variable(next->getArg(0)) != p)
      return nullptr;
    return consumer(*next->getDirectCallee(), depth + 1) ? next : nullptr;
  }
  const auto* d = dyn_cast<CXXDeleteExpr>(body->body_front());
  if (!d || d->isArrayForm() || variable(d->getArgument()) != p) return nullptr;
  return def->getType()->castAs<FunctionProtoType>()->isNothrow() ? d : nullptr;
}

struct Check {
  const FunctionDecl& fd;
  const VarDecl* owner;
  std::set<const Stmt*>& nodes;
  bool loop = false;
  std::set<const FunctionDecl*>* transfers = nullptr;
  std::set<const FunctionDecl*>* lends = nullptr;

  bool arrayOwner() const {
    if (!owner) return false;
    const auto* n = dyn_cast<CXXNewExpr>(owner->getInit()->IgnoreParenImpCasts());
    return n && n->isArray();
  }

  bool loopHeader(const Stmt* s) const {
    if (const auto* w = dyn_cast<WhileStmt>(s))
      return !w->getConditionVariable() && value(w->getCond());
    const auto* f = dyn_cast<ForStmt>(s);
    if (!f || !f->getInit() || !f->getCond() || !f->getInc() || f->getConditionVariable()) return false;
    const auto* i = declaration(f->getInit());
    const auto* cond = dyn_cast<BinaryOperator>(f->getCond()->IgnoreParenImpCasts());
    const auto* step = dyn_cast<UnaryOperator>(f->getInc()->IgnoreParenImpCasts());
    return i && i->getType()->isIntegerType() && value(i->getInit()) &&
           cond && cond->isComparisonOp() && variable(cond->getLHS()) == i && value(cond->getRHS()) &&
           step && step->isIncrementDecrementOp() && variable(step->getSubExpr()) == i;
  }

  // Every permitted pointer or reference declaration must bind from
  // another local in this closed grammar. LoanChecker tracks its origin.
  bool pointer(const Expr* e) const {
    const auto* v = variable(e);
    return v && v->isLocalVarDecl() && v->getType()->isPointerType();
  }

  bool element(const Expr* e) const {
    const auto* a = dyn_cast<ArraySubscriptExpr>(e->IgnoreParenImpCasts());
    return a && arrayOwner() && variable(a->getBase()) == owner && value(a->getIdx());
  }

  bool elementAddress(const Expr* e) const {
    const auto* u = dyn_cast<UnaryOperator>(e->IgnoreParenImpCasts());
    return u && u->getOpcode() == UO_AddrOf && element(u->getSubExpr());
  }

  bool borrowedValue(const Expr* e) const {
    if (element(e)) return true;
    const auto* operand = e->IgnoreParenImpCasts();
    if (const auto* m = dyn_cast<MemberExpr>(operand))
      return m->isArrow() && pointer(m->getBase()) && isa<FieldDecl>(m->getMemberDecl()) &&
             scalar(m->getType());
    if (const auto* u = dyn_cast<UnaryOperator>(operand))
      return u->getOpcode() == UO_Deref && pointer(u->getSubExpr());
    const auto* v = variable(operand);
    return v && v->isLocalVarDecl() && v->getType()->isLValueReferenceType() && scalar(operand->getType());
  }

  std::string line(const Stmt* s) const {
    return std::to_string(fd.getASTContext().getSourceManager().getExpansionLineNumber(s->getBeginLoc()));
  }

  // Closed grammar. No call, implicit user conversion, assignment, escape
  // or second allocation can hide in a scalar expression.
  bool value(const Expr* e) const {
    if (!e || !scalar(e->getType())) return false;
    if (borrowedValue(e)) return true;
    e = e->IgnoreParenImpCasts();
    if (isa<IntegerLiteral, FloatingLiteral, CXXBoolLiteralExpr, CharacterLiteral>(e)) return true;
    const auto* v = variable(e);
    return v && v->hasLocalStorage() && scalar(v->getType());
  }

  // STN-244: a call of a free function that only borrows: it gets the
  // owner (or a local pointer) and scalar values, takes pointers to
  // scalars, and returns a scalar, a pointer to a scalar or nothing. It is
  // not a transfer; the loan model follows what it returns, and the core
  // requires it not to throw.
  bool lend(const Expr* e) const {
    const auto* call = e ? dyn_cast<CallExpr>(e->IgnoreParenImpCasts()) : nullptr;
    if (!call || !lends || isa<CXXMemberCallExpr, CXXOperatorCallExpr>(call)) return false;
    const auto* dest = call->getDirectCallee();
    if (!dest || isa<CXXMethodDecl>(dest) || dest->isTemplated() || dest->isVariadic() || consumer(*dest) ||
        dest->getNumParams() != call->getNumArgs())
      return false;
    QualType r = dest->getReturnType();
    if (!r->isVoidType() && !scalar(r) && !(r->isPointerType() && scalar(r->getPointeeType()))) return false;
    bool lent = false;
    for (unsigned i = 0; i < call->getNumArgs(); ++i) {
      QualType p = dest->getParamDecl(i)->getType();
      const Expr* a = call->getArg(i);
      if (scalar(p) && value(a)) continue;
      if (!p->isPointerType() || !scalar(p->getPointeeType()) || p.isVolatileQualified() ||
          (!pointer(a) && !elementAddress(a)))
        return false;
      lent = true;
    }
    if (!lent) return false;
    lends->insert(dest);
    return true;
  }

  // STN-244, local arrays: `p[i] = v;` or `p[i] op= v;` on an element of the
  // original owner, or, with an array owner only, on an arithmetic local;
  // `counter` (a counted for's) is not written.
  bool assignment(const Stmt* s, const VarDecl* counter = nullptr) const {
    const auto* op = dyn_cast<BinaryOperator>(s);
    if (!arrayOwner() || !op || !op->isAssignmentOp() || !value(op->getRHS())) return false;
    if (element(op->getLHS())) return true;
    const auto* v = variable(op->getLHS());
    return v && v != counter && v->isLocalVarDecl() && !v->getType()->isReferenceType() && scalar(v->getType());
  }

  // STN-244, local arrays: `for (T i = a; i < b; ++i)` (<=, or > and >= with
  // --i), the counter an integer declared in it.
  const VarDecl* countedFor(const ForStmt* f) const {
    if (!f->getInit() || !f->getCond() || !f->getInc() || f->getConditionVariable()) return nullptr;
    const auto* i = declaration(f->getInit());
    const auto* cond = dyn_cast<BinaryOperator>(f->getCond()->IgnoreParenImpCasts());
    const auto* step = dyn_cast<UnaryOperator>(f->getInc()->IgnoreParenImpCasts());
    if (!i || !i->getType()->isIntegerType() || !value(i->getInit()) || !cond || !step ||
        variable(cond->getLHS()) != i || !value(cond->getRHS()) || variable(step->getSubExpr()) != i)
      return nullptr;
    const bool up = step->getOpcode() == UO_PreInc, down = step->getOpcode() == UO_PreDec;
    const auto c = cond->getOpcode();
    return (up && (c == BO_LT || c == BO_LE)) || (down && (c == BO_GT || c == BO_GE)) ? i : nullptr;
  }

  // The body of the counted for: these assignments, scalar declarations and
  // if/else with simple scalar conditions; nothing that leaves or releases.
  std::optional<std::string> loopBody(const Stmt* s, const VarDecl* counter) const {
    if (const auto* block = dyn_cast<CompoundStmt>(s)) {
      for (const auto* child : block->body())
        if (auto why = loopBody(child, counter)) return why;
      return {};
    }
    if (const auto* branch = dyn_cast<IfStmt>(s)) {
      if (branch->isConsteval() || branch->isConstexpr() || branch->getInit() ||
          branch->getConditionVariable() || !value(branch->getCond()))
        return "unsupported condition at line " + line(s);
      if (auto why = loopBody(branch->getThen(), counter)) return why;
      if (const auto* other = branch->getElse()) return loopBody(other, counter);
      return {};
    }
    if (assignment(s, counter)) return {};
    if (const auto* local = declaration(s); local && scalar(local->getType()) && value(local->getInit())) return {};
    return "unsupported statement in a counted loop at line " + line(s);
  }

  std::optional<std::string> statement(const Stmt* s, bool& fallsThrough) {
    if (!fallsThrough) return "unreachable statement at line " + line(s);
    if (assignment(s)) return {};
    if (const auto* f = dyn_cast<ForStmt>(s); f && arrayOwner()) {
      // It does not combine with the loop extension.
      const VarDecl* counter = loop ? nullptr : countedFor(f);
      if (!counter) return "unsupported loop at line " + line(s);
      return loopBody(f->getBody(), counter);
    }
    if (const auto* block = dyn_cast<CompoundStmt>(s)) {
      for (const auto* child : block->body())
        if (auto why = statement(child, fallsThrough)) return why;
      return {};
    }
    if (const auto* branch = dyn_cast<IfStmt>(s)) {
      if (branch->isConsteval() || branch->isConstexpr() || branch->getInit() ||
          branch->getConditionVariable() || !value(branch->getCond()))
        return "unsupported condition at line " + line(s);
      bool yes = true, no = true;
      if (auto why = statement(branch->getThen(), yes)) return why;
      if (const auto* other = branch->getElse())
        if (auto why = statement(other, no)) return why;
      fallsThrough = yes || no;
      return {};
    }
    // Keep exception edges explicit. Only a catch-all immediately
    // discharging the owner can propagate the original exception.
    if (const auto* ts = dyn_cast<CXXTryStmt>(s)) {
      if (ts->getNumHandlers() != 1 || ts->getHandler(0)->getExceptionDecl())
        return "requires a single catch-all cleanup";
      const auto* handler = dyn_cast<CompoundStmt>(ts->getHandler(0)->getHandlerBlock());
      const auto* body = ts->getTryBlock();
      if (!handler || handler->size() != 2 || body->size() != 1)
        return "requires delete followed by rethrow";
      const auto* rethrow = dyn_cast<CXXThrowExpr>(handler->body_back());
      const auto* test = dyn_cast<IfStmt>(body->body_front());
      if (!rethrow || rethrow->getSubExpr() || !isa<CXXDeleteExpr>(handler->body_front()) ||
          !test || test->getElse() || !isa<CXXThrowExpr>(test->getThen()))
        return "requires a guarded throw and unconditional cleanup";
      if (auto why = statement(test, fallsThrough)) return why;
      return statement(handler->body_front(), fallsThrough);
    }
    if (const auto* te = dyn_cast<CXXThrowExpr>(s)) {
      if (!te->getSubExpr() || !isa<IntegerLiteral>(te->getSubExpr()->IgnoreParens()))
        return "unsupported thrown value";
      fallsThrough = false;
      return {};
    }
    if (loop && isa<BreakStmt, ContinueStmt>(s)) {
      fallsThrough = false;
      return {};
    }
    if (const auto* e = dyn_cast<Expr>(s); e && lend(e)) return {};
    if (const auto* call = dyn_cast<CallExpr>(s)) {
      const auto* dest = call->getDirectCallee();
      if (arrayOwner() || !dest || !consumer(*dest) || (call->getNumArgs() == 2 && !value(call->getArg(1))) ||
          variable(call->getArg(0)) != owner)
        return "call requires a verified transfer of the original owner at line " + line(s);
      transfers->insert(dest);
      nodes.insert(s);
      return {};
    }
    if (const auto* d = dyn_cast<CXXDeleteExpr>(s)) {
      if (d->isArrayForm() != arrayOwner() || variable(d->getArgument()) != owner)
        return std::string(kWrongRelease) + line(s);
      nodes.insert(s);
      return {};
    }
    if (const auto* local = declaration(s)) {
      const auto* init = local->getInit();
      QualType t = local->getType();
      if ((t->isPointerType() && (pointer(init) || elementAddress(init))) ||
          (t->isLValueReferenceType() && borrowedValue(init)) ||
          (scalar(t) && value(init))) return {};
      if ((scalar(t) || (t->isPointerType() && scalar(t->getPointeeType()))) && lend(init)) return {};
    }
    if (const auto* ret = dyn_cast<ReturnStmt>(s)) {
      fallsThrough = false;
      if (!ret->getRetValue() || value(ret->getRetValue()) ||
          (scalar(ret->getRetValue()->getType()) && lend(ret->getRetValue())))
        return {};
    }
    if (const auto* op = dyn_cast<BinaryOperator>(s);
        op && op->isAssignmentOp() && variable(op->getLHS()) == owner)
      return std::string(kOverwrite) + line(s);
    return "unsupported statement at line " + line(s);
  }

  static bool safeDestructor(QualType t) {
    const auto* record = t->getAsCXXRecordDecl();
    if (!record || !record->hasDefinition()) return true;
    const auto* dtor = record->getDefinition()->getDestructor();
    if (!dtor) return record->getDefinition()->hasTrivialDestructor();
    const auto* proto = dtor->getType()->getAs<FunctionProtoType>();
    if (!proto || dtor->isDeleted()) return false;
    // A trivial defaulted destructor may still explicitly allow exceptions.
    if (isUnresolvedExceptionSpec(proto->getExceptionSpecType())) return dtor->isTrivial();
    return proto->isNothrow();
  }

  bool object(QualType t, const Expr* init) const {
    const auto* record = t->getAsCXXRecordDecl();
    if (!record || !record->hasDefinition() || record->isUnion() || record->getNumBases() ||
        record->isPolymorphic() || t.isVolatileQualified()) return false;
    for (const FieldDecl* field : record->fields())
      if (!scalar(field->getType())) return false;
    if (!safeDestructor(t)) return false;
    if (const auto* ctor = dyn_cast_or_null<CXXConstructExpr>(init)) {
      for (const auto* arg : ctor->arguments())
        if (!value(arg)) return false;
      return true;
    }
    if (const auto* list = dyn_cast_or_null<InitListExpr>(init)) {
      for (const auto* arg : list->inits())
        if (!value(arg)) return false;
      return true;
    }
    return false;
  }

  bool allocation(const CXXNewExpr* n, QualType target) const {
    if (!n || !target->isPointerType()) return false;
    const QualType t = n->getAllocatedType();
    if (!fd.getASTContext().hasSameUnqualifiedType(target->getPointeeType(), t) ||
        n->getNumPlacementArgs() || !n->getOperatorNew() ||
        !n->getOperatorNew()->isReplaceableGlobalAllocationFunction()) return false;
    if (n->isArray()) {
      // Only a local site carries the array form. It cannot cross a scalar contract.
      if (!owner || owner->getInit()->IgnoreParenImpCasts() != n || !n->getArraySize() ||
          !value(*n->getArraySize())) return false;
      if (!scalar(t)) {
        // Induction over the completed prefix [0,k): each element owns
        // only its scalar fields. On failure at k the same nonthrowing
        // destructor applies independently to k-1 down to zero. No loan
        // or owner can reach the caller before all n elements complete.
        if (const auto* list = dyn_cast_or_null<InitListExpr>(n->getInitializer())) {
          const auto* count = dyn_cast<IntegerLiteral>((*n->getArraySize())->IgnoreParenImpCasts());
          if (!count || !list->getNumInits() || count->getValue() != list->getNumInits() ||
              !n->getOperatorDelete() || list->hasArrayFiller()) return false;
          for (const Expr* item : list->inits()) {
            const auto* element = dyn_cast<CXXConstructExpr>(item->IgnoreParenImpCasts());
            if (!element || !element->getConstructor()->isUserProvided() || !object(t, element))
              return false;
          }
          return true;
        }
        const auto* ctor = dyn_cast_or_null<CXXConstructExpr>(n->getInitializer());
        return ctor && !ctor->getNumArgs() && ctor->getConstructor()->isUserProvided() &&
               n->getOperatorDelete() && object(t, ctor);
      }
      const auto* init = dyn_cast_or_null<InitListExpr>(n->getInitializer());
      return scalar(t) && init && !init->getNumInits();
    }
    return scalar(t) ? value(n->getInitializer()) : object(t, n->getInitializer());
  }

  const Expr* factory(const FunctionDecl& f, unsigned depth = 0) const {
    if (depth == 16) return nullptr;
    if (isa<CXXMethodDecl>(f) || f.isTemplated() || f.isVariadic() || !f.getReturnType()->isPointerType())
      return nullptr;
    for (const auto* p : f.parameters())
      if (!scalar(p->getType())) return nullptr;
    const auto* block = dyn_cast_or_null<CompoundStmt>(f.getBody());
    if (!block || block->size() != 1) return nullptr;
    const auto* ret = dyn_cast<ReturnStmt>(block->body_front());
    if (!ret || !ret->getRetValue()) return nullptr;
    const auto* result = ret->getRetValue()->IgnoreParenImpCasts();
    if (const auto* next = dyn_cast<CallExpr>(result)) {
      if (!next->getDirectCallee() ||
          !fd.getASTContext().hasSameType(next->getType(), f.getReturnType())) return nullptr;
      for (const auto* arg : next->arguments())
        if (!value(arg)) return nullptr;
      return factory(*next->getDirectCallee(), depth + 1) ? result : nullptr;
    }
    return allocation(dyn_cast<CXXNewExpr>(result), f.getReturnType()) ? result : nullptr;
  }

  std::optional<std::string> body(const CompoundStmt* block, const Expr* init) {
    nodes.insert(init);
    bool fallsThrough = true;
    for (auto it = block->body_begin() + 1; it != block->body_end(); ++it)
      if (auto why = statement(*it, fallsThrough)) return why;
    return {};
  }
};
}  // namespace

OwnershipFacts::OwnershipFacts(const FunctionDecl& fd) {
  reset_ = resetFunction(fd, failure);
  if (reset_ || failure) return;
  if (isa<CXXMethodDecl>(fd) || fd.isTemplated()) return;
  if (fd.getReturnType()->isPointerType()) {
    Check shape{fd, nullptr, nodes_};
    if (const auto* result = shape.factory(fd)) {
      if (const auto* call = dyn_cast<CallExpr>(result)) callees_.insert(call->getDirectCallee());
      produces_ = true;
      acquisition_ = result;
      nodes_.insert(result);
    }
    return;
  }
  if (!fd.getReturnType()->isVoidType() && !scalar(fd.getReturnType())) return;
  const auto* block = dyn_cast_or_null<CompoundStmt>(fd.getBody());
  if (!block || block->body_empty()) return;
  if (const auto* release = consumer(fd)) {
    if (const auto* call = dyn_cast<CallExpr>(release)) callees_.insert(call->getDirectCallee());
    consumes_ = true;
    nodes_.insert(release);
    return;
  }
  // STN-244: a body of direct transfers, `consume(make(...))` or
  // `consume(new T(v))`, with scalar declarations between them and a final
  // return of a scalar value. Nothing is live between the statements.
  {
    Check shape{fd, nullptr, nodes_};
    std::set<const FunctionDecl*> calls;
    std::set<const Stmt*> allocations;
    bool any = false, shaped = true;
    for (auto it = block->body_begin(); shaped && it != block->body_end(); ++it) {
      const Stmt* s = *it;
      if (const auto* v = declaration(s); v && scalar(v->getType()) && shape.value(v->getInit())) continue;
      if (const auto* ret = dyn_cast<ReturnStmt>(s); ret && it + 1 == block->body_end()) {
        shaped = !ret->getRetValue() || shape.value(ret->getRetValue());
        continue;
      }
      const auto* call = dyn_cast<CallExpr>(s);
      if (!call || !call->getDirectCallee() || !consumer(*call->getDirectCallee())) {
        shaped = false;
        break;
      }
      const Expr* given = call->getArg(0)->IgnoreParenImpCasts();
      if (const auto* argument = dyn_cast<CallExpr>(given);
          argument && argument->getDirectCallee() && shape.factory(*argument->getDirectCallee())) {
        for (const auto* arg : argument->arguments())
          if (!shape.value(arg)) shaped = false;
        calls.insert(argument->getDirectCallee());
      } else if (const auto* n = dyn_cast<CXXNewExpr>(given);
                 n && !n->isArray() &&
                 shape.allocation(n, call->getDirectCallee()->getParamDecl(0)->getType())) {
        allocations.insert(n);
      } else {
        shaped = false;
        break;
      }
      // A sibling may run after the allocation but before the callee takes over.
      if (call->getNumArgs() == 2 && !shape.value(call->getArg(1))) {
        failure = "local ownership: argument may throw before transfer";
        lifetime = true;  // the allocation would leak
        return;
      }
      calls.insert(call->getDirectCallee());
      any = true;
    }
    if (shaped && any) {
      callees_.insert(calls.begin(), calls.end());
      nodes_.insert(allocations.begin(), allocations.end());
      return;
    }
  }
  // The enclosing scope can hold scalar values only. No pointer or loan
  // from one iteration can reach the next through these declarations.
  const auto* outer = block;
  auto site = outer->body_begin();
  auto scalarDeclaration = [](const Stmt* s, const Check& check) {
    const auto* v = declaration(s);
    return v && scalar(v->getType()) && check.value(v->getInit());
  };
  Check prefix{fd, nullptr, nodes_};
  while (site != outer->body_end() && scalarDeclaration(*site, prefix)) ++site;
  if (site == outer->body_end()) return;
  const auto* first = *site;
  const bool loop = isa<ForStmt, WhileStmt>(first);
  if (!loop && site != outer->body_begin()) return;
  if (loop) {
    const Stmt* inner = isa<ForStmt>(first) ? cast<ForStmt>(first)->getBody() : cast<WhileStmt>(first)->getBody();
    block = dyn_cast<CompoundStmt>(inner);
    if (!block || block->body_empty()) return;
  }
  const auto* owner = declaration(block->body_front());
  if (!owner) return;
  const auto* init = owner->getInit()->IgnoreParenImpCasts();
  Check check{fd, owner, nodes_, loop, &callees_, &lends_};
  if (loop && !check.loopHeader(first)) return;
  if (const auto* n = dyn_cast<CXXNewExpr>(init)) {
    if (!check.allocation(n, owner->getType())) {
      if (!n->isArray() && !Check::safeDestructor(n->getAllocatedType())) {
        failure = "local ownership: requires a nonthrowing destructor";
        return;
      }
      failure = n->isArray()
                    ? "local ownership: array requires checked elements without stored loans and a nonthrowing destructor"
                    : "local ownership: requires initialized scalar or simple value object and ordinary global new";
      return;
    }
  } else if (const auto* call = dyn_cast<CallExpr>(init);
             call && call->getDirectCallee() && owner->getType()->isPointerType() &&
             check.factory(*call->getDirectCallee()) &&
             fd.getASTContext().hasSameUnqualifiedType(call->getType()->getPointeeType(),
                                                       owner->getType()->getPointeeType())) {
    for (const auto* arg : call->arguments())
      if (!check.value(arg)) return;
    callees_.insert(call->getDirectCallee());
  } else {
    return;
  }
  if (loop) {
    for (auto it = site + 1; it != outer->body_end(); ++it) {
      if (scalarDeclaration(*it, check)) continue;
      const auto* ret = dyn_cast<ReturnStmt>(*it);
      if (ret && it + 1 == outer->body_end() &&
          (!ret->getRetValue() || check.value(ret->getRetValue()))) continue;
      failure = "local ownership: expected scalar declarations or a final return after the loop";
      return;
    }
  }
  if (auto why = check.body(block, init)) {
    nodes_.clear();
    lends_.clear();
    failure = "local ownership: " + *why;
    lifetime = why->starts_with(kOverwrite) || why->starts_with(kWrongRelease);
  } else {
    acquisition_ = init;
    owner_ = owner;
    for (const Stmt* node : nodes_)
      if (const auto* d = dyn_cast<CXXDeleteExpr>(node))
        deleteOperands_.insert(d->getArgument()->IgnoreParenImpCasts());
  }
}

}  // namespace pork
