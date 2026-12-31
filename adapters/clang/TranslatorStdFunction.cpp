// SLV-174: a local std::function whose values are all seen in the function.
// SLV-241: a std::function parameter whose targets the unit's calls give.
#include "Translator.hpp"
#include "FunctionPointer.hpp"
#include "StdFunctionLocals.hpp"
#include "StdFunctionParameters.hpp"

using namespace clang;

namespace pork::ctranslate {

namespace {

const DeclRefExpr* declRefOf(const Expr* e) {
  if (e == nullptr) return nullptr;
  return dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
}

const CXXMethodDecl* signatureOf(const VarDecl& v) { return stdFunctionSignature(v); }

}  // namespace

std::expected<Translator::FunctionSource, std::string> Translator::functionSource(const VarDecl& v, const Expr* e,
                                                                                  bool converting) {
  return stdFunctionSource(v, e, converting);
}

// The locals of the function and their groups (StdFunctionLocals.hpp). A
// capture by copy of a type with a user-provided copy constructor is not
// translated.
void Translator::scanStdFunctions() {
  if (stdFunctionsScanned_) return;
  stdFunctionsScanned_ = true;
  for (auto& [v, g] : stdFunctionLocals(fd_, true)) {
    stdFunctions_[v] = g;
    captureReason(*g);
  }
}

// A capture of this, or a copy that runs a user-provided copy constructor,
// leaves the group untranslated.
void Translator::captureReason(FunctionGroup& g) {
  for (const FunctionTarget& t : g.targets)
    if (t.lambda != nullptr && g.reason.empty())
      for (const LambdaCapture& cap : t.lambda->captures()) {
        if (cap.capturesThis()) {
          g.reason = std::string("a lambda in a std::function that ") + starThisReason;
        } else if (const auto* cv = dyn_cast<VarDecl>(cap.getCapturedVar());
                   cap.getCaptureKind() == LCK_ByCopy && cv != nullptr && userMove(cv->getType())) {
          g.reason = "a lambda in a std::function that copies " + cv->getType().getAsString() +
                     ", which runs a user-provided copy constructor (not translated yet)";
        }
      }
}

// SLV-241: a std::function parameter whose targets are known (STN-264) is
// the index of its target among them (-1: empty, only when a call may give
// an empty one) and a slot for each capture of each lambda target, as a
// local of SLV-174. The C parameters, and for the harness any target and
// for each slot any valid value: a copy, or the address of an object of
// its own.
Text Translator::stdFunctionParameterInput(const ParmVarDecl& p, const std::string& slot, std::string& setup,
                                           std::vector<std::string>& suffixes) {
  auto known = stdFunctionParamTargets(p);
  if (!known)
    return fail("std::function parameter '" + varName(p) + "' whose targets are not known: a call through it "
                "dispatches (SLV-34), and " + known.error() + ". A std::function parameter of a function with "
                "internal linkage that the unit's calls give lambdas, functions or local std::function objects "
                "(SLV-241), a local std::function given its lambdas in the function (SLV-174), or a function "
                "pointer parameter of a function with internal linkage (SLV-173), is proved");
  scanStdFunctions();
  auto g = std::make_shared<FunctionGroup>();
  g->targets = known->targets;
  g->mayBeEmpty = known->mayBeEmpty;
  captureReason(*g);
  if (!g->reason.empty()) return fail(g->reason);
  stdFunctions_[&p] = g;
  std::string name = varName(p);
  std::string params = "int " + name;
  setup += "  int " + slot + " = " + nondet("int") + ";\n  __CPROVER_assume(" + slot +
           (known->mayBeEmpty ? " >= -1" : " >= 0") + " && " + slot + " < " + std::to_string(g->targets.size()) +
           ");\n";
  for (std::size_t j = 0; j < g->targets.size(); ++j)
    if (g->targets[j].lambda != nullptr)
      for (const LambdaCapture& cap : g->targets[j].lambda->captures()) {
        const auto* cv = llvm::cast<VarDecl>(cap.getCapturedVar());
        QualType vt = cv->getType().getNonReferenceType().getUnqualifiedType();
        TRY(ct, cType(vt));
        std::string suffix = captureSlot(p, j, *cv).substr(name.size());
        std::string h = slot + suffix;
        suffixes.push_back(suffix);
        if (cap.getCaptureKind() == LCK_ByRef) {
          params += ", " + ct + " *" + name + suffix;
          setup += input(vt, ct, h + "__obj") + assumeValid(vt, h + "__obj") + "  " + ct + " *" + h + " = &" + h +
                   "__obj;\n";
        } else {
          params += ", " + ct + " " + name + suffix;
          setup += input(vt, ct, h) + assumeValid(vt, h);
        }
      }
  return params;
}

// SLV-241: in the contract version, new values for the objects the
// captures by reference of p's targets name (a slot that is 0 names none).
Text Translator::capturedHavoc(const ParmVarDecl& p) {
  const FunctionGroup& g = *stdFunctions_.at(&p);
  std::string out;
  for (std::size_t j = 0; j < g.targets.size(); ++j)
    if (g.targets[j].lambda != nullptr)
      for (const LambdaCapture& cap : g.targets[j].lambda->captures()) {
        if (cap.getCaptureKind() != LCK_ByRef) continue;
        const auto* cv = llvm::cast<VarDecl>(cap.getCapturedVar());
        std::string slot = captureSlot(p, j, *cv);
        TRY(h, havocInto(cv->getType().getNonReferenceType(), "(*" + slot + ")", true, true));
        if (!h.empty()) out += "  if (" + slot + " != 0) {\n" + h + "  }\n";
      }
  return out;
}

// SLV-241: the C arguments for a std::function parameter of STN-264: the
// index of the target among the parameter's, and its slots. A lambda gives
// its captures (copies now, or addresses); a local std::function or a
// parameter passed on gives the slots of the target it holds, its index
// mapped; the other slots get any value.
Text Translator::stdFunctionParamArgument(const ParmVarDecl& param, const Expr* arg) {
  auto known = stdFunctionParamTargets(param);
  if (!known) {
    const auto* owner = dyn_cast_or_null<FunctionDecl>(param.getParentFunctionOrMethod());
    return fail("std::function parameter '" + param.getNameAsString() + "' of '" +
                (owner != nullptr ? displayName(*owner) : std::string("?")) + "' whose targets are not known: a call through it dispatches (SLV-34), and " + known.error());
  }
  auto given = stdFunctionArgumentOf(param, arg);
  if (!given) return fail(given.error());
  scanStdFunctions();
  const std::vector<FunctionTarget>& targets = known->targets;
  auto indexOf = [&](const FunctionTarget& t) -> std::optional<std::size_t> {
    auto it = std::ranges::find_if(targets, [&](const FunctionTarget& u) { return u.fn == t.fn && u.lambda == t.lambda; });
    if (it == targets.end()) return std::nullopt;
    return static_cast<std::size_t>(it - targets.begin());
  };
  // The holder's targets and its C name, for a local or a parameter passed on.
  const VarDecl* holder = given->source.copy != nullptr ? given->source.copy : given->param;
  const std::vector<FunctionTarget>* held = nullptr;
  if (holder != nullptr) {
    auto it = stdFunctions_.find(holder);
    if (it == stdFunctions_.end()) return fail("std::function '" + varName(*holder) + "' not seen in the function");
    if (!it->second->reason.empty()) return fail(it->second->reason);
    held = &it->second->targets;
  }
  std::string index;
  std::size_t chosen = targets.size();
  if (held != nullptr) {
    std::string sel = varName(*holder);
    index = "-1";
    for (std::size_t j = held->size(); j-- > 0;) {
      auto k = indexOf((*held)[j]);
      if (!k) return fail("a target of '" + varName(*holder) + "' outside the known targets of '" + param.getNameAsString() + "'");
      index = "(" + sel + " == " + std::to_string(j) + " ? " + std::to_string(*k) + " : " + index + ")";
    }
  } else if (given->source.fn == nullptr && given->source.lambda == nullptr) {
    index = "-1";
  } else {
    auto k = indexOf(FunctionTarget{given->source.fn, given->source.lambda});
    if (!k) return fail("a callable outside the known targets of '" + param.getNameAsString() + "'");
    chosen = *k;
    index = std::to_string(*k);
  }
  std::string out = index;
  for (std::size_t j = 0; j < targets.size(); ++j) {
    const LambdaExpr* le = targets[j].lambda;
    if (le == nullptr) continue;
    std::optional<std::size_t> inHolder;
    if (held != nullptr)
      for (std::size_t m = 0; m < held->size(); ++m)
        if ((*held)[m].lambda == le) inHolder = m;
    for (const LambdaCapture& cap : le->captures()) {
      const auto* cv = llvm::cast<VarDecl>(cap.getCapturedVar());
      std::string value;
      if (inHolder) {
        value = captureSlot(*holder, *inHolder, *cv);
      } else if (j == chosen) {
        std::string n = varName(*cv);
        if (cap.getCaptureKind() == LCK_ByRef) {
          value = pointers_.contains(cv) ? n : "&" + n;
        } else if (cv->isInitCapture()) {  // STN-219: [x = expr], evaluated now
          if (cv->getInit() == nullptr) return fail("lambda init capture without an initializer");
          TRY(x, expr(cv->getInit()));
          value = x;
        } else {
          value = pointers_.contains(cv) ? "(*" + n + ")" : n;
        }
      } else if (cap.getCaptureKind() == LCK_ByRef) {
        value = "0";
      } else {
        TRY(ct, cType(cv->getType().getNonReferenceType().getUnqualifiedType()));
        value = nondet(ct);
      }
      out += ", " + value;
    }
  }
  return out;
}

// The argument of a std algorithm without its copy into the parameter.
const Expr* Translator::callableArg(const Expr* e) { return callableArgument(e); }

const VarDecl* Translator::stdFunctionVar(const Expr* e) {
  const DeclRefExpr* dr = declRefOf(e);
  const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  return v != nullptr && stdFunctions_.contains(v) ? v : nullptr;
}

std::string Translator::captureSlot(const VarDecl& v, std::size_t j, const VarDecl& captured) {
  return varName(v) + "__f" + std::to_string(j) + "__" + varName(captured);
}

// The source given to v, as an expression of type int (the new index).
Text Translator::giveStdFunction(const VarDecl& v, const FunctionSource& s) {
  const FunctionGroup& g = *stdFunctions_.at(&v);
  std::string name = varName(v);
  if (s.copy != nullptr) {
    std::string out = "(";
    for (std::size_t j = 0; j < g.targets.size(); ++j)
      if (g.targets[j].lambda != nullptr)
        for (const LambdaCapture& cap : g.targets[j].lambda->captures()) {
          const auto* cv = llvm::cast<VarDecl>(cap.getCapturedVar());
          out += captureSlot(v, j, *cv) + " = " + captureSlot(*s.copy, j, *cv) + ", ";
        }
    return out + name + " = " + varName(*s.copy) + ")";
  }
  if (s.fn == nullptr && s.lambda == nullptr) return "(" + name + " = -1)";
  auto it = std::ranges::find_if(g.targets, [&](const FunctionTarget& t) { return t.fn == s.fn && t.lambda == s.lambda; });
  std::size_t j = static_cast<std::size_t>(it - g.targets.begin());
  std::string out = "(";
  if (s.lambda != nullptr) {
    auto captureInit = s.lambda->capture_init_begin();
    for (const LambdaCapture& cap : s.lambda->captures()) {
      const Expr* copyInit = *captureInit++;
      const auto* cv = llvm::cast<VarDecl>(cap.getCapturedVar());
      std::string n = varName(*cv);
      std::string value;
      if (cap.getCaptureKind() == LCK_ByRef) {
        value = pointers_.contains(cv) ? n : "&" + n;
      } else if (cv->isInitCapture()) {  // STN-219: [x = expr], evaluated now
        if (cv->getInit() == nullptr) return fail("lambda init capture without an initializer");
        TRY(x, expr(cv->getInit()));
        value = x;
      } else {
        (void)copyInit;
        value = pointers_.contains(cv) ? "(*" + n + ")" : n;
      }
      out += captureSlot(v, j, *cv) + " = " + value + ", ";
    }
  }
  return out + name + " = " + std::to_string(j) + ")";
}

// SLV-174: the local is the index of its target in the group's list (-1:
// empty) and a slot for each capture of each lambda target: copies as
// values taken at the conversion, references as the address then.
Text Translator::stdFunctionLocal(const VarDecl& vd) {
  scanStdFunctions();
  auto it = stdFunctions_.find(&vd);
  if (it == stdFunctions_.end()) return fail("std::function '" + varName(vd) + "' not seen in the function");
  const FunctionGroup& g = *it->second;
  if (!g.reason.empty()) return fail(g.reason);
  std::string out;
  for (std::size_t j = 0; j < g.targets.size(); ++j)
    if (g.targets[j].lambda != nullptr)
      for (const LambdaCapture& cap : g.targets[j].lambda->captures()) {
        const auto* cv = llvm::cast<VarDecl>(cap.getCapturedVar());
        TRY(ct, cType(cv->getType().getNonReferenceType()));
        std::string slot = captureSlot(vd, j, *cv);
        if (cap.getCaptureKind() == LCK_ByRef) out += ct + " *" + slot + " = 0;\n";
        else out += ct + " " + slot + " = " + nondet(ct) + ";\n";
      }
  out += "int " + varName(vd) + " = -1;\n";
  const Expr* init = vd.getInit();
  const auto* ce = init != nullptr ? dyn_cast<CXXConstructExpr>(peelTemporary(init)) : nullptr;
  if (ce != nullptr && ce->getNumArgs() == 1) {
    auto s = functionSource(vd, ce->getArg(0), stdFunctionConversion(*ce->getConstructor()) != nullptr);
    if (!s) return fail(s.error());
    TRY(x, giveStdFunction(vd, *s));
    out += x + ";\n";
  }
  return out;
}

// A call of the local's target (calling an empty one throws
// std::bad_function_call), an assignment to it, or operator bool.
std::optional<Text> Translator::stdFunctionCallExpr(const CallExpr& c) {
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c))
    if (const auto* cd = dyn_cast_or_null<CXXConversionDecl>(mc->getMethodDecl());
        cd != nullptr && stdFunctionClass(cd->getParent()) != nullptr)
      if (const VarDecl* v = stdFunctionVar(mc->getImplicitObjectArgument())) return Text("(" + varName(*v) + " != -1)");
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  if (oc == nullptr || oc->getNumArgs() < 1) return std::nullopt;
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
  if (md == nullptr || stdFunctionClass(md->getParent()) == nullptr) return std::nullopt;
  const VarDecl* v = stdFunctionVar(oc->getArg(0));
  if (v == nullptr) return std::nullopt;
  const FunctionGroup& g = *stdFunctions_.at(v);
  if (!g.reason.empty()) return fail(g.reason);
  if (oc->getOperator() == OO_Equal) {
    auto s = functionSource(*v, oc->getArg(1), stdFunctionConversion(*md) != nullptr);
    if (!s) return fail(s.error());
    return giveStdFunction(*v, *s);
  }
  if (oc->getOperator() != OO_Call) return std::nullopt;
  std::string k = std::to_string(++loops_);
  std::string before;
  std::vector<std::string> args;
  for (unsigned i = 1; i < oc->getNumArgs(); ++i) {
    TRY(ct, cType(md->getParamDecl(i - 1)->getType()));
    TRY(a, expr(oc->getArg(i)));
    std::string n = "pork_sa" + k + "_" + std::to_string(i);
    before += ct + " " + n + " = " + a + "; ";
    args.push_back(n);
  }
  TRY(call, stdFunctionInvoke(*v, args, c.getBeginLoc()));
  if (c.getType()->isVoidType()) return Text("({ " + before + "(void)" + call + "; })");
  return Text("({ " + before + call + "; })");
}

