// Coordinate inputs, body and contracts, then emit the requested queries.
#include "OwnerAssignment.hpp"
#include "NoReturn.hpp"
#include "ProofCondition.hpp"
#include "SilverOwner.hpp"
#include "Translator.hpp"
#include "TranslationSignature.hpp"
#include "TranslationHarness.hpp"
#include "Lookup.hpp"
#include "FloatingMode.hpp"

#include <functional>
#include <string_view>

using namespace clang;

namespace pork::ctranslate {

// SLV-189: the most elements the leading PORK_PRE of fd allows the
// parameter p, from a conjunct `p.size() < K`, `p.size() <= K`,
// `K > p.size()` or `K >= p.size()` with K an integer constant; nullopt
// when no such conjunct stands at the top of a PORK_PRE (under && only).
std::optional<std::uint64_t> preSizeBound(const FunctionDecl& fd, const ParmVarDecl& p, const ASTContext& ctx) {
  const auto* body = dyn_cast_or_null<CompoundStmt>(fd.getBody());
  if (body == nullptr) return std::nullopt;
  auto sizeOfP = [&](const Expr* e) {
    const auto* call = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
    if (call == nullptr || call->getNumArgs() != 0 || call->getMethodDecl() == nullptr ||
        call->getMethodDecl()->getIdentifier() == nullptr || call->getMethodDecl()->getName() != "size")
      return false;
    const auto* ref = dyn_cast<DeclRefExpr>(call->getImplicitObjectArgument()->IgnoreParenImpCasts());
    return ref != nullptr && ref->getDecl() == &p;
  };
  auto constant = [&](const Expr* e) -> std::optional<llvm::APSInt> {
    Expr::EvalResult r;
    if (e->isValueDependent() || !e->EvaluateAsInt(r, ctx)) return std::nullopt;
    return r.Val.getInt();
  };
  std::optional<std::uint64_t> most;
  std::function<void(const Expr*)> conjuncts = [&](const Expr* e) {
    const auto* b = dyn_cast<BinaryOperator>(e->IgnoreParenImpCasts());
    if (b == nullptr) return;
    if (b->getOpcode() == BO_LAnd) {
      conjuncts(b->getLHS());
      conjuncts(b->getRHS());
      return;
    }
    BinaryOperatorKind op = b->getOpcode();
    const Expr* size = b->getLHS();
    const Expr* k = b->getRHS();
    if (op == BO_GT || op == BO_GE) {  // K > p.size()
      std::swap(size, k);
      op = op == BO_GT ? BO_LT : BO_LE;
    }
    if ((op != BO_LT && op != BO_LE) || !sizeOfP(size)) return;
    std::optional<llvm::APSInt> v = constant(k);
    if (!v || v->isNegative() || v->getActiveBits() > 63) return;
    std::uint64_t n = v->getZExtValue();
    if (op == BO_LT) {
      if (n == 0) return;  // no size at all: the self-test reports it
      --n;
    }
    most = most ? std::min(*most, n) : n;
  };
  const SourceManager& sm = ctx.getSourceManager();
  for (const Stmt* s : body->body()) {
    if (const Expr* c = preCondition(s)) conjuncts(c);
    else if (!proofCondition(s) && !postCondition(s) && unchangedValue(s) == nullptr && flowRequirement(s) == nullptr &&
             !assertMacro(s, sm, ctx.getLangOpts()) && !disabledAssert(s, sm, ctx.getLangOpts()))
      break;
  }
  return most;
}

namespace {
// C11 `restrict`, C23 `typeof` and `typeof_unqual`: identifiers in C++.
// PORK_LIMIT(c, m): a check of the model's limit (a container that may grow
// beyond it), also assumed after it, so that no execution goes on past the
// limit (SLV-104, SLV-145): a write past the model's array after it is no
// error of the program. Eva and the fuzzer define it as the check alone
// (their assume is a statement).
constexpr const char* kCKeywords =
    "#define restrict restrict_pork\n#define typeof typeof_pork\n#define typeof_unqual typeof_unqual_pork\n"
    "#ifndef PORK_LIMIT\n#define PORK_LIMIT(c, m) (__CPROVER_assert((c), (m)), __CPROVER_assume(c))\n#endif\n"
    "#ifndef PORK_ASSUMED\n#define PORK_ASSUMED(c, m) __CPROVER_assume(c)\n#endif\n";

// A postcondition assumed at a call (SLV-18) was proved with its checks: the
// callee's proof asserts the same condition, checks included, at every
// return. At the call the result is arbitrary until the assumption, so a
// check there would fail for results the callee never returns. Pork's own
// checks become assumptions (PORK_ASSUMED; Eva and the fuzzer define it as an
// expression, their assume is a statement). The prover's built-in checks
// (overflow, division, shift) cannot be turned into assumptions: the
// translation guards that arithmetic with assumptions of its own
// (assumedArith), so the prover's check after them always holds.
std::string assumedChecks(std::string text) {
  static constexpr std::string_view from = "__CPROVER_assert(", to = "PORK_ASSUMED(";
  for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
    text.replace(at, from.size(), to);
  return text;
}

}  // namespace

bool Translator::binaryFloat(QualType t) const {
  return (t->isSpecificBuiltinType(BuiltinType::Float) && ctx_.getTypeSize(t) == 32 &&
          &ctx_.getFloatTypeSemantics(t) == &llvm::APFloat::IEEEsingle()) ||
         (t->isSpecificBuiltinType(BuiltinType::Double) && ctx_.getTypeSize(t) == 64 &&
          &ctx_.getFloatTypeSemantics(t) == &llvm::APFloat::IEEEdouble());
}

// The function's C name, and the forms that stop the translation before
// anything is translated.
std::expected<void, std::string> Translator::prepareRun() {
  out_.loopGeneratorSkipped = options_.loopGenerator != "off";
  out_.name = cFunctionName(fd_);
  if (const auto* m = dyn_cast<CXXMethodDecl>(&fd_); m && owning_.inferred(m->getParent())) {
    // The ownership proof precedes translation. A specialization needs
    // its own complete proof even when another instantiation translated.
    for (const auto* f : m->getParent()->fields()) {
      if (!f->getType()->isPointerType()) continue;
      if (arrayLength(*f)) continue;
      if (!owning_.releases(m) &&
          (translatedRecordOwner(m->getParent(), owning_) == f ||
           scalarOwnerField(m->getParent(), owning_) == f))
        continue;
      if (releasedField(*m) == f) continue;  // SLV-75: release()
      if (silverOwnerProblem(*f))
        return fail("a method-based ownership proof (STN-106)");
    }
  }
  // SLV-2: where plain char is unsigned (-funsigned-char, Arm) the C keeps
  // `char` and starts with a line that tells each prover and compiler so;
  // otherwise a char of 255 would be -1 in the proof.
  if (QualType(ctx_.CharTy)->isSpecificBuiltinType(BuiltinType::Char_U))
    out_.decls.emplace_back("pork_char_unsigned", kCharUnsignedMarker);
  if (isInterfaceContract(fd_)) {
    contractOf_ = contractedMethod(fd_);
    if (contractOf_ == nullptr) return fail("interface contract without a method");
    out_.name = interfaceContractName(*contractOf_);
    out_.contracts.emplace(out_.name, displayName(*contractOf_));  // metodens namn i meddelanden
  }

  // SLV-74: en egen destruktor översätts som en metod, om inga fält eller
  // baser kör egna destruktorer efter kroppen (det översätts inte än).
  if (const auto* d = dyn_cast<CXXDestructorDecl>(&fd_); d != nullptr && d->isUserProvided())
    if (directDestructor(ctx_.getCanonicalTagType(d->getParent()), /*exactType=*/true) == nullptr)
      return fail("destructor of a class whose members or bases run user-provided destructors (not translated yet)");
  // SLV-74: allt som förstör ett objekt med egen destruktor (STN-68) ska
  // anropa den i C. Lokaler i ett block gör det (stmt); temporärer och
  // uttryckliga destruktoranrop översätts inte.
  if (std::optional<std::string> why = concurrentTask()) return fail(*why);  // SLV-159
  if (fd_.hasBody())
    if (std::optional<std::string> why = unsupportedDestruction(fd_.getBody())) return fail(*why);
  if (fd_.hasBody()) throwOnlyCallees(fd_.getBody());
  if (std::optional<std::string> why = sharedLifetime()) return fail(*why);
  if (std::optional<std::string> why = valarrayUse()) return fail(*why);  // SLV-185
  if (std::optional<std::string> why = mdspanUse()) return fail(*why);  // SLV-239
  if (std::optional<std::string> why = flatUse()) return fail(*why);  // SLV-186
  if (std::optional<std::string> why = initListUse()) return fail(*why);  // SLV-187
  return {};
}

// STN-254: a pointer to an array of variable length is translated where
// it is `(*a)[k]`, or given to a call (memcpy, memmove and memset on a
// position in it: Memset.hpp). Why another use is not, or nullopt.
std::optional<std::string> Translator::variableArrayPointerUse() {
  std::set<const DeclRefExpr*> allowed;
  std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
    if (st == nullptr) return;
    auto vlaRef = [](const Expr* e) -> const DeclRefExpr* {
      const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
      return d != nullptr && !vlaPointee(d->getType()).isNull() ? d : nullptr;
    };
    if (const auto* a = dyn_cast<ArraySubscriptExpr>(st))
      if (const auto* u = dyn_cast<UnaryOperator>(a->getBase()->IgnoreParenImpCasts()); u && u->getOpcode() == UO_Deref)
        if (const auto* d = vlaRef(u->getSubExpr())) allowed.insert(d);
    if (const auto* c = dyn_cast<CallExpr>(st)) {
      for (const Expr* arg : c->arguments())
        if (const auto* d = vlaRef(arg)) allowed.insert(d);
      if (auto m = memcpyWhole(*c); m && m->fromVla) allowed.insert(m->fromVla->array);
      if (auto w = bufferWrite(*c)) {  // STN-255
        if (w->to.vla) allowed.insert(w->to.ref);
        if (w->from && w->from->vla) allowed.insert(w->from->ref);
      }
    }
    if (const auto* d = dyn_cast<DeclRefExpr>(st); d && !vlaPointee(d->getType()).isNull() && !allowed.contains(d))
      return void(allowed.insert(nullptr));
    for (const Stmt* k : st->children()) walk(k);
  };
  walk(fd_.getBody());
  if (allowed.contains(nullptr))
    return "a pointer to an array of variable length used other than as (*a)[k] or an argument (not translated yet)";
  return std::nullopt;
}

