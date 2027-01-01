// Diamond eligibility, executable body, domain and observable values.
#include "Translator.hpp"
#include "TranslationHarness.hpp"
#include "TranslationSignature.hpp"
#include "FloatingMode.hpp"
#include "LocalCheck.hpp"
#include "Span.hpp"
#include "Intrinsics.hpp"
#include "VectorPlace.hpp"

#include <cstdint>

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
         call->getMethodDecl()->getIdentifier() != nullptr && call->getMethodDecl()->getName() == "size" &&
         variable(call->getImplicitObjectArgument()) == &v;
}

// `++k`, `k++`, `k += 1` or `k = k + 1`.
bool increment(const Expr* e, const VarDecl& k, const ASTContext& ctx) {
  e = bare(e);
  if (const auto* op = dyn_cast_or_null<UnaryOperator>(e)) return op->isIncrementOp() && variable(op->getSubExpr()) == &k;
  auto one = [&](const Expr* x) {
    auto c = intValue(x, ctx);
    return c && *c == 1;
  };
  if (const auto* add = dyn_cast_or_null<CompoundAssignOperator>(e))
    return add->getOpcode() == BO_AddAssign && variable(add->getLHS()) == &k && one(add->getRHS());
  const auto* assign = dyn_cast_or_null<BinaryOperator>(e);
  if (assign == nullptr || assign->getOpcode() != BO_Assign || variable(assign->getLHS()) != &k) return false;
  const auto* sum = dyn_cast<BinaryOperator>(bare(assign->getRHS()));
  return sum != nullptr && sum->getOpcode() == BO_Add && variable(sum->getLHS()) == &k && one(sum->getRHS());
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

// q reads its part only as part[j] with a constant j below its size, or
// with one vector load of the whole part (a listed load, not one that
// merges into another vector, at part.data() or &part[0], of size *
// sizeof(T) bytes), so that
// its result depends on the values of the elements, not their places.
bool readsByIndex(const FunctionDecl& q, unsigned size, const ASTContext& ctx) {
  const ParmVarDecl* part = q.getParamDecl(1);
  unsigned uses = 0, indexed = 0, loads = 0;
  auto refs = [&](this auto&& self, const Stmt* s) -> unsigned {
    unsigned n = 0;
    if (const auto* ref = dyn_cast<DeclRefExpr>(s); ref != nullptr && ref->getDecl() == part) ++n;
    for (const Stmt* child : s->children())
      if (child != nullptr) n += self(child);
    return n;
  };
  // The pointer argument of a load of the whole part, or nullptr.
  auto wholeLoad = [&](const CallExpr& c) -> const Expr* {
    if (!intrinsicCall(c, ctx)) return nullptr;
    auto mem = memoryIntrinsic(c.getDirectCallee()->getName());
    if (!mem || mem->store || mem->form == MemoryIntrinsic::Form::mergeLow ||
        mem->form == MemoryIntrinsic::Form::mergeHigh || mem->pointer >= c.getNumArgs())
      return nullptr;
    auto place = vectorPlace(c.getArg(mem->pointer), ctx);
    if (!place || variable(place->buffer) != part) return nullptr;
    if (place->offset != nullptr) {
      auto k = intValue(place->offset, ctx);
      if (!k || !k->isZero()) return nullptr;
    }
    if (place->element.isNull() ||
        mem->bytes != std::uint64_t{size} * ctx.getTypeSizeInChars(place->element).getQuantity())
      return nullptr;
    return c.getArg(mem->pointer);
  };
  auto walk = [&](this auto&& self, const Stmt* s) -> void {
    if (s == nullptr) return;
    if (const auto* c = dyn_cast<CallExpr>(s); c != nullptr && c->getDirectCallee() != nullptr)
      if (const Expr* at = wholeLoad(*c)) {
        ++loads;
        const unsigned n = refs(at);
        uses += n;
        indexed += n;
        for (unsigned i = 0; i < c->getNumArgs(); ++i)
          if (c->getArg(i) != at) self(c->getArg(i));
        return;
      }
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
  return uses == indexed && loads <= 1;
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
            self(f->getType(), path + "." + cField(*f));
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
// implementation's (C elements a round, then the rest one by one), with
// each round a call of a step function or written inline. Only the exact
// forms of the rule; anything else leaves rounds empty.
void Translator::buildRounds() {
  if (fd_.getNumParams() != 1 || isa<CXXMethodDecl>(fd_) || !fd_.hasBody()) return;
  const ParmVarDecl& v = *fd_.getParamDecl(0);
  const auto* spec = constSpanSpec(v.getType());
  const QualType acc = fd_.getReturnType();
  if (spec == nullptr || v.getType()->isReferenceType() || !unsignedInteger(acc)) return;
  const QualType elem = spec->getTemplateArgs()[0].getAsType().getUnqualifiedType();
  if (!unsignedInteger(elem)) return;
  const auto* body = dyn_cast<CompoundStmt>(fd_.getBody());
  if (body == nullptr) return;
  std::vector<const Stmt*> s(body->body_begin(), body->body_end());
  // An explicit Gold probe can accompany the two-loop form. Its POST
  // must be checked at every length too, including the empty span.
  std::optional<Postcondition> post;
  if (s.size() == 6 && !out_.goldEntry.empty()) {
    post = postCondition(s.front());
    if (!post || !post->result || !post->condition) return;
    const auto* op = dyn_cast<BinaryOperator>(bare(post->condition));
    if (!op || !op->isComparisonOp() || variable(op->getLHS()) != post->result ||
        !isa<IntegerLiteral>(bare(op->getRHS())))
      return;
    s.erase(s.begin());
  }
  if (s.size() != 3 && s.size() != 5) return;
  const VarDecl* a = nullptr;
  auto start = declared(s[0], acc, a, ctx_);
  const auto* ret = dyn_cast<ReturnStmt>(s.back());
  if (!start || ret == nullptr || variable(ret->getRetValue()) != a) return;
  auto accText = cType(acc);
  auto elemText = cType(elem);
  auto spanText = cType(v.getType().getUnqualifiedType());
  auto sizeText = cType(ctx_.getSizeType());
  if (!accText || !elemText || !spanText || !sizeText) return;
  Rounds rounds;
  rounds.acc = *accText;
  rounds.elem = *elemText;
  rounds.start = llvm::toString(*start, 10);
  // S0: folding (EvaluateAsInt) also gives a value to `2147483647 + 1`;
  // a constant expression has no undefined behaviour ([expr.const]).
  rounds.startConstant = a->getInit() != nullptr && a->getInit()->isCXX11ConstantExpr(ctx_);
  rounds.size = *sizeText;
  const std::uint64_t elemBytes = ctx_.getTypeSize(elem) / ctx_.getCharWidth();
  if (elemBytes != 0)
    rounds.sizeLimit =
        llvm::toString(llvm::APInt::getSignedMaxValue(ctx_.getIntWidth(ctx_.getPointerDiffType())).udiv(elemBytes), 10, false);
  // A step takes the accumulator and a part by value and returns A.
  auto step = [&](const FunctionDecl* f, QualType second) {
    return f != nullptr && f->getReturnType().getCanonicalType() == acc.getCanonicalType() &&
           f->getParamDecl(0)->getType().getCanonicalType() == acc.getCanonicalType() &&
           f->getParamDecl(1)->getType().getCanonicalType() == second.getCanonicalType();
  };
  // How a round reaches its elements: the range-for's variable x, or v[k]
  // (and in the fast loop v[k + j], j < chunk).
  struct Reach {
    const VarDecl* x = nullptr;
    const VarDecl* k = nullptr;
    unsigned chunk = 1;
  };
  auto leaf = [&](const Expr* e, const Reach& at) {
    e = bare(e);
    if (at.x != nullptr) return variable(e) == at.x;
    const auto* call = dyn_cast_or_null<CXXOperatorCallExpr>(e);
    if (call == nullptr || call->getOperator() != OO_Subscript || call->getNumArgs() != 2 ||
        variable(call->getArg(0)) != &v)
      return false;
    const Expr* index = bare(call->getArg(1));
    if (variable(index) == at.k) return true;
    const auto* plus = dyn_cast<BinaryOperator>(index);
    if (plus == nullptr || plus->getOpcode() != BO_Add || variable(plus->getLHS()) != at.k) return false;
    auto j = intValue(plus->getRHS(), ctx_);
    return j && j->isNonNegative() && j->getZExtValue() < at.chunk;
  };
  // An inline round reads only the accumulator, its elements, constants
  // and the round's own locals declared before (each a value of the same
  // kind), through integer operations: its value depends on the values
  // of the elements and not on where they are.
  std::set<const VarDecl*> roundLocals;
  std::vector<const FunctionDecl*> roundCalls;
  auto pure = [&](this auto&& self, const Expr* e, const Reach& at) -> bool {
    if (e == nullptr) return false;
    if (leaf(e, at)) return true;
    e = e->IgnoreParens();
    if (isa<IntegerLiteral, CharacterLiteral>(e)) return true;
    if (const auto* ref = dyn_cast<DeclRefExpr>(e))
      return ref->getDecl() == a || roundLocals.contains(dyn_cast<VarDecl>(ref->getDecl()));
    if (const auto* cast = dyn_cast<CastExpr>(e)) {
      if (!cast->getType()->isIntegerType() || cast->getType()->isBooleanType()) return false;
      const auto kind = cast->getCastKind();
      if (kind != CK_LValueToRValue && kind != CK_IntegralCast && kind != CK_NoOp) return false;
      return self(cast->getSubExpr(), at);
    }
    if (const auto* op = dyn_cast<UnaryOperator>(e))
      return (op->getOpcode() == UO_Not || op->getOpcode() == UO_Minus || op->getOpcode() == UO_Plus) &&
             self(op->getSubExpr(), at);
    // `x < acc ? x : acc`: a comparison of such values chooses one.
    if (const auto* choice = dyn_cast<ConditionalOperator>(e)) {
      const auto* test = dyn_cast<BinaryOperator>(choice->getCond()->IgnoreParens());
      return test != nullptr && (test->isRelationalOp() || test->isEqualityOp()) && self(test->getLHS(), at) &&
             self(test->getRHS(), at) && self(choice->getTrueExpr(), at) && self(choice->getFalseExpr(), at);
    }
    // A step called on such values (`min_step(t0, v[k + 1])`): the step
    // inlined, whose body is a function of its arguments (Silver on its
    // own, as the steps of the rounds are).
    if (const auto* call = dyn_cast<CallExpr>(e);
        call != nullptr && !isa<CXXMemberCallExpr, CXXOperatorCallExpr>(call) && call->getNumArgs() == 2) {
      const FunctionDecl* f = call->getDirectCallee();
      if (f == nullptr || isa<CXXMethodDecl>(f) || f->isVariadic() || f->getNumParams() != 2) return false;
      f = f->getDefinition();
      if (f == nullptr || !step(f, elem) || !self(call->getArg(0), at) || !self(call->getArg(1), at)) return false;
      roundCalls.push_back(f);
      return true;
    }
    if (const auto* op = dyn_cast<BinaryOperator>(e)) {
      switch (op->getOpcode()) {
        case BO_Add: case BO_Sub: case BO_Mul: case BO_And: case BO_Or: case BO_Xor: case BO_Shl: case BO_Shr:
          return self(op->getLHS(), at) && self(op->getRHS(), at);
        default:
          return false;
      }
    }
    return false;
  };
  // The C text of a round: a call of a step, or the body's expression.
  struct Round {
    std::string block, step;
    const FunctionDecl* callee = nullptr;
    std::vector<const FunctionDecl*> inlined{};  // steps an inline round calls
  };
  const std::string accName = varName(*a);
  auto inlineRound = [&](const Stmt* stmt, const Reach& at) -> std::optional<Round> {
    // `T t = e;` before the accumulator's statement: a local of an integer
    // type, written once by its initializer, which is itself of the
    // round's kind (and may read the locals before it). Being declared in
    // the body, it is not seen after the round; only reads of it are pure.
    roundLocals.clear();
    roundCalls.clear();
    std::string locals;
    if (const auto* body = dyn_cast_or_null<CompoundStmt>(stmt); body != nullptr && body->size() > 1) {
      for (const Stmt* part : llvm::make_range(body->body_begin(), body->body_end() - 1)) {
        const auto* ds = dyn_cast<DeclStmt>(part);
        if (ds == nullptr) return std::nullopt;
        for (const Decl* d : ds->decls()) {
          const auto* vd = dyn_cast<VarDecl>(d);
          if (vd == nullptr || !vd->hasLocalStorage() || vd->isStaticLocal() || vd->getType()->isReferenceType() ||
              !vd->getType()->isIntegerType() || vd->getType()->isBooleanType() ||
              vd->getType().isVolatileQualified() || vd->getInit() == nullptr || !pure(vd->getInit(), at))
            return std::nullopt;
          auto type = cType(vd->getType().getUnqualifiedType());
          auto init = expr(vd->getInit());
          if (!type || !init) return std::nullopt;
          locals += *type + " " + varName(*vd) + " = (" + *type + ")(" + *init + ");\n";
          roundLocals.insert(vd);
        }
      }
      stmt = body->body_back();
    }
    stmt = single(stmt);
    const auto* assign = dyn_cast_or_null<BinaryOperator>(stmt);
    if (assign == nullptr || !assign->isAssignmentOp() || variable(assign->getLHS()) != a ||
        !pure(assign->getRHS(), at))
      return std::nullopt;
    std::string op;
    switch (assign->getOpcode()) {
      case BO_Assign: break;
      case BO_AddAssign: op = "+"; break;
      case BO_SubAssign: op = "-"; break;
      case BO_MulAssign: op = "*"; break;
      case BO_AndAssign: op = "&"; break;
      case BO_OrAssign: op = "|"; break;
      case BO_XorAssign: op = "^"; break;
      default: return std::nullopt;
    }
    auto text = expr(assign->getRHS());
    if (!text) return std::nullopt;
    std::string block = "{\n";
    if (at.x != nullptr) block += rounds.elem + " " + varName(*at.x) + " = pork_in_x[0];\n";
    else
      block += *spanText + " " + varName(v) + " = {" + std::to_string(at.chunk) + "ul, pork_in_x};\n" + *sizeText +
               " " + varName(*at.k) + " = 0;\n";
    block += rounds.acc + " " + accName + " = pork_in_acc;\n" + locals + accName + " = (" + rounds.acc + ")(" +
             (op.empty() ? "" : accName + " " + op + " ") + "(" + *text + "));\npork_out = " + accName + ";\n}\n";
    return Round{block, {}, nullptr, roundCalls};
  };
  // `acc = r(acc, x)` or `acc = r(acc, v[k])`, or written inline.
  auto elementRound = [&](const Stmt* stmt, const Reach& at) -> std::optional<Round> {
    auto [f, arg] = fold(stmt, *a);
    if (f != nullptr && leaf(arg, at) && step(f, elem))
      return Round{"pork_out = " + cFunctionName(*f) + "(pork_in_acc, pork_in_x[0]);\n", usrOf(*f), f};
    if (f != nullptr) return std::nullopt;
    return inlineRound(stmt, at);
  };
  auto keep = [&](const Round& r) {
    if (r.callee != nullptr) rounds.steps.push_back(usrOf(*r.callee));
    for (const FunctionDecl* f : r.inlined) rounds.steps.push_back(usrOf(*f));
  };
  if (s.size() == 3) {
    std::optional<Round> r;
    if (const auto* range = dyn_cast<CXXForRangeStmt>(s[1])) {
      const VarDecl* x = range->getLoopVariable();
      if (variable(range->getRangeInit()) != &v || x == nullptr || x->getType()->isReferenceType() ||
          x->getType().getCanonicalType().getUnqualifiedType() != elem.getCanonicalType())
        return;
      r = elementRound(range->getBody(), Reach{x, nullptr, 1});
    } else if (const auto* loop = dyn_cast<ForStmt>(s[1])) {
      const VarDecl* k = nullptr;
      auto zero = declared(loop->getInit(), ctx_.getSizeType(), k, ctx_);
      if (!zero || !zero->isZero() || !below(loop->getCond(), *k, v) || !increment(loop->getInc(), *k, ctx_)) return;
      r = elementRound(loop->getBody(), Reach{nullptr, k, 1});
    }
    if (!r) return;
    keep(*r);
    rounds.round = r->block;
    rounds.roundStep = r->step;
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
  // `acc = q(acc, v.subspan(k).first<C>())`, or the round inline.
  std::optional<Round> round;
  auto [q, part] = fold(fast->getBody(), *a);
  if (q != nullptr) {
    const auto* first = dyn_cast_or_null<CXXMemberCallExpr>(bare(part));
    const auto* sub = first != nullptr ? dyn_cast<CXXMemberCallExpr>(bare(first->getImplicitObjectArgument())) : nullptr;
    if (first == nullptr || first->getNumArgs() != 0 || first->getMethodDecl()->getIdentifier() == nullptr ||
        first->getMethodDecl()->getName() != "first" || sub == nullptr ||
        sub->getMethodDecl()->getIdentifier() == nullptr || sub->getMethodDecl()->getName() != "subspan" ||
        sub->getNumArgs() < 1 ||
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
    auto partText = cType(partType.getUnqualifiedType());
    if (!partText) return;
    // q's part is a fresh array, which q reads only by value (readsByIndex).
    round = Round{"pork_out = " + cFunctionName(*q) + "(pork_in_acc, (" + *partText + "){" + std::to_string(chunk) +
                      "ul, pork_in_x});\n",
                  usrOf(*q), q};
  } else {
    round = inlineRound(fast->getBody(), Reach{nullptr, k, chunk});
  }
  if (!round) return;
  // `acc = r2(acc, v[k])` for the rest, or inline.
  if (!below(rest->getCond(), *k, v) || !increment(rest->getInc(), *k, ctx_)) return;
  auto tail = elementRound(rest->getBody(), Reach{nullptr, k, 1});
  if (!tail) return;
  keep(*round);
  keep(*tail);
  rounds.chunk = chunk;
  rounds.round = round->block;
  rounds.roundStep = round->step;
  rounds.rest = tail->block;
  rounds.restStep = tail->step;
  if (post) {
    // Use the ordinary POST translation, including the comparison's
    // promotions. Prove preservation without restricting the inputs of
    // the safety or equality queries to accumulators satisfying POST.
    auto initial = intLiteral(*start, acc);
    if (!initial) return;
    auto base = postText({*post}, "(" + *initial + ")", PostUse::check);
    auto before = postText({*post}, "pork_in_acc", PostUse::check);
    auto after = postText({*post}, "pork_out", PostUse::check);
    if (!base || !before || !after) return;
    const std::string check = "__CPROVER_assert(" + *base + " && (!" + *before + " || " + *after +
                              "), \"pork: postcondition preserved by the round\");\n";
    rounds.round += check;
    rounds.rest += check;
  }
  out_.comparison.rounds = std::move(rounds);
}

}  // namespace pork::ctranslate
