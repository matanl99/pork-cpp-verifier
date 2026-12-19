// The translation to C: tasks of std::async and threads (SLV-159).
#include "Translator.hpp"
#include "Lookup.hpp"

#include <functional>

using namespace clang;

namespace pork::ctranslate {

namespace {

// The name of a std task or thread type in t, searched through the type
// arguments of std templates (std::vector<std::jthread>), or "".
std::string taskType(QualType t, int depth = 0) {
  const auto* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr || depth > 3 || !rd->isInStdNamespace()) return "";
  const std::string n = rd->getName().str();
  if (n == "future" || n == "shared_future" || n == "thread" || n == "jthread") return "std::" + n;
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
    for (const TemplateArgument& a : spec->getTemplateArgs().asArray())
      if (a.getKind() == TemplateArgument::Type)
        if (std::string in = taskType(a.getAsType(), depth + 1); !in.empty()) return in;
  return "";
}

std::string notTranslated(const std::string& what) {
  bool thread = what == "std::thread" || what == "std::jthread";
  return (thread ? "a thread (" + what + ", STN-206)" : "a task of std::async (" + what + ", STN-192)") +
         " is not translated yet (SLV-159)";
}

bool stdFunction(const FunctionDecl* f, const char* name) {
  return f != nullptr && f->isInStdNamespace() && f->getIdentifier() != nullptr && f->getName() == name;
}

// The expression under the temporaries and casts an argument of std::async
// is bound through (`_Args&&`).
const Expr* argumentPeel(const Expr* e) {
  while (true) {
    e = e->IgnoreParenImpCasts();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else return e;
  }
}

// std::ref(x) or std::cref(x): the call, else nullptr.
const CallExpr* refCall(const Expr* e) {
  const auto* c = dyn_cast<CallExpr>(argumentPeel(e));
  if (c == nullptr || c->getNumArgs() != 1) return nullptr;
  const FunctionDecl* f = c->getDirectCallee();
  return stdFunction(f, "ref") || stdFunction(f, "cref") ? c : nullptr;
}

}  // namespace

// std::async(...) under the temporaries and the (elided) move of a
// std::future's initializer, else nullptr.
const CallExpr* Translator::asyncCall(const Expr* e) const {
  while (e != nullptr) {
    e = argumentPeel(e);
    if (const auto* ce = dyn_cast<CXXConstructExpr>(e); ce != nullptr && ce->getNumArgs() == 1) {
      e = ce->getArg(0);
      continue;
    }
    const auto* c = dyn_cast<CallExpr>(e);
    return c != nullptr && stdFunction(c->getDirectCallee(), "async") ? c : nullptr;
  }
  return nullptr;
}