// The contract at the start of the body (PORK_PRE, PORK_POST, assert,
// PORK_PROVED_FOR, PORK_UNCHANGED), as GNAT's pragma Precondition first in
// a body, and where the rest begins.
std::expected<void, std::string> Translator::readContractPrologue(RunState& s) {
  bool sawProofCondition = false;
  const std::string shownName = contractOf_ ? displayName(*contractOf_) : displayName(fd_);
  const std::string precondition = "precondition of '" + shownName + "'";
  // STN-175: a function-try-block (not of a constructor or destructor) is a
  // try block around the body, with no contract at its start.
  const auto* fnTry = dyn_cast_or_null<CXXTryStmt>(fd_.getBody());
  const auto* body = dyn_cast_or_null<CompoundStmt>(fd_.getBody());
  if (body == nullptr && fnTry == nullptr) return fail("a function whose body is not a block");
  if (std::optional<std::string> why = variableArrayPointerUse()) return fail(*why);  // STN-254
  if (body != nullptr) s.stmts.assign(body->body_begin(), body->body_end());
  else s.stmts.push_back(fnTry);
  s.bodyEnd = body != nullptr
                  ? body->getRBracLoc()
                  : fnTry->getHandler(fnTry->getNumHandlers() - 1)->getHandlerBlock()->getEndLoc();
  for (; body != nullptr && s.first < s.stmts.size(); ++s.first) {
    const Stmt* const* it = &s.stmts[s.first];
    if (auto exit = exceptionalExit(*it)) {
      if (declaredExit_ || contractOf_) return fail("unsupported exceptional declaration");
      declaredExit_ = *exit;
      continue;
    }
    if (const Expr* bound = proofCondition(*it)) {
      if (sawProofCondition) return fail("only one PORK_PROVED_FOR per function");
      sawProofCondition = true;
      if (contractOf_) return fail("PORK_PROVED_FOR in an interface contract");
      if (!validProofCondition(bound, ctx_, !s.ctor)) continue;
      auto condition = contractExpr(bound);
      if (!condition) return std::unexpected(condition.error());
      s.proofConditionText = *condition;
      llvm::raw_string_ostream os(out_.proofDomain);
      bound->printPretty(os, nullptr, ctx_.getPrintingPolicy());
      if (out_.proofDomain.empty() || out_.proofDomain.find_first_of("\r\n\t") != std::string::npos)
        return fail("cannot display PORK_PROVED_FOR");
    } else if (const Expr* cond = preCondition(*it)) {
      auto c = contractExpr(cond, ContractUse::precondition);
      if (!c) return std::unexpected(c.error());
      s.pre.push_back({lineOf(cond->getBeginLoc()), *c, precondition});
    } else if (auto a = assertMacro(*it, sm_, ctx_.getLangOpts())) {
      auto c = contractExpr(a->condition);
      if (!c) return std::unexpected(c.error());
      s.pre.push_back({lineOf((*it)->getBeginLoc()), *c, precondition + ": assert(" + a->text + ")"});
    } else if (disabledAssert(*it, sm_, ctx_.getLangOpts())) {
      // assert med NDEBUG: inget förvillkor, men inledningen fortsätter.
    } else if (std::optional<Postcondition> post = postCondition(*it)) {
      s.posts.push_back(*post);
    } else if (const Expr* value = unchangedValue(*it)) {
      s.unchanged.push_back(value);
    } else if (flowRequirement(*it) != nullptr) {
      // Bronze-krav (BRZ-1): inget att översätta.
    } else {
      break;
    }
  }
  return {};
}

namespace {

// SLV-19: the nested predicate must be repeatable, including calls made
// by it. Accept only expressions over value fields, scalar parameters
// and constants. In particular a const method alone is no guarantee.
const Expr* singleReturn(const CXXMethodDecl& method) {
  const auto* body = dyn_cast_or_null<CompoundStmt>(method.getBody());
  if (!body || body->size() != 1) return nullptr;
  const auto* ret = dyn_cast<ReturnStmt>(*body->body_begin());
  return ret ? ret->getRetValue() : nullptr;
}

bool repeatable(const Expr* e, unsigned& fuel) {
  if (!e || !fuel || e->getType().isVolatileQualified()) return false;
  --fuel;
  if (isa<CXXThisExpr, IntegerLiteral, FloatingLiteral, CXXBoolLiteralExpr>(e)) return true;
  if (const auto* ref = dyn_cast<DeclRefExpr>(e)) {
    const auto* v = dyn_cast<VarDecl>(ref->getDecl());
    return isa<EnumConstantDecl>(ref->getDecl()) ||
           (v && (isa<ParmVarDecl>(v) || v->isConstexpr()) && v->getType()->isArithmeticType());
  }
  if (const auto* m = dyn_cast<MemberExpr>(e))
    return isa<FieldDecl>(m->getMemberDecl()) && repeatable(m->getBase(), fuel);
  if (const auto* p = dyn_cast<ParenExpr>(e)) return repeatable(p->getSubExpr(), fuel);
  if (const auto* c = dyn_cast<ImplicitCastExpr>(e)) return repeatable(c->getSubExpr(), fuel);
  if (const auto* u = dyn_cast<UnaryOperator>(e))
    return (u->getOpcode() == UO_LNot || u->getOpcode() == UO_Minus) && repeatable(u->getSubExpr(), fuel);
  if (const auto* b = dyn_cast<BinaryOperator>(e))
    return (b->isComparisonOp() || b->isLogicalOp()) && repeatable(b->getLHS(), fuel) &&
           repeatable(b->getRHS(), fuel);
  const auto* call = dyn_cast<CallExpr>(e);
  if (!call) return false;
  const auto* method = dyn_cast_or_null<CXXMethodDecl>(call->getDirectCallee());
  if (!method || !method->isConst() || method->isVirtual() || method->isVolatile() ||
      hasAnnotation(*method, Annotation::trusted)) return false;
  const auto* member = dyn_cast<CXXMemberCallExpr>(call);
  if (member && !repeatable(member->getImplicitObjectArgument(), fuel)) return false;
  for (const Expr* arg : call->arguments())
    if (!repeatable(arg, fuel)) return false;
  if (optionalSpec(method->getParent()))
    return (isa<CXXConversionDecl>(method) && method->getReturnType()->isBooleanType()) ||
           method->getOverloadedOperator() == OO_Star;
  if (!member || !method->isInstance() || pork::library::systemDeclaration(*method) ||
      !method->getReturnType()->isBooleanType())
    return false;
  for (const auto* p : method->parameters())
    if (!p->getType()->isArithmeticType()) return false;
  return repeatable(singleReturn(*method), fuel);
}

}  // namespace