// A call of the target v holds, with args (values of the signature's
// parameter types, each evaluated once): calling an empty one throws
// std::bad_function_call.
Text Translator::stdFunctionInvoke(const VarDecl& vv, const std::vector<std::string>& args, SourceLocation at) {
  const VarDecl* v = &vv;
  const FunctionGroup& g = *stdFunctions_.at(v);
  if (!g.reason.empty()) return fail(g.reason);
  std::string sel = "pork_sf" + std::to_string(++loops_);
  std::string before = "int " + sel + " = " + varName(*v) + "; ";
  auto joined = [&](std::string first) {
    for (const std::string& a : args) first += (first.empty() ? "" : ", ") + a;
    return first;
  };
  std::string chain;
  for (std::size_t j = g.targets.size(); j-- > 0;) {
    const FunctionTarget& t = g.targets[j];
    std::string one;
    if (t.fn != nullptr) {
      const FunctionDecl* def = t.fn->getDefinition() != nullptr ? t.fn->getDefinition() : t.fn;
      TRY(x, targetsCall({def}, "0", joined(""), at));
      // SLV-241: Stone sees a dispatching call through a parameter; the
      // proof takes the function in as a callee.
      if (isa<ParmVarDecl>(v)) out_.devirtualized.insert(usrOf(*def));
      one = x;
    } else {
      TRY(name, lambdaFunction(*t.lambda->getCallOperator(), t.lambda));
      std::string caps;
      for (const LambdaCapture& cap : t.lambda->captures())
        caps += (caps.empty() ? "" : ", ") + captureSlot(*v, j, *llvm::cast<VarDecl>(cap.getCapturedVar()));
      one = name + "(" + joined(caps) + ")";
    }
    chain = chain.empty() ? one : "(" + sel + " == " + std::to_string(j) + " ? " + one + " : " + chain + ")";
  }
  std::string empty = check(sel + " != -1", "call of an empty std::function (throws std::bad_function_call)",
                            "std::bad_function_call") + "; ";
  if (chain.empty()) chain = "0";
  if (signatureOf(*v)->getReturnType()->isVoidType()) return "({ " + before + empty + "(void)" + chain + "; })";
  return "({ " + before + empty + chain + "; })";
}

