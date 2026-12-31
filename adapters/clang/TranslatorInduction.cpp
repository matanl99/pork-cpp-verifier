// The translation to C: induction over loops (SLV-125), its step contracts
// and the counting of parts and fields.
#include "LibraryOrigin.hpp"
#include "Translator.hpp"
#include "Lookup.hpp"

using namespace clang;

namespace pork::ctranslate {

namespace {
// SLV-125: what a failed PORK_LOOP_INVARIANT says.
constexpr const char* loopInvariantKept = "loop invariant: PORK_LOOP_INVARIANT holds at the start of every round";
}  // namespace

// The part `data.subspan(k).first<M>()` or `data.subspan(k, M)`: data in it.
const DeclRefExpr* Translator::inductionPart(const Expr* e, const VarDecl& k, uint64_t m) const {
  auto args = [](const CXXMemberCallExpr& c) {
    std::vector<const Expr*> out;
    for (const Expr* a : c.arguments())
      if (!isa<CXXDefaultArgExpr>(a)) out.push_back(a);
    return out;
  };
  auto named = [](const CXXMemberCallExpr* c, llvm::StringRef n) {
    return c != nullptr && c->getMethodDecl() != nullptr && c->getMethodDecl()->getDeclName().isIdentifier() &&
           c->getMethodDecl()->getName() == n && silverSpanSpec(c->getObjectType()) != nullptr;
  };
  auto isM = [&](const Expr* a) {
    auto v = a->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
    return v && !v->isNegative() && v->getZExtValue() == m;
  };
  const auto* call = dyn_cast<CXXMemberCallExpr>(stripped(e));
  const CXXMemberCallExpr* sub = nullptr;
  if (named(call, "first") && args(*call).empty()) {
    const TemplateArgumentList* ta = call->getMethodDecl()->getTemplateSpecializationArgs();
    if (ta == nullptr || ta->size() != 1 || ta->get(0).getKind() != TemplateArgument::Integral ||
        ta->get(0).getAsIntegral().getZExtValue() != m)
      return nullptr;
    sub = dyn_cast<CXXMemberCallExpr>(stripped(call->getImplicitObjectArgument()));
    if (!named(sub, "subspan") || args(*sub).size() != 1) return nullptr;
  } else if (named(call, "subspan") && args(*call).size() == 2 && isM(args(*call)[1])) {
    sub = call;
  } else {
    return nullptr;
  }
  if (sub->getMethodDecl()->getTemplateSpecializationArgs() != nullptr || refTo(args(*sub)[0], &k) == nullptr)
    return nullptr;
  const auto* d = dyn_cast<DeclRefExpr>(sub->getImplicitObjectArgument()->IgnoreParenImpCasts());
  return d != nullptr && silverSpanParam(d) != nullptr ? d : nullptr;
}

// SLV-125: a part `s.subspan(e).first<M>()` or `s.subspan(e, M)` of a
// std::span parameter s of dynamic extent, at a position e without side
// effects (`w.pos`): s in it. The subspan and first check e and M against
// s's size in the round.
const DeclRefExpr* Translator::positionPart(const Expr* e, const Expr** offset, uint64_t* count) const {
  auto args = [](const CXXMemberCallExpr& c) {
    std::vector<const Expr*> out;
    for (const Expr* a : c.arguments())
      if (!isa<CXXDefaultArgExpr>(a)) out.push_back(a);
    return out;
  };
  auto named = [](const CXXMemberCallExpr* c, llvm::StringRef n) {
    return c != nullptr && c->getMethodDecl() != nullptr && c->getMethodDecl()->getDeclName().isIdentifier() &&
           c->getMethodDecl()->getName() == n && silverSpanSpec(c->getObjectType()) != nullptr;
  };
  const auto* call = dyn_cast<CXXMemberCallExpr>(stripped(e));
  const CXXMemberCallExpr* sub = nullptr;
  uint64_t m = 0;
  if (named(call, "first") && args(*call).empty() && call->getMethodDecl()->getTemplateSpecializationArgs() != nullptr) {
    const TemplateArgumentList* ta = call->getMethodDecl()->getTemplateSpecializationArgs();
    if (ta->size() != 1 || ta->get(0).getKind() != TemplateArgument::Integral) return nullptr;
    m = ta->get(0).getAsIntegral().getZExtValue();
    sub = dyn_cast<CXXMemberCallExpr>(stripped(call->getImplicitObjectArgument()));
    if (!named(sub, "subspan") || args(*sub).size() != 1) return nullptr;
  } else if (named(call, "subspan") && args(*call).size() == 2) {
    auto v = args(*call)[1]->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
    if (!v || v->isNegative()) return nullptr;
    m = v->getZExtValue();
    sub = call;
  } else {
    return nullptr;
  }
  if (sub->getMethodDecl()->getTemplateSpecializationArgs() != nullptr || args(*sub)[0]->HasSideEffects(ctx_))
    return nullptr;
  const auto* d = dyn_cast<DeclRefExpr>(sub->getImplicitObjectArgument()->IgnoreParenImpCasts());
  const auto* p = d != nullptr ? dyn_cast<ParmVarDecl>(d->getDecl()) : nullptr;
  const auto* spec = p != nullptr ? silverSpanSpec(p->getType().getNonReferenceType()) : nullptr;
  if (p == nullptr || p->getDeclContext() != &fd_ || p->getType()->isReferenceType() || spec == nullptr ||
      spanExtent(*spec))
    return nullptr;
  if (offset != nullptr) *offset = args(*sub)[0];
  if (count != nullptr) *count = m;
  return d;
}

// SLV-125: at a jump, the part of the other span is within it: the round
// before checked it (the invariant's check evaluates the next round's
// arguments), the first round checks it at the call.
Text Translator::otherPartFits(const Induction& ind) {
  if (ind.otherPart == nullptr) return std::string();
  TRY(s, expr(ind.otherPart));
  TRY(off, expr(ind.otherOffset));
  std::string m = std::to_string(ind.otherCount) + "ul";
  return "  __CPROVER_assume((" + off + ") <= (" + s + ").size && " + m + " <= (" + s + ").size - (" + off + "));\n";
}

// A container whose size() a loop may run up to.
bool Translator::sizedContainer(QualType t) const {
  t = t.getNonReferenceType().getCanonicalType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  return rd != nullptr && (silverSpanSpec(t) != nullptr || viewSpec(t) != nullptr || stdArraySpec(t) != nullptr ||
                           vectorSpec(rd) != nullptr || stringSpec(rd) != nullptr || dequeSpec(rd) != nullptr);
}

// The counter declared with a constant: `std::size_t k = K0;`.
const VarDecl* Translator::counterDecl(const Stmt* s) const {
  const auto* ds = dyn_cast_or_null<DeclStmt>(s);
  if (ds == nullptr || !ds->isSingleDecl()) return nullptr;
  const auto* k = dyn_cast<VarDecl>(ds->getSingleDecl());
  if (k == nullptr || k->getInit() == nullptr || k->getType().isVolatileQualified() ||
      k->getType()->isReferenceType() || !k->getInit()->getIntegerConstantExpr(ctx_))
    return nullptr;
  return k;
}

// The step of the counter: `k += M`, `k = k + M`, `++k` or `k++` (M = 1).
std::optional<std::uint64_t> Translator::counterStep(const Expr* inc, const VarDecl& k) const {
  if (inc == nullptr) return std::nullopt;
  inc = inc->IgnoreParens();
  if (const auto* u = dyn_cast<UnaryOperator>(inc))
    return u->isIncrementOp() && refTo(u->getSubExpr(), &k) != nullptr ? std::optional<std::uint64_t>(1)
                                                                        : std::nullopt;
  const Expr* m = nullptr;
  if (const auto* ca = dyn_cast<CompoundAssignOperator>(inc); ca != nullptr && ca->getOpcode() == BO_AddAssign &&
                                                              refTo(ca->getLHS(), &k) != nullptr) {
    m = ca->getRHS();
  } else if (const auto* a = dyn_cast<BinaryOperator>(inc); a != nullptr && a->getOpcode() == BO_Assign &&
                                                            refTo(a->getLHS(), &k) != nullptr) {
    const auto* sum = dyn_cast<BinaryOperator>(a->getRHS()->IgnoreParenImpCasts());
    if (sum == nullptr || sum->getOpcode() != BO_Add || refTo(sum->getLHS(), &k) == nullptr) return std::nullopt;
    m = sum->getRHS();
  }
  if (m == nullptr) return std::nullopt;
  auto v = m->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
  if (!v || v->isNegative() || v->isZero()) return std::nullopt;
  return v->getZExtValue();
}

std::optional<Translator::Induction> Translator::induction(const ForStmt& f) const {
  const VarDecl* k = counterDecl(f.getInit());
  if (f.getInc() == nullptr) {
    // SLV-125: `for (std::size_t k = E; k-- > 0;)`
    const auto* ds = dyn_cast_or_null<DeclStmt>(f.getInit());
    const auto* d = ds != nullptr && ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
    if (d == nullptr) return std::nullopt;
    Induction ind;
    ind.init = f.getInit();
    ind.round = f.getBody();
    if (!countedDown(ind, *d, f.getCond())) return std::nullopt;
    return ind;
  }
  // SLV-125: `std::size_t k = K0; for (; <condition>; <step of k>)`, the
  // declaration right before the loop, as in the while form: k lives on
  // after the loop with the value it ends with.
  // SLV-125: `for (T k = E; k > 0; --k)` with a round of statements
  if (k == nullptr && f.getInit() != nullptr) {
    const auto* ds = dyn_cast<DeclStmt>(f.getInit());
    const auto* d = ds != nullptr && ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
    if (d == nullptr) return std::nullopt;
    Induction ind;
    ind.init = f.getInit();
    ind.round = f.getBody();
    if (!countdownRound(ind, *d, f.getCond(), f.getInc())) return std::nullopt;
    return ind;
  }
  if (k == nullptr && f.getInit() == nullptr) {
    DynTypedNodeList ps = ctx_.getParentMapContext().getParents(f);
    const auto* outer = ps.size() == 1 ? ps[0].get<CompoundStmt>() : nullptr;
    if (outer == nullptr) return std::nullopt;
    const Stmt* before = nullptr;
    for (const Stmt* c : outer->body()) {
      if (c == &f) break;
      before = c;
    }
    k = counterDecl(before);
  }
  if (k == nullptr) return std::nullopt;
  Induction ind;
  ind.init = f.getInit();
  ind.round = f.getBody();
  if (!counted(ind, *k, f.getCond(), f.getInc())) return std::nullopt;
  return ind;
}

// SLV-125: `std::size_t k = K0; while (<condition>) { <round> <step of k> }`,
// the declaration right before the loop, the condition and the step as in a
// for loop. k lives on after the loop, with the value it ends with.
// SLV-154: `while (in >> x) <round>` (or std::getline, a chain of
// several targets), the read as SLV-152 translates it, with the round of
// SLV-125. Every target is a local that the round passes to the step by
// value or const&, and the step's precondition reads none of those
// parameters: the invariant, the precondition, then holds whatever the
// next read gives.
std::optional<Translator::Induction> Translator::inputInduction(const WhileStmt& w) const {
  std::optional<InputExpr> in = inputExpr(w.getCond());
  if (!in) return std::nullopt;
  const Expr* top = w.getCond()->IgnoreParenImpCasts();
  if (const auto* ew = dyn_cast<ExprWithCleanups>(top)) top = ew->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(top); oc != nullptr && oc->getOperator() == OO_Exclaim)
    return std::nullopt;
  if (in->stream != "std::cin" && in->stream != "std::istream&" && in->stream != "std::ifstream" &&
      in->stream != "std::istringstream")
    return std::nullopt;
  Induction ind;
  ind.round = w.getBody();
  ind.input = w.getCond();
  if (!inductionRound(ind.round, ind)) return std::nullopt;
  for (const Expr* t : in->targets) {
    const Expr* x = t->IgnoreParenImpCasts();
    const auto* d = dyn_cast<DeclRefExpr>(x);
    if (d != nullptr && isa<FunctionDecl>(d->getDecl())) continue;  // a manipulator
    const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    if (v == nullptr || !v->hasLocalStorage() || v->getType()->isReferenceType() || v == ind.state) return std::nullopt;
    for (const Expr* wr : ind.written)
      if (refTo(wr, v) != nullptr) return std::nullopt;
    for (unsigned i = 0; i < ind.call->getNumArgs(); ++i)
      if (refTo(ind.call->getArg(i), v) != nullptr && ind.contract->preconditionReads.contains(i)) return std::nullopt;
    ind.inputTargets.push_back(v);
  }
  if (ind.inputTargets.empty()) return std::nullopt;
  return ind;
}

// SLV-156: a loop that reads until the input ends whose round is any
// statements: a command loop that picks a step by what it read, reads
// more, writes, or returns. What the round writes outside itself is the
// state, locals of the function (searchRound collects them); the steps
// are the calls of functions with a contract (SLV-125) that are given a
// state variable, and the conjunction of their preconditions is the
// invariant. A precondition shall read only variables declared outside
// the round, which keep their values from round to round unless they are
// state.
std::optional<Translator::RoundsInduction> Translator::roundsInduction(const WhileStmt& w) const {
  std::optional<InputExpr> in = inputExpr(w.getCond());
  if (!in || (in->stream != "std::cin" && in->stream != "std::istream&" && in->stream != "std::ifstream" &&
              in->stream != "std::istringstream"))
    return std::nullopt;
  const Expr* top = w.getCond()->IgnoreParenImpCasts();
  if (const auto* ew = dyn_cast<ExprWithCleanups>(top)) top = ew->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(top); oc != nullptr && oc->getOperator() == OO_Exclaim)
    return std::nullopt;
  RoundsInduction r;
  r.input = w.getCond();
  r.round = w.getBody();
  for (const Expr* t : in->targets) {
    const auto* d = dyn_cast<DeclRefExpr>(t->IgnoreParenImpCasts());
    if (d != nullptr && isa<FunctionDecl>(d->getDecl())) continue;  // a manipulator
    const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    if (v == nullptr || !v->hasLocalStorage() || v->getType()->isReferenceType() || pointers_.contains(v))
      return std::nullopt;
    r.targets.push_back(v);
  }
  if (r.targets.empty()) return std::nullopt;
  // A continue of this loop would leave the proof's one round.
  std::function<bool(const Stmt*, bool)> continues = [&](const Stmt* s, bool inner) -> bool {
    if (s == nullptr) return false;
    if (isa<ContinueStmt>(s)) return !inner;
    bool loop = isa<ForStmt, WhileStmt, DoStmt, CXXForRangeStmt>(s);
    for (const Stmt* c : s->children())
      if (continues(c, inner || loop)) return true;
    return false;
  };
  if (continues(w.getBody(), false)) return std::nullopt;
  std::set<const VarDecl*> written;
  if (!searchRound(w.getBody(), nullptr, &written)) return std::nullopt;
  for (const VarDecl* v : written)
    if (v->isStaticLocal() || pointers_.contains(v)) return std::nullopt;
  r.state.assign(written.begin(), written.end());
  std::ranges::sort(r.state, [](const VarDecl* a, const VarDecl* b) {
    return a->getLocation().getRawEncoding() < b->getLocation().getRawEncoding();
  });
  bool refused = false;
  r.steps = roundSteps(w.getBody(), r.state, &refused);
  if (refused || r.steps.empty()) return std::nullopt;
  return r;
}