// Both translations must visit the same invariants, on the same owned
// fields. Do not follow references or admit another implicit invariant
// below a checked leaf. Leave all unfamiliar representations alone.
bool Translator::reusableInside(const CXXMethodDecl& inv) {
  if (options_.gold || options_.outsideContracts || contractOf_ || declaredExit_ ||
      !inv.isConst() || inv.isVolatile() ||
      inv.isVirtual() ||
      inv.getNumParams() || !inv.getReturnType()->isBooleanType() || !singleReturn(inv) ||
      isTrustedCallee(inv) || constSelfPointer(inv) || inv.getParent()->getNumBases()) return false;
  unsigned fuel = 512;
  bool found = false;
  auto owned = [&](auto&& visit, QualType t, unsigned depth, bool below) -> bool {
    if (!fuel || depth > 8 || t->isReferenceType() || t.isVolatileQualified()) return false;
    --fuel;
    if (t->isArithmeticType() || t->isEnumeralType()) return true;
    if (const auto* at = ownedArray(t)) return visit(visit, at->getElementType(), depth + 1, below);
    const auto* rd = t->getAsCXXRecordDecl();
    if (!rd || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (const auto* spec = optionalSpec(rd)) return visit(visit, optionalValue(*spec), depth + 1, below);
    if (const auto* spec = vectorSpec(rd)) return visit(visit, optionalValue(*spec), depth + 1, below);
    if (pork::library::systemDeclaration(*rd) || rd->isUnion() || rd->isPolymorphic() || rd->getNumBases())
      return false;
    if (depth) {
      if (const auto* leaf = invariantOf(t)) {
        if (below || invariantHelper(*leaf, fd_) || invariantHelper(*leaf, inv) || !leaf->isConst() ||
            leaf->isVolatile() || leaf->getNumParams() || !leaf->getReturnType()->isBooleanType() ||
            leaf->isVirtual() || isTrustedCallee(*leaf) || constSelfPointer(*leaf) ||
            !repeatable(singleReturn(*leaf), fuel)) return false;
        found = true;
        below = true;
      }
    }
    for (const auto* f : rd->fields())
      if (f->isMutable() || owning_.owning(f) || !visit(visit, f->getType(), depth + 1, below)) return false;
    return true;
  };
  return owned(owned, selfTypeOf(inv), 0, false) && found;
}

// Consume a pair together. The scope lasts for these two checks only.
// An assertion can fail and execution continue, so pass the actual bit.
// A different translation unit may lack the specialized entry point.
std::string Translator::invariantChecks(const std::vector<Cond>& conditions, bool assume, bool location) {
  auto check = [&](const Cond& c, const std::string& value) {
    return (location ? c.line : "") + (assume ? "  __CPROVER_assume(" + value + ");\n"
                                              : "__CPROVER_assert(" + value + ", " + quoted(c.what) + ");\n");
  };
  std::string text;
  for (std::size_t i = 0; i < conditions.size(); ++i) {
    const auto& c = conditions[i];
    if (i + 1 == conditions.size() || conditions[i + 1].withInside.empty()) {
      text += check(c, c.text);
      continue;
    }
    const auto& next = conditions[++i];
    const std::string callee = next.text.substr(0, next.text.find('('));
    text += "#if defined(PORK_INSIDE_" + callee + ") && !defined(PORK_FREE_INSIDE) && "
            "!defined(PORK_REACH_" + callee + ") && !defined(PORK_VECTOR_B)\n";
    text += (location ? c.line : "") + "{ _Bool pork_inside = " + c.text + ";\n";
    text += check(c, "pork_inside") + check(next, next.withInside) + "}\n#else\n";
    text += check(c, c.text) + check(next, next.text) + "#endif\n";
  }
  return text;
}

// Typinvarianter: förvillkor för parametrar och *this, eftervillkor för
// T&-parametrar, *this i en icke-const-metod och resultatet (s.invPost).
// De står först i s.pre, i parameterordning (s.invariantsAt), och antas och
// kontrolleras före PORK_PRE/PORK_POST: ett kontrakt som anropar en metod på
// objektet förutsätter invarianten, och metoden kontrollerar den vid inträdet.
std::expected<void, std::string> Translator::addTypeInvariants(RunState& s, const TranslationSignature& signature) {
  auto invariant = [&](QualType t, const std::string& value, bool before, bool after, const std::string& name) {
    // SLV-19: the objects inside it (fields, elements, an optional's value)
    std::set<std::string> types;
    // SLV-19: also the objects its reference fields reach (a context). The
    // function may write them through a const object too, so they are
    // checked on exit whenever they are there; a dispatching call and a
    // contract then assume them after their new values (havocInto).
    std::set<std::string> ownTypes;
    // The two conditions are compared below: give their loops the same
    // counters, or a std::array or std::vector alone makes them differ.
    const unsigned loopsBefore = loops_;
    std::string owned = nestedInvariants(t, value, ownTypes);
    bool paired = false;
    loops_ = loopsBefore;
    if (std::string nested = nestedInvariants(t, value, types, 0, true); !nested.empty()) {
      paired = nested == owned;
      std::string which;
      for (const std::string& n : types) which += (which.empty() ? "'" : ", '") + n + "'";
      std::string what = "invariant of " + which + " inside '" + name + "'";
      if (before) {
        s.pre.insert(s.pre.begin() + static_cast<std::ptrdiff_t>(s.invariantsAt++),
                   {lineOf(fd_.getLocation()), nested, what + " on entry to '" + displayName(fd_) + "'", true});
        out_.insideInvariants.push_back("the " + what);
      }
      if (after || nested != owned) s.invPost.push_back({"", nested, what + " on exit from '" + displayName(fd_) + "'"});
    }
    const CXXMethodDecl* inv = invariantOf(t);
    if (inv == nullptr || invariantHelper(*inv, fd_)) return;
    out_.contractCallees.insert(usrOf(*inv));
    std::string call = cFunctionName(*inv) + "(" + (constSelfPointer(*inv) ? "&(" + value + ")" : value) + ")";
    std::string type = inv->getParent()->getQualifiedNameAsString();
    std::string checked;
    if (paired && reusableInside(*inv))
      checked = cFunctionName(*inv) + "__inside(" + value + ", pork_inside)";
    if (before)
      s.pre.insert(s.pre.begin() + static_cast<std::ptrdiff_t>(s.invariantsAt++),
                   {lineOf(fd_.getLocation()), call, "invariant of '" + type + "' on entry to '" + displayName(fd_) + "'", false, checked});
    if (after)
      s.invPost.push_back({"", call, "invariant of '" + type + "' on exit from '" + displayName(fd_) + "'", false, checked});
  };
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && objectMember(md))
    // SLV-93: en destruktor avslutar objektets livstid: invarianten gäller
    // vid ingången men behöver inte återställas.
    invariant(selfTypeOf(*md), selfIsPointer() ? "*self" : "self", s.ctor == nullptr,
              self_ == Self::pointer && !isa<CXXDestructorDecl>(fd_), "*this");
  for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
    const ParmVarDecl* p = fd_.getParamDecl(i);
    // STN-254: n > 0 (C11 6.7.6.2p5, evaluated on entry, 6.9.1p10) and the
    // array a points to has n elements (6.7.6.2p6: the types the call
    // converts between are compatible only then).
    const auto& param = signature.parameters[i];
    if (!param.variableArrayElement.isNull()) {
      unsigned j = 0;
      while (j < fd_.getNumParams() && fd_.getParamDecl(j) != param.length) ++j;
      std::string n = varName(*param.length, j), a = varName(*p, i);
      std::string cond = "(" + n + " > 0 && (" + a + ".data == 0 || " + a + ".size == (unsigned long)" + n + "))";
      s.pre.insert(s.pre.begin() + static_cast<std::ptrdiff_t>(s.invariantsAt++),
                 {lineOf(fd_.getLocation()), cond,
                  "length of the array '" + p->getNameAsString() + "' points to is '" +
                      param.length->getNameAsString() + "', above 0, on entry to '" + displayName(fd_) + "'"});
      continue;
    }
    bool pointer = pointers_.contains(p);
    // SLV-19, SLV-50: the object behind a pointer to non-const, when it is not
    // null: on entry and on exit, as for a T& parameter.
    if (QualType pt = p->getType(); pt->isPointerType() && !pt->getPointeeType().isConstQualified() &&
                                    pt->getPointeeType()->isRecordType() && !pointer) {
      std::string n = varName(*p, i);
      if (std::string c = invariantCondition(pt->getPointeeType(), "(*" + n + ")"); !c.empty()) {
        std::string cond = "(" + n + " == 0 || (" + c + "))";
        std::string what = "invariant of the object behind '" + p->getNameAsString() + "'";
        s.pre.insert(s.pre.begin() + static_cast<std::ptrdiff_t>(s.invariantsAt++),
                   {lineOf(fd_.getLocation()), cond, what + " on entry to '" + displayName(fd_) + "'"});
        s.invPost.push_back({"", cond, what + " on exit from '" + displayName(fd_) + "'"});
      }
      continue;
    }
    invariant(p->getType(), (pointer ? "*" : "") + varName(*p, i), true,
              pointer && !p->getType()->getPointeeType().isConstant(ctx_), p->getNameAsString());
  }
  if (!fd_.getReturnType()->isVoidType() && !fd_.getReturnType()->isReferenceType() &&
      !fd_.getReturnType()->isPointerType())
    invariant(fd_.getReturnType(), "pork_result", false, true, "the result");
  return {};
}

// En override (eller en definierad virtuell metod) ärver gränssnittets
// förvillkor: antas i beviset, kontrolleras vid direkta anrop.
std::expected<void, std::string> Translator::addInheritedPreconditions(RunState& s) {
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && md->isVirtual() && contractOf_ == nullptr) {
    std::vector<const CXXMethodDecl*> todo{md};
    std::set<const CXXMethodDecl*> seen;
    while (!todo.empty()) {
      const CXXMethodDecl* u = todo.back();
      todo.pop_back();
      if (!seen.insert(u).second) continue;
      todo.insert(todo.end(), u->begin_overridden_methods(), u->end_overridden_methods());
      TRY(it, cType(ctx_.getCanonicalTagType(u->getParent())));
      std::string macro = interfaceContractName(*u) + "__inh";
      out_.inherits[macro] = usrOf(*u);
      std::string call = macro + "(" + (u->isConst() ? "((" + it + "){0})" : "&(" + it + "){0}");
      for (unsigned i = 0; i < fd_.getNumParams(); ++i) call += ", " + varName(*fd_.getParamDecl(i), i);
      s.pre.push_back({lineOf(fd_.getLocation()), call + ")", "precondition of the contract of '" + displayName(*u) + "'"});
    }
  }
  return {};
}

