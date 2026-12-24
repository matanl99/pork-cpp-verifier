// The translation to C: tasks of std::async and threads (SLV-159).
#include "LibraryOrigin.hpp"
#include "Translator.hpp"
#include "Lookup.hpp"
#include "ThreadFlow.hpp"
#include "TaskThread.hpp"

#include <functional>

using namespace clang;

namespace pork::ctranslate {

namespace {

// The name of a std task or thread type in t, searched through the type
// arguments of std templates (std::vector<std::jthread>), or "".
std::string taskType(QualType t, int depth = 0) {
  const auto* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr || depth > 3 || !library::inStdNamespace(*rd)) return "";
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
  return f != nullptr && library::inStdNamespace(*f) && f->getIdentifier() != nullptr && f->getName() == name;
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
// std::future's initializer, also in braces (`std::future<int> f{...}`),
// else nullptr.
const CallExpr* Translator::asyncCall(const Expr* e) const {
  while (e != nullptr) {
    e = argumentPeel(e);
    if (const auto* ce = dyn_cast<CXXConstructExpr>(e); ce != nullptr && ce->getNumArgs() == 1) {
      e = ce->getArg(0);
      continue;
    }
    if (const auto* il = dyn_cast<InitListExpr>(e);
        il != nullptr && il->getNumInits() == 1 &&
        il->getType().getCanonicalType().getUnqualifiedType() ==
            il->getInit(0)->getType().getCanonicalType().getUnqualifiedType()) {
      e = il->getInit(0);
      continue;
    }
    const auto* c = dyn_cast<CallExpr>(e);
    return c != nullptr && stdFunction(c->getDirectCallee(), "async") ? c : nullptr;
  }
  return nullptr;
}

// SLV-159: a class of the program that is copied as its bytes and holds
// only values: scalars that are not pointers, enumerations, arrays of them
// and such classes, with such bases. Nothing in it borrows, so the task's
// copy, made at the start ([futures.async]/3.1, [thread.jthread.cons]),
// is the value there.
static bool plainValue(QualType t, int depth = 0) {
  t = t.getCanonicalType();
  if (depth > 8) return false;
  if (const auto* a = t->getAsArrayTypeUnsafe()) return isa<ConstantArrayType>(a) && plainValue(a->getElementType(), depth + 1);
  if (t->isArithmeticType() || t->isEnumeralType()) return true;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || rd->isUnion() || rd->isLambda() ||
      rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation()))
    return false;
  rd = rd->getDefinition();
  if (!rd->isTriviallyCopyable() || rd->isPolymorphic()) return false;
  for (const FieldDecl* f : rd->fields())
    if (f->getType()->isReferenceType() || !plainValue(f->getType(), depth + 1)) return false;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (b.isVirtual() || !plainValue(b.getType(), depth + 1)) return false;
  return true;
}