// SLV-159: the form of std::async that is translated: a policy or none, a
// named function of the program, and arguments that are values of its
// parameters' scalar types or std::ref/std::cref of objects; the result
// is void or a scalar. nullopt when `start` has that form.
std::optional<std::string> Translator::taskForm(const CallExpr& start, Task& task) const {
  const std::string head = "std::async with ";
  const std::string tail = " is not translated yet (SLV-159)";
  task.start = &start;
  task.first = 0;
  if (start.getNumArgs() > 0)
    if (const auto* et = start.getArg(0)->getType()->getAs<EnumType>();
        et != nullptr && et->getDecl()->isInStdNamespace() && et->getDecl()->getName() == "launch")
      task.first = 1;
  if (task.first == 1 && !start.getArg(0)->isCXX11ConstantExpr(ctx_)) return head + "a policy that is not a constant" + tail;
  if (start.getNumArgs() <= task.first) return head + "no function" + tail;
  const auto* dr = dyn_cast<DeclRefExpr>(start.getArg(task.first)->IgnoreParenImpCasts());
  const auto* fn = dr != nullptr ? dyn_cast<FunctionDecl>(dr->getDecl()) : nullptr;
  if (fn == nullptr || sm_.isInSystemHeader(fn->getLocation()) ||
      (isa<CXXMethodDecl>(fn) && !cast<CXXMethodDecl>(fn)->isStatic()))
    return head + "a callable that is not a function of the program" + tail;
  if (fn->getCanonicalDecl() == fd_.getCanonicalDecl()) return head + "the function itself" + tail;
  task.callee = fn;
  if (fn->isVariadic() || start.getNumArgs() - task.first - 1 != fn->getNumParams())
    return head + "default or variadic arguments of '" + fn->getNameAsString() + "'" + tail;
  QualType rt = fn->getReturnType();
  if (!rt->isVoidType() && !(rt->isScalarType() && !rt->isAnyPointerType() && !rt->isMemberPointerType()))
    return head + "a result of type " + rt.getAsString() + tail;
  for (unsigned k = 0; k < fn->getNumParams(); ++k) {
    QualType pt = fn->getParamDecl(k)->getType();
    const Expr* a = start.getArg(task.first + 1 + k);
    if (const CallExpr* r = refCall(a)) {
      const auto* lr = pt->getAs<LValueReferenceType>();
      bool cref = r->getDirectCallee()->getName() == "cref";
      if (lr == nullptr || (cref && !lr->getPointeeType().isConstQualified()))
        return head + "std::" + r->getDirectCallee()->getName().str() + " for parameter '" +
               fn->getParamDecl(k)->getNameAsString() + "'" + tail;
      continue;
    }
    QualType at = argumentPeel(a)->getType();
    QualType target = pt.getNonReferenceType();
    if ((pt->isReferenceType() && !target.isConstQualified()) || !(target->isArithmeticType() || target->isEnumeralType()) ||
        at.getCanonicalType().getUnqualifiedType() != target.getCanonicalType().getUnqualifiedType())
      return head + "a copied argument for parameter '" + fn->getParamDecl(k)->getNameAsString() + "'" + tail;
  }
  return std::nullopt;
}

// The std::async a declaration of a task starts, else nullptr.
const CallExpr* Translator::taskStart(const Stmt* s) const {
  const auto* ds = dyn_cast_or_null<DeclStmt>(s);
  if (ds == nullptr || !ds->isSingleDecl()) return nullptr;
  const auto* vd = dyn_cast<VarDecl>(ds->getSingleDecl());
  auto it = vd != nullptr ? tasks_.find(vd) : tasks_.end();
  return it == tasks_.end() ? nullptr : it->second.start;
}

// get(), wait() or valid() on a task, else nullptr.
const CXXMemberCallExpr* Translator::taskQuery(const Stmt* s) const {
  const auto* mc = dyn_cast_or_null<CXXMemberCallExpr>(s);
  if (mc == nullptr || mc->getNumArgs() != 0 || mc->getMethodDecl() == nullptr) return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || !tasks_.contains(vd)) return nullptr;
  const std::string m = mc->getMethodDecl()->getNameAsString();
  return m == "get" || m == "wait" || m == "valid" ? mc : nullptr;
}