// The values a postcondition or PORK_UNCHANGED compares with (s.old, at
// the start of the body; s.savedOlds and s.kept for the contract), and the
// checks at each return (postCheck_).
std::expected<void, std::string> Translator::addSavedValues(RunState& s) {
  // PORK_OLD(e) i eftervillkoren (SLV-51): e sparas när förvillkoren
  // antagits, som PORK_UNCHANGED; i eftervillkoret står kopian. I
  // kontraktsversionen sparas e före de nya värdena.
  {
    std::vector<const CallExpr*> found;
    std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
      if (st == nullptr) return;
      if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && oldValue(c) != nullptr) {
        found.push_back(c);
        return;
      }
      for (const Stmt* k : st->children()) walk(k);
    };
    for (const Postcondition& post : s.posts) walk(post.condition);
    if (!found.empty() && contractOf_ != nullptr) return fail("PORK_OLD in an interface contract (not translated yet)");
    for (const CallExpr* c : found) {
      const Expr* e = oldValue(c);
      TRY(ct, cType(e->getType()));
      auto v = contractExpr(e);
      if (!v) return std::unexpected(v.error());
      std::string name = "pork_oldv" + std::to_string(olds_.size());
      olds_[c] = name;
      s.savedOlds += ct + " " + name + " = " + *v + ";\n";
    }
    s.old += s.savedOlds;
  }
  // Eftervillkoret i funktionen: värdeparametrar är ingångsvärdena (kopior
  // tas först), T& och *this slutvärdena; kontrolleras vid varje return.
  if (!s.posts.empty()) {
    PostNames entryNames;
    for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
      const ParmVarDecl* p = fd_.getParamDecl(i);
      if (pointers_.contains(p) || p->getName().empty()) continue;
      if (stdFunctions_.contains(p)) continue;  // SLV-241: never changed, no value to copy
      std::string copy = "pork_old_" + varName(*p, i);
      if (p->getType()->isPointerType()) {  // SLV-50: pekarvärdet vid ingången
        TRY(pt, pointerCType(p->getType()));
        s.old += pt + copy + " = " + varName(*p, i) + ";\n";
        entryNames[p] = copy;
        continue;
      }
      TRY(ct, cType(p->getType().getNonReferenceType()));
      s.old += ct + " " + copy + " = " + varName(*p, i) + ";\n";
      entryNames[p] = copy;
    }
    TRY(check, postText(s.posts, "pork_result", PostUse::check, std::move(entryNames)));
    postCheck_ = "__CPROVER_assert(" + check + ", " + quoted("postcondition of '" + displayName(fd_) + "'") + ");";
  }
  // PORK_UNCHANGED (SLV-49): värdet sparas när förvillkoren antagits och
  // jämförs vid varje return. Kontraktsversionen sparar det före de nya
  // värdena och antar likheten efter.
  for (const Expr* e : s.unchanged) {
    TRY(ct, cType(e->getType()));
    auto v = contractExpr(e);
    if (!v) return std::unexpected(v.error());
    std::string name = "pork_unchanged" + std::to_string(s.kept.size());
    s.kept.push_back({ct, name, *v, "unchanged value of '" + displayName(fd_) + "': " + sourceText(*e)});
    s.old += ct + " " + name + " = " + *v + ";\n";
  }
  std::string keptChecks;
  for (const RunState::Kept& k : s.kept)
    keptChecks += (keptChecks.empty() ? "" : "\n") + std::string("__CPROVER_assert((") + k.text + ") == " + k.name +
                  ", " + quoted(k.what) + ");";
  if (!keptChecks.empty()) postCheck_ = keptChecks + (postCheck_.empty() ? "" : "\n" + postCheck_);
  if (!s.invPost.empty()) {
    std::string checks = invariantChecks(s.invPost, false, false);
    if (postCheck_.empty()) checks.pop_back();
    postCheck_ = checks + postCheck_;
  }
  return {};
}

// The body: what the translation adds before it, its statements, the
// destructors at its end and the saved values first.
Text Translator::translateBody(RunState& s) {
  std::string rest;
  // SLV-179: a vector parameter whose capacity is followed: any value at
  // least its size on entry, the same until a change that may reallocate.
  for (const ParmVarDecl* p : fd_.parameters())
    if (capacityFloor(*p)) {
      std::string n = varName(*p), cap = n + "__cap";
      std::string v = pointers_.contains(p) ? "(*" + n + ")" : n;
      rest += "unsigned long " + cap + " = " + nondet("unsigned long") + ";\n__CPROVER_assume(" + cap + " >= " + v +
              ".size);\n";
    }
  if (s.ctor != nullptr) {
    TRY(inits, ctorInits(*s.ctor));
    rest += inits;
  }
  // SLV-150: the statements the translation adds before the body (a
  // followed capacity, the initializers) are on the function's line.
  rest = linesAt(rest, lineOf(fd_.getLocation()));
  scopes_.emplace_back();  // SLV-74: funktionskroppens lokaler
  // SLV-74: the function destroys its parameters by value (calleeDestroys),
  // after its locals.
  for (unsigned i = 0; i < fd_.getNumParams(); ++i)
    if (const ParmVarDecl* p = fd_.getParamDecl(i); calleeDestroys(p->getType())) {
      std::string n = varName(*p, i);
      scopes_.back().push_back(destructorCall(*directDestructor(p->getType()), pointers_.contains(p) ? n : "&" + n));
    }
  for (std::size_t k = s.first; k < s.stmts.size(); ++k) {
    const Stmt* const* it = &s.stmts[k];
    directChild_ = withoutHints(*it);
    TRY(text, stmt(*it));
    rest += reached(*it) + text;
  }
  rest += destroyFrom(0);  // slutet av en void-funktion (efter return: död C)
  scopes_.pop_back();
  if (!postCheck_.empty() && fd_.getReturnType()->isVoidType())
    rest += linesAt(postCheck_, lineOf(s.bodyEnd)) + "\n";  // slutet av en void-funktion
  // SLV-158: whether each std::stop_token parameter has shown a stop.
  for (const ParmVarDecl* p : fd_.parameters())
    if (stopState(*p)) s.old = "_Bool " + varName(*p) + "__stopped = 0;\n" + s.old;
  // The saved values (PORK_OLD, PORK_UNCHANGED) too.
  rest = linesAt(s.old, lineOf(fd_.getLocation())) + rest;
  postCheck_.clear();
  for (const std::string& m : issuedMarks_) {
    std::size_t n = 0;
    for (const std::string* text : {&lambdaDefs_, &rest})
      for (std::size_t at = text->find(m); at != std::string::npos; at = text->find(m, at + 1)) ++n;
    if (n != 1)
      return fail("a side effect inside an expression would be evaluated " + std::to_string(n) +
                  " times in the translation (not translated yet)");
  }
  return rest;
}

// The function with its preconditions checked (the definition), or
// assumed (the entry of its own proof).
std::string Translator::defineFunction(const RunState& s, const TranslationHarness& frame, const std::string& name,
                                       bool assume) {
  std::string text = s.where + frame.ret + " " + name + "(" + frame.params + ")\n{\n";
  if (!assume) {
    text += invariantChecks(s.pre, false, true);
  } else {
    for (const Cond& c : s.pre) {
      // SLV-52: a second reachability run leaves these out, to tell a line
      // that they rule out from one beyond the model's bounds.
      if (c.inside) text += "#ifndef PORK_FREE_INSIDE\n";
      text += c.line + "__CPROVER_assume(" + c.text + ");\n";
      if (c.inside) text += "#endif\n";
    }
  }
  if (assume) text += s.gated;
  // SLV-133: a precondition that Silver tries for a tip.
  if (assume) text += "#ifdef PORK_TRY_PRE\n__CPROVER_assume(PORK_TRY_PRE);\n#endif\n";
  for (const auto& [shadow, decl] : shadows_) text += linesAt(decl, s.where);
  return text + s.body + "}\n";
}

// DIA-9: `f__exit(_Bool *pork_raised, ...)` with the body: an uncaught
// throw of the declared type, or a call's propagated exit of it, checks
// the guard as in the proof and then leaves with *pork_raised set.
std::string Translator::exitDefinition(const RunState& s) {
  const std::string escape = "__CPROVER_assert(pork_exit_allowed, " +
                             quoted("throw " + out_.exitType + " outside PORK_THROWS_IF") + ");\n__CPROVER_assume(0);";
  const std::string leave = "__CPROVER_assert(pork_exit_allowed, " +
                            quoted("throw " + out_.exitType + " outside PORK_THROWS_IF") + ");\n*pork_raised = 1;\nreturn" +
                            (fd_.getReturnType()->isVoidType() ? "" : " 0") + ";";
  std::string body = s.body;
  for (std::size_t at = body.find(escape); at != std::string::npos; at = body.find(escape, at + leave.size()))
    body.replace(at, escape.size(), leave);
  std::string text = s.where + exitSignature_ + "\n{\n  *pork_raised = 0;\n" + invariantChecks(s.pre, false, true);
  for (const auto& [shadow, decl] : shadows_) text += linesAt(decl, s.where);
  return text + body + "}\n";
}

