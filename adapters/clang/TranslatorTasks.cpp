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

// SLV-159: the form of a task that is translated: for std::async a policy
// or none; a named function of the program or a lambda; and arguments that are values
// of its parameters' scalar types, std::span values of its std::span
// parameters, or std::ref/std::cref of objects. The result is void or a
// scalar. A std::jthread's function may take its std::stop_token first.
// nullopt when
// the task has that form.
std::optional<std::string> Translator::taskForm(Task& task) const {
  const std::string head = task.thread ? "a std::jthread with " : "std::async with ";
  const std::string tail = " is not translated yet (SLV-159)";
  const std::vector<const Expr*>& args = task.args;
  task.first = 0;
  if (!task.thread && !args.empty())
    if (const auto* et = args[0]->getType()->getAs<EnumType>();
        et != nullptr && et->getDecl()->isInStdNamespace() && et->getDecl()->getName() == "launch")
      task.first = 1;
  if (task.first == 1 && !args[0]->isCXX11ConstantExpr(ctx_)) return head + "a policy that is not a constant" + tail;
  if (args.size() <= task.first) return head + "no function" + tail;
  const Expr* callable = argumentPeel(args[task.first]);
  const auto* dr = dyn_cast<DeclRefExpr>(callable);
  const FunctionDecl* fn = dr != nullptr ? dyn_cast<FunctionDecl>(dr->getDecl()) : nullptr;
  // A lambda expression: its call operator is the function, and its
  // captures are taken at the start, as for `[...]{...}(args)` (STN-147).
  // (Stone starts a task with no other lambda.) A generic lambda is not
  // translated yet.
  if (const auto* le = dyn_cast<LambdaExpr>(callable)) {
    if (le->getLambdaClass()->isGenericLambda()) return head + "a generic lambda" + tail;
    task.lambda = le;
    fn = le->getCallOperator();
  } else if (fn == nullptr || sm_.isInSystemHeader(fn->getLocation()) ||
             (isa<CXXMethodDecl>(fn) && !cast<CXXMethodDecl>(fn)->isStatic())) {
    return head + "a callable that is not a function of the program or a lambda" + tail;
  } else if (fn->getCanonicalDecl() == fd_.getCanonicalDecl()) {
    return head + "the function itself" + tail;
  }
  task.callee = fn;
  // SLV-158: a std::jthread passes its std::stop_token first when f takes
  // one ([thread.jthread.cons]); in C it carries nothing. A std::async task
  // gets no token.
  const unsigned given = args.size() - task.first - 1;
  if (fn->getNumParams() > 0)
    if (const auto* rd = fn->getParamDecl(0)->getType().getNonReferenceType()->getAsCXXRecordDecl();
        rd != nullptr && rd->isInStdNamespace() && rd->getName() == "stop_token") {
      QualType p0 = fn->getParamDecl(0)->getType();
      if (!task.thread || fn->getNumParams() != given + 1 ||
          (p0->isReferenceType() && !p0.getNonReferenceType().isConstQualified()))
        return head + "a std::stop_token argument of '" + fn->getNameAsString() + "'" + tail;
      task.token = true;
    }
  if (fn->isVariadic() || given + (task.token ? 1 : 0) != fn->getNumParams())
    return head + "default or variadic arguments of '" + fn->getNameAsString() + "'" + tail;
  QualType rt = fn->getReturnType();
  if (!rt->isVoidType() && !(rt->isScalarType() && !rt->isAnyPointerType() && !rt->isMemberPointerType()))
    return head + "a result of type " + rt.getAsString() + tail;
  for (unsigned k = task.token ? 1 : 0; k < fn->getNumParams(); ++k) {
    QualType pt = fn->getParamDecl(k)->getType();
    const Expr* a = args[task.first + 1 + k - (task.token ? 1 : 0)];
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
    bool same = at.getCanonicalType().getUnqualifiedType() == target.getCanonicalType().getUnqualifiedType();
    // STN-205: a part of an array as a std::span, copied as the view it is.
    if (const auto* rd = target->getAsCXXRecordDecl();
        same && !pt->isReferenceType() && rd != nullptr && rd->isInStdNamespace() && rd->getName() == "span")
      continue;
    if ((pt->isReferenceType() && !target.isConstQualified()) || !(target->isArithmeticType() || target->isEnumeralType()) ||
        !same)
      return head + "a copied argument for parameter '" + fn->getParamDecl(k)->getNameAsString() + "'" + tail;
  }
  return std::nullopt;
}

// SLV-159: `std::jthread t(f, args...)`: its constructor, else nullptr.
const CXXConstructExpr* Translator::threadStart(const VarDecl& vd) const {
  const auto* rd = vd.getType()->getAsCXXRecordDecl();
  if (!vd.isLocalVarDecl() || vd.isStaticLocal() || rd == nullptr || !rd->isInStdNamespace() ||
      rd->getName() != "jthread" || vd.getInit() == nullptr)
    return nullptr;
  const auto* ce = dyn_cast<CXXConstructExpr>(argumentPeel(vd.getInit()));
  return ce != nullptr && ce->getNumArgs() > 0 ? ce : nullptr;
}

// The task a declaration starts, else nullptr.
const Translator::Task* Translator::taskStart(const Stmt* s) const {
  const auto* ds = dyn_cast_or_null<DeclStmt>(s);
  if (ds == nullptr || !ds->isSingleDecl()) return nullptr;
  const auto* vd = dyn_cast<VarDecl>(ds->getSingleDecl());
  auto it = vd != nullptr ? tasks_.find(vd) : tasks_.end();
  return it == tasks_.end() ? nullptr : &it->second;
}

