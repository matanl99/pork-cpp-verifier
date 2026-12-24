// The translation to C: the harness, run, the flow oracle, C types, arrays, associative containers.
#include "OwnerAssignment.hpp"
#include "ProofCondition.hpp"
#include "SilverOwner.hpp"
#include "Translator.hpp"
#include "TranslationSignature.hpp"
#include "TranslationHarness.hpp"
#include "FunctionPointer.hpp"
#include "Lookup.hpp"
#include "FloatingMode.hpp"
#include "MainArgs.hpp"
#include "DiamondBuffer.hpp"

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
        call->getMethodDecl()->getName() != "size")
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
    else if (!proofCondition(s) && postCondition(s) == nullptr && unchangedValue(s) == nullptr && flowRequirement(s) == nullptr &&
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

// the strict weak order of a comparator bool(T, T) ([alg.sorting]):
// the harness's two arguments a and b, a third c made as the first, and
// the four properties for those values.
std::string Translator::orderHarness(const TranslationHarness& frame) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd_);
  if ((md != nullptr && objectMember(md)) || contractOf_ != nullptr || fd_.getNumParams() != 2 ||
      frame.inputs.size() != 2 || !fd_.getReturnType()->isBooleanType())
    return "";
  QualType a = fd_.getParamDecl(0)->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
  QualType b = fd_.getParamDecl(1)->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
  if (a != b) return "";
  const auto& first = frame.inputs.front();
  const auto thirdName = TranslationHarness::name(2);
  const auto third = first.render(thirdName);
  const std::string args[] = {first.a.argument, frame.inputs[1].a.argument,
                              (first.address ? "&" : "") + thirdName};
  auto call = [&](int x, int y) {
    return out_.name + "(" + args[x] + ", " + args[y] + ")";
  };
  std::string what = "strict weak order of '" + displayName(fd_) + "' ([alg.sorting]): ";
  std::string line = lineOf(fd_.getLocation());
  return "void pork_harness(void)\n{\n" + frame.setupA + third +  //
         "  _Bool pork_aa = " + call(0, 0) + ";\n" +
         "  _Bool pork_ab = " + call(0, 1) + ";\n  _Bool pork_ba = " + call(1, 0) + ";\n" +
         "  _Bool pork_bc = " + call(1, 2) + ";\n  _Bool pork_cb = " + call(2, 1) + ";\n" +
         "  _Bool pork_ac = " + call(0, 2) + ";\n  _Bool pork_ca = " + call(2, 0) + ";\n" + line +
         "  __CPROVER_assert(!pork_aa, " + quoted(what + "comp(a, a) is false") + ");\n" + line +
         "  __CPROVER_assert(!(pork_ab && pork_ba), " + quoted(what + "comp(a, b) and comp(b, a) are not both true") +
         ");\n" + line + "  __CPROVER_assert(!(pork_ab && pork_bc) || pork_ac, " +
         quoted(what + "comp(a, b) and comp(b, c) give comp(a, c)") + ");\n" + line +
         "  __CPROVER_assert(!(!pork_ab && !pork_ba && !pork_bc && !pork_cb) || (!pork_ac && !pork_ca), " +
         quoted(what + "incomparability is transitive") + ");\n}\n";
}

TranslationSignature Translator::describeSignature() const {
  TranslationSignature sig;
  sig.result = fd_.getReturnType();
  sig.singleIntegerResultInput = !isa<CXXMethodDecl>(fd_) && fd_.getNumParams() == 1 &&
                                 !fd_.isVariadic() && sig.result->isIntegerType();
  sig.bufferCandidate = !diamondBufferElement(fd_).isNull();
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md && objectMember(md)) {
    sig.receiver = md;
    sig.receiverType = selfTypeOf(*md);
    sig.receiverWritable = !md->isConst();
  }
  sig.parameters.reserve(fd_.getNumParams());
  for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
    const auto* p = fd_.getParamDecl(i);
    const auto t = p->getType();
    const bool nonNull = nonNullParams_.contains(i);
    // DIA-7: an observing pointer required non-null is a place only for
    // non-volatile integers. A buffer comparison takes precedence below.
    const bool place = nonNull && t->isPointerType() && !t->isFunctionPointerType() &&
                       !t->getPointeeType().isVolatileQualified() && t->getPointeeType()->isIntegerType();
    const bool writable = (place || t->isReferenceType()) && !t->getPointeeType().isConstant(ctx_);
    const auto* length = sig.bufferCandidate && i == 0 && fd_.getNumParams() == 2 ? fd_.getParamDecl(1) : nullptr;
    const auto vla = vlaParam(*p);
    sig.parameters.push_back({p, i, t, nonNull, place, writable, vla ? vla->length : length,
                              vla ? vla->element : QualType{}});
  }
  return sig;
}