// SLV-159: a task or thread that runs beside the function (std::async and
// its std::future, std::thread, std::jthread, also as an element of a std
// container) is not translated: the C program is one thread. Said by name
// before other reasons, such as the std::shared_ptr inside a std::future
// (sharedLifetime). The functions the tasks run are proved on their own.
//
// The exception: a local std::future from std::async in the form
// taskForm accepts, used only by get(), wait() and valid(). Stone has
// shown that nothing else touches what the task writes until get() or
// wait(), or reads what it is lent to read, until the end of the block
// (STN-192, STN-208), so every interleaving gives the state of running
// the function at the start. A deferred task runs then too: a finding in
// a task that is never fetched is one more finding, never one less. The
// function's own proof shows that it does not throw (SLV-43).
std::optional<std::string> Translator::concurrentTask() {
  for (const ParmVarDecl* p : fd_.parameters())
    if (std::string w = taskType(p->getType()); !w.empty()) return notTranslated(w);
  if (std::string w = taskType(fd_.getReturnType()); !w.empty()) return notTranslated(w);
  if (!fd_.hasBody()) return std::nullopt;
  std::optional<std::string> out;
  std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
    if (st == nullptr || out) return;
    if (taskQuery(st) != nullptr) return;
    if (const auto* ds = dyn_cast<DeclStmt>(st)) {
      for (const Decl* d : ds->decls()) {
        const auto* vd = dyn_cast<VarDecl>(d);
        if (vd == nullptr) continue;
        const CallExpr* start = nullptr;
        if (const auto* rd = vd->getType()->getAsCXXRecordDecl();
            ds->isSingleDecl() && vd->isLocalVarDecl() && !vd->isStaticLocal() && rd != nullptr &&
            rd->isInStdNamespace() && rd->getName() == "future")
          start = asyncCall(vd->getInit());
        if (start == nullptr) {
          if (std::string w = taskType(vd->getType()); !w.empty()) out = notTranslated(w);
          walk(vd->getInit());
          continue;
        }
        Task task{};
        if (std::optional<std::string> why = taskForm(*start, task)) {
          out = *why;
          return;
        }
        tasks_.emplace(vd, task);
        for (unsigned i = task.first + 1; i < start->getNumArgs(); ++i) walk(start->getArg(i));
      }
      return;
    }
    if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && stdFunction(c->getDirectCallee(), "async"))
      out = notTranslated("std::future");
    if (const auto* e = dyn_cast<Expr>(st); e != nullptr && !out)
      if (std::string w = taskType(e->getType()); !w.empty()) out = notTranslated(w);
    for (const Stmt* k : st->children()) walk(k);
  };
  walk(fd_.getBody());
  return out;
}

// SLV-159: `auto t = std::async(policy, f, args...)` is the call f(args...)
// now, and the state of t: `t__valid`, and `t__value` for a result.
// std::ref(x) and std::cref(x) give x to the reference parameter.
Text Translator::taskLocal(const VarDecl& vd, const Task& task) {
  const FunctionDecl& fn = *task.callee;
  std::string args;
  for (unsigned k = 0; k < fn.getNumParams(); ++k) {
    QualType pt = fn.getParamDecl(k)->getType();
    const Expr* a = task.start->getArg(task.first + 1 + k);
    if (const CallExpr* r = refCall(a)) a = r->getArg(0);
    else a = argumentPeel(a);
    std::string x;
    if (viaPointer(pt, &fn)) {
      TRY(p, pointerArgument(pt, a));
      x = p;
    } else {
      TRY(v, expr(a));
      x = v;
    }
    args += (args.empty() ? "" : ", ") + x;
  }
  std::string name = cFunctionName(fn);
  if (!fn.isDefined()) {  // in another TU, or trusted through the trust file
    auto contract = contractFor(fn);
    out_.externals[name] = contract ? *contract : std::string();
    out_.contracts.emplace(name, trustName(fn));
  }
  const std::string n = varName(vd);
  const std::string call = name + "(" + args + ")";
  if (fn.getReturnType()->isVoidType()) return call + ";\n_Bool " + n + "__valid = 1;\n";
  TRY(ct, cType(fn.getReturnType()));
  return ct + " " + n + "__value = " + call + ";\n_Bool " + n + "__valid = 1;\n";
}

// SLV-159: get() and wait() require valid() ([futures.unique.future]/3);
// get() leaves the future without a state.
Text Translator::taskMemberCall(const CXXMemberCallExpr& c) {
  const auto* dr = cast<DeclRefExpr>(c.getImplicitObjectArgument()->IgnoreParenImpCasts());
  const auto& vd = *cast<VarDecl>(dr->getDecl());
  const std::string n = varName(vd);
  const std::string m = c.getMethodDecl()->getNameAsString();
  if (m == "valid") return "(" + n + "__valid)";
  const std::string check =
      "__CPROVER_assert(" + n + "__valid, " + quoted("precondition of 'std::future::" + m + "': valid()") + "); ";
  if (m == "wait") return "({ " + check + "(void)0; })";
  if (tasks_.at(&vd).callee->getReturnType()->isVoidType()) return "({ " + check + n + "__valid = 0; (void)0; })";
  return "({ " + check + n + "__valid = 0; " + n + "__value; })";
}

}  // namespace pork::ctranslate
