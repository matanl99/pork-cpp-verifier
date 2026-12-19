// SLV-174: a local std::function whose values are all seen in the function.
#include "Translator.hpp"
#include "FunctionPointer.hpp"
#include "StdFunction.hpp"

using namespace clang;

namespace pork::ctranslate {

namespace {

const Expr* peelTemporary(const Expr* e) {
  for (;;) {
    e = e->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* p = dyn_cast<ParenExpr>(e)) e = p->getSubExpr();
    else return e;
  }
}

bool stdFunctionLocalVar(const VarDecl& vd) {
  return vd.hasLocalStorage() && !isa<ParmVarDecl>(vd) && !vd.getType()->isReferenceType() &&
         stdFunctionClass(vd.getType()->getAsCXXRecordDecl()) != nullptr;
}

const DeclRefExpr* declRefOf(const Expr* e) {
  if (e == nullptr) return nullptr;
  return dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
}

// The operator() of std::function<Sig> for the type of v.
const CXXMethodDecl* signatureOf(const VarDecl& v) {
  const auto* rd = stdFunctionClass(v.getType()->getAsCXXRecordDecl());
  return rd != nullptr ? stdFunctionCallOperator(*rd) : nullptr;
}

// The value types of a call operator's signature: each parameter by value,
// the same as the std::function's.
std::optional<std::string> sameSignature(const FunctionDecl& f, const CXXMethodDecl& sig, const std::string& what) {
  if (f.getNumParams() != sig.getNumParams() || f.isVariadic())
    return what + " with another number of parameters than the std::function";
  for (unsigned i = 0; i < f.getNumParams(); ++i) {
    QualType a = f.getParamDecl(i)->getType(), b = sig.getParamDecl(i)->getType();
    if (a->isReferenceType() || b->isReferenceType())
      return what + " with a reference parameter (not translated yet)";
    if (a.getCanonicalType().getUnqualifiedType() != b.getCanonicalType().getUnqualifiedType())
      return what + " whose parameter " + std::to_string(i + 1) + " has another type than the std::function's";
  }
  QualType r = sig.getReturnType();
  if (!r->isVoidType() && f.getReturnType().getCanonicalType().getUnqualifiedType() != r.getCanonicalType().getUnqualifiedType())
    return what + " whose return type is not the std::function's";
  return std::nullopt;
}

}  // namespace

// What a source gives a std::function local: empty (-1), a target, or a copy
// of another local. nullopt with a reason: anything else.
std::expected<Translator::FunctionSource, std::string> Translator::functionSource(const VarDecl& v, const Expr* e,
                                                                                  bool converting) {
  const Expr* p = peelTemporary(e);
  FunctionSource s;
  if (isa<CXXNullPtrLiteralExpr>(p)) return s;
  if (converting) {
    if (const auto* le = dyn_cast<LambdaExpr>(p)) {
      s.lambda = le;
      return s;
    }
    const FunctionDecl* f = namedFunctionOf(p);
    if (const auto* dr = dyn_cast<DeclRefExpr>(p); f == nullptr && dr != nullptr) f = dyn_cast<FunctionDecl>(dr->getDecl());
    if (f != nullptr && !isa<CXXMethodDecl>(f)) {
      s.fn = f->getCanonicalDecl();
      return s;
    }
    return std::unexpected("std::function '" + varName(v) + "' given a callable that is neither a lambda nor the name of a function");
  }
  if (const DeclRefExpr* dr = declRefOf(p))
    if (const auto* w = dyn_cast<VarDecl>(dr->getDecl());
        w != nullptr && stdFunctionLocalVar(*w) && ctx_.hasSameType(w->getType(), v.getType())) {
      s.copy = w;
      return s;
    }
  return std::unexpected("std::function '" + varName(v) + "' given another std::function than a local one");
}

