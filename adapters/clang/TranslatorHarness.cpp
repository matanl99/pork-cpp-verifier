// Signature, input objects, size assumptions and comparator harness.
#include "Translator.hpp"
#include "TranslationHarness.hpp"
#include "TranslationSignature.hpp"
#include "DiamondBuffer.hpp"
#include "FunctionPointer.hpp"
#include "StdFunction.hpp"
#include "StdFunctionParameters.hpp"
#include "MainArgs.hpp"
#include "LocalOwner.hpp"
#include "OwnerAssignment.hpp"

using namespace clang;

namespace pork::ctranslate {

// STN-234, SLV-173: the form whose function pointer targets Silver knows.
std::string openTargetsHint() {
  return "; give the function internal linkage (static or an anonymous namespace), so that the calls in its "
         "unit give it all its targets (STN-223, SLV-173)";
}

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

std::expected<void, std::string> Translator::buildHarness(const TranslationSignature& signature,
                                                          TranslationHarness& frame) {
  const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd_);
  // SLV-201: inputs whose writable pointer fields may share an object.
  if (signature.receiver != nullptr && !ctor) {
    if (auto r = writablePointerAlias(signature.receiverType, "*this"); !r) return std::unexpected(r.error());
  }
  for (const ParmVarDecl* p : fd_.parameters()) {
    QualType t = p->getType().getNonReferenceType();
    if (t->isPointerType()) t = t->getPointeeType();
    if (auto r = writablePointerAlias(t, "'" + p->getNameAsString() + "'"); !r) return std::unexpected(r.error());
  }
  // Signatur.
  auto& params = frame.params;
  auto add = [&](const std::string& p) { params += (params.empty() ? "" : ", ") + p; };

  // --silver-counterexample: the parameters whose value, or whose size, is
  // in the trace. The others are named on a line of their own.
  std::set<unsigned> shown;
  auto traceSize = [&](unsigned i, const ParmVarDecl& p, const std::string& h) {
    if (!options_.counterexample) return;
    std::string label = p.getNameAsString();
    if (label.empty()) label = "argument " + std::to_string(i + 1);
    frame.traceInputs += "  __CPROVER_input(" + quoted(label + ".size()") + ", " + h + ".size);\n";
    shown.insert(i);
  };
  auto& pair = out_.comparison;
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
      return fail("reading argv[k] after a guard on argc (STN-187, use the copy "
                  "`std::vector<std::string> args(argv, argv + argc);` from SLV-151)");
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
        return fail("function pointer parameter '" + name + "' whose targets are not known (STN-234)" +
                    openTargetsHint());
      auto targets = pointerTargets(*p);
      if (!targets) return fail("function pointer parameter '" + name + "': " + targets.error());
      fnPointers_[p] = *targets;
      add("int " + name);
      harness += "  int " + h + " = " + nondet("int") + ";\n  __CPROVER_assume(" + h + " >= 0 && " + h + " < " +
                 std::to_string(targets->size()) + ");\n";
      continue;
    }
    // SLV-241: a std::function parameter whose targets the unit's calls
    // give (STN-264): the index of its target and the slots of the captures.
    if (const ParmVarDecl* sp = stdFunctionParameter(*p)) {
      std::vector<std::string> suffixes;
      TRY(cparams, stdFunctionParameterInput(*sp, h, harness, suffixes));
      add(cparams);
      for (const std::string& s : suffixes) {
        binding.a.argument += ", " + binding.a.variable + s;
        binding.b.argument += ", " + binding.b.variable + s;
      }
      continue;
    }
    // SLV-34, SLV-174: a call through any other std::function parameter
    // dispatches to the targets of every conversion in the program, and
    // Silver binds none of them to the call. Say so, with the forms that
    // are proved.
    if (stdFunctionClass(t.getNonReferenceType()->getAsCXXRecordDecl()) != nullptr)
      return fail("std::function parameter '" + name +
                  "' whose targets are not known: a call through it dispatches (SLV-34). A std::function parameter "
                  "of a free function with internal linkage that the unit's calls give lambdas, functions or local "
                  "std::function objects (SLV-241), a local std::function given its lambdas in the function "
                  "(SLV-174), or a function pointer parameter of a function with internal linkage (SLV-173), is "
                  "proved");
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
      } else if (param.index == 0 && options_.localOwnership != nullptr && options_.localOwnership->consumes()) {
        // SLV-242: a consumer releases what its caller allocated with new
        // (STN-244): an object on the heap.
        out_.decls.emplace_back("proto:malloc", "void *malloc(unsigned long);\n");
        harness += input(pointee, ot, object) + assumeValid(pointee, object) + "  " + ot + " *" + object +
                   "p = (" + ot + " *)malloc(sizeof(" + ot + "));\n  __CPROVER_assume(" + object + "p != 0);\n  *" +
                   object + "p = " + object + ";\n  " + pt + h + " = " + object + "p;\n";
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
      // SLV-76: a T&& parameter is a pointer, as T& is: the source of a
      // move constructor, or any other function's (`void keep(T&& t)`).
      // The caller passes the moved path, or a temporary of its own block.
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
      if (std::string inner = assumeValid(et, d + "p[" + k + "]", {harness, arrayCap()}); !inner.empty())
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
      std::string inner = assumeValid(et, d + ".v[" + k + "]", {harness, arrayCap()});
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
        frame.traceInputs += trace;
        shown.insert(i);
      }
      if (options_.gold) {
        frame.uniquenessInputs += trace;
        frame.traced.insert(i);
      }
    }
    if (vectorSpec(t) != nullptr || stringSpec(t) != nullptr) traceSize(i, *p, binding.a.variable);
    if (pointer) binding.byAddress();
  }
  frame.finish();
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
    if (!omitted.empty()) frame.traceInputs += "  __CPROVER_input(" + quoted("(inputs not shown: " + omitted + ")") + ", 0);\n";
  }
  reads_ = nullptr;
  if (params.empty()) params = "void";

  // `const T&` (Stone: pekar in i *this eller en const&-parameter) returneras
  // som värde: inget kan ändra objektet medan anroparen använder resultatet.
  frame.ret = "void";
  if (!fd_.getReturnType()->isVoidType()) {
    TRY(r, returnCType());
    frame.ret = r;
  }
  nameParameterSizes(paramSizes);
  // Testramen är klar; gränser efter det gäller kropp och kontrakt.
  out_.harnessBounded = inputBounds_ > inactiveBounds;
  return {};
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

}  // namespace pork::ctranslate