std::vector<const CallExpr*> Translator::roundSteps(const Stmt* round, const std::vector<const VarDecl*>& state,
                                                    bool* refused) const {
  std::vector<const CallExpr*> out;
  // The variables declared in the round: not readable before it.
  std::set<const VarDecl*> inRound;
  std::function<void(const Stmt*)> declared = [&](const Stmt* s) {
    if (s == nullptr) return;
    if (const auto* ds = dyn_cast<DeclStmt>(s))
      for (const Decl* d : ds->decls())
        if (const auto* v = dyn_cast<VarDecl>(d)) inRound.insert(v);
    for (const Stmt* c : s->children()) declared(c);
  };
  declared(round);
  bool ok = true;
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    if (s == nullptr || !ok || isa<LambdaExpr>(s)) return;
    for (const Stmt* c : s->children()) walk(c);
    const auto* c = dyn_cast<CallExpr>(s);
    if (c == nullptr || isa<CXXOperatorCallExpr, CXXMemberCallExpr>(c)) return;
    const FunctionDecl* fn = c->getDirectCallee();
    if (fn == nullptr || isa<CXXMethodDecl>(fn) || isTrustedCallee(*fn)) return;
    bool given = false;
    for (const Expr* a : c->arguments())
      for (const VarDecl* v : state)
        if (refTo(a, v) != nullptr) given = true;
    if (!given) return;
    // A function without a contract is translated as any call: not a step.
    const StepContract* contract = stepContract(*fn);
    if (contract == nullptr || fn->isVariadic() || c->getNumArgs() != fn->getNumParams()) return;
    for (unsigned i : contract->preconditionReads) {
      const auto* d = i < c->getNumArgs() ? dyn_cast<DeclRefExpr>(stripped(c->getArg(i))) : nullptr;
      const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
      if (v == nullptr || inRound.contains(v) || !v->hasLocalStorage() || pointers_.contains(v)) {
        ok = false;
        return;
      }
    }
    out.push_back(c);
  };
  walk(round);
  if (refused != nullptr) *refused = !ok;
  return ok ? out : std::vector<const CallExpr*>{};
}


std::optional<Translator::Induction> Translator::induction(const WhileStmt& w) const {
  if (w.getConditionVariable() != nullptr) return std::nullopt;
  if (std::optional<Induction> ind = inputInduction(w)) return ind;
  // SLV-125: `std::size_t k = E; while (k-- > 0) <round>`
  if (const auto* c = dyn_cast_or_null<BinaryOperator>(w.getCond()->IgnoreParenImpCasts());
      c != nullptr && isa<UnaryOperator>(c->getLHS()->IgnoreParenImpCasts()) &&
      cast<UnaryOperator>(c->getLHS()->IgnoreParenImpCasts())->getOpcode() == UO_PostDec) {
    DynTypedNodeList ps = ctx_.getParentMapContext().getParents(w);
    const auto* outer = ps.size() == 1 ? ps[0].get<CompoundStmt>() : nullptr;
    if (outer == nullptr) return std::nullopt;
    const Stmt* before = nullptr;
    for (const Stmt* s : outer->body()) {
      if (s == &w) break;
      before = s;
    }
    const auto* ds = dyn_cast_or_null<DeclStmt>(before);
    const auto* d = ds != nullptr && ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
    if (d == nullptr) return std::nullopt;
    Induction ind;
    ind.round = w.getBody();
    if (const auto* body = dyn_cast<CompoundStmt>(ind.round); body != nullptr && body->size() == 1)
      ind.round = body->body_front();
    if (!countedDown(ind, *d, w.getCond())) return std::nullopt;
    return ind;
  }
  const auto* body = dyn_cast<CompoundStmt>(w.getBody());
  if (body == nullptr || body->size() != 2) return std::nullopt;
  DynTypedNodeList ps = ctx_.getParentMapContext().getParents(w);
  const auto* outer = ps.size() == 1 ? ps[0].get<CompoundStmt>() : nullptr;
  if (outer == nullptr) return std::nullopt;
  const Stmt* before = nullptr;
  for (const Stmt* c : outer->body()) {
    if (c == &w) break;
    before = c;
  }
  const VarDecl* k = counterDecl(before);
  const auto* inc = dyn_cast<Expr>(body->body_back());
  if (inc == nullptr) return std::nullopt;
  Induction ind;
  ind.round = body->body_front();
  ind.incStmt = body->body_back();
  if (k == nullptr) {
    // SLV-125: `T k = E; while (k > 0) { <round> --k; }`
    const auto* ds = dyn_cast_or_null<DeclStmt>(before);
    const auto* d = ds != nullptr && ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
    if (d == nullptr || !countdownRound(ind, *d, w.getCond(), inc)) return std::nullopt;
    return ind;
  }
  if (!counted(ind, *k, w.getCond(), inc)) return std::nullopt;
  return ind;
}

// SLV-125: `k = K0; do { <round> <step of k>; } while (k < E);` (also
// k + C <= E, and k != E or E - k > 0 of the for loop), or the countdown
// `k = E; do { <round> --k; } while (k > 0);`, the declaration of k right
// before the loop and a round of statements (no step with PORK_POST).
std::optional<Translator::Induction> Translator::induction(const DoStmt& d) const {
  const auto* body = dyn_cast<CompoundStmt>(d.getBody());
  if (body == nullptr || body->size() != 2) return std::nullopt;
  DynTypedNodeList ps = ctx_.getParentMapContext().getParents(d);
  const auto* outer = ps.size() == 1 ? ps[0].get<CompoundStmt>() : nullptr;
  if (outer == nullptr) return std::nullopt;
  const Stmt* before = nullptr;
  for (const Stmt* c : outer->body()) {
    if (c == &d) break;
    before = c;
  }
  const VarDecl* k = counterDecl(before);
  const auto* inc = dyn_cast<Expr>(body->body_back());
  if (inc == nullptr) return std::nullopt;
  Induction ind;
  ind.round = body->body_front();
  ind.incStmt = body->body_back();
  if (k == nullptr) {
    // `T k = E; do { <round> --k; } while (k > 0);`
    const auto* ds = dyn_cast_or_null<DeclStmt>(before);
    const auto* v = ds != nullptr && ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
    if (v == nullptr || !countdownRound(ind, *v, d.getCond(), inc)) return std::nullopt;
  } else if (!counted(ind, *k, d.getCond(), inc) || !ind.generic) {
    return std::nullopt;
  }
  ind.doWhile = true;
  return ind;
}

// SLV-125: a loop down, `k-- > 0` (or `k-- != 0`) with k a std::size_t
// declared with E: the rounds run with k = E - 1, ..., 0. E is read once,
// before the first round, so the round may change what it was read from;
// the invariant (step's precondition) carries what a round needs.
bool Translator::countedDown(Induction& ind, const VarDecl& k, const Expr* condition) const {
  if (k.getInit() == nullptr || k.getType().isVolatileQualified() || k.getType()->isReferenceType() ||
      !ctx_.hasSameUnqualifiedType(k.getType(), ctx_.getSizeType()) || !k.hasLocalStorage())
    return false;
  const auto* cond = dyn_cast_or_null<BinaryOperator>(condition ? condition->IgnoreParenImpCasts() : nullptr);
  if (cond == nullptr || (cond->getOpcode() != BO_GT && cond->getOpcode() != BO_NE)) return false;
  const auto* dec = dyn_cast<UnaryOperator>(cond->getLHS()->IgnoreParenImpCasts());
  auto zero = cond->getRHS()->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
  if (dec == nullptr || dec->getOpcode() != UO_PostDec || refTo(dec->getSubExpr(), &k) == nullptr || !zero ||
      !zero->isZero())
    return false;
  // E: a bound of the forms of a fixed bound (no call with effects); that
  // the round writes its variables does not matter, it is read once.
  Induction probe;
  if (!fixedBound(k.getInit(), k, probe)) return false;
  ind.counter = &k;
  ind.cond = condition;
  ind.inc = nullptr;
  ind.bound = k.getInit();
  ind.width = 1;
  ind.backward = true;
  return inductionRound(ind.round, ind) && ind.partData == nullptr;
}

// SLV-125: `for (T k = E; k > 0; --k)` (or k--), T a std::size_t or a
// signed type (int, long, long long) that E has too, and a round of
// statements: the rounds run with k = E down to 1, so --k neither wraps
// nor overflows (a negative E runs none).
bool Translator::countdownRound(Induction& ind, const VarDecl& k, const Expr* condition,
                                const Expr* decrement) const {
  if (k.getInit() == nullptr || k.getType().isVolatileQualified() || k.getType()->isReferenceType() ||
      !k.hasLocalStorage() || condition == nullptr || decrement == nullptr)
    return false;
  QualType kt = k.getType().getUnqualifiedType();
  const bool isSigned =
      ctx_.hasSameType(kt, ctx_.IntTy) || ctx_.hasSameType(kt, ctx_.LongTy) || ctx_.hasSameType(kt, ctx_.LongLongTy);
  if (!isSigned && !ctx_.hasSameType(kt, ctx_.getSizeType())) return false;
  if (!ctx_.hasSameUnqualifiedType(k.getInit()->IgnoreParenImpCasts()->getType(), kt)) return false;
  const auto* cond = dyn_cast<BinaryOperator>(condition->IgnoreParenImpCasts());
  if (cond == nullptr || cond->getOpcode() != BO_GT || refTo(cond->getLHS(), &k) == nullptr) return false;
  auto zero = cond->getRHS()->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
  const auto* dec = dyn_cast<UnaryOperator>(decrement->IgnoreParens());
  if (!zero || !zero->isZero() || dec == nullptr || !dec->isDecrementOp() || refTo(dec->getSubExpr(), &k) == nullptr)
    return false;
  if (!fixedBound(k.getInit(), k, ind)) return false;
  ind.counter = &k;
  ind.cond = condition;
  ind.inc = decrement;
  ind.bound = k.getInit();
  ind.width = 1;
  ind.countdown = true;
  ind.signedCounter = isSigned;
  return genericRound(ind, k);
}

// The condition, the step of k and the round of a counted loop.
bool Translator::counted(Induction& ind, const VarDecl& kd, const Expr* condition, const Expr* increment) const {
  const VarDecl* k = &kd;
  ind.counter = k;
  ind.cond = condition;
  ind.inc = increment;
  // k + C <= E or k < E: E data.size() with k of the type of size(), or
  // a fixed bound with k a std::size_t. Further conjuncts `&& k < F` (or
  // k <= F) with F a fixed bound end the loop earlier: the condition is
  // assumed and checked whole, so a round after a jump has them too.
  const Expr* first = condition ? condition->IgnoreParenImpCasts() : nullptr;
  std::vector<const Expr*> earlier;
  while (const auto* a = dyn_cast_or_null<BinaryOperator>(first)) {
    if (a->getOpcode() != BO_LAnd) break;
    earlier.push_back(a->getRHS());
    first = a->getLHS()->IgnoreParenImpCasts();
  }
  for (const Expr* e : earlier) {
    const auto* b = dyn_cast<BinaryOperator>(e->IgnoreParenImpCasts());
    if (b == nullptr || (b->getOpcode() != BO_LT && b->getOpcode() != BO_LE) || refTo(b->getLHS(), k) == nullptr ||
        !ctx_.hasSameUnqualifiedType(k->getType(), ctx_.getSizeType()) ||
        !ctx_.hasSameUnqualifiedType(b->getRHS()->getType(), ctx_.getSizeType()) || !fixedBound(b->getRHS(), *k, ind))
      return false;
  }
  const auto* cond = dyn_cast_or_null<BinaryOperator>(first);
  if (cond == nullptr) return false;
  if (cond->getOpcode() == BO_LE) {
    const auto* sum = dyn_cast<BinaryOperator>(cond->getLHS()->IgnoreParenImpCasts());
    if (sum == nullptr || sum->getOpcode() != BO_Add || refTo(sum->getLHS(), k) == nullptr) return false;
    auto m = sum->getRHS()->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
    if (!m || m->isNegative() || m->isZero()) return false;
    ind.margin = m->getZExtValue();
    ind.fits = true;
  } else if (cond->getOpcode() == BO_NE && earlier.empty() && refTo(cond->getLHS(), k) != nullptr) {
    ind.notEqual = true;
  } else if (const auto* sub = dyn_cast<BinaryOperator>(cond->getLHS()->IgnoreParenImpCasts());
             cond->getOpcode() == BO_GT && earlier.empty() && sub != nullptr && sub->getOpcode() == BO_Sub &&
             refTo(sub->getRHS(), k) != nullptr) {
    auto zero = cond->getRHS()->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
    if (!zero || !zero->isZero()) return false;
    ind.difference = true;
  } else if (cond->getOpcode() != BO_LT || refTo(cond->getLHS(), k) == nullptr) {
    return false;
  }
  // E: the right of k < E, or the left of E - k > 0
  const Expr* limit = ind.difference ? cast<BinaryOperator>(cond->getLHS()->IgnoreParenImpCasts())->getLHS()
                                     : cond->getRHS();
  ind.size = dyn_cast<CXXMemberCallExpr>(limit->IgnoreParenImpCasts());
  const auto* dataRef = ind.size != nullptr && ind.size->getNumArgs() == 0 && ind.size->getMethodDecl() != nullptr &&
                                memberName(*ind.size->getMethodDecl()) == "size" &&
                                sizedContainer(ind.size->getObjectType())
                            ? dyn_cast<DeclRefExpr>(ind.size->getImplicitObjectArgument()->IgnoreParenImpCasts())
                            : nullptr;
  ind.data = dataRef != nullptr ? dyn_cast<VarDecl>(dataRef->getDecl()) : nullptr;
  if (ind.data != nullptr && ind.data->hasLocalStorage() && ctx_.hasSameUnqualifiedType(k->getType(), ind.size->getType())) {
    ind.bound = ind.size;
  } else {
    // A fixed bound: the round cannot change it (checked with the round).
    ind.size = nullptr;
    ind.data = nullptr;
    QualType kt = k->getType().getUnqualifiedType();
    ind.signedCounter = (cond->getOpcode() == BO_LT || ind.difference) && earlier.empty() &&
                        (ctx_.hasSameType(kt, ctx_.IntTy) || ctx_.hasSameType(kt, ctx_.LongTy) ||
                         ctx_.hasSameType(kt, ctx_.LongLongTy)) &&
                        ctx_.hasSameUnqualifiedType(limit->getType(), kt);
    QualType bt = ind.signedCounter ? kt : ctx_.getSizeType();
    if (!ctx_.hasSameUnqualifiedType(k->getType(), bt) || !ctx_.hasSameUnqualifiedType(limit->getType(), bt) ||
        !fixedBound(limit, *k, ind))
      return false;
    ind.bound = limit;
  }
  std::optional<std::uint64_t> step = counterStep(increment, *k);
  if (!step) return false;
  ind.width = *step;
  if (Induction before = ind; ind.notEqual || ind.difference || ind.signedCounter || !inductionRound(ind.round, ind)) {
    ind = std::move(before);
    if (!genericRound(ind, *k)) return false;
  }
  // k != E is k < E in every round when k is a std::size_t that starts at
  // 0 and steps by 1, and the round writes neither k nor E (genericRound).
  if (ind.notEqual) {
    auto k0 = k->getInit() != nullptr ? k->getInit()->getIntegerConstantExpr(ctx_) : std::nullopt;
    if (!k0 || !k0->isZero() || ind.width != 1 || !ctx_.hasSameUnqualifiedType(k->getType(), ctx_.getSizeType()))
      return false;
  }
  // E - k > 0 is k < E in every round when k starts at 0 and steps by 1:
  // then 0 <= k <= E, so E - k neither wraps nor overflows (a signed E may
  // be negative: E - 0 is E, and the loop does not run).
  if (ind.difference) {
    auto k0 = k->getInit() != nullptr ? k->getInit()->getIntegerConstantExpr(ctx_) : std::nullopt;
    if (!k0 || !k0->isZero() || ind.width != 1) return false;
  }
  // A signed counter starts at a constant of at least 0 and steps by 1.
  if (ind.signedCounter) {
    auto k0 = k->getInit()->getIntegerConstantExpr(ctx_);
    if (!k0 || k0->isNegative() || ind.width != 1) return false;
  }
  // a part of data follows k + M <= size() with M the step
  if (ind.partData != nullptr && ind.margin != ind.width) return false;
  for (const Expr* w : ind.written) {
    std::optional<PathKey> wk = fieldPath(w);
    if (!wk) return false;
    for (const VarDecl* v : ind.boundVars)
      if (wk->overlaps(PathKey{v, {}})) return false;
    for (const PathKey& b : ind.boundPaths)
      if (wk->overlaps(b)) return false;
  }
  for (const VarDecl* v : ind.boundVars)
    if (v == ind.state) return false;
  // a non-const method step writes all of *this, a bound in it too
  for (const PathKey& b : ind.boundPaths)
    if (ind.selfWritten && b.root == nullptr) return false;
  for (const PathKey& b : ind.boundPaths)
    if (ind.state != nullptr && b.overlaps(PathKey{ind.state, {}})) return false;
  return true;
}