std::expected<CFunction, std::string> Translator::run() {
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
        return fail("method-based ownership proof (STN-106) has no Silver translation");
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
    if (directDestructor(ctx_.getCanonicalTagType(d->getParent())) == nullptr)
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
  if (std::optional<std::string> why = flatUse()) return fail(*why);  // SLV-186
  if (std::optional<std::string> why = initListUse()) return fail(*why);  // SLV-187

  // SLV-39: en konstruktor är en metod på ett objekt som inte är giltigt än.
  const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd_);

  // Testramen antar giltighet bara för fält som programmet kan läsa.
  InputReads collect(sm_);
  collect.function(&fd_);
  std::set<const FieldDecl*> reads = collect.run();
  reads_ = &reads;

  // Signatur.
  std::string params;
  auto add = [&](const std::string& p) { params += (params.empty() ? "" : ", ") + p; };
  TranslationHarness frame;
  std::string traceInputs, uniquenessInputs;
  std::set<unsigned> traced;
  // --silver-counterexample: the parameters whose value, or whose size, is
  // in the trace. The others are named on a line of their own.
  std::set<unsigned> shown;
  auto traceSize = [&](unsigned i, const ParmVarDecl& p, const std::string& h) {
    if (!options_.counterexample) return;
    std::string label = p.getNameAsString();
    if (label.empty()) label = "argument " + std::to_string(i + 1);
    traceInputs += "  __CPROVER_input(" + quoted(label + ".size()") + ", " + h + ".size);\n";
    shown.insert(i);
  };
  auto& pair = out_.comparison;
  const auto signature = describeSignature();
  const bool singleInput = signature.singleIntegerResultInput;
  if (const auto* md = signature.receiver) {
    TRY(t, cType(signature.receiverType));  // SLV-164: the D of a CRTP base
    self_ = signature.receiverWritable ? Self::pointer : constSelfPointer(*md) ? Self::constPointer : Self::value;
    add(t + (selfIsPointer() ? " *self" : " self"));
    auto& receiver = frame.receiver();
    receiver.setup = input(signature.receiverType, t, receiver.slot) +
                     (ctor ? "" : assumeValid(signature.receiverType, receiver.slot));
    if (selfIsPointer()) receiver.byAddress();
  }
  // SLV-128: the size assumption of each span or view parameter, with its
  // name, so that two of one type with different bounds can be told apart.
  std::vector<std::pair<std::string, std::string>> paramSizes;
  unsigned inactiveBounds = 0;  // SLV-189
  // STN-187: main's copy of its arguments, `std::vector<std::string>
  // args(argv, argv + argc);`, is its only input: any vector of strings
  // ([basic.start.main]/2: argc >= 0, argv[0..argc) C strings), given as a
  // parameter in place of argc and argv. Its declaration in the body is
  // left out (statement).
  if (fd_.isMain() && fd_.getNumParams() == 2) {
    auto copy = argvCopyOf(fd_);
    if (!copy && argvReadsOf(fd_))
      return fail("main reads argv[k] after a guard on argc (STN-187), which is not translated yet; the copy "
                  "`std::vector<std::string> args(argv, argv + argc);` is (SLV-151)");
    if (!copy) return fail(copy.error());
    argvCopy_ = *copy;
    QualType t = argvCopy_->getType().getUnqualifiedType();
    TRY(ct, cType(t));
    std::string name = varName(*argvCopy_);
    add(ct + " " + name);
    auto& argv = frame.inputs.emplace_back("pork_argv", "pork_argv", "pork_argv");
    argv.setup = input(t, ct, argv.slot) + assumeValid(t, argv.slot);
    out_.assumptions.insert("input argv");
  }
  for (const auto& param : signature.parameters) {
    if (argvCopy_) break;
    const unsigned i = param.index;
    auto& binding = frame.parameter(i);
    auto& harness = binding.setup;
    const auto& h = binding.slot;
    const auto* p = param.decl;
    std::string name = varName(*p, i);
    QualType t = param.source;
    if (!t->isReferenceType() && destroys(t) && !calleeDestroys(t))
      return fail("parameter '" + name + "' of type " + t.getAsString() +
                  " by value, whose destruction runs a user-provided destructor (not translated yet)");
    // SLV-173: a function pointer parameter (STN-223) is the index of its
    // target among the functions the unit's calls give it (SLV-160), any of
    // them: the function has internal linkage (STN-223), so those are all.
    if (t->isFunctionPointerType() && localFunctionPointer(*p)) {
      if (openFunctionPointer(*p))  // STN-234
        return fail("function pointer parameter '" + name + "' whose targets are not known (STN-234)");
      auto targets = pointerTargets(*p);
      if (!targets) return fail("function pointer parameter '" + name + "': " + targets.error());
      fnPointers_[p] = *targets;
      add("int " + name);
      harness += "  int " + h + " = " + nondet("int") + ";\n  __CPROVER_assume(" + h + " >= 0 && " + h + " < " +
                 std::to_string(targets->size()) + ");\n";
      continue;
    }
    // STN-254: `const T (*a)[n]` is {size, data}: data points to the first of
    // size elements of an object of its own (any valid values), or is null
    // if the function does not require otherwise. Its precondition (below)
    // says size == n and n > 0.
    if (!param.variableArrayElement.isNull()) {
      TRY(vt, vlaStruct(param.variableArrayElement));
      TRY(et, cType(param.variableArrayElement.getUnqualifiedType()));
      add(vt + " " + name);
      const auto backing = binding.backingObject();
      std::string wrap = "struct pork_arr_" + ident(et) + "_" + bound();
      out_.decls.emplace_back(wrap, wrap + " {\n  " + et + " v[" + arrayCap() + "];\n};\n");
      harness += "  " + wrap + " " + backing + " = " + nondet(wrap) + ";\n  " + vt + " " + h + ";\n  " + h +
                 ".size = " + nondet("unsigned long") + ";\n  __CPROVER_assume(" + h + ".size <= " + inputBound() +
                 " && " + h + ".size <= " + arrayCap() + ");\n  " + h + ".data = " + backing + ".v;\n";
      if (!param.nonNull) harness += "  if (" + nondet("_Bool") + ") " + h + ".data = 0;\n";
      out_.assumptions.insert("array of variable length of size <= " + std::to_string(options_.vectorBound));
      out_.bounded = true;
      continue;
    }
    // SLV-50: en observerande pekare pekar på ett eget objekt med godtyckligt
    // giltigt innehåll, eller är null om funktionen inte kräver annat.
    if (t->isPointerType()) {
      TRY(pt, pointerCType(t));
      QualType pointee = t->getPointeeType();
      TRY(ot, cType(pointee.getUnqualifiedType()));
      add(pt + name);
      observing_.insert(p);
      const auto object = binding.backingObject();
      const bool cString = cStringParameter(*p);
      if (param.length && !cString) pair.buffer = Comparison::Buffer::pointer;
      if (cString) {
        // SLV-45: a C string of at most N characters in an object of its
        // own (the '\0' at index N at the latest), or null.
        std::string wrap = "struct pork_arr_char_" + bound();
        out_.decls.emplace_back(wrap, wrap + " {\n  char v[" + arrayCap() + "];\n};\n");
        harness += "  " + wrap + " " + object + " = " + nondet(wrap) + ";\n  " + object + ".v[" + inputBound() + " < " + arrayCap() +
                   " ? " + inputBound() + " : " + arrayCap() + " - 1] = 0;\n  " + pt + h + " = " + object + ".v;\n";
        out_.assumptions.insert("const char* parameter a C string of size <= " +
                                std::to_string(std::min<unsigned>(options_.vectorBound, capacity() - 1)));
        out_.bounded = true;
        otherBound_ = true;
      } else {
        harness += input(pointee, ot, object) + assumeValid(pointee, object) + "  " +
                   pt + h + " = &" + object + ";\n";
      }
      if (!param.nonNull) harness += "  if (" + nondet("_Bool") + ") " + h + " = 0;\n";
      continue;
    }
    // a closure parameter (a lambda passed to a function template)
    // has no C form here.
    if (const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl(); rd != nullptr && rd->isLambda())
      return fail("lambda closure parameter");
    bool pointer = false;
    if (const auto* ref = t->getAs<ReferenceType>()) {
      // SLV-76: källan i en egen flyttkonstruktor är en pekare, som T&.
      const auto* mc = dyn_cast<CXXConstructorDecl>(&fd_);
      const auto* method = dyn_cast<CXXMethodDecl>(&fd_);
      const bool ownerMove = method && i == 0 && translatedAssignment(*method, owning_);
      if (!isa<LValueReferenceType>(ref) && !ownerMove && !(mc != nullptr && mc->isMoveConstructor() && i == 0))
        return fail("rvalue reference parameter");
      pointer = viaPointer(t, &fd_);  // const T& blir ett värde, utom const std::string& (SLV-59)
      t = ref->getPointeeType();
    }
    TRY(ct, cType(t));
    if (pointer) pointers_.insert(p);
    add(ct + (pointer ? " *" : " ") + name);
    if (const auto* ils = initListSpec(t)) {
      // SLV-187: a std::initializer_list parameter is any list of at most
      // the vector bound elements. Its backing array is an object of
      // exactly its elements ([dcl.init.list]/5), so a read past them is
      // out of bounds; the fuzzer runs the program and keeps an array of the
      // model's capacity.
      QualType et = ils->getTemplateArgs()[0].getAsType();
      TRY(ect, cType(et));
      std::string wrap = "struct pork_arr_" + mangled(ect) + "_" + bound();
      out_.decls.emplace_back(wrap, wrap + " {\n  " + ect + " v[" + arrayCap() + "];\n};\n");
      out_.decls.emplace_back("proto:malloc", "void *malloc(unsigned long);\n");
      std::string d = h + "__data";
      std::string k = "pork_k" + std::to_string(++loops_);
      harness += "  " + ct + " " + h + ";\n  " + h + ".size = " + nondet("unsigned long") + ";\n  __CPROVER_assume(" + h +
                 ".size <= " + inputBound() + ");\n#ifdef PORK_FUZZ_H\n  " + wrap + " " + d + " = " + nondet(wrap) +
                 ";\n  " + ect + " *" + d + "p = " + d + ".v;\n#else\n  " + ect + " *" + d + "p = (" + ect + " *)malloc(" + h +
                 ".size * sizeof(" + ect + "));\n  __CPROVER_assume(" + d + "p != 0);\n#endif\n";
      if (std::string inner = assumeValid(et, d + "p[" + k + "]"); !inner.empty())
        harness += "  for (unsigned long " + k + " = 0; " + k + " < " + h + ".size; ++" + k + ") {\n" + inner + "  }\n";
      harness += "  " + h + ".data = " + d + "p;\n";
      std::string size = "std::initializer_list size <= " + std::to_string(options_.vectorBound);
      out_.assumptions.insert(size);
      paramSizes.emplace_back(size, p->getNameAsString());
      out_.bounded = true;
      otherBound_ = true;
      if (pointer) binding.byAddress();
      continue;
    }
    const auto* spanSpec = silverSpanSpec(t);
    const auto* view = viewSpec(t);
    if (spanSpec != nullptr || view != nullptr) {
      // En egen array med N element; size <= N eftersom spanen alltid kommer
      // från en vektor (Stone), och en vy från en sträng, en kontrollerad
      // literal eller en annan vy (SLV-45).
      QualType et = spanSpec != nullptr ? spanElement(*spanSpec) : ctx_.CharTy;
      TRY(ect, cType(et));
      // Arrayen i en omslagsstruct, så att den kan komma från en
      // nondet-funktion (en funktion kan inte returnera en array).
      std::string wrap = "struct pork_arr_" + mangled(ect) + "_" + bound();
      out_.decls.emplace_back(wrap, wrap + " {\n  " + ect + " v[" + arrayCap() + "];\n};\n");
      std::string d = h + "__data";
      std::string k = "pork_k" + std::to_string(++loops_);
      std::string inner = assumeValid(et, d + ".v[" + k + "]");
      harness += "  " + wrap + " " + d + " = " + nondet(wrap) + ";\n";
      if (!inner.empty())
        harness += "  for (unsigned long " + k + " = 0; " + k + " < " + bound() + "; ++" + k + ") {\n" + inner + "  }\n";
      std::optional<uint64_t> extent = spanSpec != nullptr ? spanExtent(*spanSpec) : std::nullopt;
      // Equal signatures use a common read-only input. Do not copy the
      // Silver harness here: size-only spans and model B can exceed its array.
      if (spanSpec && singleInput && !p->getType()->isReferenceType() && !t.isVolatileQualified() &&
          !writableSpan(*spanSpec) && et->isIntegerType() &&
          !spanSpec->getTemplateArgs()[0].getAsType().isVolatileQualified()) {
        pair.buffer = extent ? Comparison::Buffer::fixed : Comparison::Buffer::span;
        if (extent && *extent > capacity()) {
          pair.unsupported = "fixed span exceeds comparison storage";
        } else {
          const auto& span = binding.a.variable;
          pair.sharedInputs = "  " + wrap + " pork_data = " + nondet(wrap) + ";\n"
                              "  " + ct + " " + span + ";\n"
                              "  " + span + ".size = " + (extent ? std::to_string(*extent) + "ul" : nondet("unsigned long")) + ";\n";
          if (!extent) {
            pair.sharedInputs += "  __CPROVER_assume(" + span + ".size <= PORK_BOUND);\n";
            auto most = preSizeBound(fd_, *p, ctx_);
            if (!most || *most > options_.vectorBound) pair.spanBound = options_.vectorBound;
          }
          pair.sharedInputs += "  " + span + ".data = " + span + ".size || " + nondet("_Bool") + " ? &pork_data.v[0] : 0;\n"
                               "  __CPROVER_input(\"input size\", " + span + ".size);\n"
                               "  __CPROVER_input(\"input null\", (int)(" + span + ".data == 0));\n"
                               "  for (unsigned long pork_j = 0; pork_j < " + span + ".size; ++pork_j)\n"
                               "    __CPROVER_input(\"input span\", pork_j, +pork_data.v[pork_j]);\n";
        }
      }
      bool preBounded = false;
      if (signature.bufferCandidate) {
        // DIA-1: the reference can observe only the pointee (STN-112).
        // Keep all other elements arbitrary, including the last one.
        pair.buffer = Comparison::Buffer::span;
        const auto& span = binding.a.variable;
        const auto base = TranslationHarness::name(0, true);
        const auto count = TranslationHarness::name(1, true);
        pair.inputs = "  " + wrap + " pork_data = " + nondet(wrap) + ";\n"
                      "  " + ct + " " + span + ";\n"
                      "  " + span + ".size = " + count + ";\n"
                      "  " + span + ".data = " + base + " ? &pork_data.v[0] : 0;\n"
                      "  if (" + base + " && " + count + ") pork_data.v[0] = *" + base + ";\n"
                      // Coverage has not run yet. Trace only a representable span.
                      "  if (" + base + " && " + count + " <= PORK_BOUND)\n"
                      "    for (unsigned long pork_j = 1; pork_j < " + count + "; ++pork_j)\n"
                      "      __CPROVER_input(\"input span\", pork_j, +pork_data.v[pork_j]);\n";
      }
      // SLV-125: a span whose elements the body never reads has any size.
      bool anySize = spanSpec != nullptr && !extent && sizeOnly(*p);
      // SLV-130: a span of integers used in place has model B as well.
      bool modelB = spanSpec != nullptr && !extent && !anySize && modelBSpan(*p);
      harness += "  " + ct + " " + h + " = " + nondet(ct) + ";\n  " + h + ".data = " + d + ".v;\n";
      if (modelB) {
        needModelB();
        inputBound(true);  // PORK_BOUND in model A
        harness += "  PORK_VB_INPUT(" + h + ", " + ect + ");\n";
      } else if (!anySize) {
        harness += "  __CPROVER_assume(" + h + ".size " +
                   (extent ? "== " + std::to_string(*extent) + "ul" : "<= " + inputBound()) + ");\n";
        // SLV-189: a precondition that allows at most the model's size
        // makes the model's bound no bound: every input it allows is in
        // the proof.
        if (!extent && contractOf_ == nullptr) {
          std::optional<std::uint64_t> most = preSizeBound(fd_, *p, ctx_);
          preBounded = most && *most <= options_.vectorBound;
          if (preBounded) ++inactiveBounds;
        }
      } else {
        // An object has at most PTRDIFF_MAX bytes. The data is an
        // object of that size, which the provers keep symbolic (an array
        // in a struct would be flattened), so a step may also write in a
        // part far from the start. The fuzzer runs the program: it keeps
        // the array of the model and looks for findings among sizes up to it.
        harness += "  __CPROVER_assume(" + h + ".size <= 9223372036854775807ul / sizeof(" + ect + "));\n";
        out_.decls.emplace_back("proto:malloc", "void *malloc(unsigned long);\n");
        harness += "#ifdef PORK_FUZZ_H\n  __CPROVER_assume(" + h + ".size <= " + bound() + ");\n#else\n  " + h +
                   ".data = (" + ect + " *)malloc(" + h + ".size * sizeof(" + ect + "));\n  __CPROVER_assume(" + h +
                   ".data != 0);\n#endif\n";
        out_.assumptions.insert("std::span size <= PTRDIFF_MAX / element size");
        paramSizes.emplace_back("std::span size <= PTRDIFF_MAX / element size", p->getNameAsString());
      }
      // SLV-67: en span med fast storlek har exakt N element (inget antagande);
      // en dynamisk span redovisas som span, inte vektor.
      if (!extent && !anySize && !preBounded) {
        std::string size =
            std::string(view != nullptr ? "std::string_view" : "std::span") + " size <= " + std::to_string(options_.vectorBound);
        out_.assumptions.insert(size);
        paramSizes.emplace_back(size, p->getNameAsString());
        out_.bounded = true;
        if (!modelB) otherBound_ = true;
      }
      // The size of the model's input; model B and a size-only span have
      // another meaning of the field.
      if (!modelB && !anySize) traceSize(i, *p, binding.a.variable);
      continue;
    }
    harness += input(t, ct, h) + assumeValid(t, h);
    if (singleInput && p->getType()->isLValueReferenceType() && t.isConstQualified() &&
        !t.isVolatileQualified() && stdArraySpec(t)) {
      const auto* array = ownedArray(t);
      if (array && array->getElementType()->isIntegerType() && !array->getElementType().isVolatileQualified()) {
        pair.buffer = Comparison::Buffer::fixed;
        pair.sharedInputs = binding.render(binding.a.variable);
        // The trace traverses the whole array even for a single indexed read.
        const auto count = array->getSize().getZExtValue();
        if (count >= options_.unwind && count <= options_.maxArrayUnwind)
          pair.sharedInputs += std::string(kRoundsMarker) + std::to_string(count + 1) + " */\n";
        pair.sharedInputs +=
            "  for (unsigned long pork_j = 0; pork_j < " + std::to_string(count) + "ul; ++pork_j)\n"
            "    __CPROVER_input(\"input array\", pork_j, +" + binding.a.variable + ".v[pork_j]);\n";
      }
    }
    // STN-170: a char array the body reads as a C string has a '\0' in it,
    // as Stone requires of the caller.
    if (const ConstantArrayType* at = ctx_.getAsConstantArrayType(t); at != nullptr && cStringParameter(*p)) {
      std::string z = h + "__nul";
      harness += "  unsigned long " + z + " = " + nondet("unsigned long") + ";\n  __CPROVER_assume(" + z + " < " +
                 std::to_string(at->getSize().getZExtValue()) + "ul);\n  " + h + ".v[" + z + "] = 0;\n";
    }
    if ((options_.counterexample || options_.gold) && (t->isIntegralOrEnumerationType() || t->isRealFloatingType())) {
      std::string label = p->getNameAsString();
      if (label.empty()) label = "argument " + std::to_string(i + 1);
      std::string trace = "  __CPROVER_input(" + quoted(label) + ", " + binding.a.variable + ");\n";
      if (options_.counterexample) {
        traceInputs += trace;
        shown.insert(i);
      }
      if (options_.gold) {
        uniquenessInputs += trace;
        traced.insert(i);
      }
    }
    if (vectorSpec(t) != nullptr || stringSpec(t) != nullptr) traceSize(i, *p, binding.a.variable);
    if (pointer) binding.byAddress();
  }
  frame.finish();
  const auto& harness = frame.setupA;
  // A finding whose inputs are objects would otherwise show nothing, as if
  // the option had no effect: name the inputs that have no value here.
  if (options_.counterexample) {
    std::string omitted = self_ == Self::none ? "" : "this";
    for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
      if (shown.contains(i)) continue;
      if (!omitted.empty()) omitted += ", ";
      const std::string name = fd_.getParamDecl(i)->getNameAsString();
      omitted += name.empty() ? "argument " + std::to_string(i + 1) : name;
    }
    if (!omitted.empty()) traceInputs += "  __CPROVER_input(" + quoted("(inputs not shown: " + omitted + ")") + ", 0);\n";
  }
  reads_ = nullptr;
  if (params.empty()) params = "void";

  // `const T&` (Stone: pekar in i *this eller en const&-parameter) returneras
  // som värde: inget kan ändra objektet medan anroparen använder resultatet.
  std::string ret = "void";
  if (!fd_.getReturnType()->isVoidType()) {
    TRY(r, returnCType());
    ret = r;
  }

  // Kropp: inledande PORK_PRE/PORK_POST och assert (förvillkor, som GNAT:s
  // pragma Precondition först i en kropp), sedan resten.
  struct Cond {
    std::string line, text, what;
    bool inside = false;  // an invariant of the objects inside an input (SLV-19)
  };
  std::vector<Cond> pre;
  std::string proofConditionText;
  bool sawProofCondition = false;
  const std::string shownName = contractOf_ ? displayName(*contractOf_) : displayName(fd_);
  const std::string precondition = "precondition of '" + shownName + "'";
  std::vector<const LambdaExpr*> posts;
  std::vector<const Expr*> unchanged;  // PORK_UNCHANGED (SLV-49)
  std::string rest;
  nameParameterSizes(paramSizes);
  // Testramen är klar; gränser efter det gäller kropp och kontrakt.
  out_.harnessBounded = inputBounds_ > inactiveBounds;
  const unsigned harnessBounds = inputBounds_;
  // STN-175: a function-try-block (not of a constructor or destructor) is a
  // try block around the body, with no contract at its start.
  const auto* fnTry = dyn_cast_or_null<CXXTryStmt>(fd_.getBody());
  const auto* body = dyn_cast_or_null<CompoundStmt>(fd_.getBody());
  if (body == nullptr && fnTry == nullptr) return fail("function body is not a block");
  // STN-254: a pointer to an array of variable length is translated where
  // it is `(*a)[k]`, or given to a call (memcpy, memmove and memset on a
  // position in it: Memset.hpp).
  {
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
      return fail("a pointer to an array of variable length used other than as (*a)[k] or an argument (not translated yet)");
  }
  std::vector<const Stmt*> stmts;
  if (body != nullptr) stmts.assign(body->body_begin(), body->body_end());
  else stmts.push_back(fnTry);
  SourceLocation bodyEnd = body != nullptr
                               ? body->getRBracLoc()
                               : fnTry->getHandler(fnTry->getNumHandlers() - 1)->getHandlerBlock()->getEndLoc();
  auto it = stmts.begin();
  for (; body != nullptr && it != stmts.end(); ++it) {
    if (const Expr* bound = proofCondition(*it)) {
      if (sawProofCondition) return fail("only one PORK_PROVED_FOR per function");
      sawProofCondition = true;
      if (contractOf_) return fail("PORK_PROVED_FOR in an interface contract");
      if (!validProofCondition(bound, ctx_, !ctor)) continue;
      inContract_ = true;
      auto condition = expr(bound);
      inContract_ = false;
      if (!condition) return std::unexpected(condition.error());
      proofConditionText = *condition;
      llvm::raw_string_ostream os(out_.proofDomain);
      bound->printPretty(os, nullptr, ctx_.getPrintingPolicy());
      if (out_.proofDomain.empty() || out_.proofDomain.find_first_of("\r\n\t") != std::string::npos)
        return fail("cannot display PORK_PROVED_FOR");
    } else if (const Expr* cond = preCondition(*it)) {
      inContract_ = true;
      auto c = expr(cond);
      if (c) wrapBounds(cond);
      inContract_ = false;
      if (!c) return std::unexpected(c.error());
      pre.push_back({lineOf(cond->getBeginLoc()), *c, precondition});
    } else if (auto a = assertMacro(*it, sm_, ctx_.getLangOpts())) {
      inContract_ = true;
      auto c = expr(a->condition);
      inContract_ = false;
      if (!c) return std::unexpected(c.error());
      pre.push_back({lineOf((*it)->getBeginLoc()), *c, precondition + ": assert(" + a->text + ")"});
    } else if (disabledAssert(*it, sm_, ctx_.getLangOpts())) {
      // assert med NDEBUG: inget förvillkor, men inledningen fortsätter.
    } else if (const LambdaExpr* post = postCondition(*it)) {
      posts.push_back(post);
    } else if (const Expr* value = unchangedValue(*it)) {
      unchanged.push_back(value);
    } else if (flowRequirement(*it) != nullptr) {
      // Bronze-krav (BRZ-1): inget att översätta.
    } else {
      break;
    }
  }

  // Typinvarianter: förvillkor för parametrar och *this, eftervillkor för
  // T&-parametrar, *this i en icke-const-metod och resultatet. De antas och
  // kontrolleras före PORK_PRE/PORK_POST: ett kontrakt som anropar en metod på
  // objektet förutsätter invarianten, och metoden kontrollerar den vid inträdet.
  std::vector<Cond> invPost;
  std::size_t invariantsAt = 0;  // invarianterna först i `pre`, i parameterordning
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
    loops_ = loopsBefore;
    if (std::string nested = nestedInvariants(t, value, types, 0, true); !nested.empty()) {
      std::string which;
      for (const std::string& n : types) which += (which.empty() ? "'" : ", '") + n + "'";
      std::string what = "invariant of " + which + " inside '" + name + "'";
      if (before) {
        pre.insert(pre.begin() + static_cast<std::ptrdiff_t>(invariantsAt++),
                   {lineOf(fd_.getLocation()), nested, what + " on entry to '" + displayName(fd_) + "'", true});
        out_.insideInvariants.push_back("the " + what);
      }
      if (after || nested != owned) invPost.push_back({"", nested, what + " on exit from '" + displayName(fd_) + "'"});
    }
    const CXXMethodDecl* inv = invariantOf(t);
    if (inv == nullptr || invariantHelper(*inv, fd_)) return;
    out_.contractCallees.insert(usrOf(*inv));
    std::string call = cFunctionName(*inv) + "(" + (constSelfPointer(*inv) ? "&(" + value + ")" : value) + ")";
    std::string type = inv->getParent()->getQualifiedNameAsString();
    if (before)
      pre.insert(pre.begin() + static_cast<std::ptrdiff_t>(invariantsAt++),
                 {lineOf(fd_.getLocation()), call, "invariant of '" + type + "' on entry to '" + displayName(fd_) + "'"});
    if (after) invPost.push_back({"", call, "invariant of '" + type + "' on exit from '" + displayName(fd_) + "'"});
  };
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && objectMember(md))
    // SLV-93: en destruktor avslutar objektets livstid: invarianten gäller
    // vid ingången men behöver inte återställas.
    invariant(selfTypeOf(*md), selfIsPointer() ? "*self" : "self", ctor == nullptr,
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
      pre.insert(pre.begin() + static_cast<std::ptrdiff_t>(invariantsAt++),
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
        pre.insert(pre.begin() + static_cast<std::ptrdiff_t>(invariantsAt++),
                   {lineOf(fd_.getLocation()), cond, what + " on entry to '" + displayName(fd_) + "'"});
        invPost.push_back({"", cond, what + " on exit from '" + displayName(fd_) + "'"});
      }
      continue;
    }
    invariant(p->getType(), (pointer ? "*" : "") + varName(*p, i), true,
              pointer && !p->getType()->getPointeeType().isConstant(ctx_), p->getNameAsString());
  }
  if (!fd_.getReturnType()->isVoidType() && !fd_.getReturnType()->isReferenceType() &&
      !fd_.getReturnType()->isPointerType())
    invariant(fd_.getReturnType(), "pork_result", false, true, "the result");

  // En override (eller en definierad virtuell metod) ärver gränssnittets
  // förvillkor: antas i beviset, kontrolleras vid direkta anrop.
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
      pre.push_back({lineOf(fd_.getLocation()), call + ")", "precondition of the contract of '" + displayName(*u) + "'"});
    }
  }

  // PORK_OLD(e) i eftervillkoren (SLV-51): e sparas när förvillkoren
  // antagits, som PORK_UNCHANGED; i eftervillkoret står kopian. I
  // kontraktsversionen sparas e före de nya värdena.
  std::string old;
  std::string savedOlds;
  {
    std::vector<const CallExpr*> found;
    std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
      if (s == nullptr) return;
      if (const auto* c = dyn_cast<CallExpr>(s); c != nullptr && oldValue(c) != nullptr) {
        found.push_back(c);
        return;
      }
      for (const Stmt* k : s->children()) walk(k);
    };
    for (const LambdaExpr* le : posts) walk(postConditionExpr(*le));
    if (!found.empty() && contractOf_ != nullptr) return fail("PORK_OLD in an interface contract (not translated yet)");
    for (const CallExpr* c : found) {
      const Expr* e = oldValue(c);
      TRY(ct, cType(e->getType()));
      inContract_ = true;
      auto v = expr(e);
      inContract_ = false;
      if (!v) return std::unexpected(v.error());
      std::string name = "pork_oldv" + std::to_string(olds_.size());
      olds_[c] = name;
      savedOlds += ct + " " + name + " = " + *v + ";\n";
    }
    old += savedOlds;
  }
  // Eftervillkoret i funktionen: värdeparametrar är ingångsvärdena (kopior
  // tas först), T& och *this slutvärdena; kontrolleras vid varje return.
  if (!posts.empty()) {
    for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
      const ParmVarDecl* p = fd_.getParamDecl(i);
      if (pointers_.contains(p) || p->getName().empty()) continue;
      std::string copy = "pork_old_" + varName(*p, i);
      if (p->getType()->isPointerType()) {  // SLV-50: pekarvärdet vid ingången
        TRY(pt, pointerCType(p->getType()));
        old += pt + copy + " = " + varName(*p, i) + ";\n";
        overrides_[p] = copy;
        continue;
      }
      TRY(ct, cType(p->getType().getNonReferenceType()));
      old += ct + " " + copy + " = " + varName(*p, i) + ";\n";
      overrides_[p] = copy;
    }
    TRY(check, postText(posts, "pork_result"));
    postCheck_ = "__CPROVER_assert(" + check + ", " + quoted("postcondition of '" + displayName(fd_) + "'") + ");";
    overrides_.clear();
  }
  // PORK_UNCHANGED (SLV-49): värdet sparas när förvillkoren antagits och
  // jämförs vid varje return. Kontraktsversionen sparar det före de nya
  // värdena och antar likheten efter.
  struct Kept {
    std::string type, name, text, what;
  };
  std::vector<Kept> kept;
  for (const Expr* e : unchanged) {
    TRY(ct, cType(e->getType()));
    inContract_ = true;
    auto v = expr(e);
    inContract_ = false;
    if (!v) return std::unexpected(v.error());
    std::string name = "pork_unchanged" + std::to_string(kept.size());
    kept.push_back({ct, name, *v, "unchanged value of '" + displayName(fd_) + "': " + sourceText(*e)});
    old += ct + " " + name + " = " + *v + ";\n";
  }
  std::string keptChecks;
  for (const Kept& k : kept)
    keptChecks += (keptChecks.empty() ? "" : "\n") + std::string("__CPROVER_assert((") + k.text + ") == " + k.name +
                  ", " + quoted(k.what) + ");";
  if (!keptChecks.empty()) postCheck_ = keptChecks + (postCheck_.empty() ? "" : "\n" + postCheck_);
  std::string invChecks;
  for (const Cond& c : invPost)
    invChecks += (invChecks.empty() ? "" : "\n") + std::string("__CPROVER_assert(") + c.text + ", " + quoted(c.what) + ");";
  if (!invChecks.empty()) postCheck_ = invChecks + (postCheck_.empty() ? "" : "\n" + postCheck_);
  // SLV-179: a vector parameter whose capacity is followed: any value at
  // least its size on entry, the same until a change that may reallocate.
  for (const ParmVarDecl* p : fd_.parameters())
    if (capacityFloor(*p)) {
      std::string n = varName(*p), cap = n + "__cap";
      std::string v = pointers_.contains(p) ? "(*" + n + ")" : n;
      if (auto ov = overrides_.find(p); ov != overrides_.end()) v = ov->second;
      rest += "unsigned long " + cap + " = " + nondet("unsigned long") + ";\n__CPROVER_assume(" + cap + " >= " + v +
              ".size);\n";
    }
  if (ctor != nullptr) {
    TRY(inits, ctorInits(*ctor));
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
      if (auto ov = overrides_.find(p); ov != overrides_.end()) return fail("parameter '" + n + "' by value with a user-provided destructor, rebound");
      scopes_.back().push_back(destructorCall(*directDestructor(p->getType()), pointers_.contains(p) ? n : "&" + n));
    }
  for (; it != stmts.end(); ++it) {
    directChild_ = withoutHints(*it);
    TRY(s, stmt(*it));
    rest += reached(*it) + s;
  }
  rest += destroyFrom(0);  // slutet av en void-funktion (efter return: död C)
  scopes_.pop_back();
  if (!postCheck_.empty() && fd_.getReturnType()->isVoidType())
    rest += linesAt(postCheck_, lineOf(bodyEnd)) + "\n";  // slutet av en void-funktion
  // SLV-158: whether each std::stop_token parameter has shown a stop.
  for (const ParmVarDecl* p : fd_.parameters())
    if (stopState(*p)) old = "_Bool " + varName(*p) + "__stopped = 0;\n" + old;
  // The saved values (PORK_OLD, PORK_UNCHANGED) too.
  rest = linesAt(old, lineOf(fd_.getLocation())) + rest;
  postCheck_.clear();
  for (const std::string& m : issuedMarks_) {
    std::size_t n = 0;
    for (const std::string* text : {&lambdaDefs_, &rest})
      for (std::size_t at = text->find(m); at != std::string::npos; at = text->find(m, at + 1)) ++n;
    if (n != 1)
      return fail("a side effect inside an expression would be evaluated " + std::to_string(n) +
                  " times in the translation (not translated yet)");
  }

  std::string where = lineOf(fd_.getLocation());
  // Only a root proof or a probe can activate the domain. In particular
  // it is absent from both the ordinary definition and the call contract.
  std::string gated;
  if (!proofConditionText.empty())
    gated = "#ifdef PORK_APPLY_PROOF_BOUND\n__CPROVER_assume(" + proofConditionText + ");\n#endif\n";
  auto define = [&](const std::string& name, bool assume) {
    std::string text = where + ret + " " + name + "(" + params + ")\n{\n";
    for (const Cond& c : pre) {
      // SLV-52: a second reachability run leaves these out, to tell a line
      // that they rule out from one beyond the model's bounds.
      const bool optional = assume && c.inside;
      if (optional) text += "#ifndef PORK_FREE_INSIDE\n";
      text += c.line + (assume ? "__CPROVER_assume(" + c.text + ");\n"
                               : "__CPROVER_assert(" + c.text + ", " + quoted(c.what) + ");\n");
      if (optional) text += "#endif\n";
    }
    if (assume) text += gated;
    // SLV-133: a precondition that Silver tries for a tip.
    if (assume) text += "#ifdef PORK_TRY_PRE\n__CPROVER_assume(PORK_TRY_PRE);\n#endif\n";
    for (const auto& [name, decl] : shadows_) text += linesAt(decl, where);
    return text + rest + "}\n";
  };
  out_.prototype = ret + " " + out_.name + "(" + params + ");\n";
  // SLV-125: the precondition as a predicate, for loops that have it as
  // their invariant. Both the definition and the contract carry it.
  std::string holds;
  // A method too (SLV-125: a step called on *this), not a special member.
  if (!posts.empty() && contractOf_ == nullptr &&
      !isa<CXXConstructorDecl, CXXDestructorDecl, CXXConversionDecl>(fd_)) {
    std::string all;
    for (const Cond& c : pre) all += (all.empty() ? "" : " && ") + std::string("(") + c.text + ")";
    std::string guard = "PORK_HOLDS_" + out_.name;
    holds = "#ifndef " + guard + "\n#define " + guard + "\n_Bool " + out_.name + "__holds(" + params + ")\n{\n  return " +
            (all.empty() ? "1" : all) + ";\n}\n#endif\n";
    // Declared with the prototype: a loop calls it before the definition
    // or contract (ESBMC refuses an implicit declaration).
    out_.prototype += "_Bool " + out_.name + "__holds(" + params + ");\n";
  }
  out_.definition = lambdaDefs_ + holds + define(out_.name, false);

  // Kontraktsversionen (modulärt bevis): förvillkoret kontrolleras, sedan
  // godtyckliga nya värden för T&-parametrar och *this, och ett godtyckligt
  // resultat; allt antas giltigt (Silver-funktioner ger giltiga värden) och
  // uppfylla eftervillkoret.
  const bool contracted = !posts.empty() || !kept.empty() || contractOf_ != nullptr;
  // SLV-163: the contract would return an arbitrary address.
  if (contracted && returnsPath(fd_))
    return fail("a contract of a function that returns a non-const reference (not translated yet)");
  auto binary = [&](QualType t) {
    return (t->isSpecificBuiltinType(BuiltinType::Float) && ctx_.getTypeSize(t) == 32 &&
            &ctx_.getFloatTypeSemantics(t) == &llvm::APFloat::IEEEsingle()) ||
           (t->isSpecificBuiltinType(BuiltinType::Double) && ctx_.getTypeSize(t) == 64 &&
            &ctx_.getFloatTypeSemantics(t) == &llvm::APFloat::IEEEdouble());
  };
  std::string goldQuery, candidate, equalResults;
  auto contractText = [&]() -> std::expected<std::string, std::string> {
    std::string head = where + ret + " " + out_.name + "(" + params + ")\n{\n";
    for (const Cond& p : pre) head += p.line + "__CPROVER_assert(" + p.text + ", " + quoted(p.what) + ");\n";
    for (unsigned i : nonNullParams_)
      head += "  __CPROVER_assert(" + varName(*fd_.getParamDecl(i), i) + " != 0, " +
           quoted("non-null '" + fd_.getParamDecl(i)->getNameAsString() + "' of '" + displayName(fd_) + "'") + ");\n";
    // The contract and the Gold query share the old values, arbitrary
    // outputs, type invariants and UNCHANGED constraints, in that order.
    std::string c;
    for (const Kept& k : kept) c += "  " + k.type + " " + k.name + " = " + k.text + ";\n";
    c += savedOlds;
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
      c += "  " + ret + " pork_result = " + (receiver ? selfValue() : nondet(ret)) + ";\n";
      if (!fd_.getReturnType()->isPointerType())
        resultConstraints = assumeValid(fd_.getReturnType().getNonReferenceType(), "pork_result");
    }
    // A bit_cast can return NaN or infinity even when model inputs are
    // finite. Keep the finite constraint only in the ordinary contract
    // and restriction query, never in the two-candidate comparison.
    const auto resultAt = c.size();
    c += resultConstraints;
    for (const Cond& p : invPost) c += "  __CPROVER_assume(" + p.text + ");\n";
    for (const Kept& k : kept) c += "  __CPROVER_assume((" + k.text + ") == " + k.name + ");\n";
    if (!posts.empty()) {
      TRY(post, postText(posts, "pork_result", true));
      const std::string condition = assumedChecks(post);
      if (options_.gold && contractOf_ == nullptr) {
        std::string assumptions;
        for (const Cond& p : pre) assumptions += p.line + "__CPROVER_assume(" + p.text + ");\n";
        for (unsigned i : nonNullParams_)
          assumptions += "  __CPROVER_assume(" + varName(*fd_.getParamDecl(i), i) + " != 0);\n";
        assumptions += gated;
        goldQuery = where + "void " + out_.name + "__gold(" + params + ")\n{\n" + assumptions;
        // A separate question about the return value. Reuse one input
        // only if choosing an output cannot change the caller's storage.
        QualType result = fd_.getReturnType().getCanonicalType();
        bool exactFloat = binary(result) && !unsupportedFloatingMode(fd_) &&
                          ctx_.getTargetInfo().getTriple().getArch() == llvm::Triple::x86_64;
        if (unchangedInputs && (result->isIntegerType() || result->isEnumeralType() || exactFloat)) {
          if (auto same = sameValue(result, "pork_first", "pork_second", false)) {
            equalResults = *same;
            std::string choices = c;
            if (exactFloat) choices.erase(resultAt, resultConstraints.size());
            candidate = where + ret + " " + out_.name + "__candidate(" + params + ")\n{\n" + assumptions + choices +
                        "  __CPROVER_assume(" + condition + ");\n  return pork_result;\n}\n";
          }
        }
        goldQuery += c + where + "  __CPROVER_assert(" + condition + ", " + quoted(kGoldMarker) + ");\n}\n";
      }
      c += "  __CPROVER_assume(" + condition + ");\n";
    }
    c += fd_.getReturnType()->isVoidType() ? "}\n" : "  return pork_result;\n}\n";
    return holds + head + c;
  };
  if (contracted) {
    TRY(c, contractText());
    out_.contract = c;
    if (options_.outsideContracts) out_.outside = c;
  } else if (options_.outsideContracts && !returnsPath(fd_) && contractOf_ == nullptr &&
             !isa<CXXConstructorDecl, CXXDestructorDecl>(fd_)) {
    // A receipt's caller cannot see the body: without a postcondition the
    // contract only checks the precondition. What it cannot make stays out.
    std::vector<std::pair<std::string, std::string>> decls = out_.decls;
    if (auto c = contractText()) out_.outside = *c;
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

  // Gränssnittskontrakt: villkoren som egna funktioner, för Liskov-bevisen.
  // Parametrarna är som i kontraktet; i eftervillkoret är värde- och
  // const&-parametrar ingångsvärdena, T& slutvärdena (anroparen skickar så).
  if (contractOf_ != nullptr) {
    std::string all;
    for (const Cond& c : pre) all += (all.empty() ? "" : " && ") + std::string("(") + c.text + ")";
    std::string preFn = "_Bool " + out_.name + "__pre(" + params + ")";
    std::string postParams = fd_.getReturnType()->isVoidType() ? params : ret + " pork_result, " + params;
    std::string postFn = "_Bool " + out_.name + "__post(" + postParams + ")";
    std::string postCond = "1";
    if (!posts.empty()) {
      TRY(pc, postText(posts, "pork_result"));
      postCond = pc;
    }
    out_.predicates = preFn + "\n{\n  return " + (all.empty() ? "1" : all) + ";\n}\n" + postFn + "\n{\n  return " +
                      postCond + ";\n}\n";
  }

  const auto& args = frame.argsA;
  // Liskov: metoden (och det den överskuggar) mot gränssnittskontraktet.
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
      for (std::size_t k = 0; k < invariantsAt && k < pre.size(); ++k)
        invariants += (invariants.empty() ? "" : " && ") + std::string("(") + pre[k].text + ")";
      std::string invFn;
      if (!invariants.empty())
        invFn = "_Bool " + out_.name + "__inv(" + params + ")\n{\n  return " + invariants + ";\n}\n";
      std::string text = invFn + "void pork_harness(void)\n{\n" + harness + "  " + it + " pork_if = {0};\n  __CPROVER_assume(" +
                         ic + "__pre(" + selfArg + rest + "));\n";
      if (!invariants.empty()) text += "  __CPROVER_assume(" + out_.name + "__inv(" + args + "));\n";
      std::string post;
      if (fd_.getReturnType()->isVoidType()) {
        text += "  " + out_.name + "(" + args + ");\n";
        post = ic + "__post(" + selfArg + rest + ")";
      } else {
        text += "  " + ret + " pork_lr = " + out_.name + "(" + args + ");\n";
        post = ic + "__post(pork_lr, " + selfArg + rest + ")";
      }
      text += lineOf(fd_.getLocation()) + "  __CPROVER_assert(" + post + ", " +
              quoted("postcondition of the contract of '" + displayName(*u) + "'") + ");\n}\n";
      out_.lsp[usrOf(*u)] = text;
    }
  }
  if (!goldQuery.empty())
    out_.goldEntry = goldQuery + "void pork_harness(void)\n{\n" + harness + "  " + out_.name + "__gold(" + args + ");\n}\n";
  if (!candidate.empty()) {
    std::string omitted = self_ == Self::none ? "" : "this";
    for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
      if (traced.contains(i)) continue;
      if (!omitted.empty()) omitted += ", ";
      const std::string name = fd_.getParamDecl(i)->getNameAsString();
      omitted += name.empty() ? "argument " + std::to_string(i + 1) : name;
    }
    if (!omitted.empty())
      uniquenessInputs += "  __CPROVER_input(" + quoted("(inputs not shown: " + omitted + ")") + ", 0);\n";
    std::string choose = out_.name + "__candidate(" + args + ")";
    out_.uniqueEntry = candidate + "void pork_harness(void)\n{\n" + harness + uniquenessInputs +
        "  " + ret + " pork_first = " + choose + ";\n  " + ret + " pork_second = " + choose + ";\n" +
        "  __CPROVER_input(\"result 1\", pork_first);\n  __CPROVER_input(\"result 2\", pork_second);\n" +
        "  __CPROVER_assert(" + equalResults + ", " + quoted(kUniqueMarker) + ");\n}\n";
  }
  out_.order = orderHarness(frame);
  out_.bodyBounded = inputBounds_ > harnessBounds;
  // The method proof covers both alias cases. Exercise the early return
  // on self assignment as well as the transfer between distinct objects.
  std::string entryArgs = args;
  if (const auto* effects = owning_.transitions(&fd_); effects && effects->size() == 1 &&
      effects->front().hasPeer && arrayLength(*effects->front().field)) {
    if (frame.inputs.size() != 2 || !selfIsPointer() || fd_.getNumParams() != 1 ||
        !pointers_.contains(fd_.getParamDecl(0)))
      return fail("array owner peer requires two pointer arguments");
    const auto& receiver = frame.inputs[0].a.argument;
    const auto& peer = frame.inputs[1].a.argument;
    entryArgs = receiver + ", (" + nondet("_Bool") + " ? " + receiver + " : " + peer + ")";
  }
  out_.entry = define(out_.name + "__entry", true) + "void pork_harness(void)\n{\n" + harness +
               traceInputs + "  " + out_.name + "__entry(" + entryArgs + ");\n}\n";
  if (!lambdaProbes_.empty()) out_.lambdaEntry = "void pork_harness(void)\n{\n" + lambdaProbes_ + "}\n";
  buildOracle(signature, frame, ret);
  pair.signature = fd_.getType().getCanonicalType().getAsString();
  pair.result = ret;
  pair.arguments = args;
  pair.copiedArguments = frame.argsB;
  auto plain = [&](this auto&& self, QualType t, bool receiver = false, unsigned nested = 0) -> bool {
    if (t.isVolatileQualified()) return false;
    if (t->isIntegerType() || binary(t)) return true;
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
        if (!binary(e->getType())) return false;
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
        !exact(fd_.getBody())) pair.unsupported = "unsupported floating representation or operation";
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
    pair.unsupported = "normal return requires an assumption-free body";
  if (pair.buffer == Comparison::Buffer::none && singleInput) {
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
  }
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
  // Självtestet behövs inte när de enda förvillkoren är ärvda (kärnan avgör
  // om kontraktet finns: CFunction::inheritsOnly).
  out_.inheritsOnly = std::ranges::all_of(pre, [](const Cond& c) { return c.text.find("__inh(") != std::string::npos; });
  if (options_.findBound && gated.empty() && !contractOf_ && !fd_.isTemplated() &&
      !fd_.isTemplateInstantiation() && !ctor && !isa<CXXDestructorDecl>(fd_)) {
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
    if (!gated.empty()) out_.boundSkip = "explicit proof range";
    else if (contractOf_) out_.boundSkip = "contract definition";
    else if (fd_.isTemplated() || fd_.isTemplateInstantiation()) out_.boundSkip = "function template";
    else if (ctor || isa<CXXDestructorDecl>(fd_)) out_.boundSkip = "object construction or destruction";
    else out_.boundSkip = "no eligible integer expression";
  }
  if (!pre.empty() || !gated.empty() || !out_.boundCandidates.empty()) {
    std::string sat = where + "void " + out_.name + "__sat(" + params + ")\n{\n";
    for (const Cond& c : pre) sat += c.line + "__CPROVER_assume(" + c.text + ");\n";
    sat += gated;
    // SLV-133: a tip's precondition shall be satisfiable with these.
    sat += "#ifdef PORK_TRY_PRE\n__CPROVER_assume(PORK_TRY_PRE);\n#endif\n";
    sat += where + "__CPROVER_assert(0, " + quoted(kSatisfiableMarker) + ");\n}\n";
    auto& witness = pre.empty() && gated.empty() ? out_.boundWitness : out_.satisfiable;
    witness = sat + "void pork_harness(void)\n{\n" + harness + "  " + out_.name + "__sat(" + args + ");\n}\n";
  }
  // SLV-125: for loops in other units that have this function as their
  // step, and the steps of loops here that other units define.
  if (!holds.empty()) out_.step = ownStepContract(fd_);
  out_.stepsWanted = stepsWanted_;
  return out_;
}