// The prototype and the definition, with the precondition as a predicate
// (SLV-125) when there is a postcondition.
void Translator::buildDefinition(RunState& s, const TranslationHarness& frame) {
  out_.prototype = frame.ret + " " + out_.name + "(" + frame.params + ");\n";
  // SLV-125: the precondition as a predicate, for loops that have it as
  // their invariant. Both the definition and the contract carry it.
  // A method too (SLV-125: a step called on *this), not a special member.
  if (!s.posts.empty() && contractOf_ == nullptr &&
      !isa<CXXConstructorDecl, CXXDestructorDecl, CXXConversionDecl>(fd_)) {
    std::string all;
    for (const Cond& c : s.pre) all += (all.empty() ? "" : " && ") + std::string("(") + c.text + ")";
    std::string guard = "PORK_HOLDS_" + out_.name;
    s.holds = "#ifndef " + guard + "\n#define " + guard + "\n_Bool " + out_.name + "__holds(" + frame.params +
              ")\n{\n  return " + (all.empty() ? "1" : all) + ";\n}\n#endif\n";
    // Declared with the prototype: a loop calls it before the definition
    // or contract (ESBMC refuses an implicit declaration).
    out_.prototype += "_Bool " + out_.name + "__holds(" + frame.params + ");\n";
  }
  // A direct call still evaluates the nested invariants itself. Only
  // adjacent generated checks can supply the result. The root entry,
  // including its optional inside assumption, stays independent.
  const auto* md = dyn_cast<CXXMethodDecl>(&fd_);
  if (md && self_ == Self::value && s.posts.empty() && s.kept.empty() && s.pre.size() == 1 && s.pre.front().inside &&
      hasAnnotation(*md, Annotation::invariant) && reusableInside(*md)) {
    const std::string name = out_.name + "__inside";
    TranslationHarness checked = frame;
    checked.params += ", _Bool pork_inside";
    out_.prototype += "#define PORK_INSIDE_" + out_.name + " 1\n" + frame.ret + " " + name +
                      "(" + checked.params + ");\n";
    auto specialized = s;
    specialized.pre.front().text = "pork_inside";
    out_.definition = lambdaDefs_ + defineFunction(specialized, checked, name, false);
    out_.definition += s.where + frame.ret + " " + out_.name + "(" + frame.params + ")\n{\n  return " +
                       name + "(self, " + s.pre.front().text + ");\n}\n";
  } else {
    out_.definition = lambdaDefs_ + s.holds + defineFunction(s, frame, out_.name, false);
  }
}

// The text of the contract version (buildContract), and on the way the
// Gold queries (s.goldQuery, s.candidate, s.equalResults).
Text Translator::contractText(RunState& s, const TranslationHarness& frame) {
  std::string head = declaredExit_ ? s.where + exitSignature_ + "\n{\n"
                                   : s.where + frame.ret + " " + out_.name + "(" + frame.params + ")\n{\n";
  head += invariantChecks(s.pre, false, true);
  for (unsigned i : nonNullParams_)
    head += "  __CPROVER_assert(" + varName(*fd_.getParamDecl(i), i) + " != 0, " +
         quoted("non-null '" + fd_.getParamDecl(i)->getNameAsString() + "' of '" + displayName(fd_) + "'") + ");\n";
  // SLV-246: the parameters already hold the converted argument values.
  // Choose the exit before creating a result or assuming a normal post.
  if (declaredExit_) {
    head += "  *pork_raised = (" + exitGuard_ + ") && " + nondet("_Bool") + ";\n";
    head += "  if (*pork_raised) return" + std::string(fd_.getReturnType()->isVoidType() ? "" : " 0") + ";\n";
    if (declaredNoReturn(fd_)) head += "  __CPROVER_assume(0);\n";
  }
  // The contract and the Gold query share the old values, arbitrary
  // outputs, type invariants and UNCHANGED constraints, in that order.
  std::string c;
  for (const RunState::Kept& k : s.kept) c += "  " + k.type + " " + k.name + " = " + k.text + ";\n";
  c += s.savedOlds;
  const auto beforeOutputs = c.size();
  // *this och T&: nya värden; const& till en objekttyp: det dess
  // kontextreferenser pekar på (även en const-metod kan skriva genom dem).
  if (self_ != Self::none) {
    TRY(h, havocInto(selfTypeOf(llvm::cast<CXXMethodDecl>(fd_)),
                     selfIsPointer() ? "(*self)" : "self", self_ == Self::pointer, true));
    c += h;
  }
  for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
    const ParmVarDecl* p = fd_.getParamDecl(i);
    // SLV-241: a call of the target may write what its captures by
    // reference name.
    if (stdFunctions_.contains(p)) {
      TRY(h, capturedHavoc(*p));
      c += h;
      continue;
    }
    // the elements of a std::span<T> parameter get new values, as
    // the object behind a T&: the function may have written them.
    if (const auto* ss = silverSpanSpec(p->getType().getNonReferenceType()); ss != nullptr && writableSpan(*ss)) {
      TRY(h, havocSpan(*ss, pointers_.contains(p) ? "(*" + varName(*p, i) + ")" : varName(*p, i)));
      c += h;
      continue;
    }
    // SLV-50: objektet bakom en T* som inte är null får nya värden.
    if (p->getType()->isPointerType()) {
      QualType pointee = p->getType()->getPointeeType();
      if (pointee.isConstQualified()) continue;
      std::string n = varName(*p, i);
      TRY(h, havocInto(pointee, "(*" + n + ")", true, true));
      if (!h.empty()) c += "  if (" + n + " != 0) {\n" + h + "  }\n";
      continue;
    }
    if (!p->getType()->isReferenceType()) continue;
    bool pointer = pointers_.contains(p);
    bool writable = !p->getType()->getPointeeType().isConstant(ctx_);  // const std::string& är en pekare (SLV-59)
    TRY(h, havocInto(p->getType().getNonReferenceType(), pointer ? "(*" + varName(*p, i) + ")" : varName(*p, i),
                     writable, true));
    c += h;
  }
  const bool unchangedInputs = c.size() == beforeOutputs;
  std::string resultConstraints;
  if (!fd_.getReturnType()->isVoidType()) {
    const bool receiver = self_ == Self::pointer && fd_.getReturnType()->isLValueReferenceType() &&
                          returnsOwnClass(fd_);
    c += "  " + frame.ret + " pork_result = " + (receiver ? selfValue() : nondet(frame.ret)) + ";\n";
    if (!fd_.getReturnType()->isPointerType())
      resultConstraints = assumeValid(fd_.getReturnType().getNonReferenceType(), "pork_result");
  }
  // A bit_cast can return NaN or infinity even when model inputs are
  // finite. Keep the finite constraint only in the ordinary contract
  // and restriction query, never in the two-s.candidate comparison.
  const auto resultAt = c.size();
  c += resultConstraints;
  c += invariantChecks(s.invPost, true, false);
  for (const RunState::Kept& k : s.kept) c += "  __CPROVER_assume((" + k.text + ") == " + k.name + ");\n";
  if (!s.posts.empty()) {
    TRY(post, postText(s.posts, "pork_result", PostUse::assume));
    const std::string condition = assumedChecks(post);
    // GLD-8: a declared exit asks the question of its normal exit, which a
    // [[noreturn]] function does not have; the guard question it has.
    if (options_.gold && contractOf_ == nullptr) {
      std::string assumptions;
      for (const Cond& p : s.pre) assumptions += p.line + "__CPROVER_assume(" + p.text + ");\n";
      for (unsigned i : nonNullParams_)
        assumptions += "  __CPROVER_assume(" + varName(*fd_.getParamDecl(i), i) + " != 0);\n";
      assumptions += s.gated;
      s.goldQuery = s.where + "void " + out_.name + "__gold(" + frame.params + ")\n{\n" + assumptions;
      // GLD-8: whether the guard holds for every allowed input, or (with
      // PORK_EXIT_NEVER) for none.
      if (declaredExit_)
        s.exitGuardQuery = s.where + "void " + out_.name + "__exitq(" + frame.params + ")\n{\n" + assumptions +
                           "#ifdef PORK_EXIT_NEVER\n  __CPROVER_assert(!(" + exitGuard_ + "), " +
                           quoted(kExitGuardMarker) + ");\n#else\n  __CPROVER_assert(" + exitGuard_ + ", " +
                           quoted(kExitGuardMarker) + ");\n#endif\n}\n";
      const bool normalExit = !(declaredExit_ && declaredNoReturn(fd_));
      if (!normalExit) s.goldQuery.clear();
      // A separate question about the return value. Reuse one input
      // only if choosing an output cannot change the caller's storage.
      QualType result = fd_.getReturnType().getCanonicalType();
      bool exactFloat = binaryFloat(result) && !unsupportedFloatingMode(fd_) &&
                        ctx_.getTargetInfo().getTriple().getArch() == llvm::Triple::x86_64;
      if (normalExit && unchangedInputs && (result->isIntegerType() || result->isEnumeralType() || exactFloat)) {
        if (auto same = sameValue(result, "pork_first", "pork_second", false)) {
          s.equalResults = *same;
          std::string choices = c;
          if (exactFloat) choices.erase(resultAt, resultConstraints.size());
          // GLD-5 over (exit kind, result): each choice may take the exit
          // where the guard holds, before any normal result.
          const std::string exit =
              declaredExit_ ? "  *pork_exit = (" + exitGuard_ + ") && " + nondet("_Bool") +
                                  ";\n  if (*pork_exit) return 0;\n"
                            : std::string();
          s.candidate = s.where + frame.ret + " " + out_.name + "__candidate(" +
                        (declaredExit_ ? "_Bool *pork_exit, " : "") + frame.params + ")\n{\n" + assumptions + exit +
                        choices + "  __CPROVER_assume(" + condition + ");\n  return pork_result;\n}\n";
        }
      }
      if (normalExit)
        s.goldQuery += c + s.where + "  __CPROVER_assert(" + condition + ", " + quoted(kGoldMarker) + ");\n}\n";
    }
    c += "  __CPROVER_assume(" + condition + ");\n";
  }
  c += fd_.getReturnType()->isVoidType() ? "}\n" : "  return pork_result;\n}\n";
  // SLV-18: a lambda the contract calls (in std::all_of) is defined with
  // the body, which a caller does not have. The precondition is checked
  // at the call, so its lambdas keep their checks; the postcondition's
  // are assumed there.
  std::string pre = s.holds + head;  // the precondition as a predicate too
  const std::string checked = lambdaCopies(pre, false);
  const std::string assumed = lambdaCopies(c, true);
  return checked + assumed + pre + c;
}