bool Translator::PathKey::overlaps(const PathKey& o) const {
  if (root != o.root) return false;
  std::size_t n = std::min(fields.size(), o.fields.size());
  return std::equal(fields.begin(), fields.begin() + static_cast<std::ptrdiff_t>(n), o.fields.begin());
}

// A variable of the function (a local or a parameter), or a chain of fields
// of one (`h.data`) or of *this (`pixels_`, `this->pixels_`). Not through a
// reference field, a pointer or a mutable field.
std::optional<Translator::PathKey> Translator::fieldPath(const Expr* e) const {
  PathKey key;
  e = e->IgnoreParenImpCasts();
  while (const auto* m = dyn_cast<MemberExpr>(e)) {
    const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
    if (f == nullptr || f->getType()->isReferenceType() || f->isMutable()) return std::nullopt;
    key.fields.insert(key.fields.begin(), f);
    const Expr* base = m->getBase()->IgnoreParenImpCasts();
    if (m->isArrow()) {
      if (!isa<CXXThisExpr>(base)) return std::nullopt;
      return key;
    }
    e = base;
  }
  const auto* d = dyn_cast<DeclRefExpr>(e);
  const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
  if (v == nullptr || !v->hasLocalStorage()) return std::nullopt;
  key.root = v;
  return key;
}

// SLV-125: a bound the round leaves alone: an integer constant, a variable
// of integer type (a local or a parameter, not a reference), x.size() of a
// sized container that is such a variable, and + - * / of these. Not
// std::size(a): its contract gives a new value at every call, so the bound
// would not stay the same from one round to the next.
// The variables go to vars; the caller checks that the round writes none.
bool Translator::fixedBound(const Expr* e, const VarDecl& k, Induction& ind) const {
  std::set<const VarDecl*>& vars = ind.boundVars;
  e = e->IgnoreParenImpCasts();
  if (e->isIntegerConstantExpr(ctx_)) return true;
  auto local = [&](const Expr* x) -> const VarDecl* {
    const auto* d = dyn_cast<DeclRefExpr>(x->IgnoreParenImpCasts());
    const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    if (v == nullptr || v == &k || !v->hasLocalStorage() || v->getType().isVolatileQualified()) return nullptr;
    return v;
  };
  if (const auto* b = dyn_cast<BinaryOperator>(e)) {
    BinaryOperatorKind op = b->getOpcode();
    return (op == BO_Add || op == BO_Sub || op == BO_Mul || op == BO_Div) && fixedBound(b->getLHS(), k, ind) &&
           fixedBound(b->getRHS(), k, ind);
  }
  if (const auto* m = dyn_cast<CXXMemberCallExpr>(e)) {
    if (m->getNumArgs() != 0 || m->getMethodDecl() == nullptr || memberName(*m->getMethodDecl()) != "size" ||
        !sizedContainer(m->getObjectType()))
      return false;
    // a field path (`pixels_.size()`, `h.data.size()`): a std::array's size
    // is its type's; another container's may change when the round writes it
    if (const auto* me = dyn_cast<MemberExpr>(m->getImplicitObjectArgument()->IgnoreParenImpCasts())) {
      std::optional<PathKey> p = fieldPath(me);
      if (!p) return false;
      if (stdArraySpec(m->getObjectType()) == nullptr) ind.boundPaths.push_back(*p);
      return true;
    }
    const VarDecl* v = local(m->getImplicitObjectArgument());
    if (v == nullptr) return false;
    vars.insert(v);
    return true;
  }
  const VarDecl* v = local(e);
  if (v == nullptr || v->getType()->isReferenceType() || !v->getType()->isIntegerType()) return false;
  vars.insert(v);
  return true;
}

// SLV-125: `for (T x : data) <round>` or `for (const T& x : data) <round>`
// over a local variable or parameter: a sequence, span, view or owned
// array. The round passes x to step as a value; there is no counter, so
// step's precondition shall leave the state alone.
std::optional<Translator::Induction> Translator::induction(const CXXForRangeStmt& rf) const {
  Induction ind;
  const VarDecl* x = rf.getLoopVariable();
  if (x == nullptr || x->getType().isVolatileQualified() ||
      (x->getType()->isReferenceType() && !x->getType().getNonReferenceType().isConstQualified()))
    return std::nullopt;
  ind.element = x;
  const Expr* range = rf.getRangeInit()->IgnoreParenImpCasts();
  const auto* dataRef = dyn_cast<DeclRefExpr>(range);
  ind.data = dataRef != nullptr ? dyn_cast<VarDecl>(dataRef->getDecl()) : nullptr;
  // or a field path (`bytes_`, `h.data`): the round may not write it
  std::optional<PathKey> path = isa<MemberExpr>(range) ? fieldPath(range) : std::nullopt;
  if (path) ind.boundPaths.push_back(*path);
  else if (ind.data == nullptr || !ind.data->hasLocalStorage()) return std::nullopt;
  QualType t = range->getType().getNonReferenceType();
  if (ownedArray(t) == nullptr && sequenceSpec(t) == nullptr && silverSpanSpec(t) == nullptr && viewSpec(t) == nullptr)
    return std::nullopt;
  if (!inductionRound(rf.getBody(), ind)) return std::nullopt;
  for (const Expr* w : ind.written) {
    std::optional<PathKey> wk = fieldPath(w);
    if (!wk) return std::nullopt;
    for (const PathKey& b : ind.boundPaths)
      if (wk->overlaps(b)) return std::nullopt;
  }
  for (const PathKey& b : ind.boundPaths)
    if ((ind.selfWritten && b.root == nullptr) || (ind.state != nullptr && b.overlaps(PathKey{ind.state, {}})))
      return std::nullopt;
  return ind;
}

// The round of an induction loop: one call of step, its result assigned to
// the state or tested to leave the loop.
bool Translator::inductionRound(const Stmt* body, Induction& ind) const {
  const VarDecl* k = ind.counter;
  if (const auto* cs = dyn_cast_or_null<CompoundStmt>(body)) body = cs->size() == 1 ? cs->body_front() : nullptr;
  if (body == nullptr) return false;
  const Expr* round = nullptr;
  if (const auto* is = dyn_cast<IfStmt>(body)) {
    // if (!step(...)) return e;  or break
    if (is->getElse() != nullptr || is->getInit() != nullptr || is->getConditionVariable() != nullptr ||
        is->isConstexpr() || is->isConsteval())
      return false;
    const Stmt* then = is->getThen();
    if (const auto* cs = dyn_cast<CompoundStmt>(then)) then = cs->size() == 1 ? cs->body_front() : nullptr;
    if (!isa_and_nonnull<ReturnStmt, BreakStmt>(then)) return false;
    const Expr* c = is->getCond()->IgnoreParenImpCasts();
    if (const auto* u = dyn_cast<UnaryOperator>(c); u != nullptr && u->getOpcode() == UO_LNot)
      c = u->getSubExpr()->IgnoreParenImpCasts();
    round = c;
  } else if (const auto* e = dyn_cast<Expr>(body)) {
    round = e->IgnoreImplicit()->IgnoreParens();
  } else {
    return false;
  }
  const Expr *lhs = nullptr, *rhs = round;
  if (const auto* bo = dyn_cast<BinaryOperator>(round); bo != nullptr && bo->getOpcode() == BO_Assign) {
    lhs = bo->getLHS();
    rhs = bo->getRHS();
  } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(round);
             oc != nullptr && oc->getOperator() == OO_Equal && oc->getNumArgs() == 2) {
    lhs = oc->getArg(0);
    rhs = oc->getArg(1);
  }
  if (lhs != nullptr) {
    if (isa<IfStmt>(body)) return false;
    const auto* sd = dyn_cast<DeclRefExpr>(lhs->IgnoreParenImpCasts());
    ind.state = sd != nullptr ? dyn_cast<VarDecl>(sd->getDecl()) : nullptr;
    if (ind.state == nullptr || !ind.state->hasLocalStorage() || ind.state->getType()->isReferenceType() ||
        ind.state == k || ind.state == ind.data || ind.state == ind.element)
      return false;
    ind.stateRef = sd;
  }
  ind.call = dyn_cast<CallExpr>(stripped(rhs));
  if (ind.call == nullptr || isa<CXXOperatorCallExpr>(ind.call)) return false;
  // A method of this class called on *this (`halve_at(k)`), from a method:
  // the round reads *this, and writes it unless the step is const.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(ind.call)) {
    const auto* self = dyn_cast<CXXMethodDecl>(&fd_);
    const CXXMethodDecl* m = mc->getMethodDecl();
    if (self == nullptr || !objectMember(self) || m == nullptr || !objectMember(m) || m->isVirtual() ||
        isa<CXXConstructorDecl, CXXDestructorDecl, CXXConversionDecl>(m) || m->getParent() != self->getParent() ||
        !isa<CXXThisExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()))
      return false;
    ind.selfStep = true;
    ind.selfWritten = !m->isConst();
  }
  ind.step = ind.call->getDirectCallee();
  if (ind.step == nullptr || (isa<CXXMethodDecl>(ind.step) && !ind.selfStep) || ind.step->isVariadic() ||
      isTrustedCallee(*ind.step) || ind.call->getNumArgs() != ind.step->getNumParams() ||
      (ind.contract = stepContract(*ind.step)) == nullptr ||
      (ind.state != nullptr && !ctx_.hasSameUnqualifiedType(ind.step->getReturnType(), ind.state->getType())))
    return false;
  if (isa<IfStmt>(body) && !ind.step->getReturnType()->isBooleanType()) return false;
  // The arguments. Variables read by value or const& are not written by
  // the round, so none of them may also be passed to a T& parameter.
  unsigned states = 0, counters = 0, parts = 0;
  std::vector<const ParmVarDecl*> stateParams;
  std::set<const ValueDecl*> read, written;
  std::vector<PathKey> writtenPaths, readPaths;
  if (ind.selfWritten) writtenPaths.push_back(PathKey{nullptr, {}});
  else if (ind.selfStep) readPaths.push_back(PathKey{nullptr, {}});
  for (unsigned i = 0; i < ind.call->getNumArgs(); ++i) {
    const ParmVarDecl* param = ind.step->getParamDecl(i);
    QualType pt = param->getType();
    const Expr* a = ind.call->getArg(i);
    if (pt->isPointerType() || pt->isRValueReferenceType()) return false;
    // a std::span<T> argument only as the part of data: the round
    // writes the elements of the part.
    const auto* writablePart = silverSpanSpec(pt.getNonReferenceType());
    if (writablePart != nullptr && !writableSpan(*writablePart)) writablePart = nullptr;
    // a part of another span at a position the round computes
    const Expr* offset = nullptr;
    uint64_t count = 0;
    if (const DeclRefExpr* o = positionPart(a, &offset, &count);
        o != nullptr && k != nullptr && inductionPart(a, *k, ind.width) == nullptr && o->getDecl() != ind.data &&
        silverSpanSpec(pt.getNonReferenceType()) != nullptr) {
      if (ind.otherPart != nullptr) return false;
      ind.otherPart = o;
      ind.otherOffset = offset;
      ind.otherCount = count;
      ind.otherWritten = writablePart != nullptr;
      if (ind.otherWritten) writtenPaths.push_back(PathKey{cast<VarDecl>(o->getDecl()), {}});
      else readPaths.push_back(PathKey{cast<VarDecl>(o->getDecl()), {}});
      continue;
    }
    if (writablePart != nullptr && (k == nullptr || inductionPart(a, *k, ind.width) == nullptr)) {
      // data itself, a std::span<T> passed by value: the round writes its
      // elements; the copy keeps the caller's span, and with it the size
      // the condition reads.
      const auto* d = dyn_cast<DeclRefExpr>(stripped(a));
      if (k == nullptr || pt->isReferenceType() || d == nullptr || d->getDecl() != ind.data ||
          silverSpanSpec(ind.data->getType().getNonReferenceType()) == nullptr || !written.insert(ind.data).second)
        return false;
      ind.dataWritten = true;
      ind.spanWritten = d;
      continue;
    }
    if (pt->isLValueReferenceType() && !pt->getPointeeType().isConstQualified()) {
      // a field path of a variable or of *this (not a whole variable)
      if (const auto* me = dyn_cast<MemberExpr>(a->IgnoreParenImpCasts())) {
        std::optional<PathKey> p = fieldPath(me);
        if (!p || (p->root != nullptr && (p->root == k || p->root == ind.state || p->root == ind.element ||
                                          p->root == ind.data)))
          return false;
        for (const PathKey& w : writtenPaths)
          if (w.overlaps(*p)) return false;
        writtenPaths.push_back(*p);
        ind.written.push_back(me);
        ind.writtenParams.push_back(param);
        stateParams.push_back(param);
        continue;
      }
      const auto* d = dyn_cast<DeclRefExpr>(a->IgnoreParenImpCasts());
      const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
      // data itself only in a counted loop whose step keeps its size: the
      // round writes elements, the condition stays the same. A std::array
      // keeps its size by its type, with no contract.
      const bool data = v != nullptr && v == ind.data;
      const bool sizeKept = data && (stdArraySpec(pt.getNonReferenceType()) != nullptr ||
                                     ind.contract->keepsSize.contains(i) || assumeKeptSize_);
      if (v == nullptr || !v->hasLocalStorage() || v == k || (data && (k == nullptr || !sizeKept)) ||
          v == ind.state || v == ind.element || !written.insert(v).second)
        return false;
      if (data) ind.dataWritten = true;
      writtenPaths.push_back(PathKey{v, {}});
      ind.written.push_back(d);
      ind.writtenParams.push_back(param);
      stateParams.push_back(param);
      continue;
    }
    if (ind.state != nullptr && refTo(a, ind.state) != nullptr &&
        ctx_.hasSameUnqualifiedType(pt.getNonReferenceType(), ind.state->getType())) {
      stateParams.push_back(param);
      ind.stateParam = param;
      ++states;
    } else if (k != nullptr && refTo(a, k) != nullptr && pt->isIntegerType()) {
      ++counters;
    } else if (const DeclRefExpr* d = k != nullptr ? inductionPart(a, *k, ind.width) : nullptr;
               d != nullptr && ind.fits && d->getDecl() == ind.data && silverSpanSpec(pt.getNonReferenceType()) != nullptr) {
      ind.partData = d;
      ind.partWritten = writablePart != nullptr;
      ++parts;
    } else if (const auto* d = dyn_cast<DeclRefExpr>(stripped(a)); d != nullptr && isa<VarDecl>(d->getDecl())) {
      read.insert(d->getDecl());
      readPaths.push_back(PathKey{cast<VarDecl>(d->getDecl()), {}});
    } else if (const auto* me = dyn_cast<MemberExpr>(stripped(a)); me != nullptr && fieldPath(me)) {
      // a field path read as a value or const&
      readPaths.push_back(*fieldPath(me));
    } else if (const auto* view = dyn_cast<CXXConstructExpr>(stripped(a));
               view != nullptr && ind.element != nullptr && view->getNumArgs() == 1 &&
               silverSpanSpec(view->getType()) != nullptr && refTo(view->getArg(0), ind.element) != nullptr) {
      // the element (an array) as a span: read
    } else if (a->IgnoreParenImpCasts()->isIntegerConstantExpr(ctx_)) {
      // a constant
    } else {
      return false;
    }
  }
  if ((ind.state != nullptr && states != 1) || parts > 1 || counters > 1) return false;
  if (ind.dataWritten && parts > 0) return false;
  for (const ValueDecl* v : read)
    if (written.contains(v) || v == ind.state) return false;
  for (const PathKey& r : readPaths)
    for (const PathKey& w : writtenPaths)
      if (r.overlaps(w)) return false;
  for (const PathKey& r : readPaths)
    if (ind.state != nullptr && r.overlaps(PathKey{ind.state, {}})) return false;
  // Without k the invariant cannot follow the position: a precondition on
  // the state (`st.k <= ...`, a count kept in the state) would not be
  // inductive. Silver then falls back on the loop unrolled, except over a
  // part of a span of any size (sizeOnly), which unrolling cannot cover:
  // there only a precondition that leaves the state alone (xor, a flag)
  // goes by induction.
  if (counters == 0 && parts > 0)
    for (const ParmVarDecl* sp : stateParams)
      if (ind.contract->preconditionReads.contains(sp->getFunctionScopeIndex())) return false;
  return true;
}