// --- Beroendeoraklet (--flow-oracle) -----------------------------------------
// Två körningar av samma funktion i ett program: körning b:s indata heter
// pork_b<i> (och pork_bself) i stället för pork_a<i> (self). Löven namnges
// som platserna i --flow (FlowBuild.cpp): parameternamn, "this",
// "f@Klass" för fält, "[*]" för element.
std::string Translator::forAll(const std::string& k, const std::string& limit, const std::string& cond) {
  return "({ _Bool pork_ok = 1; for (unsigned long " + k + " = 0; " + k + " < " + limit + "; ++" + k + ") if (!(" +
         cond + ")) pork_ok = 0; pork_ok; })";
}

// Lika värde i hela värdet. compare: bara det som finns (k < size).
std::optional<std::string> Translator::sameValue(QualType t, const std::string& a, const std::string& b, bool compare) {
  t = t.getCanonicalType().getUnqualifiedType();
  if (QualType c = adaptedContainer(t); !c.isNull()) return sameValue(c, a, b, compare);  // SLV-168
  if (const auto* at = ownedArray(t)) {
    std::string k = "pork_q" + std::to_string(++loops_);
    auto v = sameValue(at->getElementType(), a + ".v[" + k + "]", b + ".v[" + k + "]", compare);
    if (!v) return std::nullopt;
    return forAll(k, llvm::toString(at->getSize(), 10, false) + "ul", *v);
  }
  if (const auto* bt = t->getAs<BuiltinType>()) {
    // Indata (compare == false) hålls lika bit för bit: kod som läser bitarna
    // (memcpy, std::bit_cast, STN-39) skiljer +0.0 från -0.0 och NaN med
    // olika bitar, som `==` räknar som samma värde. Utdata jämförs som värden.
    if (bt->isFloatingPoint() && !compare) {
      out_.decls.emplace_back("proto:pork_memcmp", "int memcmp(const void *, const void *, unsigned long);\n");
      return "(memcmp(&(" + a + "), &(" + b + "), sizeof(" + a + ")) == 0)";
    }
    if (bt->isFloatingPoint()) return "(" + a + " == " + b + " || (" + a + " != " + a + " && " + b + " != " + b + "))";
    return "(" + a + " == " + b + ")";
  }
  if (t->isEnumeralType()) return "(" + a + " == " + b + ")";
  const auto* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return std::nullopt;
  if (const auto* spec = optionalSpec(rd)) {
    auto v = sameValue(optionalValue(*spec), a + ".v", b + ".v", compare);
    if (!v) return std::nullopt;
    return "(" + a + ".has == " + b + ".has && (!" + a + ".has || " + *v + "))";
  }
  if (const auto* spec = variantSpec(t)) {
    std::vector<QualType> alts = variantAlternatives(*spec);
    std::string out = "(" + a + ".index == " + b + ".index";
    for (std::size_t k = 0; k < alts.size(); ++k) {
      std::string u = ".u.a" + std::to_string(k);
      auto v = sameValue(alts[k], a + u, b + u, compare);
      if (!v) return std::nullopt;
      out += " && (" + a + ".index != " + std::to_string(k) + "ul || " + *v + ")";
    }
    return out + ")";
  }
  if (const auto* spec = sequenceSpec(rd)) {
    std::string k = "pork_q" + std::to_string(++loops_);
    auto v = sameValue(optionalValue(*spec), a + ".data[" + k + "]", b + ".data[" + k + "]", compare);
    if (!v) return std::nullopt;
    return "(" + a + ".size == " + b + ".size && " + forAll(k, compare ? a + ".size" : seqLimit(*spec), *v) + ")";
  }
  if (sm_.isInSystemHeader(rd->getLocation())) return std::nullopt;
  std::string out = "1";
  for (const FieldDecl* f : allFields(*rd->getDefinition())) {
    if (f->getType()->isReferenceType()) return std::nullopt;
    auto v = sameValue(f->getType(), a + "." + f->getNameAsString(), b + "." + f->getNameAsString(), compare);
    if (!v) return std::nullopt;
    out += " && " + *v;
  }
  return "(" + out + ")";
}