// SLV-174: a local std::function given to std::transform or std::for_each:
// a call per element of the target it holds then. For std::transform,
// whose calls have no fixed order, no target may capture by reference.
std::optional<Text> Translator::stdFunctionElementCall(const Expr* arg, const std::string& elem, QualType et,
                                                       bool ordered, SourceLocation at, QualType* result) {
  const VarDecl* v = stdFunctionVar(callableArg(arg));
  if (v == nullptr) return std::nullopt;
  const FunctionGroup& g = *stdFunctions_.at(v);
  if (!g.reason.empty()) return fail(g.reason);
  const CXXMethodDecl* sig = signatureOf(*v);
  if (sig->getNumParams() != 1 || sig->getParamDecl(0)->getType()->isReferenceType() ||
      sig->getParamDecl(0)->getType().getCanonicalType().getUnqualifiedType() != et.getCanonicalType().getUnqualifiedType())
    return fail("std::function '" + varName(*v) + "' whose parameter is not the element type (not translated yet)");
  if (!ordered)
    for (const FunctionTarget& t : g.targets)
      if (t.lambda != nullptr)
        for (const LambdaCapture& cap : t.lambda->captures())
          if (cap.getCaptureKind() == LCK_ByRef)
            return fail("std::function '" + varName(*v) +
                        "' with a lambda that captures by reference (the order of the calls is not fixed)");
  if (result != nullptr) *result = sig->getReturnType().getCanonicalType().getUnqualifiedType();
  return stdFunctionInvoke(*v, {elem}, at);
}

}  // namespace pork::ctranslate