// SLV-125: what an induction loop needs of its step, read from the step's
// body: null without PORK_POST. In another unit the same facts come from
// the step's own translation (options_.steps).
std::optional<StepContract> Translator::ownStepContract(const FunctionDecl& fn) const {
  const FunctionDecl* def = nullptr;
  if (!fn.hasBody(def) || def == nullptr || !hasPost(*def)) return std::nullopt;
  const auto* body = dyn_cast_or_null<CompoundStmt>(def->getBody());
  if (body == nullptr) return std::nullopt;
  StepContract out;
  for (unsigned i = 0; i < def->getNumParams(); ++i) {
    if (keepsSize(*def, *def->getParamDecl(i))) out.keepsSize.insert(i);
    if (preconditionUses(*def, *def->getParamDecl(i))) out.preconditionReads.insert(i);
  }
  // `base.f` or `base` with base a reference to v (through PORK_OLD when old).
  auto path = [&](const Expr* e, const ValueDecl* v, bool old) -> std::optional<const FieldDecl*> {
    e = e->IgnoreParenImpCasts();
    if (old) {
      if (const Expr* o = oldValue(e)) return [&]() -> std::optional<const FieldDecl*> {
          const Expr* x = o->IgnoreParenImpCasts();
          if (const auto* m = dyn_cast<MemberExpr>(x); m != nullptr && !m->isArrow() && refTo(m->getBase(), v) != nullptr)
            return dyn_cast<FieldDecl>(m->getMemberDecl());
          if (refTo(x, v) != nullptr) return static_cast<const FieldDecl*>(nullptr);
          return std::nullopt;
        }();
      if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && !m->isArrow())
        if (const Expr* o = oldValue(m->getBase()); o != nullptr && refTo(o, v) != nullptr)
          return dyn_cast<FieldDecl>(m->getMemberDecl());
      return std::nullopt;
    }
    if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && !m->isArrow() && refTo(m->getBase(), v) != nullptr)
      return dyn_cast<FieldDecl>(m->getMemberDecl());
    if (refTo(e, v) != nullptr) return static_cast<const FieldDecl*>(nullptr);
    return std::nullopt;
  };
  auto integer = [](const FieldDecl* f, QualType whole) {
    QualType t = f != nullptr ? f->getType() : whole;
    return t->isIntegerType() && !t->isBooleanType() && !t->isEnumeralType() && (f == nullptr || !f->isBitField());
  };
  auto add = [&](bool result, unsigned param, const FieldDecl* f, std::int64_t c) {
    std::string field = f != nullptr ? f->getNameAsString() : std::string();
    if (f != nullptr && field.empty()) return;  // an anonymous field has no name to find it by
    for (const StepContract::Counting& k : out.counting)
      if (k.result == result && k.param == param && k.field == field) return;
    out.counting.push_back({result, param, field, c});
  };
  // new == old + C (or C + old, old - C), for one state.
  auto match = [&](const Expr* lhs, const Expr* rhs, const ValueDecl* now, const ValueDecl* before, bool old,
                   bool result, unsigned param, QualType whole) {
    std::optional<const FieldDecl*> f = path(lhs, now, false);
    if (!f || !integer(*f, whole)) return;
    const auto* sum = dyn_cast<BinaryOperator>(rhs->IgnoreParenImpCasts());
    if (sum == nullptr || (sum->getOpcode() != BO_Add && sum->getOpcode() != BO_Sub)) return;
    for (int side = 0; side < (sum->getOpcode() == BO_Add ? 2 : 1); ++side) {
      const Expr* x = side == 0 ? sum->getLHS() : sum->getRHS();
      const Expr* c = side == 0 ? sum->getRHS() : sum->getLHS();
      auto v = c->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
      if (!v || v->isZero() || v->getSignificantBits() > 32) continue;
      std::optional<const FieldDecl*> g = path(x, before, old);
      if (!g || *g != *f) continue;
      std::int64_t n = v->getExtValue();
      add(result, param, *f, sum->getOpcode() == BO_Sub ? -n : n);
      return;
    }
  };
  std::function<void(const Expr*, const Postcondition&)> conjuncts = [&](const Expr* e, const Postcondition& post) {
    e = e->IgnoreParenImpCasts();
    if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->getOpcode() == BO_LAnd) {
      conjuncts(b->getLHS(), post);
      conjuncts(b->getRHS(), post);
      return;
    }
    const auto* eq = dyn_cast<BinaryOperator>(e);
    if (eq == nullptr || eq->getOpcode() != BO_EQ) return;
    const VarDecl* result = post.result;
    for (int flip = 0; flip < 2; ++flip) {
      const Expr* l = flip == 0 ? eq->getLHS() : eq->getRHS();
      const Expr* r = flip == 0 ? eq->getRHS() : eq->getLHS();
      for (unsigned i = 0; i < def->getNumParams(); ++i) {
        const ParmVarDecl* p = def->getParamDecl(i);
        if (result != nullptr) match(l, r, result, p, false, true, i, result->getType().getNonReferenceType());
        match(l, r, p, p, true, false, i, p->getType().getNonReferenceType());
      }
    }
  };
  for (const Stmt* st : body->body()) {
    std::optional<Postcondition> post = postCondition(st);
    if (post && post->condition != nullptr) conjuncts(post->condition, *post);
  }
  return out;
}

// The step's contract: from its body in this unit, else from its own unit.
// A step defined elsewhere whose contract is not known yet is wanted: the
// unit is translated again once every unit has given its steps (SLV-125).
const StepContract* Translator::stepContract(const FunctionDecl& fn) const {
  const FunctionDecl* key = fn.getCanonicalDecl();
  auto it = stepContracts_.find(key);
  if (it == stepContracts_.end()) {
    std::optional<StepContract> c;
    if (fn.isDefined()) {
      c = ownStepContract(fn);
    } else if (std::string usr = usrOf(fn); !usr.empty()) {
      if (options_.steps != nullptr)
        if (auto s = options_.steps->find(usr); s != options_.steps->end()) c = s->second;
      if (!c) stepsWanted_.insert(usr);
    }
    it = stepContracts_.emplace(key, std::move(c)).first;
  }
  return it->second ? &*it->second : nullptr;
}

std::vector<Translator::Counting> Translator::countingFields(const Induction& ind) const {
  std::vector<Counting> out;
  if (ind.contract == nullptr) return out;
  // The field by its name in the type of the target (the same class in the
  // step's unit); none found, no counting field.
  auto field = [](QualType t, const std::string& name) -> std::optional<const FieldDecl*> {
    if (name.empty()) return static_cast<const FieldDecl*>(nullptr);
    const RecordDecl* rd = t.getNonReferenceType()->getAsRecordDecl();
    if (rd == nullptr) return std::nullopt;
    for (const FieldDecl* f : rd->fields())
      if (f->getName() == name) return f;
    return std::nullopt;
  };
  auto add = [&](const Expr* target, QualType t, const StepContract::Counting& c) {
    std::optional<const FieldDecl*> f = field(t, c.field);
    if (!f) return;
    for (const Counting& k : out)
      if (k.target == target && k.field == *f) return;
    out.push_back({target, *f, c.step});
  };
  for (const StepContract::Counting& c : ind.contract->counting) {
    if (c.result) {
      if (ind.state != nullptr && ind.stateParam != nullptr && ind.stateParam->getFunctionScopeIndex() == c.param)
        add(ind.stateRef, ind.state->getType(), c);
      continue;
    }
    for (std::size_t j = 0; j < ind.written.size(); ++j)
      if (ind.writtenParams[j]->getFunctionScopeIndex() == c.param)
        add(ind.written[j], ind.written[j]->getType(), c);
  }
  return out;
}

std::expected<Translator::CountingText, std::string> Translator::countingText(const Induction& ind) {
  CountingText out;
  for (const Counting& c : countingFields(ind)) {
    TRY(base, expr(c.target));
    std::string value = c.field != nullptr ? "(" + base + ")." + c.field->getNameAsString() : "(" + base + ")";
    std::string f0 = "pork_f0_" + std::to_string(++loops_);
    out.start += "unsigned long " + f0 + " = (unsigned long)" + value + ";\n";
    // Modulo 2^64: exact for fields up to 32 bits, and the same relation
    // where it is assumed and where it is checked.
    const auto* td = dyn_cast<DeclRefExpr>(c.target->IgnoreParenImpCasts());
    const auto* tm = dyn_cast<MemberExpr>(c.target->IgnoreParenImpCasts());
    out.names.push_back(c.field != nullptr ? c.field->getNameAsString()
                        : td != nullptr  ? td->getDecl()->getNameAsString()
                        : tm != nullptr  ? tm->getMemberDecl()->getNameAsString()
                                         : std::string("state"));
    out.relations.push_back("(unsigned long)" + value + " - " + f0 + " == (unsigned long)(" +
                            std::to_string(c.step) + "ll) * (%R)");
  }
  return out;
}

// Whether fn's precondition holds an invariant of an object of type t, or
// of an object inside it (SLV-19): the translation assumes it on entry, so
// the precondition reads the parameter. May say yes where the translation
// adds nothing: a loop then keeps the argument itself, which is never wrong.
bool Translator::invariantOnEntry(const FunctionDecl& fn, QualType t, unsigned depth) const {
  if (depth > 8) return true;
  t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
  if (const CXXMethodDecl* inv = invariantOf(t); inv != nullptr && !invariantHelper(*inv, fn)) return true;
  if (const auto* at = ownedArray(t)) return invariantOnEntry(fn, at->getElementType(), depth + 1);
  const auto* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  if (const auto* spec = optionalSpec(rd)) return invariantOnEntry(fn, optionalValue(*spec), depth + 1);
  if (const auto* spec = sequenceSpec(rd)) return invariantOnEntry(fn, optionalValue(*spec), depth + 1);
  if (pork::library::systemDeclaration(*rd)) return false;
  for (const FieldDecl* f : allFields(*rd->getDefinition()))
    if (!f->getType()->isReferenceType() && invariantOnEntry(fn, f->getType(), depth + 1)) return true;
  return false;
}