// Löven i ett värde: fält och element för sig, så att oraklet kan låta
// just den delen variera.
bool Translator::oracleLeaves(QualType t, const std::string& path, const std::string& a, const std::string& b, bool output,
                  std::vector<OracleLeaf>& out) {
  t = t.getCanonicalType().getUnqualifiedType();
  if (QualType c = adaptedContainer(t); !c.isNull()) return oracleLeaves(c, path, a, b, output, out);  // SLV-168
  // SLV-44: elementen i en ägd array heter `a[*]`, som i en sekvens (flödets namn).
  if (const ConstantArrayType* at = ownedArray(t)) {
    std::vector<OracleLeaf> inner;
    std::string k = "pork_q" + std::to_string(++loops_);
    if (!oracleLeaves(at->getElementType(), path + "[*]", a + ".v[" + k + "]", b + ".v[" + k + "]", output, inner))
      return false;
    std::string n = llvm::toString(at->getSize(), 10, false) + "ul";
    for (OracleLeaf& l : inner) out.push_back({l.path, forAll(k, n, l.assume), forAll(k, n, l.compare), output});
    return true;
  }
  const auto* rd = t->getAsCXXRecordDecl();
  if (rd != nullptr && rd->hasDefinition() && optionalSpec(rd) == nullptr && variantSpec(t) == nullptr) {
    if (const auto* spec = sequenceSpec(rd)) {
      out.push_back({path, "(" + a + ".size == " + b + ".size)", "(" + a + ".size == " + b + ".size)", output});
      std::vector<OracleLeaf> inner;
      std::string k = "pork_q" + std::to_string(++loops_);
      if (!oracleLeaves(optionalValue(*spec), path + "[*]", a + ".data[" + k + "]", b + ".data[" + k + "]", output,
                        inner))
        return false;
      for (OracleLeaf& l : inner)
        out.push_back({l.path, forAll(k, seqLimit(*spec), l.assume), forAll(k, a + ".size", l.compare), output});
      return true;
    }
    if (sm_.isInSystemHeader(rd->getLocation())) return false;
    for (const FieldDecl* f : allFields(*rd->getDefinition())) {
      if (f->getType()->isReferenceType()) return false;
      std::string name = f->getNameAsString();
      if (!oracleLeaves(f->getType(), path + "." + flowFieldId(*f),
                        a + "." + name, b + "." + name, output, out))
        return false;
    }
    return true;
  }
  auto assume = sameValue(t, a, b, false);
  auto compare = sameValue(t, a, b, true);
  if (!assume || !compare) return false;
  out.push_back({path, *assume, *compare, output});
  return true;
}

void Translator::buildOracle(const TranslationSignature& signature, const TranslationHarness& frame,
                             const std::string& ret) {
  const auto& harness = frame.setupA;
  if (harness.find("pork_r") != std::string::npos) {  // kontextobjekt (egna lokaler i harnessen)
    out_.oracleWhy = "context reference";
    return;
  }
  FlowOracleHarness h;
  if (const auto* md = signature.receiver) {
    if (isa<CXXConstructorDecl>(md)) {
      out_.oracleWhy = "constructor";
      return;
    }
    if (!oracleLeaves(signature.receiverType, "this", frame.inputs.front().a.object, frame.inputs.front().b.object,
                      signature.receiverWritable,
                      h.leaves)) {
      out_.oracleWhy = "type of *this";
      return;
    }
  }
  for (const auto& param : signature.parameters) {
    const auto* p = param.decl;
    const auto i = param.index;
    std::string path = p->getName().empty() ? "#param" + std::to_string(i) : p->getNameAsString();
    QualType t = param.source;
    // main has a single synthetic input for argc/argv, not two source objects.
    if (argvCopy_ && i != 0) {
      out_.oracleWhy = "type of '" + path + "'";
      return;
    }
    const auto& binding = frame.source(i);
    const auto& a = param.pointeePlace ? binding.a.object : binding.a.variable;
    const auto& b = param.pointeePlace ? binding.b.object : binding.b.variable;
    const auto* oracleSpan = silverSpanSpec(t.getNonReferenceType());
    if (oracleSpan != nullptr && writableSpan(*oracleSpan)) {  // an output the oracle does not compare yet
      out_.oracleWhy = "writable std::span '" + path + "'";
      return;
    }
    if (oracleSpan != nullptr || viewSpec(t) != nullptr) {
      std::string k = "pork_q" + std::to_string(++loops_);
      auto v = sameValue(oracleSpan != nullptr ? spanElement(*oracleSpan) : ctx_.CharTy, a + ".data[" + k + "]",
                         b + ".data[" + k + "]", false);
      if (!v) {
        out_.oracleWhy = "type of '" + path + "'";
        return;
      }
      std::string same = "(" + a + ".size == " + b + ".size && " + forAll(k, bound(), *v) + ")";
      h.leaves.push_back({path, same, same, false});
      continue;
    }
    if (!oracleLeaves(param.observed(), path, a, b, param.writable, h.leaves)) {
      out_.oracleWhy = "type of '" + path + "'";
      return;
    }
  }
  if (!signature.result->isVoidType()) {
    std::vector<OracleLeaf> r;
    // A returned reference is a pointer in C: the two calls return places in
    // two different objects, so the oracle compares what they hold.
    bool place = signature.result->isReferenceType();
    if (!oracleLeaves(signature.result.getNonReferenceType(), "return", place ? "(*pork_ra)" : "pork_ra",
                      place ? "(*pork_rb)" : "pork_rb", true, r)) {
      out_.oracleWhy = "return type";
      return;
    }
    h.leaves.insert(h.leaves.end(), r.begin(), r.end());
  }
  const auto& args = frame.argsA;
  const auto& argsB = frame.argsB;
  h.setup = harness + frame.setupB;
  std::string call = out_.name + "__entry(";
  if (ret == "void")
    h.run = "  " + call + args + ");\n  " + call + argsB + ");\n";
  else
    h.run = "  " + ret + " pork_ra = " + call + args + ");\n  " + ret + " pork_rb = " + call + argsB + ");\n";
  out_.oracle = std::move(h);
}

// --- Typer ---------------------------------------------------------------
Text Translator::cType(QualType t) {
  t = t.getCanonicalType().getUnqualifiedType();
  // SLV-159: an element of a vector of tasks is its result, whether a
  // thread is joinable(), or nothing.
  if (taskElementTypes_.contains(t.getTypePtr())) {
    if (t->getAsCXXRecordDecl()->getName() == "jthread") return std::string("_Bool");  // joinable()
    const auto* spec = cast<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
    if (spec->getTemplateArgs()[0].getAsType()->isVoidType()) return unitStruct();
    return cType(spec->getTemplateArgs()[0].getAsType());
  }
  if (const auto* bt = t->getAs<BuiltinType>()) {
    switch (bt->getKind()) {
      case BuiltinType::Bool: return "_Bool";
      case BuiltinType::Char_S:
      case BuiltinType::Char_U: return "char";
      case BuiltinType::SChar: return "signed char";
      case BuiltinType::UChar: return "unsigned char";
      case BuiltinType::Short: return "short";
      case BuiltinType::UShort: return "unsigned short";
      case BuiltinType::Int: return "int";
      case BuiltinType::UInt: return "unsigned int";
      case BuiltinType::Long: return "long";
      case BuiltinType::ULong: return "unsigned long";
      case BuiltinType::Int128:
      case BuiltinType::UInt128:
        out_.assumptions.insert("target supports __int128");
        return bt->getKind() == BuiltinType::Int128 ? "__int128" : "unsigned __int128";
      case BuiltinType::LongLong: return "long long";
      case BuiltinType::ULongLong: return "unsigned long long";
      case BuiltinType::Float: return "float";
      case BuiltinType::Double: return "double";
      case BuiltinType::LongDouble: return "long double";
      // SLV-65: teckentyperna är heltalstyper med målets bredd och tecken
      // ([basic.fundamental]); i C den heltalstyp som har samma. Befordran
      // ([conv.prom]) blir då densamma som i C.
      case BuiltinType::Char8:
      case BuiltinType::Char16:
      case BuiltinType::Char32:
      case BuiltinType::WChar_S:
      case BuiltinType::WChar_U: {
        uint64_t bits = ctx_.getTypeSize(t);
        bool isSigned = t->isSignedIntegerType();
        for (const auto& [name, width, sign] :
             {std::tuple{"unsigned char", ctx_.getTypeSize(ctx_.UnsignedCharTy), false},
              std::tuple{"signed char", ctx_.getTypeSize(ctx_.SignedCharTy), true},
              std::tuple{"unsigned short", ctx_.getTypeSize(ctx_.UnsignedShortTy), false},
              std::tuple{"short", ctx_.getTypeSize(ctx_.ShortTy), true},
              std::tuple{"unsigned int", ctx_.getTypeSize(ctx_.UnsignedIntTy), false},
              std::tuple{"int", ctx_.getTypeSize(ctx_.IntTy), true}})
          if (width == bits && sign == isSigned) return std::string(name);
        break;
      }
      // SLV-25: std::nullptr_t has one value; it is read only as the null
      // pointer (CK_NullToPointer), so the byte stored is never read.
      case BuiltinType::NullPtr: return std::string("unsigned char");
      default: break;
    }
    return fail("type " + t.getAsString() + " is not supported");
  }
  if (const auto* at = ownedArray(t)) return arrayStruct(*at);
  if (stdArraySpec(t) != nullptr) return fail("type " + t.getAsString() + " is not supported");  // N == 0
  const TagDecl* tag = t->getAsTagDecl();
  if (const auto* ed = dyn_cast_or_null<EnumDecl>(tag)) return cType(ed->getIntegerType());
  if (isOrdering(t)) return std::string("signed char");  // SLV-60
  if (const auto* rd = dyn_cast_or_null<CXXRecordDecl>(tag)) return record(*rd);
  return fail("type " + t.getAsString() + " is not supported");
}

// En ägd array T[N], eller std::array<T, N> med N > 0 (samma C-struct).
const ConstantArrayType* Translator::ownedArray(QualType t) const {
  t = t.getNonReferenceType().getCanonicalType();
  if (const auto* at = ctx_.getAsConstantArrayType(t)) return at;
  // SLV-184: the bits of a std::bitset<N> are the value bool[N], bit k at
  // v[k] (a bitset has no iterators or data(), so no form of the program
  // takes it as a range).
  if (const auto* bs = bitsetSpec(t)) {
    QualType arr = ctx_.getConstantArrayType(ctx_.BoolTy,
                                             llvm::APInt(64, bs->getTemplateArgs()[0].getAsIntegral().getZExtValue()),
                                             nullptr, ArraySizeModifier::Normal, 0);
    return ctx_.getAsConstantArrayType(arr);
  }
  const auto* spec = stdArraySpec(t);
  if (spec == nullptr || spec->getTemplateArgs().size() != 2) return nullptr;
  const TemplateArgument& n = spec->getTemplateArgs()[1];
  if (n.getKind() != TemplateArgument::Integral) return nullptr;  // N == 0: SLV-79
  QualType arr = ctx_.getConstantArrayType(spec->getTemplateArgs()[0].getAsType(),
                                           llvm::APInt(64, n.getAsIntegral().getZExtValue()), nullptr,
                                           ArraySizeModifier::Normal, 0);
  return ctx_.getAsConstantArrayType(arr);
}

// Index i i en ägd array med N element: `({ T pork_ix = i; assert(0 <= pork_ix < N); pork_ix; })`.
// Är i en variabel eller en konstant skrivs kontrollen på i själv,
// `(assert((unsigned long long)(i) < N), (i))`: en analysator som snävar in
// värdet efter kontrollen (Frama-C Eva) snävar då in variabeln, inte en
// temporär. Samma villkor: ett negativt i blir stort.
Text Translator::checkedIndex(const Expr* idx, const llvm::APInt& size, const std::string& message, const std::string& thrown) {
  TRY(i, expr(idx));
  TRY(it, cType(idx->getType()));
  std::string n = llvm::toString(size, 10, false);
  const Expr* bare = idx->IgnoreParenImpCasts();
  const auto* dr = dyn_cast<DeclRefExpr>(bare);
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  bool pure = (vd != nullptr && !vd->getType().isVolatileQualified()) || bare->isIntegerConstantExpr(ctx_);
  if (ctx_.getIntWidth(idx->getType()) > 64)
    return "({ " + it + " pork_ix = " + i + "; " +
           check("(unsigned __int128)pork_ix < " + n + "ULL", message, thrown) + "; pork_ix; })";
  if (pure)
    return "(" + check("(unsigned long long)(" + i + ") < " + n + "ULL", message, thrown) + ", (" + i + "))";
  std::string cond = idx->getType()->isSignedIntegerOrEnumerationType()
                         ? "(long long)pork_ix >= 0LL && (long long)pork_ix < " + n + "LL"
                         : "(unsigned long long)pork_ix < " + n + "ULL";
  return "({ " + it + " pork_ix = " + i + "; " + check(cond, message, thrown) + "; pork_ix; })";
}