// get(), wait() or valid() on a task, join(), joinable() or request_stop()
// on a thread, else nullptr.
const CXXMemberCallExpr* Translator::taskQuery(const Stmt* s) const {
  const auto* mc = dyn_cast_or_null<CXXMemberCallExpr>(s);
  if (mc == nullptr || mc->getNumArgs() != 0 || mc->getMethodDecl() == nullptr) return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || !tasks_.contains(vd)) return nullptr;
  const std::string m = mc->getMethodDecl()->getNameAsString();
  if (tasks_.at(vd).thread) return m == "join" || m == "joinable" || m == "request_stop" ? mc : nullptr;
  return m == "get" || m == "wait" || m == "valid" ? mc : nullptr;
}

// SLV-159: a task or thread that runs beside the function (std::async and
// its std::future, std::thread, std::jthread, also as an element of a std
// container) is not translated: the C program is one thread. Said by name
// before other reasons, such as the std::shared_ptr inside a std::future
// (sharedLifetime). The functions the tasks run are proved on their own.
//
// The exception: a local std::future from std::async, or a local
// std::jthread, in the form taskForm accepts, used only by get(), wait()
// and valid(), or join(), joinable() and request_stop(). Stone has shown
// that nothing else touches what the task writes until get(), wait() or
// join(), or reads what it is lent to read, until the end of the block,
// and that two tasks write no common part of an array (STN-192, STN-205,
// STN-206, STN-208), so every interleaving gives the state of running the
// function at the start. A deferred task runs then too: a finding in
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
        Task task{};
        if (const auto* rd = vd->getType()->getAsCXXRecordDecl();
            ds->isSingleDecl() && vd->isLocalVarDecl() && !vd->isStaticLocal() && rd != nullptr &&
            rd->isInStdNamespace() && rd->getName() == "future")
          if (const CallExpr* c = asyncCall(vd->getInit())) {
            task.start = c;
            task.args.assign(c->arg_begin(), c->arg_end());
          }
        if (ds->isSingleDecl())
          if (const CXXConstructExpr* c = threadStart(*vd)) {
            task.start = c;
            task.args.assign(c->arg_begin(), c->arg_end());
            task.thread = true;
          }
        if (task.start == nullptr) {
          if (std::string w = taskType(vd->getType()); !w.empty()) out = notTranslated(w);
          walk(vd->getInit());
          continue;
        }
        if (std::optional<std::string> why = taskForm(task)) {
          out = *why;
          return;
        }
        tasks_.emplace(vd, task);
        for (unsigned i = task.first + 1; i < task.args.size(); ++i) walk(task.args[i]);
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
  std::vector<std::string> each;
  if (task.token) {  // SLV-158: the thread's token, a value that carries nothing
    TRY(unit, unitStruct());
    each.push_back("(" + unit + "){0}");
  }
  for (unsigned k = task.token ? 1 : 0; k < fn.getNumParams(); ++k) {
    QualType pt = fn.getParamDecl(k)->getType();
    const Expr* a = task.args[task.first + 1 + k - (task.token ? 1 : 0)];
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
    each.push_back(x);
  }
  std::string call;
  if (task.lambda != nullptr) {  // STN-147: as `[...]{...}(args)`, the captures from the start
    TRY(c, lambdaCall(cast<CXXMethodDecl>(fn), *task.lambda, nullptr, each));
    call = c;
  } else {
    std::string name = cFunctionName(fn);
    if (!fn.isDefined()) {  // in another TU, or trusted through the trust file
      auto contract = contractFor(fn);
      out_.externals[name] = contract ? *contract : std::string();
      out_.contracts.emplace(name, trustName(fn));
    }
    std::string args;
    for (const std::string& x : each) args += (args.empty() ? "" : ", ") + x;
    call = name + "(" + args + ")";
  }
  const std::string n = varName(vd);
  // A std::jthread drops the result; its destructor joins (nothing left).
  if (task.thread) return "(void)" + call + ";\n_Bool " + n + "__joinable = 1;\n";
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
  // [thread.jthread.mem]: join() throws std::system_error when the thread
  // is not joinable. SLV-158: the thread has run, and what it saw of a stop
  // was unknown at every query; whether request_stop() made the request is
  // unknown too.
  if (tasks_.at(&vd).thread) {
    if (m == "joinable") return "(" + n + "__joinable)";
    if (m == "request_stop") return "((_Bool)" + nondet("_Bool") + ")";
    return "({ __CPROVER_assert(" + n + "__joinable, " +
           quoted("std::jthread::join throws std::system_error: the thread is not joinable") + "); " + n +
           "__joinable = 0; (void)0; })";
  }
  if (m == "valid") return "(" + n + "__valid)";
  const std::string check =
      "__CPROVER_assert(" + n + "__valid, " + quoted("precondition of 'std::future::" + m + "': valid()") + "); ";
  if (m == "wait") return "({ " + check + "(void)0; })";
  if (tasks_.at(&vd).callee->getReturnType()->isVoidType()) return "({ " + check + n + "__valid = 0; (void)0; })";
  return "({ " + check + n + "__valid = 0; " + n + "__value; })";
}

}  // namespace pork::ctranslate