bool Translator::preconditionUses(const FunctionDecl& fn, const ParmVarDecl& p) const {
  const auto* body = dyn_cast_or_null<CompoundStmt>(fn.getBody());
  if (body == nullptr) return true;
  // SLV-19: an invariant of the parameter's type is part of the
  // precondition (assumed on entry, before PORK_PRE).
  if (!hasAnnotation(fn, Annotation::invariant) && invariantOnEntry(fn, p.getType())) return true;
  std::function<bool(const Stmt*)> uses = [&](const Stmt* s) {
    if (s == nullptr) return false;
    if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == &p) return true;
    for (const Stmt* c : s->children())
      if (uses(c)) return true;
    return false;
  };
  for (const Stmt* s : body->body()) {
    if (const Expr* c = preCondition(s)) {
      if (uses(c)) return true;
    } else if (auto a = assertMacro(s, sm_, ctx_.getLangOpts())) {
      if (uses(a->condition)) return true;
    } else if (!proofCondition(s) && !postCondition(s) && !disabledAssert(s, sm_, ctx_.getLangOpts()) &&
               unchangedValue(s) == nullptr && flowRequirement(s) == nullptr) {
      break;
    }
  }
  return false;
}

// SLV-125: whether fn's contract keeps p.size(): PORK_UNCHANGED(p.size())
// or a conjunct p.size() == PORK_OLD(p.size()) of PORK_POST. A round may
// then write the container of the loop's condition: its elements change,
// the condition does not, and k still runs up to the same size.
bool Translator::keepsSize(const FunctionDecl& fn, const ParmVarDecl& p) const {
  const auto* body = dyn_cast_or_null<CompoundStmt>(fn.getBody());
  if (body == nullptr) return false;
  auto isSize = [&](const Expr* e) {
    const auto* mc = e != nullptr ? dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts()) : nullptr;
    return mc != nullptr && mc->getNumArgs() == 0 && mc->getMethodDecl() != nullptr &&
           memberName(*mc->getMethodDecl()) == "size" && refTo(mc->getImplicitObjectArgument(), &p) != nullptr;
  };
  std::function<bool(const Expr*)> conjunct = [&](const Expr* e) {
    e = e->IgnoreParenImpCasts();
    if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->getOpcode() == BO_LAnd)
      return conjunct(b->getLHS()) || conjunct(b->getRHS());
    const auto* eq = dyn_cast<BinaryOperator>(e);
    if (eq == nullptr || eq->getOpcode() != BO_EQ) return false;
    return (isSize(eq->getLHS()) && isSize(oldValue(eq->getRHS()))) ||
           (isSize(eq->getRHS()) && isSize(oldValue(eq->getLHS())));
  };
  for (const Stmt* s : body->body()) {
    if (const Expr* u = unchangedValue(s)) {
      if (isSize(u)) return true;
    } else if (std::optional<Postcondition> post = postCondition(s)) {
      if (post->condition != nullptr && conjunct(post->condition)) return true;
    } else if (!proofCondition(s) && preCondition(s) == nullptr && !assertMacro(s, sm_, ctx_.getLangOpts()) &&
               !disabledAssert(s, sm_, ctx_.getLangOpts()) && flowRequirement(s) == nullptr) {
      break;
    }
  }
  return false;
}

// SLV-125: a span parameter of dynamic extent that the body uses only
// through size() and as the data of induction loops: its elements are never
// read, so its size needs no bound.
bool Translator::sizeOnly(const ParmVarDecl& p) const {
  if (fd_.getBody() == nullptr) return false;
  std::set<const DeclRefExpr*> fine;
  std::vector<const DeclRefExpr*> refs;
  bool loop = false;
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    if (s == nullptr) return;
    std::optional<Induction> ind;
    if (const auto* f = dyn_cast<ForStmt>(s)) ind = induction(*f);
    if (const auto* w = dyn_cast<WhileStmt>(s)) ind = induction(*w);
    if (ind && ind->data == &p && ind->partData != nullptr) {
      fine.insert(ind->partData);
      loop = true;
    }
    if (ind && ind->otherPart != nullptr && ind->otherPart->getDecl() == &p) {
      fine.insert(ind->otherPart);
      loop = true;
    }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(s);
        mc != nullptr && mc->getNumArgs() == 0 && mc->getMethodDecl() != nullptr &&
        memberName(*mc->getMethodDecl()) == "size")
      if (const auto* d = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts());
          d != nullptr && d->getDecl() == &p)
        fine.insert(d);
    if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == &p) refs.push_back(d);
    for (const Stmt* c : s->children()) walk(c);
  };
  walk(fd_.getBody());
  if (!loop) return false;
  for (const DeclRefExpr* d : refs)
    if (!fine.contains(d)) return false;
  return true;
}

// SLV-125: the induction loop, and with PORK_UNROLL the loop unrolled as
// without SLV-125. Silver proves the unrolled program when the proof by
// induction fails: induction knows only the last round's postcondition
// after the loop, unrolling within the model's bounds knows more. If the
// loop cannot be translated unrolled, there is only the induction loop.
//
// SLV-127: a search loop (rootOnly) is a model of the loop that is not a
// function of its inputs: two calls may take different rounds. That is
// sound for the proof of the function itself, but a function called in
// another's proof, a type invariant above all (assumed on entry, checked on
// exit), shall give the same result for the same state. So the search loop
// is used only when the function is the root of the proof (PORK_ROOT_<name>,
// defined by Silver); called, the loop is unrolled, and its assumptions
// count (CFunction::searchAssumptions).
Text Translator::orUnrolled(const std::string& proof, const Stmt& loop, bool rootOnly) {
  if (!unrolling_) out_.inductionForms[loop.getBeginLoc().getRawEncoding()] = true;
  bool was = unrolling_;
  unrolling_ = true;
  std::set<std::string> before = out_.assumptions;
  // stmt already placed the range-for initializer outside both branches.
  // Rebuild only the traversal, even when the initializer has side effects.
  const auto* rangeLoop = dyn_cast<CXXForRangeStmt>(&loop);
  Text plain = rangeLoop && rangeLoop->getInit() ? rangeFor(*rangeLoop, lineOf(loop.getBeginLoc())) : stmt(&loop);
  unrolling_ = was;
  for (const std::string& a : out_.assumptions)
    if (!before.contains(a)) (rootOnly ? out_.searchAssumptions : out_.unrolledAssumptions).insert(a);
  out_.assumptions = std::move(before);
  if (!plain) return proof;
  out_.unrolled = true;
  if (!rootOnly) out_.unrolledInCallers = true;
  else out_.searchLoops = true;
  // SLV-125: with PORK_CALLEES_UNROLLED only the root keeps its induction loops.
  std::string root = "defined(" + rootMacro(out_.name) + ")";
  std::string use = rootOnly ? "#if !defined(PORK_UNROLL) && " + root + "\n"
                             : "#if !defined(PORK_UNROLL) && (!defined(PORK_CALLEES_UNROLLED) || " + root + ")\n";
  // For inclusive searches a jump past an early return need not be reachable.
  // Keep the original program for statement coverage.
  if (rootOnly && options_.loopGenerator != "off") {
    const auto* f = dyn_cast<ForStmt>(&loop);
    const auto* cond = f && f->getCond() ? dyn_cast<BinaryOperator>(f->getCond()->IgnoreParenImpCasts()) : nullptr;
    if (cond && cond->getOpcode() == BO_LE) {
      use = "#if !defined(PORK_UNROLL) && " + root + " && !defined(" + reachMacro(out_.name) + ")\n";
      out_.accumulatorInduction = true;  // discard speculative errors if the concrete retry times out
    }
  }
  std::string block = use + proof + "#else\n" + *plain + "#endif\n";
  // Diamond proves that the input span fits before running either body.
  // Limit this path to a traversal of that parameter, so the model cap
  // on the executable loop cannot shorten the traversal.
  if (!rootOnly && !was && (out_.comparison.buffer == Comparison::Buffer::span ||
                            out_.comparison.buffer == Comparison::Buffer::fixed)) {
    const auto* span = fd_.getParamDecl(0);
    bool direct = false;
    if (const auto* range = dyn_cast<CXXForRangeStmt>(&loop))
      direct = refTo(range->getRangeInit(), span) != nullptr;
    auto sizeOfSpan = [&](const Expr* e) -> const CXXMemberCallExpr* {
      const auto* size = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
      return size && isVectorSize(size) && refTo(size->getImplicitObjectArgument(), span) ? size : nullptr;
    };
    // The bound: v.size(), or a const local of its type set to v.size()
    // or v.size() / c with a positive constant c (`const std::size_t h =
    // v.size() / 2;`, a loop split in two): no more rounds either way.
    auto bounded = [&](const Expr* e) {
      if (sizeOfSpan(e) != nullptr) return true;
      const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
      const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      if (vd == nullptr || isa<ParmVarDecl>(vd) || !vd->hasLocalStorage() || vd->getType()->isReferenceType() ||
          !vd->getType().isConstQualified() || vd->getInit() == nullptr)
        return false;
      const Expr* init = vd->getInit()->IgnoreParenImpCasts();
      const CXXMemberCallExpr* size = sizeOfSpan(init);
      if (const auto* div = dyn_cast<BinaryOperator>(init); size == nullptr && div != nullptr && div->getOpcode() == BO_Div) {
        const auto* c = dyn_cast<IntegerLiteral>(div->getRHS()->IgnoreParenImpCasts());
        if (c != nullptr && c->getValue().isStrictlyPositive()) size = sizeOfSpan(div->getLHS());
      }
      return size != nullptr && ctx_.hasSameUnqualifiedType(vd->getType(), size->getType());
    };
    if (const auto* f = dyn_cast<ForStmt>(&loop); f && f->getCond()) {
      // k < v.size(), or k + c <= v.size() with a positive constant c (a
      // loop by blocks of c): either runs at most v.size() rounds.
      const auto* test = dyn_cast<BinaryOperator>(f->getCond()->IgnoreParenImpCasts());
      auto blockBound = [&](const BinaryOperator& le) {
        const auto* sum = dyn_cast<BinaryOperator>(le.getLHS()->IgnoreParenImpCasts());
        if (sum == nullptr || sum->getOpcode() != BO_Add) return false;
        const auto* c = dyn_cast<IntegerLiteral>(sum->getRHS()->IgnoreParenImpCasts());
        return c != nullptr && c->getValue().isStrictlyPositive();
      };
      if (test && (test->getOpcode() == BO_LT || (test->getOpcode() == BO_LE && blockBound(*test))))
        direct = bounded(test->getRHS());
    }
    // The other counted spellings proved by induction run at most v.size()
    // rounds as well: k from 0 by 1 with k != E or E - k > 0, k < E as a
    // while or do-while loop with the step last, and the loop down from E
    // (k > 0, --k). The do-while runs a first round also when E is 0.
    if (!direct) {
      const Expr* condition = nullptr;
      const Expr* step = nullptr;
      const Stmt* init = nullptr;
      auto last = [](const Stmt* body) -> const Expr* {
        const auto* c = dyn_cast_or_null<CompoundStmt>(body);
        return c != nullptr && !c->body_empty() ? dyn_cast<Expr>(c->body_back()) : nullptr;
      };
      if (const auto* f = dyn_cast<ForStmt>(&loop)) {
        condition = f->getCond();
        step = f->getInc();
        init = f->getInit();
      } else if (const auto* w = dyn_cast<WhileStmt>(&loop)) {
        condition = w->getCond();
        step = last(w->getBody());
      } else if (const auto* d = dyn_cast<DoStmt>(&loop)) {
        condition = d->getCond();
        step = last(d->getBody());
      }
      const auto* test = condition != nullptr ? dyn_cast<BinaryOperator>(condition->IgnoreParenImpCasts()) : nullptr;
      const auto* sub = test != nullptr ? dyn_cast<BinaryOperator>(test->getLHS()->IgnoreParenImpCasts()) : nullptr;
      if (sub != nullptr && sub->getOpcode() != BO_Sub) sub = nullptr;
      const Expr* counterRef = sub != nullptr ? sub->getRHS() : test != nullptr ? test->getLHS() : nullptr;
      const auto* kr = counterRef != nullptr ? dyn_cast<DeclRefExpr>(counterRef->IgnoreParenImpCasts()) : nullptr;
      const auto* k = kr != nullptr ? dyn_cast<VarDecl>(kr->getDecl()) : nullptr;
      // k's first value: the for loop's own declaration or assignment, else
      // the initializer of a local declared before the loop.
      const Expr* start = nullptr;
      if (k != nullptr && !isa<ParmVarDecl>(k) && k->hasLocalStorage() && !k->getType()->isReferenceType()) {
        if (const auto* ds = dyn_cast_or_null<DeclStmt>(init); ds != nullptr && ds->isSingleDecl() && ds->getSingleDecl() == k)
          start = k->getInit();
        else if (const auto* as = dyn_cast_or_null<BinaryOperator>(init);
                 as != nullptr && as->getOpcode() == BO_Assign && refTo(as->getLHS(), k) != nullptr)
          start = as->getRHS();
        else if (init == nullptr)
          start = k->getInit();
      }
      auto isZero = [&](const Expr* e) {
        auto v = e != nullptr ? e->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_) : std::nullopt;
        return v && v->isZero();
      };
      const auto* op = step != nullptr ? dyn_cast<UnaryOperator>(step->IgnoreParens()) : nullptr;
      const bool stepsK = op != nullptr && refTo(op->getSubExpr(), k) != nullptr;
      const bool up = stepsK && op->isIncrementOp(), down = stepsK && op->isDecrementOp();
      if (start != nullptr && test != nullptr) {
        if (sub != nullptr)
          direct = test->getOpcode() == BO_GT && isZero(test->getRHS()) && up && isZero(start) && bounded(sub->getLHS());
        else if (test->getOpcode() == BO_NE)
          direct = up && isZero(start) && bounded(test->getRHS());
        else if (test->getOpcode() == BO_LT)
          direct = up && !isa<ForStmt>(&loop) && bounded(test->getRHS());
        else if (test->getOpcode() == BO_GT)
          direct = down && isZero(test->getRHS()) && bounded(start);
      }
    }
    if (direct) spanLoops_.emplace_back(block, *plain);
  }
  return block;
}