// std::array<T, N>: operator[] och at med kontroll, front/back (N > 0),
// size/max_size/empty och fill. Objektet är structen med v[N].
Text Translator::arrayCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
  std::string member = memberName(md);
  QualType objectType = object->getType();
  if (objectType->isPointerType()) objectType = objectType->getPointeeType();  // a->size()
  const ConstantArrayType* at = ownedArray(objectType);
  if (at == nullptr) return fail("std::array::" + member + " on an empty array");
  if (out_.comparison.buffer == Comparison::Buffer::fixed && sm_.isInSystemHeader(md.getLocation()) &&
      (member == "operator[]" || member == "at" || member == "front" || member == "back" ||
       member == "size" || member == "max_size" || member == "empty"))
    out_.comparison.arrayAccesses.insert(usrOf(md));
  std::string n = llvm::toString(at->getSize(), 10, false);
  unsigned nargs = c.getNumArgs() - first;
  TRY(o, objectExpr(object));
  if ((member == "size" || member == "max_size") && nargs == 0) return n + "ul";
  if (member == "empty" && nargs == 0) return std::string(at->getSize() == 0 ? "1" : "0");
  if ((member == "front" || member == "back") && nargs == 0 && at->getSize() == 0)  // SLV-79
    return "(*(__CPROVER_assert(0, " + quoted("precondition of 'std::array::" + member + "': !empty()") + "), &" + o +
           ".v[0]))";
  if (member == "front" && nargs == 0) return o + ".v[0]";
  if (member == "back" && nargs == 0) return o + ".v[" + n + "ul - 1]";
  if ((member == "operator[]" || member == "at") && nargs == 1) {
    TRY(k, checkedIndex(c.getArg(first), at->getSize(),
                        "precondition of 'std::array::" + member + "': index < size()",
                        member == "at" ? "std::out_of_range" : ""));
    return o + ".v[" + k + "]";
  }
  if (member == "fill" && nargs == 1) {
    if (!isPath(object)) return fail("std::array::fill on a temporary");
    TRY(x, expr(c.getArg(first)));
    TRY(et, cType(at->getElementType()));
    return "({ " + et + " pork_fx = " + x + "; for (unsigned long pork_fk = 0; pork_fk < " + n +
           "ul; ++pork_fk) " + o + ".v[pork_fk] = pork_fx; })";
  }
  if (member == "swap" && nargs == 1) return swapPaths(object, c.getArg(first), "std::array::swap");
  return fail("std::array::" + member + " (not translated yet)");
}

// SLV-184, [template.bitset]: the members of std::bitset<N> on its bits
// v[0..N). A position out of range throws std::out_of_range (test, set,
// reset, flip) or breaks the precondition of operator[]; to_ulong and
// to_ullong throw std::overflow_error when a set bit does not fit.
Text Translator::bitsetCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
  std::string member = memberName(md);
  QualType objectType = object->getType();
  if (objectType->isPointerType()) objectType = objectType->getPointeeType();
  const ConstantArrayType* at = ownedArray(objectType);
  if (at == nullptr) return fail("std::bitset::" + member + " (not translated yet)");
  if (std::optional<Text> once = onceObject(object, "std::bitset::" + member, objectType,
                                            [&] { return bitsetCall(c, md, object, first); }))
    return *once;
  std::uint64_t bits = at->getSize().getZExtValue();
  std::string n = std::to_string(bits) + "ul";
  unsigned nargs = c.getNumArgs() - first;
  TRY(o, objectExpr(object));
  TRY(ct, cType(objectType.getNonReferenceType().getUnqualifiedType()));
  std::string k = "pork_bk" + std::to_string(++loops_);
  auto each = [&](const std::string& body) { return "for (unsigned long " + k + " = 0; " + k + " < " + n + "; ++" + k + ") " + body; };
  auto all = [&](const std::string& cond) { return forAll(k, n, cond); };
  if (member == "size" && nargs == 0) return n;
  if (member == "count" && nargs == 0)
    return "({ unsigned long pork_bc = 0; " + each("pork_bc += " + o + ".v[" + k + "];") + " pork_bc; })";
  if (member == "any" && nargs == 0) return "(!" + all("!" + o + ".v[" + k + "]") + ")";
  if (member == "none" && nargs == 0) return all("!" + o + ".v[" + k + "]");
  if (member == "all" && nargs == 0) return all(o + ".v[" + k + "]");
  if ((member == "test" || member == "operator[]") && nargs == 1) {
    TRY(i, checkedIndex(c.getArg(first), at->getSize(),
                        member == "test" ? "std::bitset::test throws std::out_of_range: pos >= N"
                                         : "precondition of 'std::bitset::operator[]': pos < size()",
                        member == "test" ? "std::out_of_range" : ""));
    if (member == "operator[]" && !md.isConst()) return fail("std::bitset::reference (not translated yet)");
    return "((_Bool)" + o + ".v[" + i + "])";
  }
  if ((member == "operator==" || member == "operator!=") && nargs == 1) {
    TRY(b, expr(c.getArg(first)));
    std::string eq = "({ " + ct + " pork_bb = " + b + "; " + all(o + ".v[" + k + "] == pork_bb.v[" + k + "]") + "; })";
    return member == "operator==" ? eq : "(!" + eq + ")";
  }
  if ((member == "to_ulong" || member == "to_ullong") && nargs == 0) {
    std::string width = member == "to_ulong" ? std::to_string(ctx_.getTypeSize(ctx_.UnsignedLongTy)) + "ul"
                                             : std::to_string(ctx_.getTypeSize(ctx_.UnsignedLongLongTy)) + "ul";
    std::string rt = member == "to_ulong" ? "unsigned long" : "unsigned long long";
    std::string fits = check(all(k + " < " + width + " || !" + o + ".v[" + k + "]"),
                             "std::bitset::" + member + " throws std::overflow_error: the value does not fit",
                             "std::overflow_error");
    return "({ " + fits + "; " + rt + " pork_bv = 0; " +
           each("if (" + k + " < " + width + " && " + o + ".v[" + k + "]) pork_bv |= (" + rt + ")1 << " + k + ";") +
           " pork_bv; })";
  }
  if (member == "operator~" && nargs == 0)
    return "({ " + ct + " pork_bn = " + o + "; " + each("pork_bn.v[" + k + "] = !pork_bn.v[" + k + "];") + " pork_bn; })";
  if ((member == "operator<<" || member == "operator>>") && nargs == 1) {
    TRY(s, expr(c.getArg(first)));
    std::string src = member == "operator<<" ? "(" + k + " >= pork_bs ? " + o + ".v[" + k + " - pork_bs] : 0)"
                                             : "(" + k + " + pork_bs < " + n + " ? " + o + ".v[" + k + " + pork_bs] : 0)";
    return "({ unsigned long pork_bs = (unsigned long)(" + s + "); if (pork_bs > " + n + ") pork_bs = " + n + "; " +
           ct + " pork_bn; " + each("pork_bn.v[" + k + "] = " + src + ";") + " pork_bn; })";
  }
  if (!isPath(object)) return fail("std::bitset::" + member + " on a temporary");
  // The changes return *this.
  auto self = [&](const std::string& body) { return "(*({ " + body + " &" + o + "; }))"; };
  if ((member == "set" || member == "reset" || member == "flip") && nargs == 0) {
    std::string v = member == "set" ? "1" : member == "reset" ? "0" : "!" + o + ".v[" + k + "]";
    return self(each(o + ".v[" + k + "] = " + v + ";"));
  }
  if ((member == "set" || member == "reset" || member == "flip") && (nargs == 1 || (nargs == 2 && member == "set"))) {
    TRY(i, checkedIndex(c.getArg(first), at->getSize(),
                        "std::bitset::" + member + " throws std::out_of_range: pos >= N", "std::out_of_range"));
    std::string v = "1";
    if (member == "reset") v = "0";
    if (member == "flip") v = "!" + o + ".v[pork_bi]";
    if (nargs == 2) {
      TRY(x, expr(c.getArg(first + 1)));
      v = "(_Bool)(" + x + ")";
    }
    return self("unsigned long pork_bi = " + i + "; " + o + ".v[pork_bi] = " + v + ";");
  }
  if ((member == "operator&=" || member == "operator|=" || member == "operator^=") && nargs == 1) {
    TRY(b, expr(c.getArg(first)));
    std::string op = member.substr(8, 1);
    return self(ct + " pork_bb = " + b + "; " +
                each(o + ".v[" + k + "] = (_Bool)(" + o + ".v[" + k + "] " + op + " pork_bb.v[" + k + "]);"));
  }
  if ((member == "operator<<=" || member == "operator>>=") && nargs == 1) {
    TRY(s, expr(c.getArg(first)));
    std::string src = member == "operator<<=" ? "(" + k + " >= pork_bs ? pork_bo.v[" + k + " - pork_bs] : 0)"
                                              : "(" + k + " + pork_bs < " + n + " ? pork_bo.v[" + k + " + pork_bs] : 0)";
    return self("unsigned long pork_bs = (unsigned long)(" + s + "); if (pork_bs > " + n + ") pork_bs = " + n + "; " +
                ct + " pork_bo = " + o + "; " + each(o + ".v[" + k + "] = " + src + ";"));
  }
  if (member == "operator=" && nargs == 1) {
    TRY(b, expr(c.getArg(first)));
    return self(o + " = " + b + ";");
  }
  return fail("std::bitset::" + member + " (not translated yet)");
}

// swap av två vägar av samma typ: C-värdena byter plats (modellen av
// std::array, std::string, std::vector ... är ett värde).
Text Translator::swapPaths(const Expr* a, const Expr* b, const std::string& what) {
  if (!isPath(a) || !isPath(b)) return fail(what + " on a temporary");
  QualType t = a->getType().getNonReferenceType().getUnqualifiedType();
  if (!ctx_.hasSameType(t, b->getType().getNonReferenceType().getUnqualifiedType()))
    return fail(what + " of two different types");
  // The pointer is a complete array value in the model. The explicit
  // length field is swapped separately by the next source statement.
  const auto* field = owningField(a);
  const auto* other = owningField(b);
  // The same owning field of two objects (array or single value): the
  // field proof (STN-106) checked the swap.
  if ((field || other) && (!field || field != other || !owning_.owning(field)))
    return fail(what + " on incompatible owner fields");
  TRY(ct, field ? ownedStruct(*field) : cType(t));
  TRY(x, expr(a));
  TRY(y, expr(b));
  std::string k = "pork_sw" + std::to_string(++loops_);
  return "({ " + ct + " " + k + " = " + x + "; " + x + " = " + y + "; " + y + " = " + k + "; })";
}

// Fria funktioner på std::array<T, N> (N > 0): ==, != (elementvis, T ett
// tal, en enum eller bool), std::get<I> (elementet, I < N enligt
// kompilatorn) och std::swap (även för andra typer, två vägar).
std::optional<Text> Translator::arrayFunction(const CallExpr& c, const FunctionDecl& callee) {
  std::string name = callee.getNameAsString();
  if (name == "get" && c.getNumArgs() == 1 && ownedArray(c.getArg(0)->getType()) != nullptr &&
      stdArraySpec(c.getArg(0)->getType()) != nullptr) {
    const TemplateArgumentList* targs = callee.getTemplateSpecializationArgs();
    if (targs == nullptr || targs->size() == 0 || targs->get(0).getKind() != TemplateArgument::Integral)
      return std::nullopt;
    auto o = expr(c.getArg(0));
    if (!o) return o;
    return Text(*o + ".v[" + std::to_string(targs->get(0).getAsIntegral().getZExtValue()) + "ul]");
  }
  if (name == "swap" && c.getNumArgs() == 2) return swapPaths(c.getArg(0), c.getArg(1), "std::swap");
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
  OverloadedOperatorKind op = oc->getOperator();
  if (op != OO_EqualEqual && op != OO_ExclaimEqual) return std::nullopt;
  const ConstantArrayType* at = ownedArray(c.getArg(0)->getType());
  if (at == nullptr || stdArraySpec(c.getArg(0)->getType()) == nullptr ||
      stdArraySpec(c.getArg(1)->getType()) == nullptr)
    return std::nullopt;
  if (!at->getElementType()->isArithmeticType() && !at->getElementType()->isEnumeralType())
    return Text(fail("== on std::array of " + at->getElementType().getAsString()));
  auto r = arrayCompare(c.getArg(0), c.getArg(1), *at, false);
  if (!r) return r;
  return Text("(" + *r + (op == OO_EqualEqual ? " == 0)" : " != 0)"));
}

// Jämförelse av två std::array<T, N>: 0 om lika; med `order` -1/1 efter
// första olika element (lexikografiskt), och 2 om det är oordnat (flyttal
// med NaN, SLV-78); annars 1.
Text Translator::arrayCompare(const Expr* a, const Expr* b, const ConstantArrayType& at, bool order) {
  TRY(ct, cType(a->getType().getNonReferenceType().getUnqualifiedType()));
  TRY(x, expr(a));
  TRY(y, expr(b));
  std::string k = std::to_string(++loops_);
  std::string l = "pork_al" + k, r = "pork_ar" + k, i = "pork_ai" + k, res = "pork_ac" + k;
  std::string n = llvm::toString(at.getSize(), 10, false) + "ul";
  std::string li = l + ".v[" + i + "]", ri = r + ".v[" + i + "]";
  std::string diff = !order                                   ? "1"
                     : at.getElementType()->isRealFloatingType() ? li + " < " + ri + " ? -1 : " + li + " > " + ri + " ? 1 : 2"
                                                                 : li + " < " + ri + " ? -1 : 1";
  return "({ " + ct + " " + l + " = " + x + "; " + ct + " " + r + " = " + y + "; int " + res +
         " = 0; for (unsigned long " + i + " = 0; " + i + " < " + n + " && " + res + " == 0; ++" + i + ") if (" +
         l + ".v[" + i + "] != " + r + ".v[" + i + "]) " + res + " = " + diff + "; " + res + "; })";
}

// a < b ... med C++20-omskrivning (<=>) på std::array<T, N> med T ett
// heltal, en enum, bool eller ett flyttal (SLV-78: <=> är en
// partial_ordering; oordnat gör alla fyra falska).
std::optional<Text> Translator::arrayRelational(const CXXRewrittenBinaryOperator& rw) {
  CXXRewrittenBinaryOperator::DecomposedForm d = rw.getDecomposedForm();
  if (!BinaryOperator::isRelationalOp(d.Opcode)) return std::nullopt;
  if (stdArraySpec(d.LHS->getType()) == nullptr || stdArraySpec(d.RHS->getType()) == nullptr) return std::nullopt;
  const ConstantArrayType* at = ownedArray(d.LHS->getType());
  if (at == nullptr) return std::nullopt;
  if (!at->getElementType()->isIntegralOrEnumerationType() && !at->getElementType()->isRealFloatingType())
    return Text(fail("ordering of std::array of " + at->getElementType().getAsString()));
  auto r = arrayCompare(d.LHS, d.RHS, *at, true);
  if (!r) return r;
  std::string op = BinaryOperator::getOpcodeStr(d.Opcode).str();
  if (!at->getElementType()->isRealFloatingType()) return Text("(" + *r + " " + op + " 0)");
  std::string t = "pork_ao" + std::to_string(++loops_);
  return Text("({ int " + t + " = " + *r + "; " + t + " != 2 && " + t + " " + op + " 0; })");
}

// SLV-44: en ägd array T[N] (STN-75) blir `struct pork_arr_<T>_<N> { T v[N]; }`,
// ett värde i C som i C++ (kopieras, fält, indata från en nondet-funktion).
// Samma struct som span-datan i testramen.
// STN-254: a pointer to an array of variable length of T is {size, data}:
// the length on entry and the address of the first element, or null.
Text Translator::vlaStruct(QualType element) {
  TRY(et, cType(element.getUnqualifiedType()));
  bool c = element.isConstQualified();
  std::string name = std::string("struct pork_vla_") + (c ? "c_" : "") + ident(et);
  if (types_.insert(name).second)
    out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n  " + (c ? "const " : "") + et + " *data;\n};\n");
  return name;
}

Text Translator::arrayStruct(const ConstantArrayType& at) {
  TRY(et, cType(at.getElementType()));
  std::string n = llvm::toString(at.getSize(), 10, false) + "ul";
  std::string name = "struct pork_arr_" + mangled(et) + "_" + n;
  // SLV-79: C har inga arrayer med 0 element; v[0] används aldrig (index och
  // front/back på en tom array är fynd, looparna går N varv).
  std::string dim = at.getSize() == 0 ? "1ul" : n;
  out_.decls.emplace_back(name, name + " {\n  " + et + " v[" + dim + "];\n};\n");
  return name;
}

// a[i] för en ägd array: elementet i structen, med kontrollen 0 <= i < N.
// STN-191: element `index` of the array of a position: `.v[i]` of an owned
// array or a std::array, `.data[i]` of the elements of a std::vector,
// std::basic_string or std::span (data()).
Text Translator::positionElement(const array_positions::Position& p, const std::string& index) {
  TRY(a, expr(p.array));
  return a + (p.sized ? ".data[" : ".v[") + index + "]";
}

// `*(a + k)`, `(a + k)->m` as Stone permits them (STN-191): k < N.
std::optional<array_positions::Position> Translator::readPosition(const Expr* e) {
  auto p = array_positions::position(e, ctx_);
  if (!p || p->sized || p->at >= p->n) return std::nullopt;
  return p;
}