// SLV-159: the form of a task that is translated: for std::async a policy
// or none; a named function of the program or a lambda; and arguments that are values
// of its parameters' scalar types or of plain classes, std::span values of its std::span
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
        et != nullptr && library::inStdNamespace(*et->getDecl()) && et->getDecl()->getName() == "launch")
      task.first = 1;
  if (task.first == 1 && !args[0]->isCXX11ConstantExpr(ctx_)) return head + "a policy that is not a constant" + tail;
  // [futures.async]/3: std::launch::async runs the task; with
  // std::launch::deferred it runs at the first get() or wait() and never if
  // there is none; with both, or none given, either may happen.
  task.always = task.thread;
  if (task.first == 1) {
    const auto* ed = args[0]->getType()->getAs<EnumType>()->getDecl();
    Expr::EvalResult policy;
    if (args[0]->EvaluateAsInt(policy, ctx_)) {
      const llvm::APSInt v = policy.Val.getInt();
      for (const EnumConstantDecl* ec : ed->enumerators()) {
        if (ec->getName() == "async" && llvm::APSInt::isSameValue(ec->getInitVal(), v)) task.always = true;
        if (ec->getName() == "deferred" && llvm::APSInt::isSameValue(ec->getInitVal(), v)) task.deferred = true;
      }
    }
  }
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
        rd != nullptr && library::inStdNamespace(*rd) && rd->getName() == "stop_token") {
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
        same && !pt->isReferenceType() && rd != nullptr && library::inStdNamespace(*rd) && rd->getName() == "span")
      continue;
    // A copy of a plain value: the call at the start passes it as it was there.
    if (same && (!pt->isReferenceType() || target.isConstQualified()) && target->isRecordType() &&
        plainValue(target))
      continue;
    if ((pt->isReferenceType() && !target.isConstQualified()) || !(target->isArithmeticType() || target->isEnumeralType()) ||
        !same)
      return head + "a copied argument for parameter '" + fn->getParamDecl(k)->getNameAsString() + "'" + tail;
  }
  // What the task may write besides its result: through a reference
  // parameter (std::ref), a std::span of what is not const, or a lambda's
  // capture by reference or of this. Stone allows no mutable global (STN-22).
  for (unsigned k = task.token ? 1 : 0; k < fn->getNumParams(); ++k) {
    QualType pt = fn->getParamDecl(k)->getType();
    if (pt->isReferenceType() && !pt.getNonReferenceType().isConstQualified()) task.writes = true;
    if (const auto* sp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(pt.getNonReferenceType()->getAsCXXRecordDecl());
        sp != nullptr && sp->getName() == "span" && !sp->getTemplateArgs()[0].getAsType().isConstQualified())
      task.writes = true;
  }
  if (task.lambda != nullptr)
    for (const LambdaCapture& c : task.lambda->captures())
      if (c.capturesThis() || (c.capturesVariable() && c.getCaptureKind() == LCK_ByRef)) task.writes = true;
  return std::nullopt;
}

// SLV-159: `std::jthread t(f, args...)`, or `std::thread t(f, args...)`
// joined by the next statement (STN-249): its
// constructor, else nullptr.
const CXXConstructExpr* Translator::threadStart(const VarDecl& vd) const {
  const auto* rd = vd.getType()->getAsCXXRecordDecl();
  if (!vd.isLocalVarDecl() || vd.isStaticLocal() || rd == nullptr || !library::inStdNamespace(*rd) ||
      (rd->getName() != "jthread" && rd->getName() != "thread") || vd.getInit() == nullptr)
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
  if (vd == nullptr || (!tasks_.contains(vd) && !taskElements_.contains(vd))) return nullptr;
  const std::string m = mc->getMethodDecl()->getNameAsString();
  if (taskElements_.contains(vd)) {
    if (vd->getType().getNonReferenceType()->getAsCXXRecordDecl()->getName() == "jthread")
      return m == "join" || m == "joinable" || m == "request_stop" ? mc : nullptr;
    return m == "get" || m == "wait" || m == "valid" ? mc : nullptr;
  }
  if (tasks_.at(vd).thread) return m == "join" || m == "joinable" || m == "request_stop" ? mc : nullptr;
  return m == "get" || m == "wait" || m == "valid" ? mc : nullptr;
}

// SLV-159: std::vector<std::future<R>> or std::vector<std::jthread>, else
// nullptr.
const ClassTemplateSpecializationDecl* Translator::taskVectorSpec(QualType t) const {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || !library::inStdNamespace(*spec) || spec->getName() != "vector") return nullptr;
  const auto* el = spec->getTemplateArgs()[0].getAsType().getCanonicalType()->getAsCXXRecordDecl();
  if (el == nullptr || !library::inStdNamespace(*el) || (el->getName() != "future" && el->getName() != "jthread")) return nullptr;
  return spec;
}