// The state of a round: st and what step writes.
Text Translator::inductionHavoc(const Induction& ind) {
  std::string havoc;
  if (ind.state != nullptr) {
    TRY(st, expr(ind.stateRef));
    TRY(h, havocInto(ind.state->getType(), st, true));
    havoc += h;
  }
  for (const Expr* w : ind.written) {
    TRY(target, expr(w));
    TRY(h, havocInto(w->getType().getNonReferenceType(), target, true));
    havoc += h;
  }
  // a step that is a non-const method: earlier rounds wrote *this
  if (ind.selfWritten) {
    const auto* m = cast<CXXMethodDecl>(&fd_);
    TRY(h, havocInto(ctx_.getCanonicalTagType(m->getParent()), "(*self)", true));
    havoc += h;
  }
  // earlier rounds wrote elements of data, passed whole as a span
  if (ind.spanWritten != nullptr) {
    TRY(target, expr(ind.spanWritten));
    TRY(h, havocSpan(*silverSpanSpec(ind.data->getType().getNonReferenceType()), target));
    havoc += h;
  }
  // earlier rounds wrote parts of data. A span of any size (sizeOnly)
  // needs nothing: the body never reads its elements, they are any values.
  if (ind.partWritten && !sizeOnly(*cast<ParmVarDecl>(ind.data))) {
    TRY(target, expr(ind.partData));
    TRY(h, havocSpan(*silverSpanSpec(ind.data->getType().getNonReferenceType()), target));
    havoc += h;
  }
  // the same for parts of another span at a position the round computes
  if (ind.otherWritten) {
    const auto& p = *cast<ParmVarDecl>(ind.otherPart->getDecl());
    if (!sizeOnly(p)) {
      TRY(target, expr(ind.otherPart));
      TRY(h, havocSpan(*silverSpanSpec(p.getType()), target));
      havoc += h;
    }
  }
  return havoc;
}

// The loop without unrolling it. A round starts either at K0 or, by a
// jump, from any k and state where the condition and the invariant (the
// precondition of step) hold. The round runs through step's contract, which
// checks the invariant at its start (at K0 that is the base case). If the
// loop goes on after it, the invariant shall hold again, and the path ends
// there: every later round is a jump. Otherwise the loop is over with the
// state of the last round. The rounds terminate: k grows by M and stays
// below size().
// HLP-FAST-BREAK-1: a round that is a plain call of step (not `if
// (!step(...)) break;`), where step's first statement after its contract
// is `if (c) return ...;` with c reading the state it is given: once c
// holds, every further round does nothing, but the loop still runs them.
// A note, not a finding: the proof is not concerned, and whether it is
// slow is the program's affair.
void Translator::fastBreakNote(const Induction& ind) {
  const Stmt* round = ind.round;
  if (const auto* cs = dyn_cast_or_null<CompoundStmt>(round); cs != nullptr && cs->size() == 1) round = cs->body_front();
  if (round == nullptr || isa<IfStmt>(round) || ind.step == nullptr) return;
  const auto* body = dyn_cast_or_null<CompoundStmt>(ind.step->getBody());
  if (body == nullptr) return;
  const Stmt* first = nullptr;
  for (const Stmt* s : body->body()) {
    if (proofCondition(s) || preCondition(s) != nullptr || postCondition(s) || unchangedValue(s) != nullptr ||
        flowRequirement(s) != nullptr || assertMacro(s, sm_, ctx_.getLangOpts()) ||
        disabledAssert(s, sm_, ctx_.getLangOpts()))
      continue;
    first = s;
    break;
  }
  const auto* is = dyn_cast_or_null<IfStmt>(first);
  if (is == nullptr || is->getElse() != nullptr || is->getInit() != nullptr || is->getConditionVariable() != nullptr)
    return;
  const Stmt* then = is->getThen();
  if (const auto* cs = dyn_cast<CompoundStmt>(then)) then = cs->size() == 1 ? cs->body_front() : nullptr;
  if (!isa_and_nonnull<ReturnStmt>(then)) return;
  // the condition reads the state: step's parameter for st, or one for a
  // variable the round writes
  std::set<const ParmVarDecl*> state(ind.writtenParams.begin(), ind.writtenParams.end());
  if (ind.stateParam != nullptr) state.insert(ind.stateParam);
  bool reads = false;
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    if (s == nullptr || reads) return;
    if (const auto* d = dyn_cast<DeclRefExpr>(s))
      if (const auto* p = dyn_cast<ParmVarDecl>(d->getDecl()); p != nullptr && state.contains(p)) reads = true;
    for (const Stmt* k : s->children()) walk(k);
  };
  walk(is->getCond());
  if (!reads) return;
  PresumedLoc p = sm_.getPresumedLoc(sm_.getExpansionLoc(ind.call->getBeginLoc()));
  if (p.isInvalid()) return;
  std::string step = displayName(*ind.step);
  LineNote n{p.getLine(), p.getColumn(),
             "'" + step + "' does nothing once " + quotedSource(is->getCond()->getSourceRange()) +
                 " holds, but the loop still runs every round; letting it return false then, with 'if (!" +
                 step + "(...)) break;', may be faster [HLP-FAST-BREAK-1]"};
  if (std::ranges::find(out_.notes, n) == out_.notes.end()) out_.notes.push_back(n);
}

// SLV-125: a round whose step gets a std::span<T> that is not the
// container of the condition, or by reference, whole: the loop is unrolled,
// which is easy to miss (it shows only as a bound on its rounds). A note
// says why and what form is taken.
void Translator::wholeSpanNote(const ForStmt& f) {
  const Stmt* body = f.getBody();
  if (const auto* cs = dyn_cast_or_null<CompoundStmt>(body)) body = cs->size() == 1 ? cs->body_front() : nullptr;
  const Expr* round = nullptr;
  if (const auto* is = dyn_cast_or_null<IfStmt>(body)) {
    round = is->getCond()->IgnoreParenImpCasts();
    if (const auto* u = dyn_cast<UnaryOperator>(round); u != nullptr && u->getOpcode() == UO_LNot)
      round = u->getSubExpr();
  } else if (const auto* e = dyn_cast_or_null<Expr>(body)) {
    round = e;
    if (const auto* bo = dyn_cast<BinaryOperator>(e->IgnoreImplicit()); bo != nullptr && bo->getOpcode() == BO_Assign)
      round = bo->getRHS();
  }
  const auto* call = round != nullptr ? dyn_cast<CallExpr>(stripped(round)) : nullptr;
  const FunctionDecl* step = call != nullptr ? call->getDirectCallee() : nullptr;
  if (call == nullptr || isa<CXXMemberCallExpr, CXXOperatorCallExpr>(call) || step == nullptr ||
      isa<CXXMethodDecl>(step) || !step->isDefined() || isTrustedCallee(*step) || !hasPost(*step))
    return;
  for (unsigned i = 0; i < call->getNumArgs() && i < step->getNumParams(); ++i) {
    QualType pt = step->getParamDecl(i)->getType();
    const auto* spec = silverSpanSpec(pt.getNonReferenceType());
    if (spec == nullptr || !writableSpan(*spec)) continue;
    const auto* d = dyn_cast<DeclRefExpr>(stripped(call->getArg(i)));
    if (d == nullptr) continue;  // a part, or something else: not this note
    PresumedLoc p = sm_.getPresumedLoc(sm_.getExpansionLoc(call->getArg(i)->getBeginLoc()));
    if (p.isInvalid()) return;
    std::string name = d->getDecl()->getNameAsString();
    LineNote n{p.getLine(), p.getColumn(),
               "the loop is unrolled, not proved by induction (SLV-125): '" + name +
                   "', a std::span whose elements '" + displayName(*step) +
                   "' may write, is passed whole; pass the container of the loop's condition by value, or a part "
                   "of it ('" + name + ".subspan(k).first<M>()') [HLP-WHOLE-SPAN-1]"};
    if (std::ranges::find(out_.notes, n) == out_.notes.end()) out_.notes.push_back(n);
    return;
  }
}

// SLV-125: a round whose step gets the container of the loop's condition by
// reference, with a contract that does not keep its size: the loop is
// unrolled, as the step might change the bound. When that alone keeps the
// loop from the form (it is taken with every size assumed kept), a note
// names the line to add.
void Translator::keptSizeNote(const ForStmt& f) {
  if (induction(f)) return;
  assumeKeptSize_ = true;
  std::optional<Induction> ind = induction(f);
  assumeKeptSize_ = false;
  if (!ind || ind->generic || ind->call == nullptr || ind->step == nullptr || ind->data == nullptr ||
      ind->contract == nullptr)
    return;
  for (unsigned i = 0; i < ind->call->getNumArgs() && i < ind->step->getNumParams(); ++i) {
    const ParmVarDecl* param = ind->step->getParamDecl(i);
    QualType pt = param->getType();
    if (!pt->isLValueReferenceType() || pt->getPointeeType().isConstQualified() ||
        stdArraySpec(pt.getNonReferenceType()) != nullptr || ind->contract->keepsSize.contains(i))
      continue;
    const auto* d = dyn_cast<DeclRefExpr>(ind->call->getArg(i)->IgnoreParenImpCasts());
    if (d == nullptr || d->getDecl() != ind->data) continue;
    PresumedLoc p = sm_.getPresumedLoc(sm_.getExpansionLoc(ind->call->getArg(i)->getBeginLoc()));
    if (p.isInvalid()) return;
    std::string step = displayName(*ind->step);
    LineNote n{p.getLine(), p.getColumn(),
               "the loop is unrolled, not proved by induction (SLV-125): '" + step + "' gets '" +
                   d->getDecl()->getNameAsString() +
                   "', the container of the loop's condition, by reference, and its contract does not keep the "
                   "size; add 'PORK_UNCHANGED(" + param->getNameAsString() + ".size());' to '" + step +
                   "' [HLP-KEPT-SIZE-1]"};
    if (std::ranges::find(out_.notes, n) == out_.notes.end()) out_.notes.push_back(n);
    return;
  }
}

// SLV-125: a round of statements in a for loop with a counter of the
// induction form. A round that is a call of a step with PORK_POST (that
// failed the step form) is not taken: its notes say why. The round's
// writes are those of SLV-156: to locals of the function that cannot
// reach other objects, collected on every path that goes on to the next
// round (a path that leaves runs only in the last round, which the proof
// runs as it is). None of them is the counter or a variable or path of the
// bound, so k and E are those of the header in every round.
bool Translator::stepShaped(const Stmt* round) const {
  if (const auto* cs = dyn_cast_or_null<CompoundStmt>(round)) round = cs->size() == 1 ? cs->body_front() : nullptr;
  const Expr* e = nullptr;
  if (const auto* is = dyn_cast_or_null<IfStmt>(round)) {
    e = is->getCond()->IgnoreParenImpCasts();
    if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_LNot) e = u->getSubExpr();
  } else if (const auto* x = dyn_cast_or_null<Expr>(round)) {
    e = x->IgnoreImplicit();
    if (const auto* bo = dyn_cast<BinaryOperator>(e); bo != nullptr && bo->getOpcode() == BO_Assign) e = bo->getRHS();
  }
  const auto* call = e != nullptr ? dyn_cast<CallExpr>(stripped(e)) : nullptr;
  const FunctionDecl* fn = call != nullptr ? call->getDirectCallee() : nullptr;
  return fn != nullptr && hasPost(*fn);
}

bool Translator::genericRound(Induction& ind, const VarDecl& k) const {
  if (ind.round == nullptr || stepShaped(ind.round)) return false;
  // The while form: the step is the body's last statement, which a
  // continue of this loop would skip.
  if (ind.incStmt != nullptr) {
    std::function<bool(const Stmt*, bool)> continues = [&](const Stmt* s, bool inner) -> bool {
      if (s == nullptr) return false;
      if (isa<ContinueStmt>(s)) return !inner;
      bool loop = isa<ForStmt, WhileStmt, DoStmt, CXXForRangeStmt>(s);
      for (const Stmt* c : s->children())
        if (continues(c, inner || loop)) return true;
      return false;
    };
    if (continues(ind.round, false)) return false;
  }
  // A constant number of rounds is unrolled whole, as before: exact, and
  // nothing to gain (a constant bound, or the size of a std::array).
  if (ind.bound->isIntegerConstantExpr(ctx_)) return false;
  if (ind.size != nullptr) {
    QualType dt = ind.size->getObjectType().getCanonicalType();
    if (const auto* rd = dt->getAsCXXRecordDecl(); rd != nullptr && library::inStdNamespace(*rd) && rd->getName() == "array")
      return false;
  }
  std::set<const VarDecl*> written;
  std::vector<const DeclRefExpr*> spans;
  if (!searchRound(ind.round, nullptr, &written, &spans)) return false;
  for (const VarDecl* v : written) {
    if (v == &k || v == ind.data || v->isStaticLocal() || pointers_.contains(v) || ind.boundVars.contains(v))
      return false;
    for (const PathKey& b : ind.boundPaths)
      if (b.overlaps(PathKey{v, {}})) return false;
  }
  ind.generic = true;
  ind.roundSpans = std::move(spans);
  ind.roundState.assign(written.begin(), written.end());
  std::ranges::sort(ind.roundState, [](const VarDecl* a, const VarDecl* b) {
    return a->getLocation().getRawEncoding() < b->getLocation().getRawEncoding();
  });
  // As SLV-156: the preconditions of the steps the round calls with its
  // state are the invariant (none: true).
  ind.roundSteps = roundSteps(ind.round, ind.roundState);
  return true;
}

// A round starts at K0 or, by a jump, from any k of the counter's sequence
// where the condition holds and any value of what the round writes. The
// loop is a C loop whose second round is cut: a round that goes on (also
// by continue, through the step of k) ends the path, a round that leaves
// (the condition fails, break, return, throw) goes on after the loop with
// the state it leaves.
const Expr* Translator::bodyInvariant(const Stmt* body) {
  const auto* cs = dyn_cast_or_null<CompoundStmt>(body);
  return cs != nullptr && cs->size() > 0 ? loopInvariant(cs->body_front()) : nullptr;
}