Text Translator::subscript(const ArraySubscriptExpr& s) {
  const Expr* base = s.getBase()->IgnoreParens();
  const auto* decay = dyn_cast<ImplicitCastExpr>(base);
  if (decay == nullptr || decay->getCastKind() != CK_ArrayToPointerDecay)
    return fail("subscript of a pointer");
  // STN-254: (*a)[k] for `const T (*a)[n]`: k below the length on entry.
  if (const auto* u = dyn_cast<UnaryOperator>(decay->getSubExpr()->IgnoreParens());
      u != nullptr && u->getOpcode() == UO_Deref && !vlaPointee(u->getSubExpr()->getType()).isNull()) {
    TRY(a, expr(u->getSubExpr()));
    TRY(index, expr(s.getIdx()));
    std::string k = "pork_vk" + std::to_string(++loops_), v = "pork_vv" + std::to_string(loops_);
    TRY(vt, vlaStruct(vlaPointee(u->getSubExpr()->getType())));
    std::string kt = s.getIdx()->getType()->isSignedIntegerType() ? "long long" : "unsigned long long";
    return "(*({ " + vt + " " + v + " = " + a + "; " + kt + " " + k + " = " + index + "; " +
           check(v + ".data != 0", "null pointer to an array of variable length") + "; " +
           check(std::string(kt == "long long" ? k + " >= 0 && " : "") + "(unsigned long long)" + k + " < " + v + ".size",
                 "array index out of bounds") +
           "; &" + v + ".data[" + k + "]; }))";
  }
  const ConstantArrayType* at = ctx_.getAsConstantArrayType(decay->getSubExpr()->getType());
  if (at == nullptr) return fail("subscript of an array without a known size");
  TRY(a, expr(decay->getSubExpr()));
  TRY(k, checkedIndex(s.getIdx(), at->getSize(), "array index out of bounds"));
  return a + ".v[" + k + "]";
}

// --- std::map, std::set, std::unordered_map, std::unordered_set (SLV-58) ---
//
// {size, used[N], data[N]}: element i finns om used[i]. Elementen flyttas
// aldrig (insättning tar en ledig plats, borttagning släpper platsen), så
// referenser och iteratorer förblir giltiga som i C++ ([associative.reqmts],
// [unord.req]). En iterator är platsens index, end() är N. Ordningen i
// map/set är nyckelordningen: begin() är minsta nyckeln, ++ nästa större.
QualType Translator::assocValue(const ClassTemplateSpecializationDecl& spec) {
  for (const NamedDecl* d : spec.lookup(&ctx_.Idents.get("value_type")))
    if (const auto* td = dyn_cast<TypedefNameDecl>(d)) return td->getUnderlyingType().getCanonicalType();
  // SLV-186: libstdc++ declares value_type of the flat containers in a base.
  if (assocFlat(spec) && spec.hasDefinition())
    for (const CXXBaseSpecifier& b : spec.bases())
      if (const auto* base = b.getType()->getAsCXXRecordDecl())
        for (const NamedDecl* d : base->lookup(&ctx_.Idents.get("value_type")))
          if (const auto* td = dyn_cast<TypedefNameDecl>(d)) return td->getUnderlyingType().getCanonicalType();
  return QualType();
}

// Nyckeln i plats i av o (C-text).
std::string Translator::assocKeyAt(const ClassTemplateSpecializationDecl& spec, const std::string& slot) {
  return slot + (assocIsMap(spec) ? ".first" : "");
}

// Jämförelse av nycklar: heltal, enum och std::string.
Text Translator::keyLess(QualType k, const std::string& a, const std::string& b) {
  k = k.getCanonicalType().getUnqualifiedType();
  if (k->isIntegralOrEnumerationType()) return "(" + a + " < " + b + ")";
  if (stringSpec(k) != nullptr) {
    needStringHelpers();
    return "(pork_s_compare(" + a + ".data, " + a + ".size, " + b + ".data, " + b + ".size) < 0)";
  }
  return fail("key type " + k.getAsString() + " (not translated yet)");
}

Text Translator::keyEq(QualType k, const std::string& a, const std::string& b) {
  k = k.getCanonicalType().getUnqualifiedType();
  if (k->isIntegralOrEnumerationType()) return "(" + a + " == " + b + ")";
  if (stringSpec(k) != nullptr) return elementEq(k, a, b);
  if (const FunctionDecl* eq = keyEqualOperator(k)) {  // SLV-139
    // A defaulted member compares field by field without a call; a friend
    // or free one is in the proof as a callee (Stone sees it called), so it
    // is called and its lines are reached.
    if (eq->isDefaulted() && isa<CXXMethodDecl>(eq))
      if (std::optional<std::string> m = memberwiseEq(k, a, b)) return *m;
    TRY(call, isa<CXXMethodDecl>(eq) ? keyMethodCall(*eq, a, {b}) : keyMethodCall(*eq, "", {a, b}));
    return "(" + call + ")";
  }
  return fail("key type " + k.getAsString() + " (not translated yet)");
}

// A parameter that reads a key: K by value or const K&.
bool Translator::readsKey(QualType param, QualType k) const {
  if (!ctx_.hasSameUnqualifiedType(param.getNonReferenceType(), k)) return false;
  return !param->isReferenceType() || param.getNonReferenceType().isConstQualified();
}

// SLV-139: the program's operator== of a class key (defaulted or its own),
// which std::equal_to<K> calls as `a == b` ([comparisons.equal_to]): a
// member `bool operator==(const K&) const`, a friend declared in K (a hidden
// friend, found by argument-dependent lookup) or a function in K's
// namespace, each taking two keys. Not a template.
const FunctionDecl* Translator::keyEqualOperator(QualType k) const {
  const CXXRecordDecl* rd = k->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || sm_.isInSystemHeader(rd->getLocation())) return nullptr;
  rd = rd->getDefinition();
  auto twoKeys = [&](const FunctionDecl* f) {
    return f != nullptr && f->getOverloadedOperator() == OO_EqualEqual && !isa<CXXMethodDecl>(f) &&
           f->getNumParams() == 2 && f->getReturnType()->isBooleanType() &&
           readsKey(f->getParamDecl(0)->getType(), k) && readsKey(f->getParamDecl(1)->getType(), k);
  };
  for (const CXXMethodDecl* m : rd->methods())
    if (m->getOverloadedOperator() == OO_EqualEqual && m->isConst() && m->getNumParams() == 1 &&
        m->getReturnType()->isBooleanType() && readsKey(m->getParamDecl(0)->getType(), k))
      return m;
  for (const FriendDecl* fr : rd->friends())
    if (const auto* f = dyn_cast_or_null<FunctionDecl>(fr->getFriendDecl()); twoKeys(f))
      return f->getDefinition() != nullptr ? f->getDefinition() : f;
  DeclarationName eq = ctx_.DeclarationNames.getCXXOperatorName(OO_EqualEqual);
  for (const NamedDecl* d : rd->getDeclContext()->getRedeclContext()->lookup(eq))
    if (const auto* f = dyn_cast<FunctionDecl>(d); twoKeys(f))
      return f->getDefinition() != nullptr ? f->getDefinition() : f;
  return nullptr;
}

// A defaulted operator== compares the subobjects in order with ==
// ([class.eq]): with fields that are scalars, strings or classes with a
// defaulted operator== of their own, that is the comparison of each field,
// without a call. Otherwise nothing, and the operator is called.
std::optional<std::string> Translator::memberwiseEq(QualType k, const std::string& a, const std::string& b) {
  const CXXRecordDecl* rd = k->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return std::nullopt;
  std::string out = "1";
  for (const FieldDecl* f : allFields(*rd->getDefinition())) {
    if (f->isBitField()) return std::nullopt;
    QualType ft = f->getType().getCanonicalType().getUnqualifiedType();
    std::string fa = a + "." + f->getNameAsString(), fb = b + "." + f->getNameAsString();
    if (ft->isArithmeticType() || ft->isEnumeralType() || stringSpec(ft) != nullptr) {
      auto e = elementEq(ft, fa, fb);
      if (!e) return std::nullopt;
      out += " && " + *e;
    } else if (const FunctionDecl* inner = keyEqualOperator(ft);
               inner != nullptr && inner->isDefaulted() && isa<CXXMethodDecl>(inner)) {
      std::optional<std::string> e = memberwiseEq(ft, fa, fb);
      if (!e) return std::nullopt;
      out += " && " + *e;
    } else {
      return std::nullopt;
    }
  }
  return "(" + out + ")";
}

// SLV-139: the program's std::hash<K>::operator()(const K&) const of an
// unordered container's hash (the explicit specialization is the program's).
const CXXMethodDecl* Translator::keyHashOperator(const ClassTemplateSpecializationDecl& spec) const {
  unsigned at = assocIsMap(spec) ? 2 : 1;
  const TemplateArgumentList& args = spec.getTemplateArgs();
  if (at >= args.size() || args[at].getKind() != TemplateArgument::Type) return nullptr;
  const CXXRecordDecl* h = args[at].getAsType()->getAsCXXRecordDecl();
  if (h == nullptr || !h->hasDefinition() || sm_.isInSystemHeader(h->getLocation())) return nullptr;
  for (const CXXMethodDecl* m : h->getDefinition()->methods())
    if (m->getOverloadedOperator() == OO_Call && m->isConst() && m->getNumParams() == 1) return m;
  return nullptr;
}

// A call of the program's function fd on C lvalues, passed as a call in
// the program would pass them (SLV-59): a const method on `self` and
// `args`, a free function (or friend) on `args`.
Text Translator::keyMethodCall(const FunctionDecl& fd, const std::string& self, const std::vector<std::string>& args) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if ((md != nullptr && (!objectMember(md) || !md->isConst())) || fd.getNumParams() != args.size() ||
      isTrustedCallee(fd, sm_) || fd.isVariadic())
    return fail("'" + displayName(fd) + "' (not translated yet)");
  if (!fd.isDefined()) return fail("'" + displayName(fd) + "' without a definition here (not translated yet)");
  // In the proof although Stone sees std's code call it, not the function.
  out_.contractCallees.insert(usrOf(fd));
  // Its prototype before the model's helpers that call it (Eva rejects an
  // implicit declaration; the definition comes later).
  std::string fn = cFunctionName(fd);
  if (!types_.contains("proto " + fn)) {
    TRY(rt, cType(fd.getReturnType()));
    std::string params;
    if (md != nullptr) {
      TRY(st, cType(selfTypeOf(*md)));
      params = st + (constSelfPointer(*md) ? " *" : " ");
    }
    for (unsigned i = 0; i < fd.getNumParams(); ++i) {
      QualType pt = fd.getParamDecl(i)->getType();
      TRY(ct, cType(pt.getNonReferenceType().getUnqualifiedType()));
      params += (params.empty() ? "" : ", ") + ct + (viaPointer(pt, &fd) ? " *" : " ");
    }
    types_.insert("proto " + fn);
    out_.decls.emplace_back("proto " + fn, rt + " " + fn + "(" + params + ");\n");
  }
  std::string out;
  if (md != nullptr) out = constSelfPointer(*md) ? "&" + self : self;
  for (unsigned i = 0; i < args.size(); ++i)
    out += (out.empty() ? "" : ", ") + (viaPointer(fd.getParamDecl(i)->getType(), &fd) ? "&" + args[i] : args[i]);
  return fn + "(" + out + ")";
}

Text Translator::assocStruct(const ClassTemplateSpecializationDecl& spec) {
  const TemplateArgumentList& args = spec.getTemplateArgs();
  std::string n = assocName(spec);
  QualType k = assocKey(spec);
  auto isStd = [&](unsigned i, const char* name) {
    if (i >= args.size() || args[i].getKind() != TemplateArgument::Type) return false;
    const auto* s = dyn_cast_or_null<ClassTemplateSpecializationDecl>(args[i].getAsType()->getAsCXXRecordDecl());
    return s != nullptr && s->getSpecializedTemplate()->getQualifiedNameAsString() == name;
  };
  unsigned extra = assocIsMap(spec) ? 2 : 1;
  // SLV-58: std::greater<K> for an integer, enum or std::string key K is
  // the reverse of std::less<K>: a < b in its order is b < a.
  bool reversed = false;
  if (assocOrdered(spec) && isStd(extra, "std::greater")) {
    const auto* g = cast<ClassTemplateSpecializationDecl>(args[extra].getAsType()->getAsCXXRecordDecl());
    QualType gk = g->getTemplateArgs()[0].getKind() == TemplateArgument::Type ? g->getTemplateArgs()[0].getAsType()
                                                                               : QualType();
    QualType ck = k.getCanonicalType().getUnqualifiedType();
    reversed = !gk.isNull() && ctx_.hasSameType(gk.getCanonicalType(), ck) &&
              (ck->isIntegralOrEnumerationType() || stringSpec(ck) != nullptr);
  }
  if (assocOrdered(spec) ? !isStd(extra, "std::less") && !reversed
                         : (!isStd(extra, "std::hash") || !isStd(extra + 1, "std::equal_to")))
    return fail(n + " with a custom comparison or hash (not translated yet)");
  // a before b in the container's order
  auto less = [&](const std::string& a, const std::string& b) { return reversed ? keyLess(k, b, a) : keyLess(k, a, b); };
  std::string name = "struct a_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  QualType vt = assocValue(spec);
  if (vt.isNull()) return fail("value type of " + n);
  TRY(et, cType(vt));
  if (assocOrdered(spec)) {
    TRY(lt, less("a", "b"));
  }
  TRY(eq, keyEq(k, "a", "b"));
  TRY(kt, cType(k));
  // SLV-139: a lookup hashes its key with the program's std::hash<K> first
  // ([unord.req.general]); the elements' hashes were taken when they were
  // inserted. The value does not matter to the model: only what the call
  // may do wrong.
  std::string hashing;
  if (!assocOrdered(spec) && keyEqualOperator(k) != nullptr) {
    const CXXMethodDecl* hm = keyHashOperator(spec);
    if (hm == nullptr) return fail(n + " with a class key and std's hash of it (not translated yet)");
    TRY(ht, cType(ctx_.getCanonicalTagType(hm->getParent())));
    // A copy of b: its address would make b address-taken in the search
    // loop, which cbmc then follows through memory (much slower).
    TRY(hc, keyMethodCall(*hm, "pork_hash", {"pork_hkey"}));
    hashing = "  {\n    " + ht + " pork_hash = " + nondet(ht) + ";\n    " + kt + " pork_hkey = b;\n    (void)" + hc +
              ";\n  }\n";
  }
  types_.insert(name);
  std::string N = bound();
  out_.assumptions.insert(n + " size <= " + std::to_string(options_.vectorBound));
  out_.bounded = true;
  otherBound_ = true;
  // SLV-58: a multiset or multimap keeps when each element was inserted
  // (seq): equal keys stay in insertion order ([associative.reqmts.general]).
  bool multi = assocMulti(spec);
  out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n  _Bool used[" + arrayCap() + "];\n  " + et +
                                    " data[" + arrayCap() + "];\n" +
                                    (multi ? "  unsigned long seq[" + arrayCap() + "];\n" : "") + "};\n");
  std::string h = optionalHelper(name);
  std::string key = assocKeyAt(spec, "o.data[i]");
  // find: platsen med nyckeln k, annars N.
  out_.decls.emplace_back(h + "__find", "static unsigned long " + h + "__find(" + name + " o, " + kt + " b)\n{\n" +
                                            hashing + "  for (unsigned long i = 0; i < " + bound() + "; ++i) {\n    " + kt +
                                            " a = " + key + ";\n    if (o.used[i] && " + eq +
                                            ") return i;\n  }\n  return " + bound() + ";\n}\n");
  // free: första lediga platsen, annars N.
  out_.decls.emplace_back(h + "__free", "static unsigned long " + h + "__free(" + name + " o)\n{\n" +
                                            "  for (unsigned long i = 0; i < " + bound() +
                                            "; ++i)\n    if (!o.used[i]) return i;\n  return " + bound() + ";\n}\n");
  if (multi) {
    // count: the elements with key k; next: a seq above every element's.
    out_.decls.emplace_back(h + "__count", "static unsigned long " + h + "__count(" + name + " o, " + kt +
                                               " b)\n{\n" + hashing + "  unsigned long n = 0;\n  for (unsigned long i = 0; i < " +
                                               bound() + "; ++i) {\n    " + kt + " a = " + key + ";\n    if (o.used[i] && " +
                                               eq + ") ++n;\n  }\n  return n;\n}\n");
    out_.decls.emplace_back(h + "__next", "static unsigned long " + h + "__next(" + name +
                                              " o)\n{\n  unsigned long n = 0;\n  for (unsigned long i = 0; i < " + bound() +
                                              "; ++i)\n    if (o.used[i] && o.seq[i] >= n) n = o.seq[i] + 1;\n  return n;\n}\n");
  }
  if (assocOrdered(spec)) {
    // after(o, i): platsen med minsta nyckel större än nyckeln i plats i
    // (i == N: minsta nyckeln över huvud taget); before: största mindre
    // (i == N: största). N om ingen finns.
    for (bool up : {true, false}) {
      std::string fn = h + (up ? "__after" : "__before");
      // x på rätt sida om pivoten p, och bättre än nuvarande y.
      TRY(side, up ? less("p", "x") : less("x", "p"));
      TRY(better, up ? less("x", "y") : less("y", "x"));
      if (multi) {  // equal keys: by seq
        TRY(px, keyEq(k, "p", "x"));
        TRY(xy, keyEq(k, "x", "y"));
        side = "(" + side + " || (" + px + " && " + (up ? "o.seq[c] < o.seq[i]" : "o.seq[i] < o.seq[c]") + "))";
        better = "(" + better + " || (" + xy + " && " + (up ? "o.seq[i] < o.seq[r]" : "o.seq[r] < o.seq[i]") + "))";
      }
      out_.decls.emplace_back(
          fn, "static unsigned long " + fn + "(" + name + " o, unsigned long c)\n{\n  unsigned long r = " + bound() +
                  ";\n  for (unsigned long i = 0; i < " + bound() + "; ++i) {\n    if (!o.used[i]) continue;\n    " +
                  kt + " x = " + key + ";\n    if (c < " + bound() + ") {\n      " + kt + " p = " +
                  assocKeyAt(spec, "o.data[c]") + ";\n      if (!" + side + ") continue;\n    }\n    if (r < " +
                  bound() + ") {\n      " + kt + " y = " + assocKeyAt(spec, "o.data[r]") + ";\n      if (!" +
                  better + ") continue;\n    }\n    r = i;\n  }\n  return r;\n}\n");
    }
    // SLV-180: bound(o, b, strict): the first element in order whose key is
    // not less than b (strict: greater than b), N if none
    // ([associative.reqmts.general]: lower_bound, upper_bound).
    {
      TRY(notLess, less("x", "b"));
      TRY(greater, less("b", "x"));
      TRY(better, less("x", "y"));
      if (multi) {
        TRY(xy, keyEq(k, "x", "y"));
        better = "(" + better + " || (" + xy + " && o.seq[i] < o.seq[r]))";
      }
      std::string fn = h + "__bound";
      out_.decls.emplace_back(
          fn, "static unsigned long " + fn + "(" + name + " o, " + kt + " b, _Bool strict)\n{\n  unsigned long r = " +
                  bound() + ";\n  for (unsigned long i = 0; i < " + bound() + "; ++i) {\n    if (!o.used[i]) continue;\n    " +
                  kt + " x = " + key + ";\n    if (strict ? !" + greater + " : " + notLess + ") continue;\n    if (r < " +
                  bound() + ") {\n      " + kt + " y = " + assocKeyAt(spec, "o.data[r]") + ";\n      if (!" + better +
                  ") continue;\n    }\n    r = i;\n  }\n  return r;\n}\n");
    }
  }
  return name;
}