// SLV-18: copies of the lambdas text calls, directly or through each
// other, with `__checked` or `__assumed` added to the name, renamed in text
// too. A copy for a postcondition assumes pork's checks (as assumedChecks
// does for the condition itself); the body's reachability markers are left
// out of both.
std::string Translator::lambdaCopies(std::string& text, bool assumed) const {
  std::vector<bool> used(lambdaDefList_.size(), false);
  std::string scan = text;
  // A lambda may call only lambdas defined before it: one pass from the last.
  for (std::size_t i = lambdaDefList_.size(); i-- > 0;) {
    if (scan.find(lambdaDefList_[i].first + "(") == std::string::npos) continue;
    used[i] = true;
    scan += lambdaDefList_[i].second;
  }
  const std::string suffix = assumed ? "__assumed(" : "__checked(";
  auto rename = [&](std::string& t) {
    for (std::size_t i = 0; i < lambdaDefList_.size(); ++i) {
      if (!used[i]) continue;
      const std::string from = lambdaDefList_[i].first + "(", to = lambdaDefList_[i].first + suffix;
      for (std::size_t at = t.find(from); at != std::string::npos; at = t.find(from, at + to.size()))
        t.replace(at, from.size(), to);
    }
  };
  const std::string reach = "#ifdef " + reachMacro(out_.name) + "\n";
  std::string defs;
  for (std::size_t i = 0; i < lambdaDefList_.size(); ++i) {
    if (!used[i]) continue;
    std::string def = lambdaDefList_[i].second;
    for (std::size_t at = def.find(reach); at != std::string::npos; at = def.find(reach, at)) {
      const std::size_t end = def.find("#endif\n", at);
      if (end == std::string::npos) break;
      def.erase(at, end + 7 - at);
    }
    rename(def);
    defs += assumed ? assumedChecks(def) : def;
  }
  rename(text);
  return defs;
}

// Kontraktsversionen (modulärt bevis): förvillkoret kontrolleras, sedan
// godtyckliga nya värden för T&-parametrar och *this, och ett godtyckligt
// resultat; allt antas giltigt (Silver-funktioner ger giltiga värden) och
// uppfylla eftervillkoret.
std::expected<void, std::string> Translator::buildContract(RunState& s, const TranslationHarness& frame) {
  const bool contracted = !s.posts.empty() || !s.kept.empty() || contractOf_ != nullptr;
  // SLV-163: the contract would return an arbitrary address.
  if (contracted && returnsPath(fd_))
    return fail("a contract of a function that returns a non-const reference (not translated yet)");
  if (contracted) {
    TRY(c, contractText(s, frame));
    out_.contract = c;
    if (options_.outsideContracts) out_.outside = c;
  } else if (options_.outsideContracts && !returnsPath(fd_) && contractOf_ == nullptr &&
             !isa<CXXConstructorDecl, CXXDestructorDecl>(fd_)) {
    // A receipt's caller cannot see the body: without a postcondition the
    // contract only checks the precondition. What it cannot make stays out.
    std::vector<std::pair<std::string, std::string>> decls = out_.decls;
    if (auto c = contractText(s, frame)) out_.outside = *c;
    else out_.decls = std::move(decls);
  }
  // A caller without the body calls the function as a trusted one, by the
  // name of its trusted contract (`geo__div_by__int__int`): the receipt's
  // contract defines that name. A member function has none (not yet).
  if (!out_.outside.empty()) {
    std::vector<std::pair<std::string, std::string>> decls = out_.decls;
    std::map<std::string, std::string> contracts = out_.contracts;
    auto name = contractFor(fd_);
    out_.decls = std::move(decls);
    out_.contracts = std::move(contracts);
    out_.outside = name ? "#define " + out_.name + " " + *name + "\n" + out_.outside : std::string();
  }
  return {};
}

// Gränssnittskontrakt: villkoren som egna funktioner, för Liskov-bevisen.
// Parametrarna är som i kontraktet; i eftervillkoret är värde- och
// const&-parametrar ingångsvärdena, T& slutvärdena (anroparen skickar så).
std::expected<void, std::string> Translator::buildInterfacePredicates(const RunState& s,
                                                                      const TranslationHarness& frame) {
  if (contractOf_ != nullptr) {
    std::string all;
    for (const Cond& c : s.pre) all += (all.empty() ? "" : " && ") + std::string("(") + c.text + ")";
    std::string preFn = "_Bool " + out_.name + "__pre(" + frame.params + ")";
    std::string postParams = fd_.getReturnType()->isVoidType() ? frame.params : frame.ret + " pork_result, " + frame.params;
    std::string postFn = "_Bool " + out_.name + "__post(" + postParams + ")";
    std::string postCond = "1";
    if (!s.posts.empty()) {
      TRY(pc, postText(s.posts, "pork_result", PostUse::check));
      postCond = pc;
    }
    out_.predicates = preFn + "\n{\n  return " + (all.empty() ? "1" : all) + ";\n}\n" + postFn + "\n{\n  return " +
                      postCond + ";\n}\n";
  }
  return {};
}

// Liskov: metoden (och det den överskuggar) mot gränssnittskontraktet.
std::expected<void, std::string> Translator::buildLiskovProofs(const RunState& s, const TranslationHarness& frame) {
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && md->isVirtual() && contractOf_ == nullptr) {
    std::vector<const CXXMethodDecl*> todo{md};
    std::set<const CXXMethodDecl*> seen;
    while (!todo.empty()) {
      const CXXMethodDecl* u = todo.back();
      todo.pop_back();
      if (!seen.insert(u).second) continue;
      todo.insert(todo.end(), u->begin_overridden_methods(), u->end_overridden_methods());
      TRY(it, cType(ctx_.getCanonicalTagType(u->getParent())));
      std::string ic = interfaceContractName(*u);
      std::string selfArg = u->isConst() ? "pork_if" : "&pork_if";
      std::string rest;
      for (std::size_t k = 1; k < frame.inputs.size(); ++k) rest += ", " + frame.inputs[k].a.argument;
      // SLV-19: the type invariants the method assumes on entry (of
      // *this, of its parameters and of what their references reach) hold
      // at every call, as every function keeps them on exit; the contract's
      // caller cannot state them, as it does not see the implementation.
      std::string invariants;
      for (std::size_t k = 0; k < s.invariantsAt && k < s.pre.size(); ++k)
        invariants += (invariants.empty() ? "" : " && ") + std::string("(") + s.pre[k].text + ")";
      std::string invFn;
      if (!invariants.empty())
        invFn = "_Bool " + out_.name + "__inv(" + frame.params + ")\n{\n  return " + invariants + ";\n}\n";
      std::string text = invFn + "void pork_harness(void)\n{\n" + frame.setupA + "  " + it +
                         " pork_if = {0};\n  __CPROVER_assume(" + ic + "__pre(" + selfArg + rest + "));\n";
      if (!invariants.empty()) text += "  __CPROVER_assume(" + out_.name + "__inv(" + frame.argsA + "));\n";
      std::string post;
      if (fd_.getReturnType()->isVoidType()) {
        text += "  " + out_.name + "(" + frame.argsA + ");\n";
        post = ic + "__post(" + selfArg + rest + ")";
      } else {
        text += "  " + frame.ret + " pork_lr = " + out_.name + "(" + frame.argsA + ");\n";
        post = ic + "__post(pork_lr, " + selfArg + rest + ")";
      }
      text += lineOf(fd_.getLocation()) + "  __CPROVER_assert(" + post + ", " +
              quoted("postcondition of the contract of '" + displayName(*u) + "'") + ");\n}\n";
      out_.lsp[usrOf(*u)] = text;
    }
  }
  return {};
}