bool Translator::firstInLoopBody(const CallExpr& c) const {
  bool found = false;
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    if (s == nullptr || found) return;
    const Stmt* body = nullptr;
    if (const auto* f = dyn_cast<ForStmt>(s)) body = f->getBody();
    else if (const auto* w = dyn_cast<WhileStmt>(s)) body = w->getBody();
    else if (const auto* d = dyn_cast<DoStmt>(s)) body = d->getBody();
    else if (const auto* r = dyn_cast<CXXForRangeStmt>(s)) body = r->getBody();
    if (const auto* cs = dyn_cast_or_null<CompoundStmt>(body); cs != nullptr && cs->size() > 0) {
      const Stmt* first = cs->body_front();
      if (const auto* e = dyn_cast<Expr>(first)) first = e->IgnoreParens();
      if (const auto* w = dyn_cast<ExprWithCleanups>(first)) first = w->getSubExpr()->IgnoreParens();
      if (first == &c) found = true;
    }
    for (const Stmt* k : s->children()) walk(k);
  };
  walk(fd_.getBody());
  return found;
}

namespace {
// Clang treats even vector::size as a possible effect. Admit just the
// library operation on a named vector or a path of fields, never an
// arbitrary const member, a computed receiver or a user specialization.
bool readsVectorSize(const CXXMemberCallExpr& call) {
  const CXXMethodDecl* method = call.getMethodDecl();
  if (!hasName(method, "size") || call.getNumArgs() != 0 || !method->isConst() ||
      !library::systemDeclaration(*method) || library::programDefinition(*method))
    return false;
  const Expr* object = call.getImplicitObjectArgument();
  if (!object || object->HasSideEffects(method->getASTContext())) return false;
  object = object->IgnoreParenImpCasts();
  const auto* spec = vectorSpec(object->getType());
  if (!spec || spec != method->getParent() || !library::systemDeclaration(*spec)) return false;
  while (const auto* field = dyn_cast<MemberExpr>(object)) {
    if (field->isArrow() || !isa<FieldDecl>(field->getMemberDecl())) return false;
    object = field->getBase()->IgnoreParenImpCasts();
  }
  const auto* ref = dyn_cast<DeclRefExpr>(object);
  return ref && isa<VarDecl>(ref->getDecl());
}

// SLV-125: a narrow alternative to HasSideEffects for integer conditions.
// Walk only built-in operators and conversions. In particular do not look
// through calls, assignments, increments or temporary cleanup.
bool sizeCondition(const Expr* e) {
  e = e->IgnoreParens();
  if (e->getType().isVolatileQualified() || !e->getType()->isIntegerType()) return false;
  if (const auto* call = dyn_cast<CXXMemberCallExpr>(e)) return readsVectorSize(*call);
  if (const auto* b = dyn_cast<BinaryOperator>(e))
    return !b->isAssignmentOp() && b->getOpcode() != BO_Comma &&
           sizeCondition(b->getLHS()) && sizeCondition(b->getRHS());
  if (const auto* u = dyn_cast<UnaryOperator>(e))
    return (u->getOpcode() == UO_LNot || u->getOpcode() == UO_Not ||
            u->getOpcode() == UO_Plus || u->getOpcode() == UO_Minus) && sizeCondition(u->getSubExpr());
  if (const auto* c = dyn_cast<CastExpr>(e))
    return (c->getCastKind() == CK_LValueToRValue || c->getCastKind() == CK_IntegralCast ||
            c->getCastKind() == CK_IntegralToBoolean || c->getCastKind() == CK_NoOp) && sizeCondition(c->getSubExpr());
  return isa<DeclRefExpr, IntegerLiteral, CXXBoolLiteralExpr>(e);
}
}  // namespace

Text Translator::checkedLoopInvariant(const Expr* c) {
  if (c->HasSideEffects(ctx_) && !sizeCondition(c)) return fail("PORK_LOOP_INVARIANT with a side effect");
  return contractExpr(c);
}

Text Translator::roundLoopInvariant(const Stmt* body) {
  const Expr* c = bodyInvariant(body);
  if (c == nullptr) return std::string();
  auto t = checkedLoopInvariant(c);
  if (!t) return t;
  return "(" + *t + ")";
}

// What a later round of a generic round starts from: any value of the
// locals the round writes, and of the elements it writes in spans.
Text Translator::roundHavoc(const Induction& ind) {
  std::string havoc;
  for (const VarDecl* v : ind.roundState) {
    TRY(h, havocInto(v->getType(), varName(*v), true));
    havoc += h;
  }
  // earlier rounds wrote elements of these spans: any values
  for (const DeclRefExpr* d : ind.roundSpans) {
    TRY(target, expr(d));
    TRY(h, havocSpan(*silverSpanSpec(d->getType().getNonReferenceType()), target));
    havoc += h;
  }
  return havoc;
}

// SLV-125: the do-while form, `k = K0; do { <round> <step of k>; } while
// (k < E);` (or another condition of induction(const DoStmt&)). The first
// round runs as written; a later one starts from any k of the counter's
// sequence where the condition holds. A round after which the condition holds goes on to the next: the
// invariant is checked and the path ends. One after which it fails, or that breaks, goes on
// after the loop.
Text Translator::genericDoLoop(const Induction& ind, const std::string& at) {
  TRY(c, expr(ind.cond));
  TRY(inc, expr(ind.inc));
  TRY(kt, cType(ind.counter->getType()));
  TRY(havoc, roundHavoc(ind));
  std::string inv = "1", what;
  if (!ind.roundSteps.empty()) {
    TRY(x, roundInvariant(ind.roundSteps, &what));
    inv = x;
  }
  TRY(given, roundLoopInvariant(ind.round));
  TRY(b, branch(ind.round));
  std::string k = varName(*ind.counter);
  const std::string suffix = ind.signedCounter ? "" : "ul";
  std::string m = std::to_string(ind.width) + suffix;
  std::string condAt = lineOf(ind.cond->getBeginLoc());
  // The first round runs whatever E is. When it starts below E (above 0
  // for the countdown), k steps by 1 to E (to 0) and stops there, so a
  // later round has k < E (k < E as read at the do); else a later round
  // has only the condition.
  std::string below = k + "__below", top = k + "__top", from;
  std::string out = "{\n";
  if (ind.countdown) {
    out += kt + " " + top + " = " + k + ";\n_Bool " + below + " = " + top + " > 0" + suffix + ";\n";
  } else {
    llvm::APSInt k0 = *ind.counter->getInit()->getIntegerConstantExpr(ctx_);
    from = llvm::toString(k0, 10) + suffix;
    if (ind.notEqual || ind.difference) {
      TRY(size, expr(ind.bound));
      out += "_Bool " + below + " = " + from + " < " + size + ";\n";
    }
  }
  out += "if (" + nondet("_Bool") + ") {\n";  // a later round
  out += "  " + k + " = " + nondet(kt) + ";\n" + havoc;
  if (ind.countdown) {
    out += "  __CPROVER_assume(" + k + " >= 1" + suffix + ");\n";
    out += "  if (" + below + ") __CPROVER_assume(" + k + " < " + top + ");\n";
  } else {
    out += "  __CPROVER_assume(" + k + " >= " + from + " && (" + k + " - " + from + ") % " + m + " == 0);\n";
  }
  if (ind.notEqual || ind.difference) {
    // before the condition, whose E - k is checked for overflow as it is read
    TRY(size, expr(ind.bound));
    out += "  if (" + below + ") __CPROVER_assume(" + k + " < " + size + ");\n";
  }
  if (ind.fits) {
    // k + C <= E without a wrap of k + C, as for the for loop
    TRY(size, expr(ind.bound));
    std::string margin = std::to_string(ind.margin) + "ul";
    out += "  __CPROVER_assume(" + margin + " <= " + size + " && " + k + " <= " + size + " - " + margin + ");\n";
  }
  out += "  __CPROVER_assume(" + c + ");\n";
  if (!ind.roundSteps.empty()) out += "  __CPROVER_assume(" + inv + ");\n";
  if (!given.empty()) out += "  __CPROVER_assume(" + given + ");\n";
  out += "}\n" + at + "do {\n" + b;
  if (!ind.signedCounter && !ind.countdown)
    out += lineOf(ind.incStmt->getBeginLoc()) + "__CPROVER_assert(" + k + " <= 18446744073709551615ul - " + m +
           ", " + quoted("loop counter wraps around") + ");\n";
  out += reached(ind.incStmt) + "  " + inc + ";\n";
  // the condition holds: the next round is a later one
  out += condAt + "if (" + c + ") {\n";
  if (!ind.roundSteps.empty()) out += condAt + "__CPROVER_assert(" + inv + ", " + quoted(what) + ");\n";
  if (!given.empty()) out += condAt + "__CPROVER_assert(" + given + ", " + quoted(loopInvariantKept) + ");\n";
  out += "  __CPROVER_assume(0);\n}\n} while (0);\n}\n";
  return out;
}

Text Translator::genericLoop(const Induction& ind, const std::string& at) {
  TRY(init, stmt(ind.init));
  TRY(c, expr(ind.cond));
  TRY(inc, expr(ind.inc));
  TRY(kt, cType(ind.counter->getType()));
  TRY(size, expr(ind.bound));
  TRY(havoc, roundHavoc(ind));
  std::string inv = "1", what;
  if (!ind.roundSteps.empty()) {
    TRY(x, roundInvariant(ind.roundSteps, &what));
    inv = x;
  }
  TRY(given, roundLoopInvariant(ind.round));
  TRY(b, branch(ind.round));
  std::string k = varName(*ind.counter);
  // a signed counter's constants keep its type: an unsigned K0 would let
  // a negative k pass k >= K0
  const std::string suffix = ind.signedCounter ? "" : "ul";
  std::string m = std::to_string(ind.width) + suffix;
  std::string first = k + "__first", top = k + "__top";
  std::string out = "{\n" + init + "_Bool " + first + " = 1;\n";
  // the countdown starts at E, read once: a later round has 1 <= k <= E
  if (ind.countdown) out += kt + " " + top + " = " + k + ";\n";
  out += "if (" + nondet("_Bool") + ") {\n";  // a later round
  out += "  " + k + " = " + nondet(kt) + ";\n" + havoc;
  if (ind.countdown) {
    out += "  __CPROVER_assume(" + k + " >= 1" + suffix + " && " + k + " <= " + top + ");\n";
  } else {
    llvm::APSInt k0 = *ind.counter->getInit()->getIntegerConstantExpr(ctx_);
    std::string from = llvm::toString(k0, 10) + suffix;
    out += "  __CPROVER_assume(" + k + " >= " + from + " && (" + k + " - " + from + ") % " + m + " == 0);\n";
  }
  std::string margin = std::to_string(ind.margin) + "ul";
  if (ind.fits)
    out += "  __CPROVER_assume(" + margin + " <= " + size + " && " + k + " <= " + size + " - " + margin + ");\n";
  // before the condition, whose E - k is checked for overflow as it is read
  if (ind.notEqual || ind.difference) out += "  __CPROVER_assume(" + k + " < " + size + ");\n";
  out += "  __CPROVER_assume(" + c + ");\n";
  if (!ind.roundSteps.empty()) out += "  __CPROVER_assume(" + inv + ");\n";
  if (!given.empty()) out += "  __CPROVER_assume(" + given + ");\n";
  out += "}\n";
  // The while form steps k as the body's last statement.
  const bool whileForm = ind.incStmt != nullptr;
  out += at + "for (; " + c + "; " + (whileForm ? std::string() : inc) + ") {\n";
  // a round went on: the invariant holds for the next one, which is a jump
  out += "  if (!" + first + ") {\n";
  if (!ind.roundSteps.empty()) out += at + "__CPROVER_assert(" + inv + ", " + quoted(what) + ");\n";
  if (!given.empty()) out += at + "__CPROVER_assert(" + given + ", " + quoted(loopInvariantKept) + ");\n";
  out += "  __CPROVER_assume(0);\n  }\n  " + first + " = 0;\n";
  if (ind.signedCounter || ind.countdown) {
    // k < E, E of k's type: ++k stays in range; k >= 1: --k does too
  } else if (!ind.fits)
    out += at + "__CPROVER_assert(" + k + " <= 18446744073709551615ul - " + m + ", " +
           quoted("loop counter wraps around") + ");\n";
  else if (ind.margin != ind.width)
    out += at + "__CPROVER_assert(" + k + " <= 18446744073709551615ul - " + std::to_string(ind.width + ind.margin) +
           "ul, " + quoted("loop counter wraps around") + ");\n";
  out += b;
  if (whileForm) out += reached(ind.incStmt) + "  " + inc + ";\n";
  out += "}\n}\n";
  return out;
}

// SLV-125: a range-for over a sequence (not an owned array, whose number of
// rounds is a constant) whose round is not a call of a step with
// PORK_POST. The element is a value or a const reference: a reference that
// may write would write the sequence. The round writes no variable the
// range starts from.
std::optional<Translator::GenericRange> Translator::genericRange(const CXXForRangeStmt& rf) const {
  const VarDecl& var = *rf.getLoopVariable();
  // SLV-125: a T& element of a std::span<T> parameter of integers writes
  // the span's elements; a later round starts from any values of them.
  const DeclRefExpr* through = nullptr;
  if (const auto* ref = var.getType()->getAs<ReferenceType>(); ref != nullptr && !ref->getPointeeType().isConstQualified()) {
    through = writableIntegerSpan(rf.getRangeInit());
    if (through == nullptr || !ref->getPointeeType()->isScalarType()) return std::nullopt;
  }
  if (stepShaped(rf.getBody()) || taskElements_.contains(&var) ||
      (through == nullptr && !roundLocalType(var.getType())))
    return std::nullopt;
  std::set<const VarDecl*> written;
  std::vector<const DeclRefExpr*> spans;
  if (through != nullptr) spans.push_back(through);
  if (!searchRound(rf.getBody(), &var, &written, &spans)) return std::nullopt;
  const VarDecl* root = nullptr;
  writeRoot(rf.getRangeInit(), {}, &root);
  for (const VarDecl* v : written)
    if (v == root || v->isStaticLocal() || pointers_.contains(v)) return std::nullopt;
  GenericRange g;
  g.spans = std::move(spans);
  g.state.assign(written.begin(), written.end());
  std::ranges::sort(g.state, [](const VarDecl* a, const VarDecl* b) {
    return a->getLocation().getRawEncoding() < b->getLocation().getRawEncoding();
  });
  g.steps = roundSteps(rf.getBody(), g.state);
  return g;
}