// Indata: size <= N, size är antalet använda platser, nycklarna olika och
// elementen giltiga.
std::string Translator::assocValid(const ClassTemplateSpecializationDecl& spec, const std::string& path) {
  auto name = cType(ctx_.getCanonicalTagType(&spec));
  if (!name) return "";
  QualType k = assocKey(spec);
  std::string i = "pork_ai" + std::to_string(++loops_), j = "pork_aj" + std::to_string(loops_),
              n = "pork_an" + std::to_string(loops_);
  auto eq = keyEq(k, assocKeyAt(spec, path + ".data[" + i + "]"), assocKeyAt(spec, path + ".data[" + j + "]"));
  if (!eq) return "";
  std::string inner = assumeValid(assocValue(spec), path + ".data[" + i + "]");
  // A multiset or multimap: equal keys may repeat; the seqs are distinct and
  // small, so an insertion's next seq never wraps.
  std::string distinct = "!" + *eq;
  if (assocMulti(spec)) {
    inner += "  __CPROVER_assume(" + path + ".seq[" + i + "] < " + bound() + ");\n";
    distinct = path + ".seq[" + i + "] != " + path + ".seq[" + j + "]";
  }
  return "  __CPROVER_assume(" + path + ".size <= " + inputBound() + ");\n  { unsigned long " + n + " = 0;\n" +
         "  for (unsigned long " + i + " = 0; " + i + " < " + bound() + "; ++" + i + ") if (" + path + ".used[" + i +
         "]) { ++" + n + ";\n" + inner + "  for (unsigned long " + j + " = " + i + " + 1; " + j + " < " + bound() +
         "; ++" + j + ") if (" + path + ".used[" + j + "]) __CPROVER_assume(" + distinct + "); }\n" +
         "  __CPROVER_assume(" + n + " == " + path + ".size); }\n";
}

std::string Translator::assocGrowMessage(const ClassTemplateSpecializationDecl& spec) const {
  return "std::" + spec.getName().str() + " may grow beyond " + std::to_string(capacity()) +
         " elements (raise --vector-growth)";
}

// Sätt in ett nytt element med nyckeln k (C-text) om nyckeln saknas.
// `init(slot)` ger satserna som fyller elementet; platsen är fri. Värdet är
// platsen (befintlig eller ny). Fullt: ett fynd.
Text Translator::assocPlace(const ClassTemplateSpecializationDecl& spec, const std::string& o, const std::string& key,
                const std::function<Text(const std::string&)>& init, const std::string& insertedVar) {
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  TRY(kt, cType(assocKey(spec)));
  std::string h = optionalHelper(name);
  std::string k = std::to_string(++loops_);
  std::string kv = "pork_ak" + k, sv = "pork_as" + k;
  TRY(fill, init(o + ".data[" + sv + "]"));
  return "({ " + kt + " " + kv + " = " + key + "; unsigned long " + sv + " = " + h + "__find(" + o + ", " + kv +
         "); " + (insertedVar.empty() ? "" : insertedVar + " = " + sv + " == " + bound() + "; ") + "if (" + sv +
         " == " + bound() + ") { PORK_LIMIT(" + o + ".size < " + bound() + ", " +
         quoted(assocGrowMessage(spec)) + "); " + sv + " = " + h + "__free(" + o + "); if (" + sv + " < " + bound() +
         ") { " + fill + o + ".used[" + sv + "] = 1; " + o + ".size = " + o + ".size + 1; } } " + sv + "; })";
}

// SLV-58: a multiset or multimap always inserts: a free slot whose seq is
// above every other element's, so equal keys stay in insertion order. The
// value is the slot (the iterator to the new element). Full: a finding.
Text Translator::assocAdd(const ClassTemplateSpecializationDecl& spec, const std::string& o, const std::string& key,
                          const std::function<Text(const std::string&)>& init) {
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  TRY(kt, cType(assocKey(spec)));
  std::string h = optionalHelper(name);
  std::string k = std::to_string(++loops_);
  std::string kv = "pork_ak" + k, sv = "pork_as" + k;
  TRY(fill, init(o + ".data[" + sv + "]"));
  // An unordered container hashes the key first ([unord.req.general]).
  std::string hash = assocOrdered(spec) ? "" : "(void)" + h + "__find(" + o + ", " + kv + "); ";
  return "({ " + kt + " " + kv + " = " + key + "; " + hash + "PORK_LIMIT(" + o + ".size < " + bound() + ", " +
         quoted(assocGrowMessage(spec)) + "); unsigned long " + sv + " = " + h + "__free(" + o + "); if (" + sv +
         " < " + bound() + ") { " + fill + o + ".seq[" + sv + "] = " + h + "__next(" + o + "); " + o + ".used[" + sv +
         "] = 1; " + o + ".size = " + o + ".size + 1; } " + sv + "; })";
}

// Elementet för (nyckel, värde) i plats `slot`: satser.
Text Translator::assocFill(const ClassTemplateSpecializationDecl& spec, const std::string& slot, const std::string& key,
               const std::string& mapped) {
  if (!assocIsMap(spec)) return slot + " = " + key + "; ";
  return slot + ".first = " + key + "; " + slot + ".second = " + mapped + "; ";
}

// Värdet ur ett argument till insert/emplace (nyckel eller mappat värde).
Text Translator::assocArg(const Expr* e, QualType t) {
  if (const auto* lit = dyn_cast<StringLiteral>(e->IgnoreParenImpCasts()); lit != nullptr && stringSpec(t))
    return stringLiteral(*stringSpec(t), *lit);
  QualType at = e->getType().getNonReferenceType().getUnqualifiedType();
  if (t->getAsCXXRecordDecl() != nullptr && !ctx_.hasSameType(at.getCanonicalType(), t.getCanonicalType().getUnqualifiedType()))
    return fail("element of a std::map or std::set built from " + e->getType().getAsString());
  return optionalPayload(e, t.getUnqualifiedType());
}

Text Translator::assocCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
               const ClassTemplateSpecializationDecl& spec) {
  std::string member = memberName(md);
  std::string n = assocName(spec);
  std::vector<const Expr*> args;
  for (unsigned i = first; i < c.getNumArgs(); ++i)
    if (!isa<CXXDefaultArgExpr>(c.getArg(i))) args.push_back(c.getArg(i));
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  std::string h = optionalHelper(name);
  QualType k = assocKey(spec);
  TRY(o, objectExpr(object));
  std::string N = bound();
  if (member == "size" && args.empty()) return "(" + o + ").size";
  if (member == "empty" && args.empty()) return "((" + o + ").size == 0)";
  if (member == "swap" && args.size() == 1) return swapPaths(object, args[0], n + "::swap");  // SLV-177
  // SLV-182, [unord.req.general]: the bucket interface without a hash
  // function or growth policy. The bucket count is any value, at least 1
  // when there are elements (each lies in a bucket); after rehash(n) or
  // reserve(n) at least n. A followed local keeps it in a variable that a
  // change makes any such value again; otherwise every read is a new one.
  if (!assocOrdered(spec) && (member == "bucket_count" || member == "bucket" || member == "load_factor" ||
                              member == "bucket_size" || member == "max_bucket_count" ||
                              member == "max_load_factor" || member == "rehash" || member == "reserve")) {
    const VarDecl* state = bucketStateOf(object);
    std::string bc = state != nullptr ? varName(*state) + "__bc" : "pork_bc" + std::to_string(++loops_);
    std::string fresh = state != nullptr ? std::string()
                                         : "unsigned long " + bc + " = " + nondet("unsigned long") +
                                               "; __CPROVER_assume(" + bc + " >= " + bucketLeast(o) + "); ";
    if (member == "bucket_count" && args.empty()) return "({ " + fresh + bc + "; })";
    if (member == "bucket" && args.size() == 1) {
      TRY(x, assocArg(args[0], k));
      std::string r = "pork_bk" + std::to_string(++loops_);
      return "({ " + fresh + "(void)(" + x + "); " +
             check(bc + " > 0", "precondition of '" + n + "::bucket': bucket_count() > 0") + "; unsigned long " + r +
             " = " + nondet("unsigned long") + "; __CPROVER_assume(" + r + " < " + bc + "); " + r + "; })";
    }
    if (member == "load_factor" && args.empty())
      return "({ " + fresh + "(" + bc + " == 0 ? 0.0f : (float)(" + o + ").size / (float)" + bc + "); })";
    if (member == "bucket_size" && args.size() == 1) {
      TRY(i, expr(args[0]));
      std::string r = "pork_bs" + std::to_string(++loops_);
      return "({ " + fresh + check("(unsigned long)(" + i + ") < " + bc,
                                   "precondition of '" + n + "::bucket_size': n < bucket_count()") +
             "; unsigned long " + r + " = " + nondet("unsigned long") + "; __CPROVER_assume(" + r + " <= (" + o +
             ").size); " + r + "; })";
    }
    if (member == "max_bucket_count" && args.empty()) {
      std::string r = "pork_mb" + std::to_string(++loops_);
      return "({ " + fresh + "unsigned long " + r + " = " + nondet("unsigned long") + "; __CPROVER_assume(" + r +
             " >= " + bc + "); " + r + "; })";
    }
    if (member == "max_load_factor" && args.empty()) {
      std::string r = "pork_ml" + std::to_string(++loops_);
      return "({ float " + r + " = " + nondet("float") + "; __CPROVER_assume(" + r + " > 0.0f); " + r + "; })";
    }
    if ((member == "rehash" || member == "reserve") && args.size() == 1) {
      TRY(m, expr(args[0]));
      if (state == nullptr) return "((void)(" + m + "))";
      std::string r = "pork_rh" + std::to_string(++loops_);
      return "({ unsigned long " + r + " = (unsigned long)(" + m + "); " + bc + " = " + nondet("unsigned long") +
             "; __CPROVER_assume(" + bc + " >= " + r + " && " + bc + " >= " + bucketLeast(o) + "); (void)0; })";
    }
    return fail(n + "::" + member + " with these arguments (not translated yet)");
  }
  if ((member == "contains" || member == "count") && args.size() == 1) {
    TRY(x, assocArg(args[0], k));
    if (member == "count" && assocMulti(spec)) return h + "__count(" + o + ", " + x + ")";
    std::string r = "(" + h + "__find(" + o + ", " + x + ") < " + N + ")";
    return member == "count" ? "((unsigned long)" + r + ")" : r;
  }
  if (member == "at" && args.size() == 1 && assocIsMap(spec)) {
    if (!isPath(object)) return fail(n + "::at on a temporary");
    TRY(x, assocArg(args[0], k));
    std::string sv = "pork_at" + std::to_string(++loops_);
    return "(*({ unsigned long " + sv + " = " + h + "__find(" + o + ", " + x + "); " +
           check(sv + " < " + N, n + "::at throws std::out_of_range: no such key", "std::out_of_range") + "; &" + o +
           ".data[" + sv + " < " + N + " ? " + sv + " : 0].second; }))";
  }
  if (!isPath(object)) return fail(n + "::" + member + " on a temporary");
  if (member == "clear" && args.empty()) {
    std::string i = "pork_ac" + std::to_string(++loops_);
    return "({ for (unsigned long " + i + " = 0; " + i + " < " + N + "; ++" + i + ") " + o + ".used[" + i +
           "] = 0; " + o + ".size = 0; })";
  }
  if (member == "operator[]" && args.size() == 1 && assocIsMap(spec)) {
    TRY(x, assocArg(args[0], k));
    TRY(v, valueInit(spec.getTemplateArgs()[1].getAsType()));
    TRY(place, assocPlace(spec, o, x, [&](const std::string& slot) -> Text {
      return assocFill(spec, slot, "pork_ak" + std::to_string(loops_), v);
    }, ""));
    std::string sv = "pork_ap" + std::to_string(++loops_);
    return "(*({ unsigned long " + sv + " = " + place + "; &" + o + ".data[" + sv + " < " + N + " ? " + sv +
           " : 0].second; }))";
  }
  bool emplace = member == "emplace" || member == "try_emplace";
  if ((member == "insert" || emplace || member == "insert_or_assign") && !args.empty() &&
      !assocIterType(args[0]->getType())) {
    std::string key, mapped;
    std::vector<QualType> els;
    if (assocIsMap(spec)) els = tupleElements(*tupleSpec(assocValue(spec)));
    if (assocIsMap(spec) && args.size() == 2) {
      TRY(x, assocArg(args[0], k));
      TRY(y, assocArg(args[1], els[1]));
      key = x;
      mapped = y;
    } else if (assocIsMap(spec) && args.size() == 1 && member == "insert") {
      const Expr* a = args[0];
      if (tupleSpec(a->getType()) == nullptr) return fail(n + "::insert of a " + a->getType().getAsString());
      TRY(pv, expr(a));
      TRY(pt, cType(a->getType().getNonReferenceType().getUnqualifiedType()));
      std::string t = "pork_ai" + std::to_string(++loops_);
      key = "({ " + pt + " " + t + " = " + pv + "; " + t + ".first; })";
      mapped = "({ " + pt + " " + t + "b = " + pv + "; " + t + "b.second; })";
    } else if (!assocIsMap(spec) && args.size() == 1 && member != "insert_or_assign") {
      TRY(x, assocArg(args[0], k));
      key = x;
    } else {
      return fail(n + "::" + member + " with these arguments (not translated yet)");
    }
    if (assocMulti(spec)) {
      if (member != "insert" && member != "emplace") return fail(n + "::" + member + " (not translated yet)");
      return assocAdd(spec, o, key, [&](const std::string& slot) -> Text {
        return assocFill(spec, slot, "pork_ak" + std::to_string(loops_), mapped);
      });
    }
    if (!assocIsMap(spec) || member != "insert_or_assign") {
      std::string ins = "pork_ain" + std::to_string(++loops_);
      TRY(place, assocPlace(spec, o, key, [&](const std::string& slot) -> Text {
        return assocFill(spec, slot, "pork_ak" + std::to_string(loops_), mapped);
      }, ins));
      // Värdet är `inserted` (pair<iterator, bool>::second); .first översätts inte.
      return "({ _Bool " + ins + "; (void)" + place + "; " + ins + "; })";
    }
    std::string ins = "pork_ain" + std::to_string(++loops_), sv = "pork_aio" + std::to_string(loops_);
    TRY(mt, cType(els[1]));
    std::string mv = "pork_aim" + std::to_string(loops_);
    TRY(place, assocPlace(spec, o, key, [&](const std::string& slot) -> Text {
      return assocFill(spec, slot, "pork_ak" + std::to_string(loops_), mv);
    }, ins));
    return "({ " + mt + " " + mv + " = " + mapped + "; _Bool " + ins + "; unsigned long " + sv + " = " + place +
           "; if (!" + ins + " && " + sv + " < " + N + ") " + o + ".data[" + sv + "].second = " + mv + "; " + ins +
           "; })";
  }
  if (member == "erase" && args.size() == 1 && !assocIterType(args[0]->getType()) && assocMulti(spec)) {
    // Every element with the key; the value is how many.
    TRY(x, assocArg(args[0], k));
    TRY(kt, cType(k));
    std::string t = std::to_string(++loops_);
    std::string xv = "pork_aex" + t, i = "pork_aei" + t, c = "pork_aen" + t;
    TRY(eq, keyEq(k, assocKeyAt(spec, o + ".data[" + i + "]"), xv));
    return "({ " + kt + " " + xv + " = " + x + "; unsigned long " + c + " = 0; for (unsigned long " + i + " = 0; " +
           i + " < " + N + "; ++" + i + ") if (" + o + ".used[" + i + "] && " + eq + ") { " + o + ".used[" + i +
           "] = 0; " + o + ".size = " + o + ".size - 1; ++" + c + "; } " + c + "; })";
  }
  if (member == "erase" && args.size() == 1 && !assocIterType(args[0]->getType())) {
    TRY(x, assocArg(args[0], k));
    std::string sv = "pork_ae" + std::to_string(++loops_);
    return "({ unsigned long " + sv + " = " + h + "__find(" + o + ", " + x + "); if (" + sv + " < " + N + ") { " +
           o + ".used[" + sv + "] = 0; " + o + ".size = " + o + ".size - 1; } (unsigned long)(" + sv + " < " + N +
           "); })";
  }
  return fail(n + "::" + member + " (not translated yet)");
}