// The locals of the function and their groups: the locals a copy joins
// share one list of targets. A local used otherwise than declared, assigned,
// copied, called or tested gets a reason.
void Translator::scanStdFunctions() {
  if (stdFunctionsScanned_) return;
  stdFunctionsScanned_ = true;
  const Stmt* body = fd_.getBody();
  if (body == nullptr) return;
  std::set<const DeclRefExpr*> used;
  std::map<const VarDecl*, std::vector<FunctionSource>> sources;
  std::map<const VarDecl*, std::string> bad;
  std::vector<const VarDecl*> vars;
  auto note = [&](const VarDecl& v, const Expr* e, bool converting) {
    auto s = functionSource(v, e, converting);
    if (!s) {
      bad.emplace(&v, s.error());
      return;
    }
    if (s->copy != nullptr)
      if (const DeclRefExpr* dr = declRefOf(peelTemporary(e))) used.insert(dr);
    sources[&v].push_back(*s);
  };
  auto localOf = [&](const Expr* e) -> const VarDecl* {
    const DeclRefExpr* dr = declRefOf(e);
    const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (v == nullptr || !stdFunctionLocalVar(*v)) return nullptr;
    used.insert(dr);
    return v;
  };
  std::vector<const DeclRefExpr*> refs;
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    if (s == nullptr) return;
    if (const auto* ds = dyn_cast<DeclStmt>(s)) {
      for (const Decl* d : ds->decls())
        if (const auto* v = dyn_cast<VarDecl>(d); v != nullptr && stdFunctionLocalVar(*v)) {
          vars.push_back(v);
          sources[v];
          const Expr* init = v->getInit();
          const auto* ce = init != nullptr ? dyn_cast<CXXConstructExpr>(peelTemporary(init)) : nullptr;
          if (init == nullptr || (ce != nullptr && ce->getNumArgs() == 0)) {
            sources[v].push_back(FunctionSource{});
          } else if (ce != nullptr && ce->getNumArgs() == 1) {
            note(*v, ce->getArg(0), stdFunctionConversion(*ce->getConstructor()) != nullptr);
          } else {
            bad.emplace(v, "std::function '" + varName(*v) + "' initialised in a way that is not translated yet");
          }
        }
    }
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(s); oc != nullptr && oc->getNumArgs() >= 1) {
      const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
      if (md != nullptr && stdFunctionClass(md->getParent()) != nullptr) {
        if (oc->getOperator() == OO_Equal && oc->getNumArgs() == 2) {
          if (const VarDecl* v = localOf(oc->getArg(0))) note(*v, oc->getArg(1), stdFunctionConversion(*md) != nullptr);
        } else if (oc->getOperator() == OO_Call) {
          localOf(oc->getArg(0));
        }
      }
    }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(s))
      if (const auto* cd = dyn_cast_or_null<CXXConversionDecl>(mc->getMethodDecl());
          cd != nullptr && stdFunctionClass(cd->getParent()) != nullptr && cd->getConversionType()->isBooleanType())
        localOf(mc->getImplicitObjectArgument());
    // SLV-174: given to std::transform or std::for_each as the callable.
    if (const auto* ce = dyn_cast<CallExpr>(s); ce != nullptr && ce->getNumArgs() >= 3)
      if (const FunctionDecl* f = ce->getDirectCallee();
          f != nullptr && ctx_.getSourceManager().isInSystemHeader(f->getLocation()) &&
          (f->getQualifiedNameAsString() == "std::transform" || f->getQualifiedNameAsString() == "std::for_each"))
        localOf(callableArg(ce->getArg(ce->getNumArgs() - 1)));
    if (const auto* dr = dyn_cast<DeclRefExpr>(s)) refs.push_back(dr);
    for (const Stmt* c : s->children()) walk(c);
  };
  walk(body);
  for (const DeclRefExpr* dr : refs)
    if (const auto* v = dyn_cast<VarDecl>(dr->getDecl()); v != nullptr && stdFunctionLocalVar(*v) && !used.contains(dr))
      bad.emplace(v, "std::function '" + varName(*v) +
                         "' used other than called, tested, assigned or copied to another local (not translated yet)");
  // Groups: a copy joins the two locals.
  std::map<const VarDecl*, const VarDecl*> parent;
  std::function<const VarDecl*(const VarDecl*)> root = [&](const VarDecl* v) {
    auto it = parent.find(v);
    if (it == parent.end() || it->second == v) return v;
    return it->second = root(it->second);
  };
  for (const VarDecl* v : vars) parent[v] = v;
  for (auto& [v, list] : sources)
    for (const FunctionSource& s : list)
      if (s.copy != nullptr && parent.contains(s.copy)) parent[root(v)] = root(s.copy);
  std::map<const VarDecl*, std::shared_ptr<FunctionGroup>> groups;
  for (const VarDecl* v : vars) {
    auto& g = groups[root(v)];
    if (!g) g = std::make_shared<FunctionGroup>();
    stdFunctions_[v] = g;
  }
  for (const VarDecl* v : vars) {
    FunctionGroup& g = *stdFunctions_[v];
    if (auto it = bad.find(v); it != bad.end() && g.reason.empty()) g.reason = it->second;
    const CXXMethodDecl* sig = signatureOf(*v);
    if (sig == nullptr && g.reason.empty()) g.reason = "std::function '" + varName(*v) + "' without a call operator";
    for (const FunctionSource& s : sources[v]) {
      if (s.fn == nullptr && s.lambda == nullptr) continue;
      bool seen = std::ranges::any_of(g.targets, [&](const FunctionTarget& t) {
        return t.fn == s.fn && t.lambda == s.lambda;
      });
      if (seen) continue;
      g.targets.push_back(FunctionTarget{s.fn, s.lambda});
      if (sig == nullptr || !g.reason.empty()) continue;
      if (s.fn != nullptr) {
        const FunctionDecl* def = s.fn->getDefinition() != nullptr ? s.fn->getDefinition() : s.fn;
        if (auto r = sameSignature(*def, *sig, "'" + s.fn->getNameAsString() + "'")) g.reason = *r;
        continue;
      }
      const CXXMethodDecl* op = s.lambda->getCallOperator();
      if (op == nullptr || s.lambda->getLambdaClass()->isGenericLambda()) {
        g.reason = "a generic lambda in a std::function (not translated yet)";
      } else if (!op->isConst()) {
        g.reason = "a mutable lambda in a std::function (not translated yet)";
      } else if (auto r = sameSignature(*op, *sig, "a lambda")) {
        g.reason = *r;
      } else {
        for (const LambdaCapture& cap : s.lambda->captures())
          if (!cap.capturesVariable()) g.reason = "a lambda that captures this in a std::function (not translated yet)";
          else if (const auto* cv = dyn_cast<VarDecl>(cap.getCapturedVar());
                   cap.getCaptureKind() == LCK_ByCopy && cv != nullptr && userMove(cv->getType()))
            g.reason = "a lambda in a std::function that copies " + cv->getType().getAsString() +
                       ", which runs a user-provided copy constructor (not translated yet)";
      }
    }
  }
}

// The argument of a std algorithm without its copy into the parameter.
const Expr* Translator::callableArg(const Expr* e) {
  for (;;) {
    e = peelTemporary(e);
    if (const auto* ce = dyn_cast<CXXConstructExpr>(e);
        ce != nullptr && ce->getNumArgs() == 1 && (ce->getConstructor()->isCopyOrMoveConstructor()))
      e = ce->getArg(0);
    else
      return e;
  }
}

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
      TRY(name, lambdaFunction(*t.lambda->getCallOperator(), *t.lambda));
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