// The vector of tasks a member call is on, else nullptr.
const VarDecl* Translator::taskVectorOf(const CXXMemberCallExpr& mc) const {
  const auto* dr = dyn_cast<DeclRefExpr>(mc.getImplicitObjectArgument()->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  return vd != nullptr && taskVectors_.contains(vd) ? vd : nullptr;
}

// A range-for over a vector of tasks.
bool Translator::overTaskVector(const CXXForRangeStmt& rf) const {
  const auto* dr = dyn_cast<DeclRefExpr>(rf.getRangeInit()->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  return vd != nullptr && taskVectors_.contains(vd);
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
// function at the start, if it runs. A deferred task runs only at its
// first get() or wait(), and one with no policy may be deferred: when it
// may write, whether it ran is unknown until then (Task::mayNotRun). Its
// findings are checked as if it ran: one more finding, never one less. The
// function's own proof shows that it does not throw (SLV-43).
std::optional<std::string> Translator::concurrentTask() {
  for (const ParmVarDecl* p : fd_.parameters())
    if (std::string w = taskType(p->getType()); !w.empty()) return notTranslated(w);
  if (std::string w = taskType(fd_.getReturnType()); !w.empty()) return notTranslated(w);
  if (!fd_.hasBody()) return std::nullopt;
  std::optional<std::string> out;
  const std::string tail159 = " is not translated yet (SLV-159)";
  std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
    if (st == nullptr || out) return;
    if (const auto* ew = dyn_cast<ExprWithCleanups>(st)) {  // its expression has the same type
      walk(ew->getSubExpr());
      return;
    }
    if (taskQuery(st) != nullptr) return;
    // A vector of tasks (STN-190, STN-210): each push_back/emplace_back
    // starts one, a range-for over the futures fetches them.
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(st))
      if (const VarDecl* vec = taskVectorOf(*mc)) {
        const std::string m = mc->getMethodDecl()->getNameAsString();
        const bool threads = taskVectorSpec(vec->getType())->getTemplateArgs()[0].getAsType()
                                 ->getAsCXXRecordDecl()->getName() == "jthread";
        if (m == "push_back" || m == "emplace_back") {
          Task task{};
          task.start = mc;
          if (threads && m == "emplace_back") {
            task.args.assign(mc->arg_begin(), mc->arg_end());
            task.thread = true;
          } else if (const CallExpr* start = !threads && mc->getNumArgs() == 1 ? asyncCall(mc->getArg(0)) : nullptr) {
            task.args.assign(start->arg_begin(), start->arg_end());
          } else {
            out = "a vector of tasks filled other than by " +
                  std::string(threads ? "emplace_back(f, args...)" : "push_back(std::async(...))") + tail159;
            return;
          }
          if (std::optional<std::string> why = taskForm(task)) {
            out = *why;
            return;
          }
          for (unsigned i = task.first + 1; i < task.args.size(); ++i) walk(task.args[i]);
          vectorTasks_.emplace(mc, std::move(task));
          return;
        }
        if (m == "size" || m == "empty" || m == "reserve" || m == "clear" || m == "capacity") {
          for (const Expr* a : mc->arguments()) walk(a);
          return;
        }
        out = "std::vector of tasks: " + m + tail159;
        return;
      }
    if (const auto* rf = dyn_cast<CXXForRangeStmt>(st); rf != nullptr && overTaskVector(*rf)) {
      if (extendedJoinLoop(*rf)) {
        out = "extended thread join loop" + std::string(tail159);
        return;
      }
      taskElements_.insert(rf->getLoopVariable());
      walk(rf->getBody());
      return;
    }
    if (const auto* ds = dyn_cast<DeclStmt>(st)) {
      for (const Decl* d : ds->decls()) {
        const auto* vd = dyn_cast<VarDecl>(d);
        if (vd == nullptr) continue;
        if (const ClassTemplateSpecializationDecl* vs = taskVectorSpec(vd->getType());
            vs != nullptr && !vd->getType()->isReferenceType() && vd->isLocalVarDecl() && !vd->isStaticLocal()) {
          const auto* ce = vd->getInit() != nullptr ? dyn_cast<CXXConstructExpr>(argumentPeel(vd->getInit())) : nullptr;
          if (ce == nullptr || ce->getNumArgs() != 0) {
            out = "a vector of tasks that is not built empty" + tail159;
            return;
          }
          taskVectors_.insert(vd);
          taskElementTypes_.insert(vs->getTemplateArgs()[0].getAsType().getCanonicalType().getTypePtr());
          continue;
        }
        Task task{};
        if (const auto* rd = vd->getType()->getAsCXXRecordDecl();
            ds->isSingleDecl() && vd->isLocalVarDecl() && !vd->isStaticLocal() && rd != nullptr &&
            library::inStdNamespace(*rd) && rd->getName() == "future")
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
Text Translator::taskCall(const Task& task) {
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
  return call;
}

// SLV-158, SLV-159: whether a stop_requested() of the running thread was
// true. Every std::jthread whose function takes the token starts with it
// false and puts back its starter's value after the call, so a thread's
// own value holds only what its token showed. Only a std::jthread makes a
// std::stop_token that Stone allows (STN-211).
std::string Translator::stopSeen() {
  if (std::ranges::none_of(out_.decls, [](const auto& d) { return d.first == "pork_stop_seen"; }))
    out_.decls.emplace_back("pork_stop_seen", "static _Bool pork_stop_seen;\n");
  return "pork_stop_seen";
}

// SLV-158: a std::stop_token parameter of the function translated, by
// value or const&: one stop state while the function runs (Stone rejects
// any other member of it, so nothing assigns it).
bool Translator::stopState(const ParmVarDecl& p) const {
  const auto* rd = p.getType().getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || rd->getQualifiedNameAsString() != "std::stop_token" || !sm_.isInSystemHeader(rd->getLocation()))
    return false;
  return llvm::is_contained(fd_.parameters(), &p) && (!p.getType()->isReferenceType() || p.getType().getNonReferenceType().isConstQualified());
}

// SLV-159: an element of a vector of tasks, made where its task starts:
// the result, whether a thread is joinable(), or nothing for a void task.
// A task that may never run and writes runs or not, unknown in C, and its
// result is then unknown too.
Text Translator::taskElement(const Task& task) {
  TRY(call, taskCall(task));
  if (task.thread && task.token) {
    const std::string seen = stopSeen();
    return "({ _Bool pork_outer_stop = " + seen + "; " + seen + " = 0; (void)" + call + "; " + seen +
           " = pork_outer_stop; (_Bool)1; })";
  }
  if (task.thread) return "({ (void)" + call + "; (_Bool)1; })";
  const bool unsure = task.mayNotRun();
  const std::string ran = unsure ? "if (" + nondet("_Bool") + ") " : "";
  if (!task.callee->getReturnType()->isVoidType()) {
    if (!unsure) return call;
    TRY(ct, cType(task.callee->getReturnType()));
    return "({ " + ct + " pork_task_result = " + nondet(ct) + "; " + ran + "pork_task_result = " + call +
           "; pork_task_result; })";
  }
  TRY(unit, unitStruct());
  return "({ " + ran + "(void)" + call + "; (" + unit + "){0}; })";
}

Text Translator::taskLocal(const VarDecl& vd, const Task& task) {
  if (plainThreadRecord(vd.getType()->getAsCXXRecordDecl()) && !immediateThreadJoin(vd))
    return fail("non-immediate thread join (STN-249, not translated yet)");
  const FunctionDecl& fn = *task.callee;
  TRY(call, taskCall(task));
  const std::string n = varName(vd);
  // A std::jthread drops the result; its destructor joins (nothing left).
  // A thread with the token: whether it saw a stop, and whether one was
  // requested before join() (taskMemberCall).
  if (task.thread && task.token) {
    const std::string seen = stopSeen();
    return "_Bool " + n + "__outer_stop = " + seen + ";\n" + seen + " = 0;\n(void)" + call + ";\n_Bool " + n +
           "__stop_seen = " + seen + ";\n" + seen + " = " + n + "__outer_stop;\n_Bool " + n +
           "__stop_asked = 0;\n_Bool " + n + "__joinable = 1;\n";
  }
  if (task.thread) return "(void)" + call + ";\n_Bool " + n + "__stop_asked = 0;\n_Bool " + n + "__joinable = 1;\n";
  // A task that may never run and writes: whether it ran is unknown, and
  // get() or wait() shows that it did. A deferred one ran exactly when it
  // was fetched, which its block's end assumes (see stmt).
  std::string ran;
  if (task.mayNotRun()) {
    ran = "if (" + n + "__ran) ";
    std::string head = "_Bool " + n + "__ran = " + nondet("_Bool") + ";\n";
    if (task.deferred) head += "_Bool " + n + "__fetched = 0;\n";
    if (fn.getReturnType()->isVoidType()) return head + ran + call + ";\n_Bool " + n + "__valid = 1;\n";
    TRY(ct, cType(fn.getReturnType()));
    return head + ct + " " + n + "__value = " + nondet(ct) + ";\n" + ran + n + "__value = " + call + ";\n_Bool " + n +
           "__valid = 1;\n";
  }
  if (fn.getReturnType()->isVoidType()) return call + ";\n_Bool " + n + "__valid = 1;\n";
  TRY(ct, cType(fn.getReturnType()));
  return ct + " " + n + "__value = " + call + ";\n_Bool " + n + "__valid = 1;\n";
}

// SLV-159: get() and wait() require valid() ([futures.unique.future]/3);
// get() leaves the future without a state.
Text Translator::taskMemberCall(const CXXMemberCallExpr& c) {
  const auto* dr = cast<DeclRefExpr>(c.getImplicitObjectArgument()->IgnoreParenImpCasts());
  const auto& vd = *cast<VarDecl>(dr->getDecl());
  const std::string m = c.getMethodDecl()->getNameAsString();
  // An element of a vector of threads is whether it is joinable() in C.
  if (taskElements_.contains(&vd) && vd.getType().getNonReferenceType()->getAsCXXRecordDecl()->getName() == "jthread") {
    TRY(o, expr(c.getImplicitObjectArgument()));
    if (m == "joinable") return "(" + o + ")";
    if (m == "request_stop") return "((_Bool)" + nondet("_Bool") + ")";  // SLV-158
    return "({ " + check(o, "std::jthread::join throws std::system_error: the thread is not joinable", "std::system_error") +
           "; " + o + " = 0; (void)0; })";
  }
  // An element of a vector of futures: valid() until get() in this turn
  // (its flag is declared with the element, rangeFor); Stone has shown that
  // one turn of one range-for fetches it at most once (STN-190).
  if (taskElements_.contains(&vd)) {
    const std::string valid = varName(vd) + "__valid";
    if (m == "valid") return "(" + valid + ")";
    const std::string check =
        "__CPROVER_assert(" + valid + ", " + quoted("precondition of 'std::future::" + m + "': valid()") + "); ";
    if (m == "wait") return "({ " + check + "(void)0; })";
    const QualType r = cast<ClassTemplateSpecializationDecl>(
                           vd.getType().getNonReferenceType()->getAsCXXRecordDecl())->getTemplateArgs()[0].getAsType();
    if (r->isVoidType()) return "({ " + check + valid + " = 0; (void)0; })";
    TRY(o, expr(c.getImplicitObjectArgument()));
    return "({ " + check + valid + " = 0; " + o + "; })";
  }
  const std::string n = varName(vd);
  // [thread.jthread.mem]: join() throws std::system_error when the thread
  // is not joinable. SLV-158: the thread has run, and what it saw of a stop
  // was unknown at every query; whether request_stop() made the request is
  // unknown too.
  if (tasks_.at(&vd).thread) {
    const bool token = tasks_.at(&vd).token;
    if (m == "joinable") return "(" + n + "__joinable)";
    if (m == "request_stop")
      // [stopsource.mem]: true when this call made the request. Only t's
      // request_stop() and its destructor request one (Stone lends t's
      // std::stop_source to no one), so the first call makes it.
      return "({ _Bool pork_made = !" + n + "__stop_asked; " + n + "__stop_asked = 1; pork_made; })";
    // Only request_stop() on t, or t's destructor, requests a stop of t's
    // thread (Stone lends its std::stop_source to no one): a join() with no
    // request before it ended a thread that saw none.
    const std::string none =
        token ? "__CPROVER_assume(!" + n + "__stop_seen || " + n + "__stop_asked); " : std::string();
    return "({ __CPROVER_assert(" + n + "__joinable, " +
           quoted("std::jthread::join throws std::system_error: the thread is not joinable") + "); " + none + n +
           "__joinable = 0; (void)0; })";
  }
  if (m == "valid") return "(" + n + "__valid)";
  const Task& task = tasks_.at(&vd);
  std::string check =
      "__CPROVER_assert(" + n + "__valid, " + quoted("precondition of 'std::future::" + m + "': valid()") + "); ";
  if (task.mayNotRun()) check += "__CPROVER_assume(" + n + "__ran); ";  // it has run now
  if (task.mayNotRun() && task.deferred) check += n + "__fetched = 1; ";
  if (m == "wait") return "({ " + check + "(void)0; })";
  if (tasks_.at(&vd).callee->getReturnType()->isVoidType()) return "({ " + check + n + "__valid = 0; (void)0; })";
  return "({ " + check + n + "__valid = 0; " + n + "__value; })";
}

}  // namespace pork::ctranslate