// SLV-58: a std::map, std::set or unordered container from a literal
// brace list (the comparison, hash and allocator as default arguments) is
// the empty container with the elements inserted in list order
// ([associative.reqmts.general], [unord.req.general]): a repeated key is
// inserted once and keeps its first element. More keys than the bound are a
// finding, as for insert. nullopt for other constructors.
std::optional<Text> Translator::assocListConstruct(const CXXConstructExpr& c) {
  const ClassTemplateSpecializationDecl* spec = assocSpec(c.getType());
  if (spec == nullptr || c.getNumArgs() < 1) return std::nullopt;
  for (unsigned i = 1; i < c.getNumArgs(); ++i)
    if (!isa<CXXDefaultArgExpr>(c.getArg(i))) return std::nullopt;
  const auto* sl = dyn_cast<CXXStdInitializerListExpr>(c.getArg(0)->IgnoreImplicit());
  if (sl == nullptr) return std::nullopt;
  std::string n = assocName(*spec);
  const auto* il = dyn_cast<InitListExpr>(sl->getSubExpr()->IgnoreImplicit());
  if (il == nullptr) return Text(fail("constructor of " + n + " from a list that is not a literal list"));
  TRY(ct, cType(c.getType()));
  TRY(z, zero(c.getType()));
  QualType k = assocKey(*spec);
  std::vector<QualType> els;
  if (assocIsMap(*spec)) els = tupleElements(*tupleSpec(assocValue(*spec)));
  std::string t = "pork_al" + std::to_string(++loops_);
  std::string body;
  for (const Expr* e : il->inits()) {
    std::string key, mapped;
    if (!assocIsMap(*spec)) {
      TRY(x, assocArg(e, k));
      key = x;
    } else {
      // {key, value}: the pair's constructor from the two (or a brace list).
      const Expr* in = e->IgnoreImplicit();
      std::vector<const Expr*> parts;
      if (const auto* pc = dyn_cast<CXXConstructExpr>(in)) {
        for (const Expr* a : pc->arguments())
          if (!isa<CXXDefaultArgExpr>(a)) parts.push_back(a);
      } else if (const auto* pl = dyn_cast<InitListExpr>(in)) {
        for (const Expr* a : pl->inits()) parts.push_back(a);
      }
      if (parts.size() != 2) return Text(fail("element of " + n + " from a list that is not a {key, value} pair"));
      TRY(x, assocArg(parts[0], k));
      TRY(y, assocArg(parts[1], els[1]));
      key = x;
      mapped = y;
    }
    auto fill = [&](const std::string& slot) -> Text {
      return assocFill(*spec, slot, "pork_ak" + std::to_string(loops_), mapped);
    };
    TRY(place, assocMulti(*spec) ? assocAdd(*spec, t, key, fill) : assocPlace(*spec, t, key, fill, ""));
    body += "(void)" + place + "; ";
  }
  return Text("({ " + ct + " " + t + " = " + z + "; " + body + t + "; })");
}

void Translator::nameParameterSizes(const std::vector<std::pair<std::string, std::string>>& sizes) {
  auto typeOf = [](const std::string& a) { return a.substr(0, a.find(" size <= ")); };
  std::map<std::string, std::set<std::string>> bounds;  // type -> its different assumptions
  for (const auto& [a, name] : sizes) bounds[typeOf(a)].insert(a);
  std::map<std::string, std::vector<std::string>> names;  // assumption -> its parameters
  for (const auto& [a, name] : sizes)
    if (bounds[typeOf(a)].size() > 1 && !name.empty()) names[a].push_back("'" + name + "'");
  for (const auto& [a, ps] : names) {
    out_.assumptions.erase(a);
    std::string list;
    for (const std::string& n : ps) list += (list.empty() ? "" : " and ") + n;
    out_.assumptions.insert(a + " for " + list);
  }
}


// SLV-182: the least bucket count of the unordered container o: 1 when it
// has elements, otherwise 0.
std::string Translator::bucketLeast(const std::string& o) const {
  return "(unsigned long)((" + o + ").size > 0)";
}

// SLV-182: is vd a local unordered container whose bucket count is a
// variable? Every use is the object of a member call (a non-const one makes
// the count any value again) or a read as a const value (a copy, a const
// reference parameter), outside any lambda.
bool Translator::bucketState(const VarDecl& vd) {
  if (auto it = bucketStates_.find(&vd); it != bucketStates_.end()) return it->second;
  bool& ok = bucketStates_[&vd];
  ok = false;
  const auto* spec = assocSpec(vd.getType());
  if (spec == nullptr || assocOrdered(*spec)) return false;
  if (!vd.hasLocalStorage() || isa<ParmVarDecl>(vd) || vd.getType()->isReferenceType() || fd_.getBody() == nullptr)
    return false;
  bool good = true, any = false;
  auto constRead = [&](const Stmt* use) {
    const Stmt* at = use;
    for (;;) {
      auto ps = ctx_.getParents(*at);
      if (ps.size() != 1) return false;
      const Stmt* p = ps[0].get<Stmt>();
      if (p == nullptr) {
        const auto* v = ps[0].get<VarDecl>();
        if (v == nullptr) return false;
        QualType t = v->getType();
        return !t->isReferenceType() || t.getNonReferenceType().isConstQualified();
      }
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(p);
          ic != nullptr && ic->getCastKind() == CK_NoOp && ic->getType().isConstQualified()) {
        at = p;
        continue;
      }
      if (isa<ParenExpr>(p)) {
        at = p;
        continue;
      }
      if (const auto* ce = dyn_cast<CXXConstructExpr>(p))
        return ce->getConstructor() != nullptr && ce->getConstructor()->isCopyConstructor();
      if (const auto* call = dyn_cast<CallExpr>(p)) {
        const FunctionDecl* f = call->getDirectCallee();
        if (f == nullptr) return false;
        unsigned shift = isa<CXXOperatorCallExpr>(call) && isa<CXXMethodDecl>(f) ? 1 : 0;
        for (unsigned i = 0; i < call->getNumArgs(); ++i)
          if (call->getArg(i) == at) {
            if (i < shift || i - shift >= f->getNumParams()) return false;
            QualType pt = f->getParamDecl(i - shift)->getType();
            return !pt->isReferenceType() || pt.getNonReferenceType().isConstQualified();
          }
        return false;
      }
      return false;
    }
  };
  std::function<void(const Stmt*, bool)> scan = [&](const Stmt* s, bool inLambda) {
    if (s == nullptr || !good) return;
    if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && dr->getDecl() == &vd) {
      any = true;
      if (inLambda) {
        good = false;
        return;
      }
      const Stmt* child = nullptr;
      const Stmt* p = streamUseParent(dr, &child);
      if (const auto* mc = dyn_cast_or_null<CXXMemberCallExpr>(p); mc != nullptr && mc->getMethodDecl() != nullptr)
        return;
      if (const auto* oc = dyn_cast_or_null<CXXOperatorCallExpr>(p);
          oc != nullptr && isa_and_nonnull<CXXMethodDecl>(oc->getDirectCallee()) && oc->getNumArgs() >= 1 &&
          oc->getArg(0)->IgnoreParenImpCasts() == dr)
        return;
      if (!constRead(dr)) good = false;
      return;
    }
    bool lambda = isa<LambdaExpr>(s);
    for (const Stmt* c : s->children()) scan(c, inLambda || lambda);
  };
  scan(fd_.getBody(), false);
  ok = good && any;
  return ok;
}

// The unordered container whose bucket count a member call on object reads
// or changes.
const VarDecl* Translator::bucketStateOf(const Expr* object) {
  const auto* dr = object != nullptr ? dyn_cast<DeclRefExpr>(object->IgnoreParenImpCasts()) : nullptr;
  if (dr == nullptr) return nullptr;
  const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
  if (vd == nullptr || !bucketState(*vd)) return nullptr;
  return vd;
}


// SLV-186: the iterators of std::flat_map and std::flat_set are those of
// their std::vector, which the sequence model would take as positions in
// a vector. A function is translated only when every member it calls on a
// flat container gives no iterator: its result is not a class, or is the
// container itself or (operator[], at) the mapped type; and when no flat
// container is the range of a range-for or an argument of a standard
// library function that is not a member.
const Expr* Translator::flatObject(const CXXMethodDecl& md, const Expr* object) {
  if (object == nullptr || !flatImplMember(md)) return object;
  while (const auto* ic = dyn_cast<ImplicitCastExpr>(object)) {
    if (ic->getCastKind() != CK_DerivedToBase && ic->getCastKind() != CK_UncheckedDerivedToBase &&
        ic->getCastKind() != CK_NoOp)
      break;
    object = ic->getSubExpr();
  }
  return object;
}

const ClassTemplateSpecializationDecl* Translator::assocOfMember(const CXXMethodDecl& md, const Expr* object) {
  if (!flatImplMember(md)) return assocSpec(ctx_.getCanonicalTagType(md.getParent()));
  object = flatObject(md, object);
  if (object == nullptr) return nullptr;
  QualType t = object->getType().getNonReferenceType();
  if (t->isPointerType()) t = t->getPointeeType();
  const auto* spec = assocSpec(t);
  return spec != nullptr && assocFlat(*spec) ? spec : nullptr;
}

std::optional<std::string> Translator::flatUse() {
  if (!fd_.hasBody()) return std::nullopt;
  auto flat = [&](QualType t) -> const ClassTemplateSpecializationDecl* {
    const auto* s = assocSpec(t);
    return s != nullptr && assocFlat(*s) ? s : nullptr;
  };
  std::optional<std::string> why;
  std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
    if (s == nullptr || why) return;
    if (const auto* rf = dyn_cast<CXXForRangeStmt>(s); rf != nullptr && flat(rf->getRangeInit()->getType()) != nullptr) {
      // SLV-186: a range-for over a flat set gives its keys in order, as
      // over a std::set (the loop goes by the container, not by the
      // iterators the hidden begin and end give). The element of a flat
      // map is a pair of references, not translated yet.
      if (assocIsMap(*flat(rf->getRangeInit()->getType()))) {
        why = "range-for over a flat map (not translated yet)";
        return;
      }
      scan(rf->getInit());
      scan(rf->getRangeInit());
      scan(rf->getBody());
      return;
    }
    if (const auto* call = dyn_cast<CallExpr>(s)) {
      const auto* md = dyn_cast_or_null<CXXMethodDecl>(call->getDirectCallee());
      if (md != nullptr && !isa<CXXConstructorDecl>(md)) {
        const Expr* object = nullptr;
        if (const auto* mc = dyn_cast<CXXMemberCallExpr>(call)) object = mc->getImplicitObjectArgument();
        else if (isa<CXXOperatorCallExpr>(call) && call->getNumArgs() > 0) object = call->getArg(0);
        if (flatImplMember(*md) && assocOfMember(*md, object) == nullptr) {
          why = "member of a flat container on an object of another type (not translated yet)";
          return;
        }
        if (const auto* spec = flatImplMember(*md) ? assocOfMember(*md, object) : flat(ctx_.getCanonicalTagType(md->getParent()))) {
          QualType r = md->getReturnType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
          const bool mapped = assocIsMap(*spec) && ctx_.hasSameUnqualifiedType(r, spec->getTemplateArgs()[1].getAsType());
          // a result that is discarded (`s.insert(x);`) is never read as
          // a position
          auto discarded = [&] {
            const Stmt* at = call;
            for (;;) {
              auto ps = ctx_.getParents(*at);
              if (ps.size() != 1) return false;
              const Stmt* q = ps[0].get<Stmt>();
              if (q == nullptr) return false;
              if (isa<ExprWithCleanups, CXXBindTemporaryExpr, MaterializeTemporaryExpr>(q)) {
                at = q;
                continue;
              }
              if (const auto* c = dyn_cast<CStyleCastExpr>(q); c != nullptr && c->getType()->isVoidType()) return true;
              return isa<CompoundStmt>(q);
            }
          };
          if (r->getAsCXXRecordDecl() != nullptr && !ctx_.hasSameUnqualifiedType(r, ctx_.getCanonicalTagType(spec)) && !mapped &&
              !discarded()) {
            why = recordName(*spec) + "::" + md->getNameAsString() + ", which gives an iterator or a container (not translated yet)";
            return;
          }
        }
      } else if (const FunctionDecl* fn = call->getDirectCallee(); fn != nullptr && sm_.isInSystemHeader(fn->getLocation())) {
        for (const Expr* a : call->arguments())
          if (flat(a->getType()) != nullptr) {
            why = "flat container passed to " + fn->getQualifiedNameAsString() + " (not translated yet)";
            return;
          }
      }
    }
    for (const Stmt* c : s->children()) scan(c);
  };
  scan(fd_.getBody());
  return why;
}

// SLV-187: std::initializer_list is translated only as a local variable
// (not static, not a reference) made from a braced list, read through
// size, begin and end or as the range of a range-for. A copy would share
// the backing array in C++ but not in the translation, so it is not
// translated; nor is a list as a parameter or a field, or one of another
// element type.
std::optional<std::string> Translator::initListUse() {
  auto isList = [&](QualType t) {
    if (t.isNull()) return false;
    const auto* s = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
    return s != nullptr && s->getSpecializedTemplate()->getQualifiedNameAsString() == "std::initializer_list";
  };
  for (const ParmVarDecl* p : fd_.parameters())
    if (isList(p->getType()) &&
        (initListSpec(p->getType()) == nullptr ||
         (p->getType()->isReferenceType() && !p->getType().getNonReferenceType().isConstQualified())))
      return std::string("std::initializer_list parameter of this type (not translated yet)");
  if (isList(fd_.getReturnType())) return std::string("std::initializer_list result (not translated yet)");
  if (!fd_.hasBody()) return std::nullopt;
  std::optional<std::string> why;
  auto readAt = [&](const DeclRefExpr* dr) {
    const Stmt* at = dr;
    for (;;) {
      auto ps = ctx_.getParents(*at);
      if (ps.size() != 1) return false;
      if (const auto* v = ps[0].get<VarDecl>()) {
        // the range of a range-for (`auto&& __range = l;`)
        for (auto qs = ctx_.getParents(*v); !qs.empty();) {
          const auto* ds = qs[0].get<DeclStmt>();
          if (ds == nullptr) return false;
          auto rs = ctx_.getParents(*ds);
          if (rs.size() != 1) return false;
          const auto* rf = rs[0].get<CXXForRangeStmt>();
          return rf != nullptr && rf->getRangeStmt() == ds;
        }
        return false;
      }
      const Stmt* p = ps[0].get<Stmt>();
      if (p == nullptr) return false;
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(p); ic != nullptr && ic->getCastKind() == CK_NoOp) {
        at = p;
        continue;
      }
      if (isa<ParenExpr>(p)) {
        at = p;
        continue;
      }
      // a copy as the argument of a function of the program whose
      // parameter is a std::initializer_list: it shares the array, in C
      // as in C++
      if (const auto* ce = dyn_cast<CXXConstructExpr>(p);
          ce != nullptr && ce->getConstructor()->isCopyOrMoveConstructor() && ce->getNumArgs() == 1) {
        at = p;
        continue;
      }
      if (const auto* call = dyn_cast<CallExpr>(p); call != nullptr && !isa<CXXMemberCallExpr, CXXOperatorCallExpr>(call)) {
        const FunctionDecl* callee = call->getDirectCallee();
        if (callee == nullptr || isTrustedCallee(*callee, sm_)) return false;
        for (unsigned i = 0; i < call->getNumArgs() && i < callee->getNumParams(); ++i)
          if (call->getArg(i) == at) {
            QualType pt = callee->getParamDecl(i)->getType();
            return !pt->isReferenceType() && initListSpec(pt) != nullptr;
          }
        return false;
      }
      if (const auto* me = dyn_cast<MemberExpr>(p)) {
        const auto* m = dyn_cast<CXXMethodDecl>(me->getMemberDecl());
        if (m == nullptr || m->getIdentifier() == nullptr) return false;
        const llvm::StringRef n = m->getName();
        return n == "size" || n == "begin" || n == "end";
      }
      return false;
    }
  };
  std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
    if (s == nullptr || why) return;
    if (const auto* ds = dyn_cast<DeclStmt>(s))
      for (const Decl* d : ds->decls())
        if (const auto* v = dyn_cast<VarDecl>(d); v != nullptr && isList(v->getType()) && !v->isImplicit()) {
          const Expr* init = v->getInit();
          if (initListSpec(v->getType()) == nullptr)
            why = "std::initializer_list of this element type (not translated yet)";
          else if (!v->hasLocalStorage() || v->getType()->isReferenceType() || init == nullptr ||
                   !isa<CXXStdInitializerListExpr>(init->IgnoreImplicit()))
            why = "std::initializer_list other than a local made from a braced list (not translated yet)";
        }
    if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && isList(dr->getType()) && !readAt(dr)) {
      why = "std::initializer_list used other than through size, begin, end or a range-for (not translated yet)";
      return;
    }
    if (isa<LambdaExpr>(s))
      for (const Stmt* c : s->children())
        if (const auto* e = dyn_cast_or_null<Expr>(c); e != nullptr && isList(e->getType()))
          why = "std::initializer_list in a lambda (not translated yet)";
    for (const Stmt* c : s->children()) scan(c);
  };
  scan(fd_.getBody());
  return why;
}

}  // namespace pork::ctranslate
