// SLV-174: a local std::function whose values are all seen in the function.
#include "Translator.hpp"
#include "FunctionPointer.hpp"
#include "StdFunctionLocals.hpp"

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
  stdFunctions_ = stdFunctionLocals(fd_);
  for (auto& [v, g] : stdFunctions_)
    for (const FunctionTarget& t : g->targets)
      if (t.lambda != nullptr && g->reason.empty())
        for (const LambdaCapture& cap : t.lambda->captures()) {
          if (cap.capturesThis()) {
            g->reason = std::string("a lambda in a std::function that ") + starThisReason;
          } else if (const auto* cv = dyn_cast<VarDecl>(cap.getCapturedVar());
                     cap.getCaptureKind() == LCK_ByCopy && cv != nullptr && userMove(cv->getType())) {
            g->reason = "a lambda in a std::function that copies " + cv->getType().getAsString() +
                        ", which runs a user-provided copy constructor (not translated yet)";
          }
        }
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
      TRY(x, targetsCall({t.fn->getDefinition() != nullptr ? t.fn->getDefinition() : t.fn}, "0", joined(""), at));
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
