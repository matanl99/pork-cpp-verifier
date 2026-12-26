// Diamond eligibility, executable body, domain and observable values.
#include "Translator.hpp"
#include "TranslationHarness.hpp"
#include "TranslationSignature.hpp"
#include "FloatingMode.hpp"
#include "LocalCheck.hpp"
#include "Span.hpp"

using namespace clang;

namespace pork::ctranslate {

namespace {

// DIA-8: the pieces of the loop forms, matched on clang's AST.
const Expr* bare(const Expr* e) { return e != nullptr ? e->IgnoreParenImpCasts() : nullptr; }

const VarDecl* variable(const Expr* e) {
  const auto* ref = dyn_cast_or_null<DeclRefExpr>(bare(e));
  return ref != nullptr ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
}

// The one statement of a loop body, with or without braces.
const Stmt* single(const Stmt* s) {
  if (const auto* block = dyn_cast_or_null<CompoundStmt>(s)) return block->size() == 1 ? block->body_front() : nullptr;
  return s;
}

std::optional<llvm::APSInt> intValue(const Expr* e, const ASTContext& ctx) {
  if (e == nullptr || e->isValueDependent()) return std::nullopt;
  Expr::EvalResult r;
  if (!e->EvaluateAsInt(r, ctx)) return std::nullopt;
  return r.Val.getInt();
}

bool unsignedInteger(QualType t) {
  const auto* b = t.getCanonicalType()->getAs<BuiltinType>();
  return b != nullptr && b->isUnsignedInteger() && b->getKind() != BuiltinType::Bool;
}

// `acc = f(acc, e)`: f, a free function with a definition, and e.
std::pair<const FunctionDecl*, const Expr*> fold(const Stmt* s, const VarDecl& acc) {
  s = single(s);
  if (const auto* cleanups = dyn_cast_or_null<ExprWithCleanups>(s)) s = cleanups->getSubExpr();
  const auto* assign = dyn_cast_or_null<BinaryOperator>(s);
  if (assign == nullptr || assign->getOpcode() != BO_Assign || variable(assign->getLHS()) != &acc) return {};
  const auto* call = dyn_cast<CallExpr>(bare(assign->getRHS()));
  if (call == nullptr || isa<CXXMemberCallExpr, CXXOperatorCallExpr>(call) || call->getNumArgs() != 2) return {};
  const FunctionDecl* f = call->getDirectCallee();
  if (f == nullptr || isa<CXXMethodDecl>(f) || f->isVariadic() || f->getNumParams() != 2 || variable(call->getArg(0)) != &acc)
    return {};
  f = f->getDefinition();
  return f != nullptr ? std::pair{f, call->getArg(1)} : std::pair<const FunctionDecl*, const Expr*>{};
}

// `v.size()` of the parameter v.
bool sizeCall(const Expr* e, const ParmVarDecl& v) {
  const auto* call = dyn_cast_or_null<CXXMemberCallExpr>(bare(e));
  return call != nullptr && call->getNumArgs() == 0 && call->getMethodDecl() != nullptr &&
         call->getMethodDecl()->getName() == "size" && variable(call->getImplicitObjectArgument()) == &v;
}

// `v[k]`.
bool element(const Expr* e, const ParmVarDecl& v, const VarDecl& k) {
  const auto* call = dyn_cast_or_null<CXXOperatorCallExpr>(bare(e));
  return call != nullptr && call->getOperator() == OO_Subscript && call->getNumArgs() == 2 &&
         variable(call->getArg(0)) == &v && variable(call->getArg(1)) == &k;
}

// `++k` or `k++`.
bool increment(const Expr* e, const VarDecl& k) {
  const auto* op = dyn_cast_or_null<UnaryOperator>(bare(e));
  return op != nullptr && op->isIncrementOp() && variable(op->getSubExpr()) == &k;
}

// `k < v.size()`.
bool below(const Expr* e, const VarDecl& k, const ParmVarDecl& v) {
  const auto* op = dyn_cast_or_null<BinaryOperator>(bare(e));
  return op != nullptr && op->getOpcode() == BO_LT && variable(op->getLHS()) == &k && sizeCall(op->getRHS(), v);
}

// A local of type t, initialized to a constant: its value, or nullopt.
std::optional<llvm::APSInt> declared(const Stmt* s, QualType t, const VarDecl*& var, const ASTContext& ctx) {
  const auto* decl = dyn_cast_or_null<DeclStmt>(s);
  if (decl == nullptr || !decl->isSingleDecl()) return std::nullopt;
  var = dyn_cast<VarDecl>(decl->getSingleDecl());
  if (var == nullptr || !var->hasLocalStorage() || var->getType().isVolatileQualified() ||
      var->getType().getCanonicalType().getUnqualifiedType() != t.getCanonicalType().getUnqualifiedType())
    return std::nullopt;
  return intValue(var->getInit(), ctx);
}

// q reads its part only as part[j] with a constant j below its size, so
// that its result depends on the values of the elements, not their places.
bool readsByIndex(const FunctionDecl& q, unsigned size, const ASTContext& ctx) {
  const ParmVarDecl* part = q.getParamDecl(1);
  unsigned uses = 0, indexed = 0;
  auto walk = [&](this auto&& self, const Stmt* s) -> void {
    if (s == nullptr) return;
    if (const auto* ref = dyn_cast<DeclRefExpr>(s); ref != nullptr && ref->getDecl() == part) ++uses;
    if (const auto* call = dyn_cast<CXXOperatorCallExpr>(s);
        call != nullptr && call->getOperator() == OO_Subscript && call->getNumArgs() == 2 &&
        variable(call->getArg(0)) == part) {
      auto j = intValue(call->getArg(1), ctx);
      if (j && j->isNonNegative() && j->getZExtValue() < size) ++indexed;
    }
    for (const Stmt* child : s->children()) self(child);
  };
  walk(q.getBody());
  return uses == indexed;
}

}  // namespace

void Translator::buildComparison(const TranslationSignature& signature, const TranslationHarness& frame,
                                 const std::vector<Cond>& pre, const std::string& proofConditionText) {
  auto& pair = out_.comparison;
  const auto& params = frame.params;
  pair.signature = fd_.getType().getCanonicalType().getAsString();
  pair.result = frame.ret;
  pair.arguments = frame.argsA;
  pair.copiedArguments = frame.argsB;
  auto plain = [&](this auto&& self, QualType t, bool receiver = false, unsigned nested = 0) -> bool {
    if (t.isVolatileQualified()) return false;
    if (t->isIntegerType() || binaryFloat(t)) return true;
    const auto* rd = t->getAsCXXRecordDecl();
    if (!rd || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (rd->isUnion() || rd->getNumBases() || rd->field_empty()) return false;
    // DIA-4: the receiver is already alive. The oracle copies its fields,
    // without constructing it or assuming the constructor's initial values.
    if (!(rd->isAggregate() && rd->isTrivial()) &&
        !(receiver && rd->isStandardLayout() && rd->isTriviallyCopyable())) return false;
    for (const auto* field : rd->fields()) {
      QualType ft = field->getType();
      if (field->isBitField() || field->isMutable() || ft.isVolatileQualified() || ft.isConstQualified()) return false;
      // Only a by-value input may contain nested records. oracleLeaves
      // already equates every scalar leaf of the two independent inputs.
      if (!ft->isIntegerType() &&
          (!nested || !ft->isRecordType() || !self(ft, false, nested - 1))) return false;
    }
    return true;
  };
  if ((!out_.oracle && pair.buffer == Comparison::Buffer::none) || fd_.isVariadic() ||
      !(signature.result->isVoidType() || plain(signature.result)))
    pair.unsupported = "unsupported replacement signature";
  unsigned places = 0;
  if (auto* md = signature.receiver) {
    if (md->isVirtual() || !plain(signature.receiverType, /*receiver=*/true) || isa<CXXConstructorDecl, CXXDestructorDecl>(md))
      pair.unsupported = "unsupported receiver";
    ++places;
  }
  for (const auto& param : signature.parameters) {
    if (pair.buffer == Comparison::Buffer::none) {
      auto t = param.source;
      if (param.pointeePlace)
        pair.nonNullPlaces += (pair.nonNullPlaces.empty() ? "" : ",") + std::to_string(param.index);
      else if (!plain(param.observed(), false, t->isReferenceType() ? 0 : 3) || t->isRValueReferenceType())
        pair.unsupported = "unsupported replacement parameter";
    }
    if (param.countsForAlias(pair.buffer != Comparison::Buffer::none)) ++places;
  }
  if (FloatingUse{}.function(fd_)) {
    // Limit representation proofs to literal and transport operations.
    // Arithmetic could select an unspecified NaN payload.
    auto exact = [&](this auto&& self, const Stmt* s) -> bool {
      if (!s) return true;
      if (auto* e = dyn_cast<Expr>(s); e && e->getType()->isRealFloatingType()) {
        if (!binaryFloat(e->getType())) return false;
        if (auto* cast = dyn_cast<CastExpr>(e)) {
          if (cast->getCastKind() != CK_LValueToRValue && cast->getCastKind() != CK_NoOp) return false;
        } else if (auto* op = dyn_cast<UnaryOperator>(e)) {
          if (op->getOpcode() != UO_Minus && op->getOpcode() != UO_Plus) return false;
        } else if (!isa<DeclRefExpr, FloatingLiteral, ParenExpr>(e)) return false;
      }
      for (auto* child : s->children()) if (!self(child)) return false;
      return true;
    };
    if (unsupportedFloatingMode(fd_) || ctx_.getTargetInfo().getTriple().getArch() != llvm::Triple::x86_64 ||
        !exact(fd_.getBody()))
      pair.unsupported = pair.bodyUnsupported = "unsupported floating representation or operation";
  }
  if (places > 1) pair.unsupported = "possible aliasing between input objects";
  // Substitute only complete blocks emitted by orUnrolled. Recheck the
  // entire executable definition, including code outside the loop.
  if (out_.unrolled && !out_.searchLoops && out_.unrolledAssumptions.empty() && !spanLoops_.empty()) {
    auto body = out_.definition;
    for (const auto& [block, plain] : spanLoops_) {
      auto pos = body.find(block);
      if (pos == std::string::npos) {
        body.clear();
        break;
      }
      body.replace(pos, block.size(), plain);
    }
    if (!body.contains("PORK_UNROLL")) pair.executable = std::move(body);
  }
  const auto& executable = pair.executable.empty() ? out_.definition : pair.executable;
  if (executable.contains("__CPROVER_assume(") || executable.contains("PORK_ASSUMED(") ||
      (out_.unrolled && pair.executable.empty()) || out_.searchLoops)
    pair.unsupported = pair.bodyUnsupported = "normal return requires an assumption-free body";
  if (pair.buffer == Comparison::Buffer::none && signature.singleIntegerResultInput) {
    QualType t = fd_.getParamDecl(0)->getType();
    if (silverSpanSpec(t) || stdArraySpec(t))
      pair.unsupported = "expected one read-only integer buffer: const std::array<T, N>& or std::span<const T, N> by value";
  }
  if (pair.unsupported.empty()) {
    pair.alternative = !signature.result->isVoidType();
    pair.predicate = "_Bool " + out_.name + "__domain(" + params + ") {\n";
    if (pair.buffer == Comparison::Buffer::span) {
      // Prove representability before evaluating the span's preconditions.
      const auto name = varName(*fd_.getParamDecl(0), 0);
      pair.predicate += "if (" + name + ".size && !" + name + ".data) return 0;\n"
                        "if (" + name + ".size > PORK_BOUND) { "
                        "__CPROVER_assert(0, \"Diamond buffer exceeds model capacity\"); return 0; }\n";
    }
    for (const auto& c : pre) pair.predicate += c.line + "if (!(" + c.text + ")) return 0;\n";
    pair.predicate += "return 1;\n}\n";
    if (!proofConditionText.empty())
      pair.predicate += "_Bool " + out_.name + "__scope(" + params + ") { return " + proofConditionText + "; }\n";
    if (pair.buffer == Comparison::Buffer::none) pair.inputs = out_.oracle->setup;
    if (pair.buffer == Comparison::Buffer::pointer) {
      const auto& base = frame.source(0).b.variable;
      const auto& size = frame.source(1).b.variable;
      pair.inputs = frame.setupB +
          "__CPROVER_input(\"input size\", " + size + ");\n"
          "__CPROVER_input(\"input null\", (int)(" + base + " == 0));\n"
          "if (" + base + ") __CPROVER_input(\"input first\", +*" + base + ");\n";
    }
    auto trace = [&](QualType t, std::string label, std::string a, std::string b, bool input, bool output) {
      auto emit = [&](const std::string& field) {
        auto record = [&](const std::string& role, const std::string& expr) {
          return "__CPROVER_input(" + quoted(role + label + field) + ", " + expr + field + ");\n";
        };
        if (input) pair.inputs += record("input", a);
        if (output) pair.copies += record("implementation", a) + record("reference", b);
      };
      auto fields = [&](this auto&& self, QualType type, const std::string& path) -> void {
        if (const auto* rd = type->getAsCXXRecordDecl()) {
          for (const auto* f : rd->getDefinition()->fields())
            self(f->getType(), path + "." + f->getNameAsString());
        } else emit(path);
      };
      fields(t, "");
    };
    if (signature.receiver)
      trace(signature.receiverType, " this", frame.inputs.front().a.object, frame.inputs.front().b.object,
            true, signature.receiverWritable);
    if (pair.buffer == Comparison::Buffer::none) {
      for (const auto& param : signature.parameters) {
        const auto k = std::to_string(param.index);
        const auto& binding = frame.source(param.index);
        trace(param.observed(), " " + k, binding.a.object, binding.b.object, true, param.writable);
      }
    }
    if (!signature.result->isVoidType()) trace(signature.result, "", "pork_ra", "pork_rb", false, true);
    if (pair.buffer != Comparison::Buffer::none) {
      pair.observations = " && (pork_ra == pork_rb)";
    } else {
      for (const auto& leaf : out_.oracle->leaves) {
        if (leaf.path != "return" && !leaf.path.starts_with("return."))
          pair.inputs += "__CPROVER_assume(" + leaf.assume + ");\n";
        if (leaf.output) {
          pair.alternative = true;
          pair.observations += " && " + leaf.assume;
        }
      }
    }
    buildRounds();
  }
}


// DIA-8: the reference's form (one element a round) or the
// implementation's (C elements a round, then the rest one by one). Only
// the exact forms of the rule; anything else leaves rounds empty.
void Translator::buildRounds() {
  if (fd_.getNumParams() != 1 || isa<CXXMethodDecl>(fd_) || !fd_.hasBody()) return;
  const ParmVarDecl& v = *fd_.getParamDecl(0);
  const auto* spec = constSpanSpec(v.getType());
  const QualType acc = fd_.getReturnType();
  if (spec == nullptr || v.getType()->isReferenceType() || !unsignedInteger(acc)) return;
  const QualType elem = spec->getTemplateArgs()[0].getAsType().getUnqualifiedType();
  if (!unsignedInteger(elem)) return;
  const auto* body = dyn_cast<CompoundStmt>(fd_.getBody());
  if (body == nullptr || (body->size() != 3 && body->size() != 5)) return;
  const std::vector<const Stmt*> s(body->body_begin(), body->body_end());
  const VarDecl* a = nullptr;
  auto start = declared(s[0], acc, a, ctx_);
  const auto* ret = dyn_cast<ReturnStmt>(s.back());
  if (!start || ret == nullptr || variable(ret->getRetValue()) != a) return;
  // r (or r2, or q's part) takes the accumulator and an element by value.
  auto step = [&](const FunctionDecl* f, QualType second) {
    return f != nullptr && f->getReturnType().getCanonicalType() == acc.getCanonicalType() &&
           f->getParamDecl(0)->getType().getCanonicalType() == acc.getCanonicalType() &&
           f->getParamDecl(1)->getType().getCanonicalType() == second.getCanonicalType();
  };
  Rounds rounds;
  auto accText = cType(acc);
  auto elemText = cType(elem);
  if (!accText || !elemText) return;
  rounds.acc = *accText;
  rounds.elem = *elemText;
  rounds.start = llvm::toString(*start, 10);
  if (s.size() == 3) {
    const FunctionDecl* r = nullptr;
    if (const auto* range = dyn_cast<CXXForRangeStmt>(s[1])) {
      const VarDecl* x = range->getLoopVariable();
      if (variable(range->getRangeInit()) != &v || x == nullptr || x->getType()->isReferenceType() ||
          x->getType().getCanonicalType().getUnqualifiedType() != elem.getCanonicalType())
        return;
      auto [f, arg] = fold(range->getBody(), *a);
      if (variable(arg) != x) return;
      r = f;
    } else if (const auto* loop = dyn_cast<ForStmt>(s[1])) {
      const VarDecl* k = nullptr;
      auto zero = declared(loop->getInit(), ctx_.getSizeType(), k, ctx_);
      if (!zero || !zero->isZero() || !below(loop->getCond(), *k, v) || !increment(loop->getInc(), *k)) return;
      auto [f, arg] = fold(loop->getBody(), *a);
      if (!element(arg, v, *k)) return;
      r = f;
    }
    if (!step(r, elem)) return;
    rounds.step = cFunctionName(*r);
    rounds.stepUsr = usrOf(*r);
    out_.comparison.rounds = std::move(rounds);
    return;
  }
  const VarDecl* k = nullptr;
  auto zero = declared(s[1], ctx_.getSizeType(), k, ctx_);
  const auto* fast = dyn_cast<ForStmt>(s[2]);
  const auto* rest = dyn_cast<ForStmt>(s[3]);
  if (!zero || !zero->isZero() || fast == nullptr || rest == nullptr || fast->getInit() != nullptr ||
      rest->getInit() != nullptr)
    return;
  // `k + C <= v.size()` and `k += C`, C at least 2.
  const auto* cond = dyn_cast_or_null<BinaryOperator>(bare(fast->getCond()));
  const auto* sum = cond != nullptr ? dyn_cast<BinaryOperator>(bare(cond->getLHS())) : nullptr;
  const auto* inc = dyn_cast_or_null<CompoundAssignOperator>(bare(fast->getInc()));
  if (cond == nullptr || cond->getOpcode() != BO_LE || !sizeCall(cond->getRHS(), v) || sum == nullptr ||
      sum->getOpcode() != BO_Add || variable(sum->getLHS()) != k || inc == nullptr ||
      inc->getOpcode() != BO_AddAssign || variable(inc->getLHS()) != k)
    return;
  auto c = intValue(sum->getRHS(), ctx_);
  auto by = intValue(inc->getRHS(), ctx_);
  if (!c || !by || *c != *by || c->getZExtValue() < 2 || c->getZExtValue() > 64) return;
  const unsigned chunk = static_cast<unsigned>(c->getZExtValue());
  // `acc = q(acc, v.subspan(k).first<C>())`.
  auto [q, part] = fold(fast->getBody(), *a);
  const auto* first = dyn_cast_or_null<CXXMemberCallExpr>(bare(part));
  const auto* sub = first != nullptr ? dyn_cast<CXXMemberCallExpr>(bare(first->getImplicitObjectArgument())) : nullptr;
  if (q == nullptr || first == nullptr || first->getNumArgs() != 0 || first->getMethodDecl()->getName() != "first" ||
      sub == nullptr || sub->getMethodDecl()->getName() != "subspan" || sub->getNumArgs() < 1 ||
      variable(sub->getArg(0)) != k || variable(sub->getImplicitObjectArgument()) != &v)
    return;
  for (unsigned n = 1; n < sub->getNumArgs(); ++n)
    if (!isa<CXXDefaultArgExpr>(sub->getArg(n))) return;
  const QualType partType = q->getParamDecl(1)->getType();
  const auto* partSpec = silverSpanSpec(partType);
  if (partSpec == nullptr || partType->isReferenceType() || constSpanSpec(partType) != nullptr ||
      !partSpec->getTemplateArgs()[0].getAsType().isConstQualified() ||
      partSpec->getTemplateArgs()[0].getAsType().getUnqualifiedType().getCanonicalType() != elem.getCanonicalType() ||
      spanExtent(*partSpec) != chunk || !step(q, partType) || !readsByIndex(*q, chunk, ctx_))
    return;
  // `acc = r2(acc, v[k])` for the rest.
  if (!below(rest->getCond(), *k, v) || !increment(rest->getInc(), *k)) return;
  auto [r2, arg] = fold(rest->getBody(), *a);
  if (!element(arg, v, *k) || !step(r2, elem)) return;
  auto partText = cType(partType.getUnqualifiedType());
  if (!partText) return;
  rounds.chunk = chunk;
  rounds.step = cFunctionName(*r2);
  rounds.stepUsr = usrOf(*r2);
  rounds.chunkStep = cFunctionName(*q);
  rounds.chunkStepUsr = usrOf(*q);
  // O2 for every accumulator and every element: q's part is a fresh
  // array, which q reads only by value (readsByIndex).
  std::string h = "void pork_harness(void) {\n" + rounds.acc + " pork_ra = " + nondet(rounds.acc) + ";\n" +
                  "__CPROVER_input(\"input acc\", pork_ra);\n" + rounds.elem + " pork_rx[" +
                  std::to_string(chunk) + "];\n";
  for (unsigned j = 0; j < chunk; ++j) {
    const auto at = "pork_rx[" + std::to_string(j) + "]";
    h += at + " = " + nondet(rounds.elem) + ";\n__CPROVER_input(\"input x" + std::to_string(j) + "\", " + at + ");\n";
  }
  h += *partText + " pork_rp = {" + std::to_string(chunk) + "ul, pork_rx};\n" + rounds.acc + " pork_rq = " +
       rounds.chunkStep + "(pork_ra, pork_rp);\n" + rounds.acc + " pork_rr = pork_ra;\n";
  for (unsigned j = 0; j < chunk; ++j)
    h += "pork_rr = " + rounds.step + "(pork_rr, pork_rx[" + std::to_string(j) + "]);\n";
  h += "__CPROVER_assert(pork_rq == pork_rr, \"" + std::string(kDiamondRounds) + "\");\n}\n";
  rounds.chunkHarness = std::move(h);
  out_.comparison.rounds = std::move(rounds);
}

}  // namespace pork::ctranslate