// As genericLoop: the first round at element 0, or a jump to any element i
// below the size with any value of what the round writes (and the steps'
// preconditions); a round that goes on ends the path.
Text Translator::genericRangeLoop(const CXXForRangeStmt& rf, const GenericRange& g, const std::string& at,
                                  const std::string& i, const std::string& decl, const std::string& size) {
  std::string havoc;
  for (const VarDecl* v : g.state) {
    TRY(h, havocInto(v->getType(), varName(*v), true));
    havoc += h;
  }
  for (const DeclRefExpr* d : g.spans) {
    TRY(target, expr(d));
    TRY(h, havocSpan(*silverSpanSpec(d->getType().getNonReferenceType()), target));
    havoc += h;
  }
  std::string inv = "1", what;
  if (!g.steps.empty()) {
    TRY(x, roundInvariant(g.steps, &what));
    inv = x;
  }
  // the loop variable is declared in the round, after the jump
  if (const Expr* c = bodyInvariant(rf.getBody())) {
    bool element = false;
    std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
      if (s == nullptr) return;
      if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == rf.getLoopVariable()) element = true;
      for (const Stmt* k : s->children()) walk(k);
    };
    walk(c);
    if (element) return fail("PORK_LOOP_INVARIANT that reads the range-for variable");
  }
  TRY(given, roundLoopInvariant(rf.getBody()));
  TRY(b, branch(rf.getBody()));
  std::string first = i + "__first";
  std::string out = "{\n" + at + "unsigned long " + i + " = 0;\n_Bool " + first + " = 1;\n";
  out += "if (" + nondet("_Bool") + ") {\n";  // a later round
  out += "  " + i + " = " + nondet("unsigned long") + ";\n" + havoc;
  out += "  __CPROVER_assume(" + i + " < " + size + ");\n";
  if (!g.steps.empty()) out += "  __CPROVER_assume(" + inv + ");\n";
  if (!given.empty()) out += "  __CPROVER_assume(" + given + ");\n";
  out += "}\n";
  out += at + "for (; " + i + " < " + size + "; " + i + "++) {\n";
  out += "  if (!" + first + ") {\n";
  if (!g.steps.empty()) out += at + "__CPROVER_assert(" + inv + ", " + quoted(what) + ");\n";
  if (!given.empty()) out += at + "__CPROVER_assert(" + given + ", " + quoted(loopInvariantKept) + ");\n";
  out += "  __CPROVER_assume(0);\n  }\n  " + first + " = 0;\n";
  out += decl + b + "}\n}\n";
  return out;
}

Text Translator::inductionLoop(const Induction& ind, const std::string& at) {
  if (ind.doWhile) return genericDoLoop(ind, at);
  if (ind.backward) return inductionDown(ind, at);
  if (ind.input != nullptr) return inductionInput(ind, at);
  if (ind.generic) return genericLoop(ind, at);
  fastBreakNote(ind);
  TRY(init, stmt(ind.init));
  TRY(c, expr(ind.cond));
  TRY(incText, expr(ind.inc));
  TRY(b, branch(ind.round));
  std::string inc = (ind.incStmt != nullptr ? reached(ind.incStmt) : std::string()) + incText;
  TRY(call, expr(ind.call));
  std::string fn = cFunctionName(*ind.step);
  if (call.rfind(fn + "(", 0) != 0) return fail("loop over the contract of '" + displayName(*ind.step) + "'");
  std::string holds = fn + "__holds(" + call.substr(fn.size() + 1);
  TRY(kt, cType(ind.counter->getType()));
  TRY(size, expr(ind.bound));
  std::string k = varName(*ind.counter);
  llvm::APSInt k0 = *ind.counter->getInit()->getIntegerConstantExpr(ctx_);
  std::string from = llvm::toString(k0, 10) + "ul", m = std::to_string(ind.width) + "ul";
  TRY(havoc, inductionHavoc(ind));
  auto countingResult = countingText(ind);
  if (!countingResult) return std::unexpected(countingResult.error());
  const CountingText& counting = *countingResult;
  std::string rounds = "((" + k + " - " + from + ") / " + m + ")";
  std::string out = "{\n" + init + counting.start + "do {\n";
  out += "  if (" + nondet("_Bool") + ") {\n";  // a later round
  out += "  " + k + " = " + nondet(kt) + ";\n" + havoc;
  out += "  __CPROVER_assume(" + k + " >= " + from + " && (" + k + " - " + from + ") % " + m + " == 0);\n";
  // In a round k + M <= size() holds without wrapping (the part checks it).
  std::string margin = std::to_string(ind.margin) + "ul";
  if (ind.fits)
    out += "  __CPROVER_assume(" + margin + " <= " + size + " && " + k + " <= " + size + " - " + margin + ");\n";
  out += counting.assume(rounds);
  TRY(fitsOther, otherPartFits(ind));
  out += "  __CPROVER_assume(" + c + ");\n" + fitsOther + "  __CPROVER_assume(" + holds + ");\n  }\n";
  out += at + "if (!(" + c + ")) break;\n";
  // k < size() <= the largest size: k + M does not wrap. Checked anyway;
  // with k + C <= E and C not the step M, k + M + C in the next condition.
  if (!ind.fits)
    out += at + "__CPROVER_assert(" + k + " <= 18446744073709551615ul - " + m + ", " +
           quoted("loop counter wraps around") + ");\n";
  else if (ind.margin != ind.width)
    out += at + "__CPROVER_assert(" + k + " <= 18446744073709551615ul - " + std::to_string(ind.width + ind.margin) +
           "ul, " + quoted("loop counter wraps around") + ");\n";
  out += b + "  " + inc + ";\n";
  out += at + "if (" + c + ") {\n" + counting.check(at, rounds) + at + "__CPROVER_assert(" + holds + ", " +
         quoted("loop invariant: the postcondition of '" + displayName(*ind.step) + "' keeps its precondition") +
         ");\n  __CPROVER_assume(0);\n  }\n";
  out += "} while (0);\n}\n";
  return out;
}

// SLV-154: a loop that reads until the input ends. A run either reaches
// the first round from the start, or jumps to a later round: what earlier
// rounds wrote (st, the T& arguments, the targets of the read) has any
// value where the invariant, the step's precondition, holds. The read
// (SLV-152) then gives the targets their values or ends the loop. After
// the round the invariant shall hold for the next round; the precondition
// reads no target, so whatever the next read gives does not change it.
// The path that jumps and then fails to read is every exit after a later
// round.
Text Translator::inductionInput(const Induction& ind, const std::string& at) {
  TRY(call, expr(ind.call));
  std::string fn = cFunctionName(*ind.step);
  if (call.rfind(fn + "(", 0) != 0) return fail("loop over the contract of '" + displayName(*ind.step) + "'");
  std::string holds = fn + "__holds(" + call.substr(fn.size() + 1);
  TRY(havoc, inductionHavoc(ind));
  for (const VarDecl* v : ind.inputTargets) {
    TRY(h, havocInto(v->getType(), varName(*v), true));
    havoc += h;
  }
  TRY(c, expr(ind.input));
  TRY(b, branch(ind.round));
  std::string out = "{\ndo {\n";
  out += "  if (" + nondet("_Bool") + ") {\n" + havoc + "  __CPROVER_assume(" + holds + ");\n  }\n";  // a later round
  out += at + "if (!(" + c + ")) break;\n";
  out += b;
  out += at + "__CPROVER_assert(" + holds + ", " +
         quoted("loop invariant: the postcondition of '" + displayName(*ind.step) + "' keeps its precondition") +
         ");\n  __CPROVER_assume(0);\n";
  out += "} while (0);\n}\n";
  return out;
}

// SLV-156: as inductionInput, with the state that the round writes and the
// invariant the conjunction of its steps' preconditions. A run reaches the
// first round from the start, or jumps to a later round with any state
// and targets where the invariant holds; every path that goes on to the
// next round shall leave the invariant holding. A path that leaves the
// loop (break, return) needs nothing.
Text Translator::roundInvariant(const std::vector<const CallExpr*>& steps, std::string* what) {
  std::string inv;
  std::vector<std::string> names;
  std::set<std::string> seen;
  for (const CallExpr* c : steps) {
    const FunctionDecl* fn = c->getDirectCallee();
    const StepContract* contract = stepContract(*fn);
    std::string args;
    for (unsigned i = 0; i < c->getNumArgs(); ++i) {
      QualType pt = fn->getParamDecl(i)->getType();
      std::string a;
      if (contract->preconditionReads.contains(i)) {
        if (viaPointer(pt, fn)) {
          TRY(x, pointerArgument(pt, c->getArg(i)));
          a = x;
        } else {
          TRY(x, expr(c->getArg(i)));
          a = x;
        }
      } else if (viaPointer(pt, fn)) {  // not read: any value
        TRY(ct, cType(pt->getPointeeType().getUnqualifiedType()));
        a = "&((" + ct + "[1]){ " + nondet(ct) + " })[0]";
      } else {
        TRY(ct, cType(pt.getNonReferenceType().getUnqualifiedType()));
        a = nondet(ct);
      }
      args += (args.empty() ? "" : ", ") + a;
    }
    std::string holds = cFunctionName(*fn) + "__holds(" + args + ")";
    if (!seen.insert(holds).second) continue;
    inv += (inv.empty() ? "" : " && ") + holds;
    if (std::ranges::find(names, displayName(*fn)) == names.end()) names.push_back(displayName(*fn));
  }
  std::string list;
  for (std::size_t i = 0; i < names.size(); ++i)
    list += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + ("'" + names[i] + "'");
  *what = "loop invariant: the round keeps the precondition" + std::string(names.size() > 1 ? "s" : "") +
                     " of " + list;
  return inv;
}

Text Translator::inductionRounds(const RoundsInduction& r, const std::string& at) {
  std::string havoc;
  std::set<const VarDecl*> done;
  for (const std::vector<const VarDecl*>* vs : {&r.state, &r.targets})
    for (const VarDecl* v : *vs) {
      if (!done.insert(v).second) continue;
      TRY(h, havocInto(v->getType(), varName(*v), true));
      havoc += h;
    }
  std::string what;
  TRY(inv, roundInvariant(r.steps, &what));
  TRY(c, expr(r.input));
  TRY(b, branch(r.round));
  std::string out = "{\ndo {\n";
  out += "  if (" + nondet("_Bool") + ") {\n" + havoc + "  __CPROVER_assume(" + inv + ");\n  }\n";  // a later round
  out += at + "if (!(" + c + ")) break;\n";
  out += b;
  out += at + "__CPROVER_assert(" + inv + ", " + quoted(what) + ");\n  __CPROVER_assume(0);\n";
  out += "} while (0);\n}\n";
  return out;
}

// SLV-125: a loop down by induction. A round starts with k = E - 1 (the
// condition, at the first round) or, by a jump, with any k < E (E read at
// the start) and state where the invariant holds. After a round with k > 0
// the invariant shall hold for k - 1; after the round with k = 0 the loop is
// over, and k has wrapped around to its largest value as in C++.
Text Translator::inductionDown(const Induction& ind, const std::string& at) {
  fastBreakNote(ind);
  std::string init;
  if (ind.init != nullptr) {
    TRY(i, stmt(ind.init));
    init = i;
  }
  TRY(c, expr(ind.cond));
  TRY(b, branch(ind.round));
  TRY(call, expr(ind.call));
  std::string fn = cFunctionName(*ind.step);
  if (call.rfind(fn + "(", 0) != 0) return fail("loop over the contract of '" + displayName(*ind.step) + "'");
  std::string holds = fn + "__holds(" + call.substr(fn.size() + 1);
  TRY(kt, cType(ind.counter->getType()));
  std::string k = varName(*ind.counter);
  std::string e0 = "pork_e0_" + std::to_string(++loops_);
  TRY(havoc, inductionHavoc(ind));
  auto countingResult = countingText(ind);
  if (!countingResult) return std::unexpected(countingResult.error());
  const CountingText& counting = *countingResult;
  std::string rounds = "(" + e0 + " - 1ul - " + k + ")";
  std::string out = "{\n" + init + "unsigned long " + e0 + " = " + k + ";\n" + counting.start + "do {\n";
  out += "  if (" + nondet("_Bool") + ") {\n";  // a later round
  out += "  " + k + " = " + nondet(kt) + ";\n" + havoc;
  out += "  __CPROVER_assume(" + k + " < " + e0 + ");\n";
  out += counting.assume(rounds);
  TRY(fitsOther, otherPartFits(ind));
  out += fitsOther + "  __CPROVER_assume(" + holds + ");\n  } else {\n";
  out += at + "if (!(" + c + ")) break;\n  }\n";
  out += b;
  out += at + "if (" + k + " > 0ul) {\n  " + k + " = " + k + " - 1ul;\n" + counting.check(at, rounds) + at +
         "__CPROVER_assert(" + holds + ", " +
         quoted("loop invariant: the postcondition of '" + displayName(*ind.step) + "' keeps its precondition") +
         ");\n  __CPROVER_assume(0);\n  }\n";
  out += "  " + k + " = " + k + " - 1ul;\n";  // the last k-- of the condition
  out += "} while (0);\n}\n";
  return out;
}

// SLV-125: a range-for by induction, as inductionLoop with the hidden
// index i of the element x. A round starts at i = 0 or, by a jump, at any
// i < n with any state where the invariant holds for x = data[i]. After the
// round the invariant shall hold for the next element.
Text Translator::inductionRange(const CXXForRangeStmt& rf, const Induction& ind, const std::string& at, const std::string& i,
                    const std::string& decl, const std::string& n) {
  fastBreakNote(ind);
  TRY(b, branch(rf.getBody()));
  TRY(call, expr(ind.call));
  std::string fn = cFunctionName(*ind.step);
  if (call.rfind(fn + "(", 0) != 0) return fail("loop over the contract of '" + displayName(*ind.step) + "'");
  std::string holds = fn + "__holds(" + call.substr(fn.size() + 1);
  TRY(havoc, inductionHavoc(ind));
  auto countingResult = countingText(ind);
  if (!countingResult) return std::unexpected(countingResult.error());
  const CountingText& counting = *countingResult;
  std::string jump = i + "__jump";
  std::string out = "{\n" + at + "unsigned long " + i + " = 0;\n_Bool " + jump + " = " + nondet("_Bool") + ";\n" +
                    counting.start;
  out += "do {\n  if (" + jump + ") {\n  " + i + " = " + nondet("unsigned long") + ";\n" + havoc +
         counting.assume(i) + "  __CPROVER_assume(" + i + " < " + n + ");\n  }\n";
  out += at + "if (!(" + i + " < " + n + ")) break;\n";
  out += "{\n" + decl + at + "__CPROVER_assume(!" + jump + " || " + holds + ");\n" + b + "}\n";
  out += "  " + i + " = " + i + " + 1ul;\n";
  out += at + "if (" + i + " < " + n + ") {\n" + counting.check(at, i) + decl + at + "__CPROVER_assert(" + holds + ", " +
         quoted("loop invariant: the postcondition of '" + displayName(*ind.step) + "' keeps its precondition") +
         ");\n  __CPROVER_assume(0);\n  }\n";
  out += "} while (0);\n}\n";
  return out;
}

}  // namespace pork::ctranslate