// The proofs' entries: the function's own proof, and the Gold questions.
std::expected<void, std::string> Translator::buildEntries(const RunState& s, TranslationHarness& frame) {
  if (!s.goldQuery.empty())
    out_.goldEntry =
        s.goldQuery + "void pork_harness(void)\n{\n" + frame.setupA + "  " + out_.name + "__gold(" + frame.argsA + ");\n}\n";
  if (!s.exitGuardQuery.empty())
    out_.exitGuardEntry = s.exitGuardQuery + "void pork_harness(void)\n{\n" + frame.setupA + "  " + out_.name +
                          "__exitq(" + frame.argsA + ");\n}\n";
  if (!s.candidate.empty()) {
    std::string omitted = self_ == Self::none ? "" : "this";
    for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
      if (frame.traced.contains(i)) continue;
      if (!omitted.empty()) omitted += ", ";
      const std::string name = fd_.getParamDecl(i)->getNameAsString();
      omitted += name.empty() ? "argument " + std::to_string(i + 1) : name;
    }
    if (!omitted.empty())
      frame.uniquenessInputs += "  __CPROVER_input(" + quoted("(inputs not shown: " + omitted + ")") + ", 0);\n";
    if (declaredExit_) {
      // GLD-5 over (exit kind, result): both take the exit, or both return
      // the same result.
      auto choose = [&](const std::string& flag) {
        return out_.name + "__candidate(&" + flag + ", " + frame.argsA + ")";
      };
      out_.uniqueEntry = s.candidate + "void pork_harness(void)\n{\n" + frame.setupA + frame.uniquenessInputs +
          "  _Bool pork_exit_1 = 0, pork_exit_2 = 0;\n" +
          "  " + frame.ret + " pork_first = " + choose("pork_exit_1") + ";\n  " + frame.ret + " pork_second = " +
          choose("pork_exit_2") + ";\n" +
          "  __CPROVER_input(\"exit 1\", pork_exit_1);\n  __CPROVER_input(\"exit 2\", pork_exit_2);\n" +
          "  __CPROVER_input(\"result 1\", pork_first);\n  __CPROVER_input(\"result 2\", pork_second);\n" +
          "  __CPROVER_assert(pork_exit_1 == pork_exit_2 && (pork_exit_1 || (" + s.equalResults + ")), " +
          quoted(kUniqueMarker) + ");\n}\n";
    } else {
    std::string choose = out_.name + "__candidate(" + frame.argsA + ")";
    out_.uniqueEntry = s.candidate + "void pork_harness(void)\n{\n" + frame.setupA + frame.uniquenessInputs +
        "  " + frame.ret + " pork_first = " + choose + ";\n  " + frame.ret + " pork_second = " + choose + ";\n" +
        "  __CPROVER_input(\"result 1\", pork_first);\n  __CPROVER_input(\"result 2\", pork_second);\n" +
        "  __CPROVER_assert(" + s.equalResults + ", " + quoted(kUniqueMarker) + ");\n}\n";
    }
  }
  out_.order = orderHarness(frame);
  out_.bodyBounded = inputBounds_ > s.harnessBounds;
  // The method proof covers both alias cases. Exercise the early return
  // on self assignment as well as the transfer between distinct objects.
  std::string entryArgs = frame.argsA;
  if (const auto* effects = owning_.transitions(&fd_); effects && effects->size() == 1 &&
      effects->front().hasPeer && arrayLength(*effects->front().field)) {
    if (frame.inputs.size() != 2 || !selfIsPointer() || fd_.getNumParams() != 1 ||
        !pointers_.contains(fd_.getParamDecl(0)))
      return fail("an array owner peer without two pointer arguments");
    const auto& receiver = frame.inputs[0].a.argument;
    const auto& peer = frame.inputs[1].a.argument;
    entryArgs = receiver + ", (" + nondet("_Bool") + " ? " + receiver + " : " + peer + ")";
  }
  const std::string harness = defineFunction(s, frame, out_.name + "__entry", true) + "void pork_harness(void)\n{\n" +
                              frame.setupA + frame.traceInputs + "  " + out_.name + "__entry(" + entryArgs + ");\n";
  out_.entry = harness + "}\n";
  heapEntry(harness);
  if (!lambdaProbes_.empty()) out_.lambdaEntry = "void pork_harness(void)\n{\n" + lambdaProbes_ + "}\n";
  return {};
}

// The declarations every program starts with: C keywords that are names
// in C++, and the bounds.
void Translator::addBoundDecls() {
  // Words that are keywords in C but names in C++ (`int restrict`): in
  // every program, before any translated text, so that the C keeps them
  // as names. The C++ name stays what C++ says; the C one gets `_pork`.
  out_.decls.insert(out_.decls.begin(), {"pork_c_keywords", std::string(kCKeywords)});
  // the bounds first, and the larger ones for the second proof.
  {
    const unsigned wide = 2 * options_.vectorBound, wideCap = wide + options_.vectorGrowth;
    out_.decls.insert(out_.decls.begin(),
                      {"pork_bounds", "#ifndef PORK_BOUND\n#define PORK_BOUND " + std::to_string(options_.vectorBound) +
                                          "ul\n#endif\n#ifndef PORK_CAP\n#define PORK_CAP " +
                                          std::to_string(capacity()) + "ul\n#endif\n#ifndef PORK_LIM\n#ifdef PORK_VECTOR_B\n"
                                          "#define PORK_LIM 9223372036854775807ul\n#else\n#define PORK_LIM PORK_CAP\n"
                                          "#endif\n#endif\n"});
    out_.vectorB = modelBFits();
    out_.divisors = divisorParams();
    out_.boundedB = otherBound_;
    if (out_.bounded || out_.harnessBounded || out_.bodyBounded) {
      out_.wideBound = wide;
      out_.sizeBound = options_.vectorBound;
      out_.widePrefix = "#define PORK_BOUND " + std::to_string(wide) + "ul\n#define PORK_CAP " +
                        std::to_string(wideCap) + "ul\n" + std::string(kRoundsMarker) +
                        std::to_string(std::max(options_.unwind, wideCap) + 1) + " */\n";
    }
  }
}

// Preconditions a bound search can try (out_.boundCandidates), or why
// there are none (out_.boundSkip).
void Translator::findBoundCandidates(const RunState& s) {
  if (options_.findBound && s.gated.empty() && !contractOf_ && !fd_.isTemplated() &&
      !fd_.isTemplateInstantiation() && !s.ctor && !isa<CXXDestructorDecl>(fd_)) {
    // Use only named integer values whose spelling survives translation.
    // Avoid templates, packs, references and expressions involving locals.
    std::vector<const ParmVarDecl*> inputs;
    for (const auto* p : fd_.parameters()) {
      QualType t = p->getType();
      if (!t->isIntegerType() || t->isBooleanType() || t.isVolatileQualified() ||
          !p->getIdentifier() || varName(*p, p->getFunctionScopeIndex()) != p->getNameAsString())
        continue;
      inputs.push_back(p);
    }
    auto operand = [&](const Expr* e) -> const ParmVarDecl* {
      const auto* ref = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
      if (!ref) return nullptr;
      for (const auto* p : inputs)
        if (p == ref->getDecl()) return p;
      return nullptr;
    };
    auto add = [&](std::string condition) {
      auto& list = out_.boundCandidates;
      if (list.size() < 6 && std::ranges::find(list, condition) == list.end())
        list.push_back(std::move(condition));
    };
    // The witness and the entry function have the same self parameter.
    // Use direct fields only, with the size representation of modeled sequences.
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md && objectMember(md) &&
        !md->getParent()->isLambda() && !md->getParent()->isUnion() &&
        selfTypeOf(*md)->getAsCXXRecordDecl() == md->getParent()) {
      for (unsigned cap : {4u, 1u}) {
        if (cap >= options_.vectorBound) continue;
        for (const auto* field : md->getParent()->fields()) {
          QualType t = field->getType();
          if (!field->getIdentifier() || t->isReferenceType() || t.isVolatileQualified() || !sequenceSpec(t))
            continue;
          std::string name = field->getNameAsString();
          std::string limit = " <= " + std::to_string(cap);
          std::string c = (selfIsPointer() ? "self->" : "self.") + name + ".size" + limit;
          add(c);
          out_.receiverBounds[c] = "this->" + name + ".size()" + limit;
        }
      }
    }
    for (int limit : {1024, 16}) {
      std::string n = std::to_string(limit);
      // The guards keep arithmetic defined even for signed inputs.
      auto visit = [&](this auto&& self, const Stmt* s) -> void {
        if (!s || isa<LambdaExpr>(s) || out_.boundCandidates.size() >= 6) return;
        if (const auto* b = dyn_cast<BinaryOperator>(s)) {
          auto op = b->getOpcode();
          if (op == BO_Add || op == BO_Sub || op == BO_Mul || op == BO_Div || op == BO_Rem) {
            const auto* lhs = operand(b->getLHS());
            const auto* rhs = operand(b->getRHS());
            if (lhs && rhs && lhs != rhs) {
              std::string x = lhs->getNameAsString(), y = rhs->getNameAsString();
              std::string guard;
              if (lhs->getType()->isSignedIntegerType()) guard += x + " >= 0 && ";
              if (op == BO_Div || op == BO_Rem) guard += y + " > 0 && ";
              else if (rhs->getType()->isSignedIntegerType()) guard += y + " >= 0 && ";
              if (op == BO_Sub) guard += x + " >= " + y + " && ";
              auto expression = [&](const std::string& cap) {
                auto bounds = guard;
                if (op == BO_Add || op == BO_Mul)
                  bounds += x + " <= " + cap + " && " + y + " <= " + cap + " && ";
                return bounds + x + " " + b->getOpcodeStr().str() + " " + y + " <= " + cap;
              };
              auto condition = expression(n);
              add(condition);
              // Even the guarded product must fit in a signed 32-bit int.
              if (limit == 1024 && b->getType()->isIntegerType() && ctx_.getIntWidth(b->getType()) >= 32)
                out_.widerBounds[condition] = {expression("4096"), expression("16384")};
            }
          }
        }
        for (const auto* c : s->children()) self(c);
      };
      visit(fd_.getBody());
      for (const auto* p : inputs) {
        const auto x = p->getNameAsString();
        if (ctx_.getIntWidth(p->getType()) <= (limit == 16 ? 5u : 11u)) continue;
        auto interval = [&](const std::string& cap) {
          return (p->getType()->isSignedIntegerType() ? x + " >= -" + cap + " && " : "") + x + " <= " + cap;
        };
        auto condition = interval(n);
        add(condition);
        if (limit == 1024 && std::ranges::find(out_.boundCandidates, condition) != out_.boundCandidates.end()) {
          unsigned bits = ctx_.getIntWidth(p->getType()) - p->getType()->isSignedIntegerType();
          for (unsigned shift : {12u, 14u, 16u, 20u, 24u})
            if (shift < bits) out_.widerBounds[condition].push_back(interval(std::to_string(1u << shift)));
        }
      }
    }
  }
  if (options_.findBound && out_.boundCandidates.empty()) {
    if (!s.gated.empty()) out_.boundSkip = "explicit proof range";
    else if (contractOf_) out_.boundSkip = "contract definition";
    else if (fd_.isTemplated() || fd_.isTemplateInstantiation()) out_.boundSkip = "function template";
    else if (s.ctor || isa<CXXDestructorDecl>(fd_)) out_.boundSkip = "object construction or destruction";
    else out_.boundSkip = "no eligible integer expression";
  }
}

// A proof that the preconditions can hold together (out_.satisfiable), or
// with none a witness for the bound search (out_.boundWitness).
void Translator::buildSatisfiable(const RunState& s, const TranslationHarness& frame) {
  if (!s.pre.empty() || !s.gated.empty() || !out_.boundCandidates.empty()) {
    std::string sat = s.where + "void " + out_.name + "__sat(" + frame.params + ")\n{\n";
    for (const Cond& c : s.pre) sat += c.line + "__CPROVER_assume(" + c.text + ");\n";
    sat += s.gated;
    // SLV-133: a tip's precondition shall be satisfiable with these.
    sat += "#ifdef PORK_TRY_PRE\n__CPROVER_assume(PORK_TRY_PRE);\n#endif\n";
    sat += s.where + "__CPROVER_assert(0, " + quoted(kSatisfiableMarker) + ");\n}\n";
    auto& witness = s.pre.empty() && s.gated.empty() ? out_.boundWitness : out_.satisfiable;
    witness = sat + "void pork_harness(void)\n{\n" + frame.setupA + "  " + out_.name + "__sat(" + frame.argsA + ");\n}\n";
  }
}

std::expected<CFunction, std::string> Translator::run() {
  if (auto ready = prepareRun(); !ready) return std::unexpected(ready.error());

  // SLV-39: en konstruktor är en metod på ett objekt som inte är giltigt än.
  const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd_);

  // Testramen antar giltighet bara för fält som programmet kan läsa.
  InputReads collect;
  collect.function(&fd_);
  std::set<const FieldDecl*> reads = collect.run();
  reads_ = &reads;

  const auto signature = describeSignature();
  TranslationHarness frame;
  auto built = buildHarness(signature, frame);
  if (!built) {
    reads_ = nullptr;
    return fail(built.error());
  }

  RunState state;
  state.ctor = ctor;
  state.harnessBounds = inputBounds_;
  if (auto read = readContractPrologue(state); !read) return std::unexpected(read.error());

  if (auto added = addTypeInvariants(state, signature); !added) return std::unexpected(added.error());
  if (auto added = addInheritedPreconditions(state); !added) return std::unexpected(added.error());

  if (auto saved = addSavedValues(state); !saved) return std::unexpected(saved.error());
  if (declaredExit_) {
    for (std::size_t k = state.first; k < state.stmts.size(); ++k)
      if (!exitScope(state.stmts[k])) return fail("effects or cleanup in a function with a declared exit");
    if (!out_.proofDomain.empty()) return fail("a proof domain on a declared exit");
    TRY(guard, contractExpr(declaredExit_->guard));
    exitGuard_ = guard;
    out_.exitType = declaredExit_->type->getAsCXXRecordDecl()->getQualifiedNameAsString();
    llvm::raw_string_ostream os(out_.exitGuard);
    declaredExit_->guard->printPretty(os, nullptr, ctx_.getPrintingPolicy());
    if (out_.exitGuard.empty() || out_.exitGuard.find_first_of("\r\n\t") != std::string::npos)
      return fail("cannot display PORK_THROWS_IF");
    state.old = lineOf(declaredExit_->guard->getBeginLoc()) + "_Bool pork_exit_allowed = " + guard + ";\n" + state.old;
    if (declaredNoReturn(fd_))
      postCheck_ = "__CPROVER_assert(0, \"normal return from a noreturn function\");\n" + postCheck_;
  }
  TRY(body, translateBody(state));
  state.body = std::move(body);
  if (!declaredExit_ && !out_.exitCalls.empty()) {
    if (isa<CXXConstructorDecl, CXXDestructorDecl>(fd_)) return fail("exceptional transfer in a special member");
    for (std::size_t k = state.first; k < state.stmts.size(); ++k)
      if (!exitScope(state.stmts[k])) return fail("effects or cleanup across an exceptional transfer");
  }

  state.where = lineOf(fd_.getLocation());
  // Only a root proof or a probe can activate the domain. In particular
  // it is absent from both the ordinary definition and the call contract.
  if (!state.proofConditionText.empty())
    state.gated = "#ifdef PORK_APPLY_PROOF_BOUND\n__CPROVER_assume(" + state.proofConditionText + ");\n#endif\n";
  if (declaredExit_) {
    // A distinct signature prevents an ordinary call from consuming a
    // summary with an exceptional path. Do not export it in a receipt.
    exitSignature_ = frame.ret + " " + out_.name + "__exit(_Bool *pork_raised" +
                     (frame.params == "void" ? "" : ", " + frame.params) + ")";
    out_.prototype = exitSignature_ + ";\n";
    TRY(summary, contractText(state, frame));
    out_.contract = std::move(summary);
    if (auto built = buildEntries(state, frame); !built) return std::unexpected(built.error());
    buildSatisfiable(state, frame);
    // GLD-8: a [[noreturn]] function has no normal exit to ask about. The
    // marker tells Silver that Gold was asked, so gold() can say why; it is
    // never run.
    if (options_.gold && out_.goldEntry.empty() && declaredNoReturn(fd_)) out_.goldEntry = std::string(kNoNormalExit);
    // DIA-9: the body as it runs, for an equivalence: the declared exit
    // sets *pork_raised and returns, where its own proof showed the guard
    // holds. Only Diamond's programs use it; Silver's use the contract.
    out_.comparison.executable = exitDefinition(state);
    out_.comparison.exitType = out_.exitType;
    buildOracle(signature, frame);
    buildComparison(signature, frame, state.pre, state.proofConditionText);
    // The model's bounds, for a receiver whose class has a string field.
    addBoundDecls();
    findUncountedRequests();
    return out_;
  }
  buildDefinition(state, frame);

  if (auto built = buildContract(state, frame); !built) return std::unexpected(built.error());
  if (auto built = buildInterfacePredicates(state, frame); !built) return std::unexpected(built.error());

  if (auto built = buildLiskovProofs(state, frame); !built) return std::unexpected(built.error());
  if (auto built = buildEntries(state, frame); !built) return std::unexpected(built.error());
  buildOracle(signature, frame);
  buildComparison(signature, frame, state.pre, state.proofConditionText);
  addBoundDecls();
  // Självtestet behövs inte när de enda förvillkoren är ärvda (kärnan avgör
  // om kontraktet finns: CFunction::inheritsOnly).
  out_.inheritsOnly = std::ranges::all_of(state.pre, [](const Cond& c) { return c.text.find("__inh(") != std::string::npos; });
  findBoundCandidates(state);
  buildSatisfiable(state, frame);
  // SLV-125: for loops in other units that have this function as their
  // step, and the steps of loops here that other units define.
  if (!state.holds.empty()) out_.step = ownStepContract(fd_);
  out_.stepsWanted = stepsWanted_;
  findUncountedRequests();
  return out_;
}

}  // namespace pork::ctranslate
