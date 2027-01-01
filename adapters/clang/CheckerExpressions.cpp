// Checker's rules for expressions, this, uninitialized values, casts, statics, narrow std contracts.
#include "ConditionWait.hpp"
#include "LibraryOrigin.hpp"
#include "OwnerConsumption.hpp"
#include "Checker.hpp"
#include "Intrinsics.hpp"
#include "VectorPlace.hpp"
#include "PostIdentity.hpp"
#include "LocalOwner.hpp"
#include "FunctionPointer.hpp"
#include "StdFunction.hpp"
#include "Lookup.hpp"
#include "JoinLoop.hpp"

using namespace clang;

namespace pork::localcheck {

// STN-89: a std iterator class made with no position (`It it;`, `It{}`,
// `It()`) is singular ([iterator.requirements.general]/7): dereferencing,
// stepping or comparing it is undefined, and the loan model has no null for
// an iterator class. The iterators whose default is a real end (of a stream,
// a regex search or a directory walk) keep it.
Reason Checker::singularIterator(const CXXConstructExpr& ce) {
  const CXXConstructorDecl* ctor = ce.getConstructor();
  if (ctor == nullptr || !ctor->isDefaultConstructor()) return std::nullopt;
  const CXXRecordDecl* rd = ce.getType().getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() ||
      pork::library::projectDeclaration(*rd))
    return std::nullopt;
  std::string n = rd->getQualifiedNameAsString();
  if (!n.starts_with("std::") && !n.starts_with("__gnu_cxx::")) return std::nullopt;
  if (rd->lookup(&rd->getASTContext().Idents.get("iterator_category")).empty()) return std::nullopt;
  for (const char* end : {"istream_iterator", "istreambuf_iterator", "regex_iterator", "regex_token_iterator",
                          "directory_iterator", "recursive_directory_iterator"})
    if (rd->getName() == end) return std::nullopt;
  QualType shown = ce.getType().getUnqualifiedType();
  return "makes a " + shown.getAsString(rd->getASTContext().getPrintingPolicy()) +
         " with no position, a singular iterator, which may not be dereferenced, stepped or compared "
         "([iterator.requirements.general]/7, STN-89)";
}

// STN-211: a std::stop_token parameter, or a copy of one (an argument
// for a std::stop_token parameter by value).
bool Checker::stopTokenParameter(const Expr* e) const {
  if (!TypeRules::isStopToken(e->getType())) return false;
  for (;;) {
    e = e->IgnoreImplicit()->IgnoreParens();
    if (const auto* c = dyn_cast<CXXConstructExpr>(e);
        c != nullptr && c->getNumArgs() == 1 && c->getConstructor()->isCopyOrMoveConstructor())
      e = c->getArg(0);
    else
      break;
  }
  const auto* dr = dyn_cast<DeclRefExpr>(e);
  return dr != nullptr && isa<ParmVarDecl>(dr->getDecl()) && TypeRules::isStopToken(dr->getType());
}

// STN-209: a lambda that asyncCall allowed as a task, also as the
// temporary that std::async or a std::jthread's constructor binds.
bool Checker::taskLambda(const Expr* e) const {
  for (;;) {
    e = e->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else break;
  }
  const auto* le = dyn_cast<LambdaExpr>(e);
  return le != nullptr && taskLambdas_.contains(le);
}

// STN-39: a constant step of a std::array iterator outside [0, N].
Reason Checker::stepOutOfStdArray(const Expr* e) const {
  auto to = array_positions::stdArrayConstantPlace(e, const_cast<ASTContext&>(types_.context()));
  if (!to || (to->at >= 0 && static_cast<std::uint64_t>(to->at) <= to->length)) return std::nullopt;
  return "steps a std::array iterator to position " + std::to_string(to->at) + " of an array of " +
         std::to_string(to->length) + ": outside the array, which is undefined ([expr.add]/4, STN-39)";
}

Reason Checker::expr(const Expr* e) {
  if (e != nullptr)
    if (auto pe = portElement(e); pe && types_.isPortArray(pe->field->getType())) {
      for (const CallExpr* c : {static_cast<const CallExpr*>(pe->subscript), static_cast<const CallExpr*>(pe->unwrap)})
        if (const FunctionDecl* fd = c->getDirectCallee())
          callees_.emplace(usrOf(*fd), Callee{displayName(*fd), trustName(*fd), true, ""});
      markRead(pe->index());
      return expr(pe->index());
    }
  // STN-51: a port accessor on *this, an element of the port array as above:
  // it reads its arguments (the index) and nothing else.
  if (const CXXMethodDecl* acc = portAccessorCall(e); acc != nullptr && types_.isPortArray(portAccessor(*acc)->getType())) {
    if (auto r = recordCallee(*acc)) return r;
    for (const Expr* a : cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts())->arguments()) {
      markRead(a);
      if (auto r = expr(a)) return r;
    }
    return std::nullopt;
  }
  CurrentExpr current(currentExpr_, e);
  // Får just den här noden vara ett anrop med sidoeffekt? Genomskinliga
  // omslag skickar rätten vidare (`pass`); alla andra deluttryck får den inte.
  bool effectHere = std::exchange(effectOk_, false);
  if (effectGranted_.erase(e) != 0) effectHere = true;  // STN-85, se eraseRemove
  auto pass = [&](const Expr* sub) {
    effectOk_ = effectHere;
    return expr(sub);
  };

  if (e == nullptr) return std::nullopt;
  if (auto d = exprEarlyForm(e)) return d->reason;
  if (auto d = exprStream(e, effectHere)) return d->reason;
  if (auto d = exprMemberCallForm(e)) return d->reason;
  if (auto d = exprLambda(e)) return d->reason;
  if (auto d = exprNamedForm(e)) return d->reason;
  if (auto d = exprSourceInfo(e)) return d->reason;
  if (auto d = exprLibraryForm(e)) return d->reason;
  if (!e->getType()->isVoidType() && !types_.isValueType(e->getType()) && bitElement(e) == nullptr &&
      !(isVectorBoolEmplaceBack(e) && discardedCall(e)) &&
      // STN-170: `print(std::cout, p);`, a call of a function that returns
      // the stream it was given, as a statement.
      !(discardedCall(e) && returnsStreamArgument(e)) &&
      !returnsLambdaArgument(e) && !returnsFunctionArgument(e) && !testedTryInsert(e) && !types_.polymorphicValue(e->getType()) && !rootConstructs_.contains(e) && !rootName(e) &&
      !(e->isGLValue() && !types_.whyNotObject(e->getType())) && !isLoanValueExpr(e) &&
      !isOwnedArrayName(e) && !minmaxPairExpr(e) &&
      // STN-206: a local std::jthread, as the object of the members
      // jthreadLocal allows.
      !(isTaskThread(e->getType()) && isa<DeclRefExpr>(e->IgnoreParenImpCasts()) &&
        jthreadLocals_.contains(dyn_cast<VarDecl>(cast<DeclRefExpr>(e->IgnoreParenImpCasts())->getDecl()))) &&
      !e->getType()->isNullPtrType() && !taskLambda(e) && !closureFromCall(e) &&
      // STN-211: a std::stop_token parameter (paramReason has checked it),
      // or its copy for a call.
      !stopTokenParameter(e)) {
    return exprNotValue(e);
  }

  if (auto d = exprPolymorphic(e)) return d->reason;
  if (auto d = exprConstant(e)) return d->reason;
  if (auto d = exprWrapper(e, effectHere)) return d->reason;

  if (const auto* ice = dyn_cast<ImplicitCastExpr>(e)) return castExpr(ice, pass);
  if (isa<CStyleCastExpr, CXXStaticCastExpr, CXXFunctionalCastExpr>(e))
    return castExpr(llvm::cast<CastExpr>(e), [&](const Expr* sub) { return expr(sub); });
  if (const auto* dc = dyn_cast<CXXDynamicCastExpr>(e)) {
    if (auto r = dynamicCast(*dc)) return r;
    return expr(dc->getSubExpr());
  }

  if (const auto* dr = dyn_cast<DeclRefExpr>(e)) return declRef(dr);
  if (const auto* m = dyn_cast<MemberExpr>(e)) return exprMember(m, effectHere);
  if (auto d = exprVector(e)) return d->reason;  // STN-269
  if (auto d = exprSubscript(e)) return d->reason;

  if (auto d = exprInitializer(e)) return d->reason;
  if (const auto* ce = dyn_cast<CXXConstructExpr>(e)) return exprConstruct(ce, effectHere);

  if (const auto* u = dyn_cast<UnaryOperator>(e)) return exprUnary(u);
  if (const auto* b = dyn_cast<BinaryOperator>(e)) return exprBinary(b);
  if (const auto* co = dyn_cast<ConditionalOperator>(e)) {
    // STN-220: a branch that is a throw-expression ([expr.cond]/2) throws
    // as a throw statement would, under the same rules (STN-83).
    auto branch = [&](const Expr* x) -> Reason {
      if (const auto* te = dyn_cast<CXXThrowExpr>(x->IgnoreParens())) return throwStmt(*te);
      return expr(x);
    };
    return all(expr(co->getCond()), branch(co->getTrueExpr()), branch(co->getFalseExpr()));
  }

  if (auto d = exprPorkMacro(e)) return d->reason;
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e); oc != nullptr && oc->getOperator() == OO_Call)
    if (auto d = exprClosureCall(oc, effectHere)) return d->reason;
  if (auto d = exprCall(e, effectHere)) return d->reason;

  // STN-106: new och delete bara där ett ägande fält tar och släpper sitt
  // objekt (formen prövades med klassens typ). T:s konstruktor och
  // destruktor körs; operator new/delete är anrop som andra.
  if (const auto* n = dyn_cast<CXXNewExpr>(e)) return exprNew(n);
  if (const auto* d = dyn_cast<CXXDeleteExpr>(e)) return exprDelete(d);

  // STN-187: argv[k] after main's guard on argc, handed to a std function
  // that copies the text (argvReadsOf).
  if (argvRead(e)) return std::nullopt;
  // [string.capacity] resize_and_overwrite: p[k] with a constant k on the
  // buffer the string gives its operation, like *(p + k).
  if (const auto* a = dyn_cast<ArraySubscriptExpr>(e); a != nullptr && overwriteBufferAt(*a))
    return expr(a->getBase());
  // p[i] through a pointer says so: the help entry for it (std::span) is
  // not the one for an array with static storage (STN-22).
  if (const auto* a = dyn_cast<ArraySubscriptExpr>(e);
      a != nullptr && a->getBase()->IgnoreParenImpCasts()->getType()->isPointerType())
    return std::string("unsupported expression: ArraySubscriptExpr on a pointer");
  return std::string("unsupported expression: ") + e->getStmtClassName();
}

Checker::ExprPart Checker::exprEarlyForm(const Expr* e) {
  // STN-39: the same step as std::next or std::prev (`std::next(a.begin(), 5)`).
  if (library::iteratorStep(e) && e->getType()->isPointerType())
    if (auto r = stepOutOfStdArray(e)) return Decided{r};
  // STN-260: memcmp over a struct of C reads its padding bytes, whose
  // values are indeterminate; rejected for now, padded or not.
  if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && c->getDirectCallee() != nullptr &&
                                             (c->getDirectCallee()->getBuiltinID() == Builtin::BI__builtin_memcmp ||
                                              (hasName(c->getDirectCallee(), "memcmp") &&
                                               !pork::library::projectDeclaration(*c->getDirectCallee()))))
    for (const Expr* a : c->arguments()) {
      QualType t = a->IgnoreParenImpCasts()->getType();
      if (t->isPointerType()) t = t->getPointeeType();
      const RecordDecl* rd = t->getAsRecordDecl();
      if (rd != nullptr && !isa<CXXRecordDecl>(rd) && !rd->isUnion())
        return Decided{"memcmp over a struct of C (" + types_.typeName(t.getUnqualifiedType()) +
               "): it compares the padding bytes too, whose values are indeterminate; compare the fields instead "
               "(STN-260)"};
    }
  // STN-210: v.emplace_back(f, args...) on a local vector of std::jthread.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e); mc != nullptr && jthreadEmplaces_.contains(mc))
    return Decided{jthreadEmplace(*mc)};
  // STN-191: std::end(a) on an owned array is one past the end, like the
  // end pointer of STN-39: only a bound of a range, or with ==, != or -
  // (or a step back into the array that Stone permits).
  if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && !isa<CXXOperatorCallExpr, CXXMemberCallExpr>(c))
    if (auto p = array_positions::position(c, const_cast<ASTContext&>(types_.context())); p && !p->runTimeLength() && p->atEnd())
      if (auto r = boundaryUse(c, "the end position '" + sourceOf(c) + "'")) return Decided{r};
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e))
    if (auto r = polymorphicAssignment(*oc)) return Decided{r};
  if (const auto* ce = dyn_cast<CXXConstructExpr>(e))
    if (auto r = singularIterator(*ce)) return Decided{r};
  // a field of an own exception class, read through the handler's
  // const reference (the fields are value types, checked at the throw).
  if (const auto* me = dyn_cast<MemberExpr>(e)) {
    const auto* base = dyn_cast<DeclRefExpr>(me->getBase()->IgnoreParenImpCasts());
    const auto* f = dyn_cast<FieldDecl>(me->getMemberDecl());
    if (base != nullptr && f != nullptr && caughtNames_.contains(dyn_cast<VarDecl>(base->getDecl())) &&
        pork::library::projectDeclaration(*f))
      return Decided{std::nullopt};
  }
  // STN-175: undantagsobjektet bara i e.what() (caughtWhat).
  if (const auto* dr = dyn_cast<DeclRefExpr>(e); dr != nullptr && caughtNames_.contains(dyn_cast<VarDecl>(dr->getDecl())))
    return Decided{"uses the caught exception '" + dr->getDecl()->getNameAsString() +
           "' other than in " + dr->getDecl()->getNameAsString() + ".what() (STN-175)"};
  if (charsResultPtr(e))
    if (auto r = boundaryUse(e, "the pointer '" + sourceOf(e) + "' of a from_chars or to_chars result")) return Decided{r};
  return std::nullopt;
}

Checker::ExprPart Checker::exprStream(const Expr* e, bool effectHere) {
  // STN-170: inläsning (`std::cin >> n`, `std::getline(in, s)`) stöds inte;
  // skälet säger det i stället för att namnge AST-noden.
  // STN-171: inläsning bara som hel sats eller hela villkoret (där tar
  // exprStmt och condition hand om den, innan expr() nås).
  if (auto in = inputExpr(e))
    return Decided{"reads from " + in->stream + " inside an expression (STN-171: only as a statement or the whole condition)"};
  if (inputFromStream(e))
    return Decided{std::string("reads from a stream other than std::cin, a std::istream& parameter or a local "
                       "std::ifstream or std::istringstream (STN-171)")};
  // STN-170 del 1: medlemmar och `!f` på en lokal utström; alla andra
  // användningar av den underkänns här.
  const Expr* object = nullptr;
  const CXXMethodDecl* md = nullptr;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParens())) {
    object = mc->getImplicitObjectArgument();
    md = mc->getMethodDecl();
  } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e->IgnoreParens());
             oc != nullptr && oc->getOperator() == OO_Exclaim && oc->getNumArgs() == 1) {
    object = oc->getArg(0);
    md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
  }
  // The arguments of an allowed member call on a stream (put's
  // character, seekg's position, clear's state) are read as any
  // expression; a position is the integer std's std::fpos is made of.
  auto arguments = [&]() -> Reason {
    const auto* call = dyn_cast<CallExpr>(e->IgnoreParens());
    if (call == nullptr) return std::nullopt;
    for (const Expr* a : call->arguments()) {
      if (isa<CXXOperatorCallExpr>(call) && a == call->getArg(0)) continue;  // the stream of `!s`
      if (isa<CXXDefaultArgExpr>(a)) continue;
      for (;;) {
        const auto* ce = dyn_cast<CXXConstructExpr>(a->IgnoreImplicit());
        const CXXRecordDecl* rd = ce != nullptr ? ce->getType()->getAsCXXRecordDecl() : nullptr;
        if (rd == nullptr || ce->getNumArgs() != 1 || rd->getQualifiedNameAsString() != "std::fpos" ||
            !inSystemHeader(*ce->getConstructor()))
          break;
        a = ce->getArg(0);
      }
      markRead(a);
      if (auto r = expr(a)) return r;
    }
    return std::nullopt;
  };
  // STN-171: std::cin och en std::istream&-parameter: bara frågorna.
  if (object != nullptr && md != nullptr && localAnyStream(object).empty())
    if (std::string kind = inputStream(object); !kind.empty()) {
      std::string n = md->getNameAsString();
      std::optional<bool> changes = streamMember(*md, kind);
      if (!changes || (*changes && kind != "std::iostream&") || n == "is_open" || n == "close" || n == "str")
        return Decided{"calls '" + n + "' on input stream " + kind +
               (kind == "std::iostream&" ? " (STN-171: only >>, <<, std::getline, flush, seekg, seekp, clear and "
                                           "the state queries)"
                                         : " (STN-171: only >>, std::getline and the state queries)")};
      if (*changes && !effectHere)
        return Decided{"side effect inside expression: '" + n + "' changes input stream " + kind};
      if (auto r = arguments()) return Decided{r};
      if (n == "flush") callees_.emplace("output:" + kind, Callee{kind, "output " + kind, true, ""});
      else callees_.emplace("input:" + kind, Callee{kind, "input " + kind, true, ""});
      return Decided{std::nullopt};
    }
  // STN-170: std::cout, std::cerr, std::clog and a std::ostream&
  // parameter: the state queries read the stream's state; flush() writes
  // it out and put(c) writes one character, only as a whole statement
  // ([iostate.flags], [ostream.unformatted]); nothing else of the
  // stream's members.
  if (object != nullptr && md != nullptr && localAnyStream(object).empty()) {
    std::string kind = standardStream(object);
    if (kind != "std::cout" && kind != "std::cerr" && kind != "std::clog") kind.clear();
    if (kind.empty() && streamParameter(object) == "std::ostream&") kind = "std::ostream&";
    if (!kind.empty()) {
      std::string n = md->getNameAsString();
      bool query = isa<CXXConversionDecl>(md) || n == "good" || n == "fail" || n == "bad" || n == "eof" ||
                   n == "operator!";
      if (!query && n != "flush" && n != "put")
        return Decided{"calls '" + n + "' on output stream " + kind + " (STN-170: only <<, put, flush and the state queries)"};
      if (!query && !effectHere) return Decided{"side effect inside expression: '" + n + "' changes output stream " + kind};
      if (auto r = arguments()) return Decided{r};
      callees_.emplace("output:" + kind, Callee{kind, "output " + kind, true, ""});
      return Decided{std::nullopt};
    }
  }
  if (object != nullptr && md != nullptr && streamRule(object))
    if (std::string kind = localAnyStream(object); !kind.empty()) {
      std::string name = cast<DeclRefExpr>(object->IgnoreParenImpCasts())->getDecl()->getNameAsString();
      std::optional<bool> changes = streamMember(*md, kind);
      bool out = !localStream(object).empty();
      if (!changes)
        return Decided{"calls '" + md->getNameAsString() + "' on " + (out ? "output" : "input") + " stream '" + name +
               (out ? "' (STN-170: only <<, put, close, flush, is_open, clear, the state queries, str and view)"
                : kind == "std::istringstream"
                    ? "' (STN-171: only >>, std::getline, close, is_open, clear, the state queries, str and view)"
                    : "' (STN-171: only >>, std::getline, close, is_open, clear and the state queries)")};
      if (*changes && !effectHere)
        return Decided{"side effect inside expression: '" + md->getNameAsString() + "' changes " + (out ? "output" : "input") +
               " stream '" + name + "'"};
      if (auto r = arguments()) return Decided{r};
      if (*changes) markWrite(object);
      else markRead(object);
      return Decided{std::nullopt};
    }
  if (std::string kind = localStream(e); !kind.empty() && streamRule(e))
    return Decided{"uses output stream '" + cast<DeclRefExpr>(e->IgnoreParenImpCasts())->getDecl()->getNameAsString() +
           "' other than as the left operand of <<, the object of close, flush, is_open, a state query or "
           "str, or an argument for a std::ostream& parameter (STN-170)"};
  if (std::string kind = localInStream(e); !kind.empty() && streamRule(e))
    return Decided{"uses input stream '" + cast<DeclRefExpr>(e->IgnoreParenImpCasts())->getDecl()->getNameAsString() +
           "' other than as the stream of >> or std::getline, or the object of close, is_open or a state "
           "query (STN-171)"};
  return std::nullopt;
}

Checker::ExprPart Checker::exprMemberCallForm(const Expr* e) {
  // Ett anrop genom en medlemspekare (`(o.*pm)()`) har ingen känd metod:
  // vilken kod som körs syns inte (G1).
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e); mc != nullptr && mc->getMethodDecl() == nullptr)
    return Decided{std::string("call through a pointer to member")};
  // STN-107: o.~T() avslutar objektets livstid, och destruktorn körs igen
  // där objektet förstörs implicit.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e); mc != nullptr && isa<CXXDestructorDecl>(mc->getMethodDecl()))
    return Decided{std::string("explicit destructor call (the destructor runs again where the object is destroyed)")};
  // STN-202: `if (add)` tests a std::function that borrows; it holds a lambda.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
      mc != nullptr && isa<CXXConversionDecl>(mc->getMethodDecl()) &&
      stdFunctionClass(mc->getMethodDecl()->getParent()) != nullptr)
    if (const auto* dr = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()))
      if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && functionLocals_.contains(vd))
        return Decided{std::nullopt};
  return std::nullopt;
}

Checker::ExprPart Checker::exprLambda(const Expr* e) {
  if (lambdaArgs_.contains(e)) return Decided{std::nullopt};  // STN-79, se lambdaArguments
  // a lambda that captures only copies of values is itself a value
  // (returned, passed to a user function, kept in a local). Its body is
  // checked where it is called.
  // STN-225: a lambda returned from the function it is written in, which
  // reads what it captures by reference. The loan model checks that what
  // it borrows outlives the function (STN-10); the body is checked as part
  // of the function (STN-125) and where it is called.
  if (const auto* le = dyn_cast<LambdaExpr>(e); le != nullptr && !returnedLambda(*le) && returnedLambda(*le, false))
    return Decided{writtenCapture(*le)};
  if (const auto* le = dyn_cast<LambdaExpr>(e);
      le != nullptr && returnedLambda(*le)) {
    if (auto r = captures(*le)) return Decided{r};
    auto init = le->capture_init_begin();
    for (const LambdaCapture& c : le->captures()) {
      const Expr* i = init != le->capture_init_end() ? *init : nullptr;
      ++init;
      if (i != nullptr && !initCapture(c)) {
        if (c.getCaptureKind() == LCK_ByRef) markRead(i);
        if (auto r = expr(i)) return Decided{r};
      }
    }
    return Decided{std::nullopt};
  }
  if (const auto* le = dyn_cast<LambdaExpr>(e); le != nullptr && types_.valueClosure(*le->getLambdaClass())) {
    if (auto r = captures(*le)) return Decided{r};
    auto init = le->capture_init_begin();
    for (const LambdaCapture& c : le->captures()) {
      const Expr* i = init != le->capture_init_end() ? *init : nullptr;
      ++init;
      if (i != nullptr && !initCapture(c))  // captures() has checked an init capture's
        if (auto r = expr(i)) return Decided{r};
    }
    return Decided{std::nullopt};
  }
  // STN-209: a lambda that asyncCall allowed as a task: what it copies is
  // read here; what it captures by reference the loan model lends.
  if (const auto* le = dyn_cast<LambdaExpr>(e); le != nullptr && taskLambdas_.contains(le)) {
    auto init = le->capture_init_begin();
    for (const LambdaCapture& c : le->captures()) {
      const Expr* i = init != le->capture_init_end() ? *init : nullptr;
      ++init;
      if (i != nullptr && c.getCaptureKind() == LCK_ByCopy)
        if (auto r = expr(i)) return Decided{r};
    }
    return Decided{std::nullopt};
  }
  return std::nullopt;
}

Checker::ExprPart Checker::exprNamedForm(const Expr* e) {
  if (const Expr* value = oldValue(e)) return Decided{oldReason(value)};  // SLV-51
  // SLV-254: PORK_ACTIVE(u.m) reads no value; the object u is a place.
  if (const Expr* member = activeArgument(e)) {
    const auto* m = dyn_cast<MemberExpr>(member);
    QualType base = m != nullptr ? m->getBase()->getType().getNonReferenceType() : QualType();
    if (m != nullptr && m->isArrow()) base = base->getPointeeType();
    const RecordDecl* u = base.isNull() ? nullptr : base->getAsRecordDecl();
    if (u == nullptr || !u->isUnion() || !isa<FieldDecl>(m->getMemberDecl()))
      return Decided{std::string("PORK_ACTIVE names a member of a scalar union (u.m, STN-268)")};
    return Decided{expr(m->getBase())};
  }
  if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
    if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && functionLocals_.contains(vd))
      return Decided{"std::function '" + vd->getNameAsString() +
             "' that captures by reference can only be called, tested or given to a std::function parameter of "
             "the program's own function (STN-202)"};
    if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && lambdas_.contains(vd))
      return Decided{"lambda '" + vd->getNameAsString() + "' can only be called"};
  }

  // a view argument that viewArguments has checked.
  if (viewArgs_.contains(e)) return Decided{std::nullopt};
  // Generellt skydd: varje uttryck måste ha värdetyp (eller void, för
  // anrop av void-funktioner). Fångar bl.a. pekare/referenser/klasser som
  // smyger in via uttryck vi annars skulle släppa igenom. (Uttryck har
  // aldrig referenstyp i clang; en referensparameter syns som ett lvalue
  // av typen T.)
  // vector<bool>: proxyn från v[i] släpps igenom här; den känns bara igen som
  // läsning (operator bool) eller skrivning (= bool), se VectorBool.hpp.
  if (const Expr* el = bitRead(e)) {
    markRead(el);
    return Decided{expr(el)};
  }
  // STN-170: formatsträngen, också med konverteringen runt sig (fmt:s
  // fstring är ingen värdetyp, men konstanten lånar bara literalen).
  if (formatStringFromLiteral(withoutConversions(e))) return Decided{std::nullopt};
  // Ett glvalue av objekttyp (en port, *this, en parameter T&) får användas
  // som objekt eller referensargument; en kopia av det är en konstruktor och
  // underkänns där.
  // STN-190: a local vector of futures, its uses checked where it is declared.
  if (futureVectorObject(e)) return Decided{std::nullopt};
  if (jthreadVectorObject(e)) return Decided{std::nullopt};
  // An ordinary string literal as an array (`larger(s, "Z")` binds it to
  // `const T&` with T = char[2]): static storage, never changed.
  if (const auto* lit = dyn_cast<StringLiteral>(e); lit != nullptr && lit->isOrdinary()) return Decided{std::nullopt};
  if (functionNameText(e)) return Decided{std::nullopt};
  // STN-18: C's NULL, `((void*)0)`, where a pointer is expected (a return
  // value, an initializer) is the null pointer, as `0` is.
  if (!types_.context().getLangOpts().CPlusPlus && cNullPointer(e)) return Decided{std::nullopt};
  return std::nullopt;
}

Checker::ExprPart Checker::exprSourceInfo(const Expr* e) {
  // [expr.typeid]: `typeid(x)` only asked (typeInfoQuery: name(),
  // hash_code(), before(), == and !=; STN-212): an object with static
  // storage owned by the program's runtime. An operand
  // of polymorphic class type is evaluated and checked as an expression.
  auto checkTypeid = [&](const CXXTypeidExpr* ti) -> Reason {
    if (ti->isTypeOperand() || !ti->isPotentiallyEvaluated()) return std::nullopt;
    markRead(ti->getExprOperand());
    return expr(ti->getExprOperand());
  };
  if (const auto* ti = dyn_cast<CXXTypeidExpr>(e); ti && typeInfoQuery(*ti)) return Decided{checkTypeid(ti)};
  if (const auto* call = dyn_cast<CXXMemberCallExpr>(e)) {
    if (const auto* ctor = typeIndexName(*call)) {
      if (auto r = recordCallee(*ctor->getConstructor())) return Decided{r};
      if (auto r = recordCallee(*call->getMethodDecl())) return Decided{r};
      const auto* ti = cast<CXXTypeidExpr>(ctor->getArg(0)->IgnoreParens());
      // A direct typeid of a standard output stream observes only its type.
      if (!ti->isTypeOperand() && !standardStream(ti->getExprOperand()).empty()) return Decided{std::nullopt};
      return Decided{checkTypeid(ti)};
    }
  }
  // The Library Fundamentals TS implementation exposes the file and
  // function pointers as defaulted parameters. Explicit arguments could
  // point at arbitrary storage, including a non-terminated character.
  auto experimentalCurrent = [](const Decl* decl) {
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(decl);
    return md && md->isStatic() && md->getIdentifier() && md->getName() == "current" &&
           systemStdClass(md->getParent(), "std::experimental::source_location");
  };
  if (const auto* c = dyn_cast<CallExpr>(e); c && experimentalCurrent(c->getDirectCallee()))
    for (const Expr* arg : c->arguments())
      if (!isa<CXXDefaultArgExpr>(arg))
        return Decided{"explicit implementation arguments to experimental source_location::current"};
  // STN-215: compiler-provided source information in the library defaults.
  if (const auto* d = dyn_cast<CXXDefaultArgExpr>(e)) {
    if (const auto* sl = dyn_cast<SourceLocExpr>(d->getExpr()->IgnoreParenImpCasts())) {
      const auto kind = sl->getIdentKind();
      if (kind == SourceLocIdentKind::SourceLocStruct) return Decided{std::nullopt};
      if (experimentalCurrent(Decl::castFromDeclContext(d->getParam()->getDeclContext())) &&
          (kind == SourceLocIdentKind::File || kind == SourceLocIdentKind::Function ||
           kind == SourceLocIdentKind::Line || kind == SourceLocIdentKind::Column))
        return Decided{std::nullopt};
    }
  }
  return std::nullopt;
}

Checker::ExprPart Checker::exprLibraryForm(const Expr* e) {
  // [template.valarray]: the result of an operator on whole valarrays
  // (std::_Expr in libstdc++) holds references to its operands. As an
  // operand inside the full expression it is read by std; a variable, a
  // parameter, a field or a result of its type is rejected where it is
  // declared, so it never outlives the operands.
  if (valarrayExpression(e->getType())) return Decided{std::nullopt};
  if (rangesProjection(e)) return Decided{std::nullopt};  // STN-261
  if (conditions::conditionOperand(*e, const_cast<ASTContext&>(types_.context())))  // STN-266
    return Decided{std::nullopt};
  // STN-262: the function std::not_fn wraps is called by the std function
  // before it returns, as when it is given directly (callArgument).
  if (const CallExpr* outer = notFnPredicate(e)) {
    const FunctionDecl* f = notFnFunction(e);
    const FunctionDecl& algorithm = *outer->getDirectCallee();
    // With an execution policy the call is refused as a function object
    // argument (STN-204) before this.
    if (auto r = callsNow(algorithm)) return Decided{r};
    for (const ParmVarDecl* p : f->parameters())
      if (constCharPointer(p->getType()))
        return Decided{"std::not_fn of '" + displayName(*f) + "', which takes a C string (STN-262)"};
    return Decided{recordCallee(*f)};
  }
  // STN-17: diagnose an early address before the type check, even for
  // a pointer local whose address would also have unsupported type T**.
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && addressBeforeAssigned_.contains(u))
    if (const auto* dr = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParens()))
      if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && unassigned_.contains(vd))
        return Decided{"takes the address of local variable '" + vd->getNameAsString() +
               "' without initializer before it is assigned"};
  return std::nullopt;
}

// The reason for an expression that is not of a value type (expr's general check).
Reason Checker::exprNotValue(const Expr* e) {
  // STN-267: a `const C&` parameter used only as the object of a member
  // access or passed on to a `const C&` parameter of a non-member function.
  if (const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts()))
    if (const auto* p = dyn_cast<ParmVarDecl>(dr->getDecl()); p != nullptr && aroundParams_.contains(p))
      return std::nullopt;
  // STN-171: a member call on an input stream under a conversion (`if
  // (std::cin.get(c))` converts its std::istream& result to bool): the
  // reason of the call, as when it is a statement.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
      mc != nullptr && mc != e->IgnoreParens() && !inputStream(mc->getImplicitObjectArgument()).empty())
    if (auto r = expr(mc)) return r;
  // STN-170, STN-171: a stream parameter is only the stream of the forms
  // the rules allow; passed on it would be used where nothing checks it.
  if (const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
      dr != nullptr && isa<ParmVarDecl>(dr->getDecl())) {
    std::string name = dr->getDecl()->getNameAsString();
    std::string out = streamParameter(e);
    std::string in = inputStream(e);
    if (in == "std::istream&")
      return "uses the stream parameter '" + name + "' other than as the stream of >>, std::getline or a state "
             "query (STN-171): std::cin or a local std::ifstream or std::istringstream may be passed on";
    if (!out.empty())
      return "uses the stream parameter '" + name + "' other than as the stream of " +
             (out == "std::iostream&" ? std::string(">>, <<, std::getline, flush, seekg, seekp, clear or a state query (STN-171)")
                                      : std::string("<<, put, flush or a state query (STN-170)")) +
             (out == "std::iostream&" ? ": std::cin, std::cout, std::cerr, std::clog or a local stream may be passed on"
                                      : ": std::cout, std::cerr, std::clog or a local stream may be passed on");
  }
  // STN-190: say why a std::future is not allowed (its result type).
  if (TypeRules::isFutureType(e->getType()))
    if (auto w = types_.whyNotValue(e->getType()); w && !w->empty())
      return "expression of type " + types_.typeName(e->getType()) + *w;
  return std::string("expression of type ") + types_.typeName(e->getType()) + " (" +
         e->getStmtClassName() + ")";
}

Checker::ExprPart Checker::exprPolymorphic(const Expr* e) {
  if (const auto* ce = dyn_cast<CXXConstructExpr>(e)) {
    if (auto r = polymorphicCopy(*ce)) return Decided{r};
    if (auto r = polymorphicOwnerConversion(*ce)) return Decided{r};
  }
  // STN-197: `std::in_place_type<U>` of a polymorphic class U makes a U
  // (std::polymorphic, std::any): U must be a polymorphic value.
  if (const auto* ip = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
          e->getType().getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
      ip != nullptr && ip->getQualifiedNameAsString() == "std::in_place_type_t" && ip->getTemplateArgs().size() == 1 &&
      ip->getTemplateArgs()[0].getKind() == TemplateArgument::Type) {
    QualType u = ip->getTemplateArgs()[0].getAsType();
    if (const CXXRecordDecl* rd = u->getAsCXXRecordDecl();
        rd != nullptr && rd->hasDefinition() && rd->getDefinition()->isPolymorphic() && !types_.polymorphicValue(u))
      return Decided{"std::in_place_type<" + types_.typeName(u) + ">: " + types_.typeName(u) +
             " is not a polymorphic value (value fields only, a virtual destructor or final, STN-197)"};
  }
  return std::nullopt;
}

Checker::ExprPart Checker::exprConstant(const Expr* e) {
  if (isa<IntegerLiteral, FloatingLiteral, CXXBoolLiteralExpr, CharacterLiteral,
          ImplicitValueInitExpr, CXXScalarValueInitExpr>(e))
    return Decided{std::nullopt};
  if (isa<CXXNullPtrLiteralExpr>(e)) return Decided{std::nullopt};  // nullptr (som pekare, se castExpr)
  // sizeof/alignof: en konstant; operanden utvärderas inte. Inte för VLA
  // (då är värdet inte konstant).
  if (const auto* u = dyn_cast<UnaryExprOrTypeTraitExpr>(e)) {
    bool sizeOrAlign = u->getKind() == UETT_SizeOf || u->getKind() == UETT_AlignOf ||
                       u->getKind() == UETT_PreferredAlignOf;
    if (sizeOrAlign && u->getIntegerConstantExpr(types_.context())) return Decided{std::nullopt};
    return Decided{std::string("unsupported expression: ") + e->getStmtClassName()};
  }
  // STN-213: a requires-expression and noexcept(e) are constant bools; their
  // operands are unevaluated ([expr.prim.req]/2, [expr.unary.noexcept]/1):
  // nothing runs, is read or is called.
  // The CFG holds noexcept's operand as if it ran: a write in it (which
  // clang warns has no effect) would mislead the analyses that follow it.
  if (const auto* n = dyn_cast<CXXNoexceptExpr>(e); n != nullptr && !n->isValueDependent()) {
    std::function<bool(const Stmt*)> writes = [&](const Stmt* x) {
      if (x == nullptr) return false;
      if (const auto* b = dyn_cast<BinaryOperator>(x); b != nullptr && b->isAssignmentOp()) return true;
      if (const auto* u = dyn_cast<UnaryOperator>(x); u != nullptr && u->isIncrementDecrementOp()) return true;
      if (const auto* o = dyn_cast<CXXOperatorCallExpr>(x);
          o != nullptr && (o->isAssignmentOp() || o->getOperator() == OO_PlusPlus || o->getOperator() == OO_MinusMinus))
        return true;
      for (const Stmt* c : x->children())
        if (writes(c)) return true;
      return false;
    };
    if (writes(n->getOperand()))
      return Decided{std::string("noexcept(e) whose unevaluated operand assigns, increments or decrements (STN-213)")};
    // A call in the operand that would write a local (`noexcept(set(x))`,
    // `noexcept(f())` of a lambda that captures by reference) is read as
    // code as well, and would count as the local's first write.
    std::function<bool(const Stmt*)> local = [&](const Stmt* x) {
      if (x == nullptr) return false;
      if (const auto* d = dyn_cast<DeclRefExpr>(x))
        if (const auto* v = dyn_cast<VarDecl>(d->getDecl()); v != nullptr && v->hasLocalStorage() && !isa<ParmVarDecl>(v)) {
          if (!v->hasInit()) return true;
          if (const CXXRecordDecl* r = v->getType()->getAsCXXRecordDecl(); r != nullptr && r->isLambda())
            for (const LambdaCapture& c : r->captures())
              if (c.capturesVariable() && c.getCaptureKind() == LCK_ByRef) return true;
        }
      for (const Stmt* c : x->children())
        if (local(c)) return true;
      return false;
    };
    if (local(n->getOperand()))
      return Decided{std::string(
          "noexcept(e) whose unevaluated operand names a local without an initializer or a lambda that captures by "
          "reference (STN-213)")};
    return Decided{std::nullopt};
  }
  if (isa<RequiresExpr>(e) && !e->isValueDependent()) return Decided{std::nullopt};
  // STN-18: `sizeof...(Ts)` in an instantiation is the number of elements
  // of the pack, a constant; nothing is evaluated.
  if (const auto* p = dyn_cast<SizeOfPackExpr>(e); p != nullptr && !p->isValueDependent()) return Decided{std::nullopt};
  return std::nullopt;
}

Checker::ExprPart Checker::exprWrapper(const Expr* e, bool effectHere) {
  if (const auto* p = dyn_cast<ParenExpr>(e)) return Decided{passOn(p->getSubExpr(), effectHere)};
  // a != b i C++20 utan egen operator!=: clang skriver om till !(a == b)
  // (eller b == a). Den omskrivna formen är koden.
  if (const auto* rw = dyn_cast<CXXRewrittenBinaryOperator>(e)) return Decided{passOn(rw->getSemanticForm(), effectHere)};
  // STN-80: ett consteval-anrop (`x < 0` på std::strong_ordering bygger
  // std::__cmp_cat::__literal_zero) har körts av kompilatorn: resultatet är
  // en konstant, inget körs. Bara för ett prvalue av aritmetisk typ, enum
  // eller tom klass: en pekare eller ett fält kunde peka in i statisk lagring.
  if (const auto* c = dyn_cast<ConstantExpr>(e)) {
    if (c->isImmediateInvocation() && c->isPRValue() && constantValue(c->getType())) return Decided{std::nullopt};
    // STN-29: `std::format("n = {}", n)`. Formatsträngen är ett
    // consteval-anrop med literalen som enda argument; lånemodellen ser
    // literalens statiska lagring (formatStringFromLiteral).
    if (c->isImmediateInvocation() && formatStringFromLiteral(c)) return Decided{std::nullopt};
    return Decided{passOn(c->getSubExpr(), effectHere)};
  }
  // STN-65: mallparameter i en instans = det insatta värdet.
  if (const auto* t = dyn_cast<SubstNonTypeTemplateParmExpr>(e)) return Decided{passOn(t->getReplacement(), effectHere)};
  if (const auto* d = dyn_cast<CXXDefaultArgExpr>(e)) return Decided{expr(d->getExpr())};
  // STN-71: en klamrad lista som blir en std::initializer_list. Elementen
  // granskas som argument; lånemodellen följer den temporära arrayen.
  if (const auto* il = dyn_cast<CXXStdInitializerListExpr>(e)) {
    const auto* array = dyn_cast<InitListExpr>(il->getSubExpr()->IgnoreImplicit());
    if (array == nullptr || !array->getType()->isConstantArrayType())
      return Decided{"unsupported initializer_list backing array"};
    return Decided{args(array->inits())};
  }
  if (const auto* d = dyn_cast<CXXDefaultInitExpr>(e)) {
    // STN-66: en standardinitierare är en del av konstruktionen, som en
    // initierare i konstruktorn (`std::span<const char> v{t};` lånar ett
    // annat fält: en kopia lånar originalet, STN-92).
    if (staticStringInit(d->getExpr(), d->getField()->getType())) return Decided{std::nullopt};
    if (auto r = expr(d->getExpr())) return Decided{r};
    if (usesThisExceptInitialized(d->getExpr(), *cast<CXXRecordDecl>(d->getField()->getParent()), earlierFields(*d->getField())))  // STN-104
      return Decided{"initializer of field '" + d->getField()->getNameAsString() + "' uses *this"};
    return Decided{std::nullopt};
  }
  // Temporärer av värdetyp: destruktorn är trivial, implicit (medlemsvis)
  // eller del av en betrodd typ.
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return Decided{passOn(m->getSubExpr(), effectHere)};
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) return Decided{passOn(w->getSubExpr(), effectHere)};
  if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) {  // STN-68: temporären förstörs
    if (const CXXDestructorDecl* d = b->getTemporary()->getDestructor())
      if (auto r = recordUserCode(*d)) return Decided{r};
    return Decided{passOn(b->getSubExpr(), effectHere)};
  }
  return std::nullopt;
}

Reason Checker::exprMember(const MemberExpr* m, bool effectHere) {
  // `it->first`, `it->second`, `(*it).second` on a flat_map
  // iterator: its operator* gives a pair of references into the key and
  // value containers, and operator-> a proxy holding that pair. The
  // member is the element, as `it->second` on a std::map iterator: the
  // dereference is checked as a call on the iterator.
  if (const CXXOperatorCallExpr* deref = flatMapElementAccess(*m)) {
    auto parts = callParts(deref);
    if (!parts) return parts.error();
    return callWith(*parts, effectHere);
  }
  // STN-97: ett fält i temporären från det yttersta anropet
  // (`m.emplace(k, v).second`) läses efter att anropet körts en gång.
  if (effectHere && !m->isArrow() && isa<FieldDecl>(m->getMemberDecl()) && isTemporary(m->getBase()))
    return passOn(m->getBase(), effectHere);
  if (auto r = constPointerField(*m)) return r;  // STN-123
  return member(m);
}

// STN-269: the operations of a supported vector value: an element v[k],
// __builtin_shufflevector with constant lanes other than -1, and
// __builtin_convertvector. (The element-wise operators are those of the
// scalars; vectorCast takes the casts.)
Checker::ExprPart Checker::exprVector(const Expr* e) {
  if (const auto* a = dyn_cast<ArraySubscriptExpr>(e); a != nullptr && types_.isValueType(a->getBase()->getType()) &&
                                                       pork::vectorType(a->getBase()->getType()) != nullptr) {
    markRead(a->getBase());
    return Decided{all(expr(a->getBase()), expr(a->getIdx()))};
  }
  if (const auto* sv = dyn_cast<ShuffleVectorExpr>(e)) {
    // The two-operand form takes its lanes from a vector at run time.
    if (sv->getNumSubExprs() < 3)
      return Decided{std::string("__builtin_shufflevector with a vector of indices, which are not constants (STN-269)")};
    for (unsigned k = 2; k < sv->getNumSubExprs(); ++k) {
      std::optional<llvm::APSInt> lane = sv->getExpr(k)->getIntegerConstantExpr(types_.context());
      if (!lane) return Decided{std::string("__builtin_shufflevector with a lane that is not a constant")};
      if (lane->isNegative())
        return Decided{std::string("__builtin_shufflevector with lane -1, which leaves the lane undefined (STN-15)")};
    }
    return Decided{all(expr(sv->getExpr(0)), expr(sv->getExpr(1)))};
  }
  if (const auto* cv = dyn_cast<ConvertVectorExpr>(e)) return Decided{expr(cv->getSrcExpr())};
  return std::nullopt;
}

Checker::ExprPart Checker::exprSubscript(const Expr* e) {
  if (const auto* subscript = dyn_cast<ArraySubscriptExpr>(e))
    if (ownership_ && ownership_->owner()) {
      // The closed owner grammar has checked both the array site and index.
      const auto* base = dyn_cast<DeclRefExpr>(subscript->getBase()->IgnoreParenImpCasts());
      if (base && base->getDecl() == ownership_->owner())
        return Decided{all(expr(base), expr(subscript->getIdx()))};
    }
  if (const auto* subscript = dyn_cast<ArraySubscriptExpr>(e))
    if (const Expr* base = ownedArrayBase(*subscript)) return Decided{all(expr(base), expr(subscript->getIdx()))};
  // A table that never changes, read by index: a const array of value
  // types at namespace scope built by the library's code (`names[i]` with
  // `const std::string names[] = {...};`), or a string literal
  // (`"CDHS"[i]`). Its size is known; that the index is inside it is
  // Silver's, as for every array.
  if (const auto* subscript = dyn_cast<ArraySubscriptExpr>(e))
    if (const Expr* table = constTableBase(*subscript)) {
      if (isa<StringLiteral>(table)) return Decided{expr(subscript->getIdx())};
      return Decided{all(declRef(cast<DeclRefExpr>(table)), expr(subscript->getIdx()))};
    }
  // STN-173: `data_[i]` i en vytyps S-medlem; indexet är inom vyn
  // (antagandet `view U S`, som S:s förvillkor).
  if (const auto* subscript = dyn_cast<ArraySubscriptExpr>(e);
      subscript != nullptr && viewFieldStep(subscript->getBase(), subscript->getIdx()))
    return Decided{all(expr(subscript->getBase()), expr(subscript->getIdx()))};
  return std::nullopt;
}

Checker::ExprPart Checker::exprInitializer(const Expr* e) {
  // STN-260: `(struct S){...}`, a braced initializer of an unnamed object
  // of a struct of C, used as a value. Its address is rejected (UO_AddrOf).
  if (const auto* cl = dyn_cast<CompoundLiteralExpr>(e)) {
    QualType t = cl->getType();
    const RecordDecl* rd = t->getAsRecordDecl();
    if (rd == nullptr || isa<CXXRecordDecl>(rd) || rd->isUnion())
      return Decided{"compound literal of type " + types_.typeName(t) + " (STN-260: only of a struct of C)"};
    if (auto w = types_.whyNotValue(t)) return Decided{"compound literal of type " + types_.typeName(t) + *w};
    return Decided{expr(cl->getInitializer())};
  }
  if (const auto* il = dyn_cast<InitListExpr>(e)) {
    // Ett godkänt arrayfält (tomt skäl) avslutar inte granskningen av
    // resten av listan (granskning 2026-12-04, L1).
    for (const Expr* init : il->inits()) {
      if (auto r = arrayFieldInit(il, init)) {
        if (*r) return Decided{*r};
        continue;
      }
      if (auto r2 = expr(init)) return Decided{r2};
    }
    return Decided{std::nullopt};
  }
  if (const auto* pl = dyn_cast<CXXParenListInitExpr>(e)) {
    for (const Expr* init : pl->getInitExprs())
      if (auto r = expr(init)) return Decided{r};
    return Decided{std::nullopt};
  }
  return std::nullopt;
}

Reason Checker::exprConstruct(const CXXConstructExpr* ce, bool effectHere) {
  const CXXConstructorDecl* ctor = ce->getConstructor();
  // STN-21: `return r.error();`, `std::string s = c.get();`: en
  // kopia (T(const T&)) av hela uttrycket är ingen del av ett större
  // uttryck. Anropet körs klart först, kopieringen läser bara resultatet.
  if (effectHere && ce->getNumArgs() == 1 && ctor->isCopyConstructor() &&
      ctor->getParamDecl(0)->getType()->getPointeeType().isConstQualified())
    effectGranted_.insert(ce->getArg(0));
  if (auto r = viewCopy(*ce)) return r;  // STN-123
  if (isUninitializedConstruct(ce))
    return "default-initialized " + recordName(*ctor->getParent()) +
           " (fields not initialized)";
  if (ctor->isTrivial() || isMemberwiseCopy(*ctor)) {
    // STN-72: en implicit/defaulted kopiering kör fältens egna
    // kopieringsfunktioner (och std::optional<T>(const optional&) T:s).
    if (!ctor->isTrivial())
      if (auto r = recordUserCode(*ctor)) return r;
    for (const Expr* a : ce->arguments()) markRead(a);
    return args(ce->arguments());
  }
  // STN-17: en implicit standardkonstruktor i en systemheader (std::array
  // av en egen typ) standardinitierar delarna; obestämda skalärer i dem
  // underkänns som i egen kod.
  if (ctor->isDefaultConstructor() && !ctor->isUserProvided() && !ce->requiresZeroInitialization() &&
      pork::library::systemDeclaration(*ctor))
    if (auto r = systemUninitialized(*ctor->getParent())) return r;
  // Implicit standardkonstruktor i egen kod: fältinitierarna granskas.
  // I en systemheader (std::vector<T>{}) är den betrodd som andra medlemmar.
  if (ctor->isDefaultConstructor() && !ctor->isUserProvided() &&
      pork::library::projectDeclaration(*ctor)) {
    // STN-66/67: den implicita konstruktorn kör fältens och basernas egna
    // konstruktorer (`Outer o;` med ett fält vars standardkonstruktor är egen).
    // recordUserCode granskar också standardargumenten som den
    // implicita konstruktorn ger fältens och basernas konstruktorer
    // (`Setting(unsigned = current_setting)`, STN-30).
    if (auto r = recordUserCode(*ctor)) return r;
    return defaultInit(*ctor->getParent(), ce->requiresZeroInitialization());  // LocalCheck 5: A()
  }
  return callWith(CallParts{ctor, nullptr, false, Mode::value, argList(ce->arguments()), ce},
                  effectHere);
}

Reason Checker::exprUnary(const UnaryOperator* u) {
  switch (u->getOpcode()) {
    case UO_Plus: case UO_Minus: case UO_Not: case UO_LNot:
      return expr(u->getSubExpr());
    case UO_Deref:
      if (isa<CXXThisExpr>(stripNoOp(u->getSubExpr()))) return std::nullopt;  // *this
      // errno is a macro for an lvalue the library hands out per thread
      // (`*__errno_location()`): state outside the function.
      if (SourceLocation at = u->getBeginLoc(); at.isMacroID()) {
        const ASTContext& ctx = types_.context();
        if (Lexer::getImmediateMacroName(at, ctx.getSourceManager(), ctx.getLangOpts()) == "errno")
          return "uses errno, which is thread-local state outside the function (STN-22)";
      }
      // *p för en pekare (ett lånevärde): lånemodellen följer vad p pekar på.
      if (types_.isLoanValue(u->getSubExpr()->getType())) return expr(u->getSubExpr());
      return "unsupported unary operator: *";
    case UO_AddrOf:
      if (isa<CompoundLiteralExpr>(u->getSubExpr()->IgnoreParens()))
        return std::string("takes the address of a compound literal (STN-260: a compound literal is a value)");
      // &x: ett lån av x (lånemodellen). Inte av en temporär eller funktion.
      if (u->getSubExpr()->isGLValue() && types_.isLoanValue(u->getType())) return expr(u->getSubExpr());
      return "unsupported unary operator: &";
    case UO_PreInc: case UO_PreDec: case UO_PostInc: case UO_PostDec:
      return innerSideEffect(u, u->getSubExpr(), nullptr, UnaryOperator::getOpcodeStr(u->getOpcode()).str());
    default:
      return std::string("unsupported unary operator: ") +
             UnaryOperator::getOpcodeStr(u->getOpcode()).str();
  }
}

Reason Checker::exprBinary(const BinaryOperator* b) {
  if (b->isPtrMemOp()) return "unsupported binary operator: pointer-to-member";
  if (b->isAssignmentOp())  // =, +=, -= osv.: som sats (exprStmt), eller STN-20 andra stycket
    return innerSideEffect(b, b->getLHS(), b->getRHS(), b->getOpcodeStr().str());
  // STN-18/20: komma bara som kedja av satser (exprStmt), inte i ett uttryck.
  // Operanderna först: deras skäl (en sidoeffekt) säger mer.
  if (b->getOpcode() == BO_Comma) {
    if (auto r = all(expr(b->getLHS()), expr(b->getRHS()))) return r;
    // `(PORK_DEPENDS_RESULT(x), x)`: the requirement is not run (BRZ-4),
    // so only the right operand is evaluated.
    if (flowRequirement(b->getLHS()) != nullptr) return {};
    return std::string("comma operator inside an expression");
  }
  // STN-39, del c: `r.ptr - x.data()`, antalet tecken
  // som lästes. Att båda pekar in i samma objekt kräver lånemodellen (STN-136).
  if (b->getOpcode() == BO_Sub && b->getLHS()->getType()->isPointerType() &&
      b->getRHS()->getType()->isPointerType()) {
    auto boundary = [&](const Expr* x) {
      x = x->IgnoreParenImpCasts();
      const auto* xb = dyn_cast<BinaryOperator>(x);
      return charsResultPtr(x) || (xb != nullptr && endPointer(*xb)) || namedEndPointer(x);
    };
    if (boundary(b->getLHS()) || boundary(b->getRHS())) return all(expr(b->getLHS()), expr(b->getRHS()));
  }
  // STN-39: slutpekaren x.data() + x.size().
  if (endPointer(*b)) {
    if (auto r = boundaryUse(b, "the end pointer '" + sourceOf(b) + "'")) return r;
    return all(expr(b->getLHS()), expr(b->getRHS()));
  }
  // STN-39: a step of a std::array iterator by a constant from a position
  // Stone knows (`a.begin() + 5` of a std::array<int, 3>) that leaves
  // [0, N] is undefined whatever the elements are ([expr.add]/4). A step
  // by a value known at run time is Silver's question.
  if (b->isAdditiveOp() && b->getType()->isPointerType())
    if (auto r = stepOutOfStdArray(b)) return r;
  // Pekare: bara == och != (nullptr eller samma objekt). Aritmetik och
  // ordning (<, >) är inte lån utan adresser.
  if ((b->getLHS()->getType()->isPointerType() || b->getRHS()->getType()->isPointerType()) &&
      !b->isEqualityOp() && !positions_.steps.contains(b) &&
      !(b->isAdditiveOp() && b->getType()->isPointerType() &&
        iteratorStep(b->getLHS()->getType()->isPointerType() ? b->getLHS() : b->getRHS(),
                     b->getLHS()->getType()->isPointerType() ? b->getRHS() : b->getLHS()))) {
    if (b->isAdditiveOp() && b->getType()->isPointerType() &&
        array_positions::intoArray(b, types_.context()))
      return "pointer arithmetic or ordering: " + b->getOpcodeStr().str() + kArrayFormsHint;
    return "pointer arithmetic or ordering: " + b->getOpcodeStr().str();
  }
  // STN-106: `this != &o`, vakten i en godkänd flyttilldelning (formen
  // prövades med klassens typ). Annars är this inget uttryck i Stone.
  if (postFunction_ && thisReturn_) {
    const auto* p = postIdentityOperand(*b);
    const auto* method = dyn_cast<CXXMethodDecl>(postFunction_);
    if (p && (p == postResult_ || (method && method->isMoveAssignmentOperator() &&
                                  p == method->getParamDecl(0)))) return std::nullopt;
  }
  if (types_.owning().sanctioned(b))
    return expr(isa<CXXThisExpr>(b->getLHS()->IgnoreParenImpCasts()) ? b->getRHS() : b->getLHS());
  // STN-74: `it != v.end()` där iteratorn är en pekare (std::array): som
  // jämförelsen av iteratorklasser läser den bara v.
  if ((b->isEqualityOp() || positions_.loopConditions.contains(b)) &&
      b->getLHS()->getType()->isPointerType() && b->getRHS()->getType()->isPointerType())
    for (const Expr* side : {b->getLHS(), b->getRHS()})
      if (const Expr* call = iteratorSource(side)) readCalls_.insert(call);
  return all(expr(b->getLHS()), expr(b->getRHS()));
}

Checker::ExprPart Checker::exprPorkMacro(const Expr* e) {
  if (exceptionalExit(e)) return Decided{"PORK_THROWS_IF must come before all other statements"};
  if (proofCondition(e)) return Decided{"PORK_PROVED_FOR must come before all other statements"};
  if (preCondition(e) != nullptr) return Decided{"PORK_PRE must come before all other statements"};
  if (postCondition(e)) return Decided{"PORK_POST must come before all other statements"};
  if (unchangedValue(e) != nullptr) return Decided{"PORK_UNCHANGED must come before all other statements"};
  // SLV-125: a loop invariant reads its condition; Silver checks where it stands.
  if (const Expr* c = loopInvariant(e)) return Decided{expr(c)};
  // BRZ-4, BRZ-6: a misplaced requirement is not run and does not change
  // the Stone verdict; it does not hold, which Bronze reports.
  if (flowRequirement(e) != nullptr) return Decided{{}};
  return std::nullopt;
}

Checker::ExprPart Checker::exprClosureCall(const CXXOperatorCallExpr* oc, bool effectHere) {
  // STN-218: with an explicit object parameter the closure is that
  // parameter's argument, a copy for `this auto self`: the object is
  // the closure copied.
  const Expr* object = oc->getArg(0);
  const auto* callOp = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
  const bool explicitSelf = callOp != nullptr && callOp->isExplicitObjectMemberFunction();
  if (const auto* ce = dyn_cast<CXXConstructExpr>(object->IgnoreImplicit());
      explicitSelf && ce != nullptr && ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor())
    object = ce->getArg(0);
  if (const VarDecl* f = lambdaVar(object)) {
    // STN-202: a std::function that borrows calls the lambda it holds.
    const auto* op = functionLocals_.contains(f) ? lambdas_.at(f)->getCallOperator()
                                                 : dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
    if (op == nullptr) return Decided{"indirect lambda call"};
    std::vector<const Expr*> rest = argList(oc->arguments());
    rest.erase(rest.begin());
    if (explicitSelf) markRead(object);
    return Decided{lambdaCall(*op, *lambdas_.at(f), rest, effectHere, "lambda '" + f->getNameAsString() + "'")};
  }
  // a call through an object of value closure type (a parameter
  // of a function template, a returned lambda kept in a local): the body
  // as for a local lambda; the object is read.
  if (const CXXRecordDecl* rd = object->getType().getNonReferenceType()->getAsCXXRecordDecl();
      rd != nullptr && rd->isLambda() && immediateLambda(object) == nullptr &&
      (types_.valueClosure(*rd) || types_.borrowingClosure(*rd))) {
    const auto* op = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
    if (op == nullptr) return Decided{"indirect lambda call"};
    markRead(object);
    if (types_.valueClosure(*rd)) {
      if (auto r = expr(object)) return Decided{r};
    } else if (const auto* dr = dyn_cast<DeclRefExpr>(object->IgnoreParenImpCasts());
               dr == nullptr || !(isa<ParmVarDecl>(dr->getDecl()) ||
                                  returnedClosures_.contains(dyn_cast<VarDecl>(dr->getDecl())))) {
      return Decided{std::string("call of a lambda that captures by reference, other than through a parameter")};
    }
    const LambdaBody& body = lambdaBody(*op);
    if (body.reason) return Decided{"in the lambda: " + *body.reason};
    std::vector<const Expr*> rest = argList(oc->arguments());
    rest.erase(rest.begin());
    std::vector<Use> uses;
    const unsigned shift = op->isExplicitObjectMemberFunction() ? 1 : 0;  // STN-218: self
    for (unsigned i = 0; i < rest.size(); ++i) uses.push_back({rest[i], paramMode(*op, i + shift)});
    for (const Use& u : uses) {
      if (u.mode == Mode::mutRef) markWrite(u.e);
      else markRead(u.e);
    }
    if (auto r = args(rest)) return Decided{r};
    return Decided{checkUses(uses, effectHere, "the lambda")};
  }
  // STN-147: en lambda som anropas där den skapas (`[&v] { ... }()`):
  // fångsterna som för en lokal lambda, anropet som ett anrop av den.
  if (const LambdaExpr* le = immediateLambda(oc->getArg(0))) {
    const auto* op = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
    if (op == nullptr) return Decided{"indirect lambda call"};
    if (auto r = captures(*le, CaptureUse::immediate)) return Decided{r};
    std::vector<const Expr*> rest = argList(oc->arguments());
    rest.erase(rest.begin());
    return Decided{lambdaCall(*op, *le, rest, effectHere, "the immediately invoked lambda")};
  }
  return std::nullopt;
}

Checker::ExprPart Checker::exprCall(const Expr* e, bool effectHere) {
  if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && e->getStmtClass() == Stmt::CallExprClass &&
                                              c->getDirectCallee() != nullptr &&
                                              c->getDirectCallee()->getQualifiedNameAsString() == "std::visit")
    return Decided{visit(*c, effectHere)};
  if (const Expr* a = moveArg(e)) return Decided{movedFrom(e, a)};
  // STN-190: get() empties a std::future (valid() is false after it, and
  // another get() is undefined, [futures.unique.future]/3): like
  // std::move(f), f shall not be used after it until it is assigned again.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
      mc != nullptr && mc->getMethodDecl() != nullptr && mc->getMethodDecl()->getNameAsString() == "get" &&
      TypeRules::isFutureType(mc->getImplicitObjectArgument()->getType()))
    if (std::optional<Path> p = pathOf(mc->getImplicitObjectArgument())) {
      std::string moved = "std::move(" + p->text + ")";
      if (auto r = movedFrom(e, mc->getImplicitObjectArgument())) {
        std::string s = *r;
        for (std::size_t at; (at = s.find(moved)) != std::string::npos;) s.replace(at, moved.size(), p->text + ".get()");
        for (std::size_t at; (at = s.find("std::move")) != std::string::npos;) s.replace(at, 9, "get()");
        return Decided{s + " (STN-190)"};
      }
    }
  // a user-defined literal (`"abc"s`, `10ms`, `1.5_km`) is a call of
  // its literal operator, checked as one.
  if (isa<CXXMemberCallExpr, CXXOperatorCallExpr, UserDefinedLiteral>(e) ||
      e->getStmtClass() == Stmt::CallExprClass) {
    // Medlemsvis tilldelning (a = b för structar) är en sidoeffekt: bara
    // tillåten som egen sats (se exprStmt).
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e); oc != nullptr && isMemberwiseAssign(oc))
      return Decided{"side effect inside expression: ="};
    if (auto r = caughtWhat(e)) return Decided{*r};  // STN-175
    if (const auto* mc = dyn_cast<CallExpr>(e); mc != nullptr && byteFunction(*mc))
      return Decided{mc->getDirectCallee()->getName().str() +
             " other than as a whole expression statement (STN-17, " + mc->getDirectCallee()->getName().str() +
             " of a whole object)"};
    // STN-39: std::bit_cast<To>(from) bara där varje bitmönster är ett värde.
    if (const auto* bc = dyn_cast<CallExpr>(e); bc != nullptr && bc->getNumArgs() == 1 &&
                                                bc->getDirectCallee() != nullptr &&
                                                bc->getDirectCallee()->getQualifiedNameAsString() == "std::bit_cast" &&
                                                inSystemHeader(*bc->getDirectCallee()))
      if (auto r = punTypes(bc->getType(), bc->getArg(0)->getType(), "std::bit_cast")) return Decided{r};
    if (auto r = viewArguments(e)) return Decided{r};
    // STN-234: through a function pointer parameter whose targets are not known.
    if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && c->getStmtClass() == Stmt::CallExprClass)
      if (const VarDecl* p = pointerCalleeOf(*c); p != nullptr && openPointers_.contains(p))
        return Decided{openPointerCall(*c, *p, effectHere)};
    // STN-269: an intrinsic of clang's x86 headers that is a value
    // operation; its body is the header's, not judged here.
    if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && c->getStmtClass() == Stmt::CallExprClass)
      if (std::optional<Reason> r = intrinsicCall(*c, types_.context())) {
        if (auto mem = memoryIntrinsic(c->getDirectCallee()->getName())) return Decided{vectorAccess(*c, *mem, false)};
        if (*r) return Decided{*r};
        return Decided{args(c->arguments())};
      }
    auto parts = callParts(e);
    if (!parts) return Decided{parts.error()};
    return Decided{callWith(*parts, effectHere)};
  }
  return std::nullopt;
}

// STN-273: a load at a position in a buffer (stores are a later step).
// The buffer is read as b[k] is, and k too; the position's form and its
// cast to the intrinsic's pointer type are the rule's, not expressions of
// their own. The other arguments are values.
// STN-273: a load reads the buffer and k as `b[k]` does; a store, a
// statement of its own as memcpy into a buffer is (STN-255), writes its
// elements, which the loan model sees as `b[k] = v` (LoanChecker).
Reason Checker::vectorAccess(const CallExpr& c, const MemoryIntrinsic& m, bool statement) {
  std::string name = "'" + c.getDirectCallee()->getName().str() + "'";
  if (m.store && !statement)
    return "calls the intrinsic " + name + ", a store, inside an expression (a vector store is a statement of its own) "
           "(STN-273)";
  if (m.pointer >= c.getNumArgs()) return "calls the intrinsic " + name + " with too few arguments (STN-273)";
  auto place = vectorPlace(c.getArg(m.pointer), types_.context());
  if (!place) return "the pointer argument of " + name + " " + place.error() + " (STN-273)";
  if (m.store && place->constElements)
    return "the intrinsic " + name + " stores into a buffer whose elements are const (STN-273)";
  std::uint64_t size = static_cast<std::uint64_t>(types_.context().getTypeSizeInChars(place->element).getQuantity());
  if (size == 0 || m.bytes % size != 0)
    return "the intrinsic " + name + (m.store ? " writes " : " reads ") + std::to_string(m.bytes) +
           " bytes, not a whole number of elements of " + place->element.getAsString() + " (STN-273)";
  markRead(place->buffer);
  if (auto r = expr(place->buffer)) return r;
  if (place->offset != nullptr) {
    markRead(place->offset);
    if (auto r = expr(place->offset)) return r;
  }
  for (unsigned i = 0; i < c.getNumArgs(); ++i)
    if (i != m.pointer)
      if (auto r = expr(c.getArg(i))) return r;
  return {};
}

Reason Checker::exprNew(const CXXNewExpr* n) {
  if (!types_.owning().sanctioned(n) && !(ownership_ && ownership_->checked(n))) return std::string("new-expression outside the initializer of an owning field (STN-106)");
  if (n->getInitializer() == nullptr)
    return "new " + types_.typeName(n->getAllocatedType()) + " without an initializer (fields not initialized)";
  if (n->isArray() && n->getArraySize())
    if (auto r = expr(*n->getArraySize())) return r;
  if (auto r = recordCallee(*n->getOperatorNew())) return r;
  if (const FunctionDecl* d = n->getOperatorDelete())
    if (auto r = recordCallee(*d)) return r;
  // Empty braces on a scalar array have no user expressions to visit.
  if (n->isArray() && types_.owning().sanctioned(n)) return {};
  if (n->isArray() && ownership_ && ownership_->checked(n)) {
    if (n->getAllocatedType()->isArithmeticType()) return {};
    // Check both dependencies at acquisition. A failed constructor
    // destroys only the completed prefix, before any explicit delete[].
    if (const auto* list = dyn_cast<InitListExpr>(n->getInitializer())) {
      for (const Expr* item : list->inits())
        if (auto r = expr(item)) return r;
    } else {
      const auto* ctor = cast<CXXConstructExpr>(n->getInitializer());
      if (auto r = recordCallee(*ctor->getConstructor())) return r;
    }
    return destroyed(n->getAllocatedType());
  }
  return expr(n->getInitializer());
}

Reason Checker::exprDelete(const CXXDeleteExpr* d) {
  bool consumed = consumesOwner(*d, types_.owning());
  if (!consumed && !types_.owning().sanctioned(d) && !(ownership_ && ownership_->checked(d))) return std::string("delete-expression outside the destructor of an owning field (STN-106)");
  if (auto r = recordCallee(*d->getOperatorDelete())) return r;
  if (auto r = destroyed(d->getDestroyedType())) return r;
  if (consumed) return effectAllowed(d->getArgument());
  return expr(d->getArgument());
}

// Standardinitiering via implicit konstruktor: varje fält har en
// initierare (granskas som rent uttryck), är en klass med egen sådan
// initiering, eller en betrodd typ (systemheader).
// Använder uttrycket *this (fält, metoder, this), även via standardinitierare
// och standardargument?
bool Checker::usesThis(const Stmt* s) {
  if (s == nullptr || flowRequirement(s) != nullptr) return false;  // not run (BRZ-4)
  if (isa<CXXThisExpr>(s)) return true;
  if (const auto* d = dyn_cast<CXXDefaultInitExpr>(s)) return usesThis(d->getExpr());
  if (const auto* d = dyn_cast<CXXDefaultArgExpr>(s)) return usesThis(d->getExpr());
  for (const Stmt* c : s->children())
    if (usesThis(c)) return true;
  return false;
}

// STN-104: fälten i samma klass som deklareras före f, och därmed
// initieras före f ([class.base.init]: i deklarationsordning).
std::set<const FieldDecl*> Checker::earlierFields(const FieldDecl& f) {
  std::set<const FieldDecl*> out;
  for (const FieldDecl* g : f.getParent()->fields()) {
    if (g == &f) break;
    out.insert(g);
  }
  return out;
}

// STN-66 (c): som usesThis, men läsning av ett aritmetiskt fält eller
// enumfält i klassen `rd` som redan är initierat (`initialized`), via
// implicit this (`y(x + 1)`), räknas inte: det är en kopia av ett värde.
bool Checker::usesThisExceptInitialized(const Stmt* s, const CXXRecordDecl& rd,
                                      const std::set<const FieldDecl*>& initialized) {
  if (s == nullptr || flowRequirement(s) != nullptr) return false;  // not run (BRZ-4)
  if (const auto* c = dyn_cast<ImplicitCastExpr>(s); c != nullptr && c->getCastKind() == CK_LValueToRValue)
    if (const auto* m = dyn_cast<MemberExpr>(c->getSubExpr()->IgnoreParens()))
      if (const auto* t = dyn_cast<CXXThisExpr>(m->getBase()); t != nullptr && t->isImplicit())
        if (const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
            f != nullptr && f->getParent() == &rd && initialized.contains(f) &&
            (f->getType()->isArithmeticType() || f->getType()->isEnumeralType()))
          return false;
  if (isa<CXXThisExpr>(s)) return true;
  if (const auto* d = dyn_cast<CXXDefaultInitExpr>(s)) return usesThis(d->getExpr());
  if (const auto* d = dyn_cast<CXXDefaultArgExpr>(s)) return usesThis(d->getExpr());
  for (const Stmt* c : s->children())
    if (usesThisExceptInitialized(c, rd, initialized)) return true;
  return false;
}

// Bas- eller delegerande initierare: anropet till konstruktorn (STN-66).
// Inte via expr(): uttrycket har basens typ, som kan vara en objekttyp.
Reason Checker::constructorCall(const CXXConstructExpr& ce) {
  const CXXConstructorDecl* ctor = ce.getConstructor();
  if (auto r = viewCopy(ce)) return r;  // STN-123
  if (ctor->isTrivial()) return args(ce.arguments());
  if (ctor->isDefaultConstructor() && !ctor->isUserProvided() &&
      pork::library::projectDeclaration(*ctor)) {
    if (auto r = recordUserCode(*ctor)) return r;  // STN-66/67, som ovan
    return defaultInit(*ctor->getParent(), ce.requiresZeroInitialization());  // LocalCheck 5: A()
  }
  return callWith(CallParts{ctor, nullptr, false, Mode::value, argList(ce.arguments()), &ce}, true);
}

// STN-17: lämnar standardinitiering av en typ från en systemheader något
// obestämt? Inte med en egen standardkonstruktor (betrodd std-kod: vector,
// string, pair). Ett aggregat (std::array, std::div_t, std::timespec)
// granskas del för del: en standardinitierare räknas, en egen typ som del
// granskas som egen kod (defaultInit), en skalär utan initierare är obestämd.
Reason Checker::systemUninitialized(const CXXRecordDecl& rd) {
  for (const CXXConstructorDecl* ctor : rd.ctors())
    if (ctor->isDefaultConstructor() && ctor->isUserProvided()) return std::nullopt;
  std::string name = types_.typeName(rd.getASTContext().getCanonicalTagType(&rd));
  if (rd.isUnion()) return "default-initialized " + name + " (a union)";
  for (const CXXBaseSpecifier& b : rd.bases()) {
    const CXXRecordDecl* brd = b.getType()->getAsCXXRecordDecl();
    if (brd == nullptr) return "default-initialized " + name + " (fields not initialized)";
    if (auto r = partUninitialized(*brd)) return r;
  }
  for (const FieldDecl* f : rd.fields()) {
    if (f->hasInClassInitializer()) continue;
    const CXXRecordDecl* frd = f->getType()->getBaseElementTypeUnsafe()->getAsCXXRecordDecl();
    if (frd == nullptr || f->getType()->isReferenceType())
      return "default-initialized " + name + " (fields not initialized)";
    if (auto r = partUninitialized(*frd)) return r;
  }
  return std::nullopt;
}

Reason Checker::partUninitialized(const CXXRecordDecl& part) {
  if (!part.hasDefinition()) return "default-initialized " + recordName(part) + " (no definition)";
  const CXXRecordDecl& d = *part.getDefinition();
  if (pork::library::systemDeclaration(d)) return systemUninitialized(d);
  for (const CXXConstructorDecl* ctor : d.ctors())
    if (ctor->isDefaultConstructor() && ctor->isUserProvided()) return std::nullopt;  // granskas i sin kropp
  if (d.hasTrivialDefaultConstructor()) {
    if (!hasFields(d.getASTContext().getCanonicalTagType(&d))) return std::nullopt;
    return "default-initialized " + recordName(d) + " (fields not initialized)";
  }
  return defaultInit(d);
}

// En implicit standardkonstruktor: varje delobjekt (baser och fält, F1 i
// den adversariella granskningen) ska få ett värde.
// `zeroed`: objektet värdeinitieras ([dcl.init.general]: nollställs före den
// implicita konstruktorn), så ett fält utan initierare har ett värde.
Reason Checker::defaultInit(const CXXRecordDecl& rd, bool zeroed) {
  std::map<const CXXRecordDecl*, Reason> done;
  return defaultInit(rd, zeroed, done);
}

// done: the classes already judged in this object, so a class that is a
// subobject many times is judged once (in the same place, the same answer).
Reason Checker::defaultInit(const CXXRecordDecl& rd, bool zeroed, std::map<const CXXRecordDecl*, Reason>& done) {
  if (auto it = done.find(&rd); it != done.end()) return it->second;
  Reason out = subobjectsInit(rd, zeroed, done);
  done.emplace(&rd, out);
  return out;
}

Reason Checker::subobjectsInit(const CXXRecordDecl& rd, bool zeroed, std::map<const CXXRecordDecl*, Reason>& done) {
  for (const Subobject& o : subobjects(rd)) {
    std::string what = o.field != nullptr ? "field '" + o.field->getNameAsString() + "'"
                                           : "base " + types_.typeName(o.type());
    if (o.field != nullptr && o.field->hasInClassInitializer()) {
      const Expr* init = o.field->getInClassInitializer();
      if (types_.isOwnedArray(o.field->getType())) {
        if (usesThis(init)) return "initializer of " + what + " uses *this";
        if (auto r = arrayElements(init)) return r;
      } else if (staticStringInit(init, o.field->getType())) {
        continue;
      } else if (auto r = expr(init)) {
        return r;
      }
      if (usesThisExceptInitialized(init, rd, earlierFields(*o.field)))  // STN-104
        return "initializer of " + what + " uses *this";
      continue;
    }
    // STN-75: ett arrayfält utan initierare initieras element för element,
    // som ett fält av elementtypen.
    const CXXRecordDecl* sub = o.type()->getBaseElementTypeUnsafe()->getAsCXXRecordDecl();
    if (sub != nullptr && pork::library::systemDeclaration(*sub)) {
      // En std-typ initierar sig själv bara med en egen standardkonstruktor
      // (vector, string, pair). Aggregat (std::array, std::div_t) granskas
      // genom sina delar.
      if (!zeroed && partUninitialized(*sub)) return what + " of " + recordName(rd) + " is not initialized";
      continue;
    }
    if (sub != nullptr && sub->hasDefinition() && !sub->hasTrivialDefaultConstructor()) {
      // LocalCheck 4 (granskning 2026-12-04): en egen standardkonstruktor
      // granskas i sin kropp (STN-66), anropet registreras (recordUserCode).
      bool own = std::ranges::any_of(sub->getDefinition()->ctors(), [](const CXXConstructorDecl* c) {
        return c->isDefaultConstructor() && c->isUserProvided();
      });
      if (!own)
        if (auto r = defaultInit(*sub->getDefinition(), zeroed, done)) return r;
      continue;
    }
    if (sub != nullptr && !hasFields(o.type())) continue;  // tom: inget att initiera
    if (zeroed) continue;
    return what + " of " + recordName(rd) + " is not initialized";
  }
  return std::nullopt;
}

// Objektets läge i ett metodanrop. En icke-const metod i en systemheader
// som summaries/std.txt säger bara läser (reads/access), och vars resultat
// bara läses, räknas som const: `*o + 1`, `v[i].x` där `o`/`v` inte är const
// (STN-37). Inte för att det finns en const-överlagring: det vore en gissning.
Checker::Mode Checker::objectMode(const CXXMethodDecl& md, const Expr* call) const {
  if (md.isConst()) return Mode::constRef;
  return readCalls_.contains(call) ? Mode::constRef : Mode::mutRef;
}

// Accessor: anrop till en instansmetod i en systemheader som är const eller
// som std.txt säger bara läser, och returnerar en referens eller (operator->) en pekare
// in i objektet: v[i], v.at(i), *o, o.value(), o->. Objektet, annars nullptr.
const Expr* Checker::accessorObject(const Expr* e) const {
  e = stripNoOp(e);
  const CXXMethodDecl* md = nullptr;
  const Expr* object = nullptr;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
    md = mc->getMethodDecl();
    object = mc->getImplicitObjectArgument();
  } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e)) {
    md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
    if (md != nullptr && oc->getNumArgs() > 0) object = oc->getArg(0);
  } else if (const auto* fc = dyn_cast<CallExpr>(e); fc != nullptr && fc->getNumArgs() == 1) {
    // std::get<I>(t) ([tuple.elem], [variant.get]): ett fritt std-anrop som
    // ger T& in i sitt enda argument, med access i std.txt, som t.first.
    const FunctionDecl* fd = fc->getDirectCallee();
    if (fd == nullptr || isa<CXXMethodDecl>(fd) || !fd->getReturnType()->isLValueReferenceType()) return nullptr;
    if (pork::library::projectDeclaration(*fd)) return nullptr;
    if (!fc->getArg(0)->isLValue() || !types_.libraryReads(*fd)) return nullptr;
    return fc->getArg(0);
  }
  if (md == nullptr || !objectMember(md) || object == nullptr) return nullptr;
  QualType rt = md->getReturnType();
  if (!rt->isLValueReferenceType() && !(md->getOverloadedOperator() == OO_Arrow && rt->isPointerType()) &&
      !isVectorBoolProxyAccessor(*md))  // v[i] på vector<bool>: proxyn räknas som elementet
    return nullptr;
  if (pork::library::projectDeclaration(*md)) return nullptr;
  if (!md->isConst() && !types_.libraryReads(*md)) return nullptr;
  return sharedOwnerObject(object);
}

// Text för en accessor-väg i meddelanden: "v[...]", "*o", "o.value()".
std::string Checker::exprText(const Expr* e, const std::string& object) {
  e = stripNoOp(e);
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e)) {
    if (oc->getOperator() == OO_Subscript) return object + "[...]";
    if (oc->getOperator() == OO_Star) return "*" + object;
  }
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e))
    return object + "." + mc->getMethodDecl()->getNameAsString() + "(...)";
  if (const auto* fc = dyn_cast<CallExpr>(e); fc != nullptr && fc->getDirectCallee() != nullptr)
    return fc->getDirectCallee()->getQualifiedNameAsString() + "(" + object + ")";
  return object;
}

// `*it`/`it->` (iteratorklass eller pekare) där it är ett anrop som
// iteratorSource godtar: anropet, annars nullptr.
const Expr* Checker::dereferencedIteratorSource(const Expr* e) const {
  const Expr* operand = nullptr;
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
      oc != nullptr && (oc->getOperator() == OO_Star || oc->getOperator() == OO_Arrow) && oc->getNumArgs() == 1 &&
      oc->getDirectCallee() != nullptr && inSystemHeader(*oc->getDirectCallee()))
    operand = oc->getArg(0);
  else if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_Deref)
    operand = u->getSubExpr();
  if (operand == nullptr) return nullptr;
  const Expr* source = iteratorSource(operand);
  return source != nullptr && isa<CXXMemberCallExpr>(source) ? source : nullptr;
}

// Roten i a.b[i].c / o->f / *o: accessor-anropet, eller nullptr.
const Expr* Checker::accessorRoot(const Expr* e) const {
  while (true) {
    e = stripNoOp(e);
    // `*c.begin()`, `c.find(k)->second`: avreferering av en iterator direkt
    // ur ett icke-const std-anrop som std.txt säger bara läser (access).
    // Anropet ändrar inte c; att iteratorn är giltig avgör lånemodellen.
    if (const Expr* source = dereferencedIteratorSource(e)) return source;
    if (accessorObject(e) != nullptr) return e;
    // `it->second` on a flat_map iterator: its operator-> or
    // operator*, as on a std::map iterator.
    if (const auto* m = dyn_cast<MemberExpr>(e))
      if (const CXXOperatorCallExpr* deref = flatMapElementAccess(*m)) {
        if (const Expr* source = dereferencedIteratorSource(deref)) return source;
        return deref;
      }
    if (const auto* m = dyn_cast<MemberExpr>(e)) {
      e = m->getBase();
      continue;
    }
    // STN-2: a base is part of the object; a method of a base class
    // called through `o->` or `*o` reaches the same accessor.
    if (const auto* c = dyn_cast<ImplicitCastExpr>(e);
        c != nullptr && (c->getCastKind() == CK_UncheckedDerivedToBase || c->getCastKind() == CK_DerivedToBase)) {
      e = c->getSubExpr();
      continue;
    }
    // STN-75: v[k].data[i] är en del av elementet v[k], som v[k].n.
    if (const auto* s = dyn_cast<ArraySubscriptExpr>(e))
      if (const Expr* base = ownedArrayBase(*s)) {
        e = base;
        continue;
      }
    if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_LValueToRValue) {
      e = c->getSubExpr();
      continue;
    }
    return nullptr;
  }
}

// `e` läses (lvalue -> rvalue, kopia, const&-argument): ett accessor-anrop
// i roten räknas som const (se objectMode).
void Checker::markRead(const Expr* e) {
  // STN-37: `c ? *o : o.error()` with two lvalues is an lvalue read as a
  // whole: each branch is read.
  for (const Expr* x = e;;) {
    x = stripNoOp(x);
    if (const auto* c = dyn_cast<ImplicitCastExpr>(x); c != nullptr && c->getCastKind() == CK_LValueToRValue) {
      x = c->getSubExpr();
      continue;
    }
    if (const auto* c = dyn_cast<ConditionalOperator>(x); c != nullptr && c->isGLValue()) {
      markRead(c->getTrueExpr());
      markRead(c->getFalseExpr());
      return;
    }
    break;
  }
  if (const Expr* root = accessorRoot(e)) readCalls_.insert(stripNoOp(root));
}

bool Checker::removesConst(const CastExpr& c) {
  QualType from = c.getSubExpr()->getType(), to = c.getType();
  if (c.getSubExpr()->isGLValue() && c.isGLValue())  // (int&)x: objektets egen typ
    return from.isConstQualified() && !to.isConstQualified();
  for (;;) {  // every pointer level: the type ends
    const auto* fp = from->getAs<PointerType>();
    const auto* tp = to->getAs<PointerType>();
    if (fp == nullptr || tp == nullptr) return false;
    from = fp->getPointeeType();
    to = tp->getPointeeType();
    if (from.isConstQualified() && !to.isConstQualified()) return true;
  }
  return false;
}

// dynamic_cast<T*>(p) gives null when the dynamic type does not fit
// (null is a value, followed by STN-89), and the result borrows p's object;
// dynamic_cast<T&>(r) throws std::bad_cast then, an assumption Silver
// proves (SLV-43), like a throw. [class.cdtor]/6: in a constructor or
// destructor of C, the object under construction may be the operand, and
// an operand whose static type is not C or a base of C is undefined.
Reason Checker::dynamicCast(const CXXDynamicCastExpr& dc) {
  QualType to = dc.getTypeAsWritten();  // dynamic_cast<void*>: no loan value, rejected as such
  const ASTContext& ctx = types_.context();
  const FunctionDecl* fn = nullptr;
  DynTypedNodeList parents = const_cast<ASTContext&>(ctx).getParents(dc);
  // The whole way up: the parents end at the translation unit.
  while (!parents.empty() && fn == nullptr) {
    if (const auto* f = parents[0].get<FunctionDecl>()) fn = f;
    else if (const auto* l = parents[0].get<LambdaExpr>()) fn = l->getCallOperator();
    else parents = const_cast<ASTContext&>(ctx).getParents(parents[0]);
  }
  if (isa_and_nonnull<CXXConstructorDecl, CXXDestructorDecl>(fn)) {
    const CXXRecordDecl* cls = cast<CXXMethodDecl>(fn)->getParent();
    QualType from = dc.getSubExpr()->getType();
    if (from->isPointerType()) from = from->getPointeeType();
    const CXXRecordDecl* op = from->getAsCXXRecordDecl();
    if (op == nullptr || cls == nullptr ||
        (op->getCanonicalDecl() != cls->getCanonicalDecl() && !cls->isDerivedFrom(op)))
      return "dynamic_cast in a constructor or destructor of " + cls->getNameAsString() +
             " of an operand of type " + types_.typeName(from.getUnqualifiedType()) +
             ", which is not that class or a base: undefined while the object is constructed or destroyed "
             "([class.cdtor]/6)";
  }
  if (to->isReferenceType())
    callees_.emplace("throws:std::bad_cast", Callee{"std::bad_cast", "throws std::bad_cast", true, ""});
  return std::nullopt;
}

// Ett värde utan adresser: inga referenser eller pekare, inte heller i fält,
// baser eller element. En konstant som håller en adress ändras aldrig själv,
// men det den pekar på kan vara en föränderlig global (STN-22).
bool Checker::holdsNoAddress(QualType t) {
  t = t.getCanonicalType();
  if (t->isReferenceType() || t->isAnyPointerType() || t->isMemberPointerType()) return false;
  if (const auto* at = dyn_cast<ArrayType>(t.getTypePtr())) return holdsNoAddress(at->getElementType());
  const auto* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr) return true;
  if (!rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  for (const CXXBaseSpecifier& b : rd->bases())
    if (!holdsNoAddress(b.getType())) return false;
  for (const FieldDecl* f : rd->fields())
    if (!holdsNoAddress(f->getType())) return false;
  return true;
}

// STN-172: startvärdet för ett `const char*`-fält (medlems-
// initierare eller standardvärde) får vara en strängliteral, eller en
// `constexpr const char* const` som är en literal eller nullptr. Pekaren
// lånar statiskt minne som aldrig ändras; inget annat sammanhang.
bool Checker::staticStringInit(const Expr* e, QualType field) {
  if (stringLiteralArg(e, field) != nullptr) return true;
  if (!isConstCharPointer(field)) return false;
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* vd = dr == nullptr ? nullptr : dyn_cast<VarDecl>(dr->getDecl());
  return vd != nullptr && staticStringConstant(*vd);
}

// A const variable of a value type (std::string, std::vector, std::map,
// ...) with static storage whose initializer runs code, but only the
// library's (constructors, literals; no function of the program's own):
// `const std::string whitespace = " \t";`. It never changes. At namespace
// scope it is initialized before main starts; a read during the dynamic
// initialization of another variable in another translation unit could
// come first, which the analysis cannot see: the caller gets the
// assumption "initialized global" (declRef). A static local is
// initialized on first use, once (staticLocal).
bool Checker::dynamicConstGlobal(const VarDecl& vd) const {
  if (vd.hasLocalStorage() || vd.isStaticLocal() || vd.getTLSKind() != VarDecl::TLS_None) return false;
  if (pork::library::systemDeclaration(vd)) return false;
  return libraryInitializedConstant(vd);
}

bool Checker::libraryInitializedConstant(const VarDecl& vd) const {
  QualType t = vd.getType();
  // A table of them (`const std::string names[] = {...};`): every element
  // is one, read by index (constTableSubscript).
  if (const auto* at = vd.getASTContext().getAsConstantArrayType(t)) {
    t = vd.getASTContext().getBaseElementType(at->getElementType());
    if (!vd.getASTContext().getBaseElementType(vd.getType()).isConstQualified()) return false;
  }
  if (t->isReferenceType() || !t.isConstQualified() || !types_.isValueType(t)) return false;
  const VarDecl* def = nullptr;
  const Expr* init = vd.getAnyInitializer(def);
  if (init == nullptr) return false;
  const auto inLibrary = [&](const FunctionDecl* fd) {
    return fd != nullptr && pork::library::systemDeclaration(*fd);
  };
  std::set<const VarDecl*> scanned;
  bool ok = true;
  std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
    if (s == nullptr || !ok) return;
    // A parameter, a local or *this in the initializer of a static local:
    // the value of the first call, kept for every later one (hidden state).
    if (isa<LambdaExpr, CXXNewExpr, CXXThrowExpr, StmtExpr, CXXThisExpr>(s)) ok = false;
    if (const auto* c = dyn_cast<CallExpr>(s)) ok &= inLibrary(c->getDirectCallee());
    if (const auto* c = dyn_cast<CXXConstructExpr>(s)) ok &= inLibrary(c->getConstructor());
    if (const auto* dr = dyn_cast<DeclRefExpr>(s)) {
      // The library may call a function passed to it, as in std::invoke(make).
      if (const auto* f = dyn_cast<FunctionDecl>(dr->getDecl())) ok &= inLibrary(f);
      if (const auto* v = dyn_cast<VarDecl>(dr->getDecl())) {
        if (!v->isConstexpr())
          ok = false;  // another global (its order is not known), or a parameter or local
        else if (!v->getType()->isArithmeticType() && !v->getType()->isEnumeralType() &&
                 scanned.insert(v->getCanonicalDecl()).second) {
          // A constexpr alias can hide the callback, even through other aliases.
          if (const Expr* value = v->getAnyInitializer())
            scan(value);
          else
            ok = false;
        }
      }
    }
    for (const Stmt* k : s->children()) scan(k);
  };
  scan(init);
  return ok;
}

bool Checker::lockedStatic(const VarDecl& vd) const { return lockedStaticObject(vd); }

namespace {

// A class (no union) with no state: no non-static data member, no virtual
// function or base, no static data member, in it or in any base.
// CXXRecordDecl::isEmpty is about layout: it also holds for a class whose
// only field is an empty [[no_unique_address]] member, so the fields are
// checked by name too.
bool statelessClass(QualType t) {
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || rd->isUnion() || !rd->hasDefinition() || !rd->isEmpty() || !rd->field_empty())
    return false;
  for (const Decl* d : rd->decls())
    if (const auto* v = dyn_cast<VarDecl>(d); (v != nullptr && v->isStaticDataMember()) || isa<VarTemplateDecl>(d))
      return false;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (!statelessClass(b.getType())) return false;
  return true;
}

}  // namespace

Reason Checker::staticVariable(const VarDecl& vd) const {
  if (vd.hasLocalStorage()) return std::nullopt;
  if (lockedStatic(vd)) return std::nullopt;
  if (!holdsNoAddress(vd.getType())) {
    // STN-22: every address in the value points into a string literal.
    if (literalViewConstant(vd)) return std::nullopt;
    return "uses variable '" + vd.getQualifiedNameAsString() + "' with static storage";
  }
  if (vd.isConstexpr()) return std::nullopt;  // kompileringstidskonstant
  // STN-22: an object of a class with no state (a captureless lambda's
  // closure type, std::placeholders::_1) that runs no code at start
  // (`auto twice = [](int x) { ... };`). Reading it reads nothing, and
  // assigning it changes nothing, const or not; its member functions are
  // checked where they are called, as for a constexpr one.
  if (statelessClass(vd.getType()) && !vd.getType().isVolatileQualified()) {
    if (vd.hasConstantInitialization()) return std::nullopt;
    // A library declaration without a visible definition (libstdc++'s
    // `extern const _Placeholder<1> _1;`): a trivial default constructor
    // runs no code either.
    const CXXRecordDecl* rd = vd.getType()->getAsCXXRecordDecl();
    if (pork::library::systemDeclaration(vd) && vd.getType().isConstQualified() && vd.getAnyInitializer() == nullptr &&
        rd->hasTrivialDefaultConstructor())
      return std::nullopt;
  }
  // `static const size_type npos = -1;` (std::string::npos): const och
  // konstant initierad, alltså en kompileringstidskonstant.
  // En out-of-line-definition kan sakna initierare även när den
  // tidigare deklarationen i klassen har en (t.ex. libstdc++:s npos).
  const VarDecl* init = nullptr;
  if (vd.getType().isConstQualified() && vd.getAnyInitializer(init) != nullptr &&
      init->isUsableInConstantExpressions(vd.getASTContext()) && init->evaluateValue() != nullptr)
    return std::nullopt;
  // STN-75: `const int table[] = {...};` är en const-array med konstant
  // initiering (ingen kod vid start) som aldrig ändras.
  if (vd.getType()->isConstantArrayType() && vd.getType().isConstant(vd.getASTContext()) &&
      vd.getAnyInitializer(init) != nullptr && init->hasConstantInitialization())
    return std::nullopt;
  return "uses variable '" + vd.getQualifiedNameAsString() + "' with static storage";
}

Reason Checker::declRef(const DeclRefExpr* dr) {
  const ValueDecl* d = dr->getDecl();
  if (isa<ParmVarDecl>(d)) return std::nullopt;  // typen kollad på funktionsnivå
  if (isa<EnumConstantDecl>(d)) return std::nullopt;
  if (const auto* binding = dyn_cast<BindingDecl>(d); binding != nullptr && bindingPaths_.contains(binding))
    return std::nullopt;
  if (const auto* vd = dyn_cast<VarDecl>(d)) {
    if (vd == initializing_)
      return "local variable '" + vd->getNameAsString() + "' is used in its own initializer";
    if (constantStatics_.contains(vd)) return std::nullopt;  // STN-99
    if (lockedStatic(*vd)) {
      // A static local is named with its function: `Registry::instance()::r`.
      std::string name = vd->getQualifiedNameAsString();
      if (const auto* in = dyn_cast<FunctionDecl>(vd->getDeclContext()); vd->isStaticLocal() && in != nullptr)
        name = in->getQualifiedNameAsString() + "()::" + vd->getNameAsString();
      callees_.emplace(std::string(kSharedStatePrefix) + name,
                       Callee{name, "shared state " + name + (destroyedAtExit(*vd) ? " until it is destroyed at program exit" : ""),
                              true, ""});
      return std::nullopt;
    }
    Reason r = staticVariable(*vd);
    if (r && dynamicConstGlobal(*vd)) {
      callees_.emplace("global:" + vd->getQualifiedNameAsString(),
                       Callee{vd->getQualifiedNameAsString(), "initialized global " + vd->getQualifiedNameAsString(),
                              true, ""});
      return std::nullopt;
    }
    return r;
  }
  return "unsupported reference to " + d->getQualifiedNameAsString() + " (" +
         d->getDeclKindName() + ")";
}

// En metod på en std-typ märkt [[gsl::Pointer]], eller en fri std-operator
// vars parametrar alla är sådana (iteratorjämförelser).
bool Checker::stdLoanOperation(const FunctionDecl& fd) {
  if (pork::library::projectDeclaration(fd)) return false;
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd); md != nullptr && objectMember(md))
    return TypeRules::isGslPointerRecord(*md->getParent());
  if (fd.getOverloadedOperator() == OO_None || fd.getNumParams() == 0) return false;
  for (const ParmVarDecl* p : fd.parameters()) {
    const CXXRecordDecl* rd = p->getType().getNonReferenceType()->getAsCXXRecordDecl();
    if (rd == nullptr || !TypeRules::isGslPointerRecord(*rd)) return false;
  }
  return true;
}

// Objektet i a.f / this->f / a.m(). `this` godtas: methodReason har redan
// krävt att klassen är en värdetyp.
Reason Checker::object(const Expr* base, bool arrow) {
  if (isa<CXXThisExpr>(base->IgnoreParenImpCasts())) return std::nullopt;
  if (arrow && types_.isLoanValue(base->getType())) return expr(base);  // p->f för en pekare
  if (arrow) {
    // o->f med en betrodd operator-> är (*o).f: anropet granskas som läsning.
    const Expr* call = stripNoOp(base);
    if (accessorObject(call) == nullptr) return "member access through pointer";
    readCalls_.insert(call);
    auto parts = callParts(call);
    if (!parts) return parts.error();
    return callWith(*parts, false);
  }
  return expr(base);
}

Reason Checker::member(const MemberExpr* m) {
  if (timeFields_.contains(m)) return std::nullopt;
  const ValueDecl* d = m->getMemberDecl();
  if (const auto* vd = dyn_cast<VarDecl>(d))  // statisk datamedlem
    return all(object(m->getBase(), m->isArrow()), staticVariable(*vd));
  if (!isa<FieldDecl>(d))
    return "unsupported member access: " + d->getQualifiedNameAsString();
  return object(m->getBase(), m->isArrow());
}

// Ett dispatchande anrop (virtuellt, inte avvirtualiserat) kan nå vilken
// override som helst, även utanför de analyserade källorna. Det registreras
// under en egen nyckel ("dispatch:" + usr) som aldrig har en definition, och
// betros: anroparen får antagandet "dispatch I::f".
// STN-128: deklarerad i projektet, inte i en systemheader.
// Implicita deklarationer (den globala `operator delete`) har ingen plats.
bool Checker::inProject(const FunctionDecl& f) const {
  if (f.getCanonicalDecl()->getLocation().isInvalid() || f.isImplicit()) return false;
  return pork::library::projectDeclaration(*f.getCanonicalDecl());
}

// STN-174: ett std::filesystem-anrop som frågar eller ändrar filsystemet:
// en fri funktion med en path-parameter (utom operatorer, swap, hash_value),
// medlemmar i katalogiteratorerna och directory_entry:s frågor.
bool Checker::touchesFilesystem(const FunctionDecl& f) {
  if (pork::library::projectDeclaration(f)) return false;
  std::string q = f.getQualifiedNameAsString();
  if (!q.starts_with("std::filesystem::")) return false;
  if (const auto* md = dyn_cast<CXXMethodDecl>(&f)) {
    std::string cls = md->getParent()->getNameAsString();
    if (cls == "directory_iterator" || cls == "recursive_directory_iterator")
      return !isa<CXXDestructorDecl>(md) && !(isa<CXXConstructorDecl>(md) && md->getNumParams() == 0);
    if (cls == "directory_entry") {
      std::string n = md->getNameAsString();
      return !isa<CXXDestructorDecl>(md) && !isa<CXXConversionDecl>(md) && n != "path" &&
             !md->isOverloadedOperator() && !(isa<CXXConstructorDecl>(md) && md->getNumParams() != 1);
    }
    return false;
  }
  if (f.isOverloadedOperator()) return false;
  std::string n = f.getNameAsString();
  if (n == "swap" || n == "hash_value" || n == "u8path" || n == "begin" || n == "end") return false;
  for (const ParmVarDecl* p : f.parameters())
    if (const CXXRecordDecl* rd = p->getType().getNonReferenceType()->getAsCXXRecordDecl();
        rd != nullptr && rd->getNameAsString() == "path")
      return true;
  return false;
}

// STN-174: std-anrop som kör en virtuell metod i std::error_category:
// message() och category() på error_code/error_condition, och jämförelser
// där en error_condition ingår (`ec == std::errc::...`). Ger kategorins
// virtuella metoder; tomt för allt annat (value(), operator bool, ==
// mellan två error_code).
std::vector<const CXXMethodDecl*> Checker::errorCategoryCalls(const FunctionDecl& f) {
  if (pork::library::projectDeclaration(f)) return {};
  auto isRec = [](QualType t, const char* name) {
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    return rd != nullptr && rd->getQualifiedNameAsString() == name;
  };
  const CXXRecordDecl* holder = nullptr;  // error_code eller error_condition
  if (const auto* md = dyn_cast<CXXMethodDecl>(&f)) {
    std::string cls = md->getParent()->getQualifiedNameAsString(), n = md->getNameAsString();
    if ((cls == "std::error_code" || cls == "std::error_condition") &&
        (n == "message" || n == "category" || n == "default_error_condition"))
      holder = md->getParent();
  } else if (f.isOverloadedOperator() && f.getNumParams() == 2) {
    bool condition = false;
    for (const ParmVarDecl* p : f.parameters()) condition = condition || isRec(p->getType(), "std::error_condition");
    if (condition)
      for (const ParmVarDecl* p : f.parameters())
        if (const CXXRecordDecl* rd = p->getType().getNonReferenceType()->getAsCXXRecordDecl();
            rd != nullptr && (isRec(p->getType(), "std::error_code") || isRec(p->getType(), "std::error_condition")))
          holder = rd;
  }
  if (holder == nullptr) return {};
  const CXXRecordDecl* category = nullptr;
  for (const CXXMethodDecl* m : holder->methods())
    if (m->getNameAsString() == "category")
      category = m->getReturnType().getNonReferenceType()->getAsCXXRecordDecl();
  if (category == nullptr || category->getDefinition() == nullptr) return {};
  std::vector<const CXXMethodDecl*> out;
  for (const CXXMethodDecl* m : category->getDefinition()->methods())
    if (m->isVirtual() && !isa<CXXDestructorDecl>(m)) out.push_back(m);
  return out;
}

// [rand.device]: std::random_device as std declares it.
bool randomDevice(QualType t) {
  return !t.isNull() && randomDevice(t->getAsCXXRecordDecl());
}

bool randomDevice(const CXXRecordDecl* rd) {
  return rd != nullptr && rd->getQualifiedNameAsString() == "std::random_device" &&
         pork::library::systemDeclaration(*rd);
}

void Checker::randomDeviceInput() {
  callees_.emplace("input:std::random_device",
                   Callee{"std::random_device", "input std::random_device", true, ""});
}

// STN-261: `&P::k`, a pointer to a data member k of arithmetic or enum
// type, as the projection argument of a std::ranges algorithm
// (`std::ranges::sort(v, {}, &P::k)`): std::invoke reads `x.*proj`, the
// field of an element ([func.invoke]), and the pointer names a field; it
// holds no loan and owns nothing. Any other use of a pointer to member
// stays rejected.
bool Checker::rangesProjection(const Expr* e) const {
  const auto* u = dyn_cast<UnaryOperator>(e->IgnoreParens());
  if (u == nullptr || u->getOpcode() != UO_AddrOf || !u->getType()->isMemberDataPointerType()) return false;
  const auto* dr = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParens());
  const auto* f = dr != nullptr ? dyn_cast<FieldDecl>(dr->getDecl()) : nullptr;
  if (f == nullptr || f->isBitField() || f->isMutable() ||
      !(f->getType()->isArithmeticType() || f->getType()->isEnumeralType()))
    return false;
  auto& ctx = const_cast<ASTContext&>(types_.context());
  const Stmt* cur = u;
  const CallExpr* call = nullptr;
  for (;;) {
    auto parents = ctx.getParents(*cur);
    if (parents.size() != 1) return false;
    const Stmt* up = parents[0].get<Stmt>();
    if (isa_and_nonnull<ParenExpr, ImplicitCastExpr, MaterializeTemporaryExpr>(up)) {
      cur = up;
      continue;
    }
    call = dyn_cast_or_null<CallExpr>(up);
    break;
  }
  const FunctionDecl* fd = call != nullptr ? call->getDirectCallee() : nullptr;
  if (fd == nullptr || !pork::library::systemDeclaration(*fd) ||
      !llvm::StringRef(fd->getQualifiedNameAsString()).starts_with("std::ranges::"))
    return false;
  // The argument for the parameter libstdc++ names __proj (`proj` in
  // [algorithms]); the object of an operator() call is argument 0.
  unsigned shift = isa<CXXOperatorCallExpr>(call) && isa<CXXMethodDecl>(fd) ? 1 : 0;
  for (unsigned i = shift; i < call->getNumArgs(); ++i)
    if (call->getArg(i)->IgnoreParenImpCasts() == u || call->getArg(i) == cur)
      return i - shift < fd->getNumParams() && fd->getParamDecl(i - shift)->getName().contains("proj");
  return false;
}

// STN-262: `std::not_fn(f)`, f a function of the program whose parameters
// are read (by value or const&), as the predicate argument of a std
// function (`std::partition(b, e, std::not_fn(odd))`): the wrapper
// holds a decayed copy of f, a function pointer, and its call is
// `!std::invoke(f, args...)` ([func.not.fn]); it holds no loan and owns
// nothing, and f is a callee as when it is given directly. Any other use of
// its result (a local, a field, a return) stays rejected.
const FunctionDecl* Checker::notFnFunction(const Expr* e) const {
  const auto* call = dyn_cast<CallExpr>(e->IgnoreParens());
  const FunctionDecl* fd = call != nullptr ? call->getDirectCallee() : nullptr;
  if (fd == nullptr || call->getNumArgs() != 1 || !pork::library::systemDeclaration(*fd) ||
      fd->getQualifiedNameAsString() != "std::not_fn")
    return nullptr;
  // `std::not_fn(odd)` binds the function by reference (no decay),
  // `std::not_fn(&odd)` gives its address.
  const Expr* a = call->getArg(0)->IgnoreParenImpCasts();
  if (const auto* u = dyn_cast<UnaryOperator>(a); u != nullptr && u->getOpcode() == UO_AddrOf)
    a = u->getSubExpr()->IgnoreParens();
  const auto* dr = dyn_cast<DeclRefExpr>(a);
  const auto* f = dr != nullptr ? dyn_cast<FunctionDecl>(dr->getDecl()) : nullptr;
  if (f == nullptr || isa<CXXMethodDecl>(f)) return nullptr;
  std::vector<QualType> params;
  for (const ParmVarDecl* p : f->parameters()) params.push_back(p->getType());
  return readingParams(params) ? f : nullptr;
}

const CallExpr* Checker::notFnPredicate(const Expr* e) const {
  if (notFnFunction(e) == nullptr) return nullptr;
  auto& ctx = const_cast<ASTContext&>(types_.context());
  const Stmt* cur = e->IgnoreParens();
  const CallExpr* call = nullptr;
  for (;;) {
    auto parents = ctx.getParents(*cur);
    if (parents.size() != 1) return nullptr;
    const Stmt* up = parents[0].get<Stmt>();
    if (const auto* ce = dyn_cast_or_null<CXXConstructExpr>(up);
        ce != nullptr && !(ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor()))
      return nullptr;
    if (isa_and_nonnull<ParenExpr, ImplicitCastExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr,
                        CXXConstructExpr>(up)) {
      cur = up;
      continue;
    }
    call = dyn_cast_or_null<CallExpr>(up);
    break;
  }
  const FunctionDecl* fd = call != nullptr ? call->getDirectCallee() : nullptr;
  // A std function, or the call operator of a std::ranges function object.
  if (fd == nullptr || !pork::library::systemDeclaration(*fd) ||
      !llvm::StringRef(fd->getQualifiedNameAsString()).starts_with("std::"))
    return nullptr;
  // The argument for the parameter libstdc++ names __pred (`pred` in
  // [algorithms]); the object of an operator() call is argument 0. Not a
  // comparator: the negation of a strict weak ordering is none
  // (`std::sort(b, e, std::not_fn(less))` orders by >=, [alg.sorting]).
  unsigned shift = isa<CXXOperatorCallExpr>(call) && isa<CXXMethodDecl>(fd) ? 1 : 0;
  for (unsigned i = shift; i < call->getNumArgs(); ++i)
    if (call->getArg(i) == cur || call->getArg(i)->IgnoreParenImpCasts() == e->IgnoreParens()) {
      if (i - shift >= fd->getNumParams()) return nullptr;
      if (!fd->getParamDecl(i - shift)->getName().contains("pred")) return nullptr;
      // Nor where the predicate shall be an equivalence relation ([alg.unique],
      // [alg.is.permutation], [list.ops]): the negation of one is
      // irreflexive, so it is never one.
      std::string name = fd->getQualifiedNameAsString();
      for (const char* prefix : {"std::", "std::ranges::"})
        for (const char* eq : {"unique", "unique_copy", "is_permutation"}) {
          std::string q = std::string(prefix) + eq;
          if (name == q || name.starts_with("std::ranges::__" + std::string(eq) + "_fn")) return nullptr;
        }
      if (const auto* md = dyn_cast<CXXMethodDecl>(fd);
          md != nullptr && md->getIdentifier() != nullptr && md->getName() == "unique" &&
          (md->getParent()->getName() == "list" || md->getParent()->getName() == "forward_list"))
        return nullptr;
      return call;
    }
  return nullptr;
}

bool Checker::valarrayExpression(QualType t) const {
  const auto* spec = t.isNull() ? nullptr : dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  return spec != nullptr && spec->getSpecializedTemplate()->getQualifiedNameAsString() == "std::_Expr" &&
         pork::library::systemDeclaration(*spec);
}

// [rand.device]: accept the receiver only at a recognised device call.
// A device passed as an argument still goes through ordinary expression checks.
bool Checker::randomDeviceObject(const CallParts& c) const {
  const auto* md = dyn_cast<CXXMethodDecl>(c.callee);
  return !c.arrow && md && c.args.empty() && randomDeviceReceiver(*md, *c.object);
}

bool randomDeviceReceiver(const CXXMethodDecl& method, const Expr& object) {
  if (!randomDevice(method.getParent())) return false;
  const Expr* base = object.IgnoreParens();
  const bool draw = method.getOverloadedOperator() == OO_Call;
  if (const auto* temp = dyn_cast<MaterializeTemporaryExpr>(base)) {
    if (!draw || temp->getExtendingDecl()) return false;
    const Expr* init = temp->getSubExpr()->IgnoreParens();
    if (const auto* bound = dyn_cast<CXXBindTemporaryExpr>(init)) init = bound->getSubExpr()->IgnoreParens();
    const auto* ctor = dyn_cast<CXXTemporaryObjectExpr>(init);
    return ctor && ctor->getNumArgs() == 0 && ctor->getConstructor()->isDefaultConstructor() &&
           randomDevice(ctor->getType()) && library::systemDeclaration(*ctor->getConstructor());
  }
  // entropy() binds a non-const local to its implicit const receiver.
  if (const auto* cast = dyn_cast<ImplicitCastExpr>(base)) {
    if (cast->getCastKind() != CK_NoOp || !method.isConst() || method.getNameAsString() != "entropy") return false;
    base = cast->getSubExpr()->IgnoreParens();
  }
  const auto* dr = dyn_cast<DeclRefExpr>(base);
  const auto* vd = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (!vd || !vd->isLocalVarDecl() || !randomDevice(vd->getType())) return false;
  const std::string name = method.getNameAsString();
  return draw || name == "entropy" || name == "min" || name == "max";
}

// A local std::random_device: built by std's default constructor (or with
// a token that is a literal), not const or volatile, never a copy.
Reason Checker::randomDeviceLocal(const VarDecl& vd) {
  std::string head = "local variable '" + localName(vd) + "' of type std::random_device";
  if (vd.getType().isConstQualified() || vd.getType().isVolatileQualified())
    return head + " shall not be const or volatile";
  const auto* ce = vd.getInit() != nullptr ? dyn_cast<CXXConstructExpr>(vd.getInit()->IgnoreImplicit()) : nullptr;
  if (ce == nullptr || !inSystemHeader(*ce->getConstructor()) || ce->getConstructor()->isCopyOrMoveConstructor())
    return head + " is not constructed by std";
  for (const Expr* a : ce->arguments()) {
    if (isa<CXXDefaultArgExpr>(a)) continue;
    const Expr* in = a->IgnoreImplicit();
    if (const auto* c = dyn_cast<CXXConstructExpr>(in); c != nullptr && c->getNumArgs() >= 1)
      in = c->getArg(0)->IgnoreImplicit();
    if (!isa<StringLiteral>(in->IgnoreParenImpCasts())) return head + " is constructed with a token that is not a literal";
  }
  randomDeviceInput();
  return std::nullopt;
}

// STN-190: the element type of std::vector<std::future<R>> (with std's
// allocator), or a null type.
QualType Checker::futureVectorElement(QualType t) const {
  if (t.isNull() || t->isReferenceType()) return {};
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || pork::library::projectDeclaration(*spec) ||
      spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::vector")
    return {};
  const TemplateArgumentList& args = spec->getTemplateArgs();
  if (args.size() != 2 || args[0].getKind() != TemplateArgument::Type || args[1].getKind() != TemplateArgument::Type)
    return {};
  QualType element = args[0].getAsType();
  if (!TypeRules::isFutureType(element)) return {};
  const auto* alloc = dyn_cast_or_null<ClassTemplateSpecializationDecl>(args[1].getAsType()->getAsCXXRecordDecl());
  if (alloc == nullptr || alloc->getSpecializedTemplate()->getQualifiedNameAsString() != "std::allocator") return {};
  return element;
}

// STN-190: a local std::vector<std::future<R>> holds only futures from
// std::async, each emptied at most once. It is built empty, and every use of
// it is one of:
//  - v.push_back(std::async(...)) or v.emplace_back(std::async(...)), the
//    call checked as any std::async call;
//  - v.size(), v.empty() or v.reserve(n);
//  - the range of a range-for whose variable is std::future<R>&, after
//    which v is not used again on any path (not in the body, not by a later
//    statement, not in the next turn of an enclosing loop): every element is
//    then reached by one turn of one loop, where get() empties it once.
// No lambda captures it, and nothing else names it: no index, no front(),
// no reference, no copy, no move, no return.
Reason Checker::futureVectorLocal(const VarDecl& vd) {
  if (auto it = futureVectors_.find(&vd); it != futureVectors_.end()) return it->second;
  Reason& verdict = futureVectors_[&vd];
  std::string head = "local variable '" + localName(vd) + "' of type " + types_.typeName(vd.getType());
  QualType element = futureVectorElement(vd.getType());
  if (vd.getType().isConstQualified() || vd.getType().isVolatileQualified())
    return verdict = head + " shall not be const or volatile (STN-190)";
  // The element on its own: R a value type that borrows nothing, or void.
  if (auto w = types_.whyNotValue(element.getUnqualifiedType()))
    return verdict = head + *w;
  const auto* ce = vd.getInit() != nullptr ? dyn_cast<CXXConstructExpr>(vd.getInit()->IgnoreImplicit()) : nullptr;
  if (ce == nullptr || !ce->getConstructor()->isDefaultConstructor() || ce->getNumArgs() != 0)
    return verdict = head + " is not built empty: it may then hold a future that std::async did not make (STN-190)";
  if (moveFunction_ == nullptr || !moveFunction_->hasBody())
    return verdict = head + ": cannot see the function's body (STN-190)";

  ASTContext& ctx = const_cast<ASTContext&>(types_.context());
  // The parent statement; through a variable to its declaration statement
  // (an initializer's parent is the VarDecl).
  auto parentOf = [&](const Stmt* s) -> const Stmt* {
    auto ps = ctx.getParents(*s);
    if (ps.size() != 1) return nullptr;
    if (const auto* v = ps[0].get<VarDecl>()) {
      auto vs = ctx.getParents(*v);
      return vs.size() == 1 ? vs[0].get<DeclStmt>() : nullptr;
    }
    return ps[0].get<Stmt>();
  };
  auto strip = [](const Expr* e) {
    for (;;) {
      e = e->IgnoreImplicit()->IgnoreParens();
      if (const auto* c = dyn_cast<CXXConstructExpr>(e); c != nullptr && c->getNumArgs() == 1 &&
                                                          c->getConstructor()->isMoveConstructor()) {
        e = c->getArg(0);
        continue;
      }
      return e;
    }
  };
  const std::string uses =
      " is used other than by push_back(std::async(...)), emplace_back(std::async(...)), size(), empty(), reserve(n) "
      "or as the "
      "range of one range-for over std::future<R>& (STN-190)";
  std::vector<const DeclRefExpr*> refs;
  std::vector<const CXXForRangeStmt*> loops;
  Reason found;
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    if (s == nullptr || found) return;
    if (const auto* l = dyn_cast<LambdaExpr>(s))
      for (const LambdaCapture& c : l->captures())
        if (c.capturesVariable() && c.getCapturedVar() == &vd) {
          found = head + " is captured by a lambda (STN-190)";
          return;
        }
    if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && dr->getDecl() == &vd) refs.push_back(dr);
    for (const Stmt* c : s->children()) walk(c);
  };
  walk(moveFunction_->getBody());
  if (found) return verdict = found;
  for (const DeclRefExpr* dr : refs) {
    const Stmt* up = parentOf(dr);
    while (const auto* ic = dyn_cast_or_null<ImplicitCastExpr>(up)) up = parentOf(ic);
    while (isa_and_nonnull<ParenExpr>(up)) up = parentOf(up);
    if (const auto* rf = dyn_cast_or_null<DeclStmt>(up)) {
      // the range of a range-for: `auto&& __range = v;`
      const CXXForRangeStmt* loop = nullptr;
      if (const Stmt* top = parentOf(rf))
        if (const auto* f = dyn_cast<CXXForRangeStmt>(top); f != nullptr && f->getRangeStmt() == rf) loop = f;
      if (loop == nullptr || loop->getRangeInit()->IgnoreParens() != dr) return verdict = head + uses;
      const VarDecl* var = loop->getLoopVariable();
      const auto* ref = var->getType()->getAs<LValueReferenceType>();
      if (ref == nullptr || ref->getPointeeType().isConstQualified() ||
          !ctx.hasSameUnqualifiedType(ref->getPointeeType(), element))
        return verdict = "range-for variable '" + var->getNameAsString() + "' over '" + localName(vd) +
                         "' is not " + types_.typeName(element) + "& (STN-190)";
      loops.push_back(loop);
      continue;
    }
    const auto* me = dyn_cast_or_null<MemberExpr>(up);
    const auto* mc = me != nullptr ? dyn_cast_or_null<CXXMemberCallExpr>(parentOf(me)) : nullptr;
    const CXXMethodDecl* m = mc != nullptr ? mc->getMethodDecl() : nullptr;
    if (m == nullptr || mc->getCallee()->IgnoreParens() != me) return verdict = head + uses;
    std::string n = m->getNameAsString();
    if ((n == "size" || n == "empty") && mc->getNumArgs() == 0) continue;
    // reserve(n) makes no future and keeps no element reachable: no index or
    // element is allowed, so moving the futures in a reallocation is unseen.
    if (n == "reserve" && mc->getNumArgs() == 1) continue;
    if ((n == "push_back" || n == "emplace_back") && mc->getNumArgs() == 1) {
      const auto* call = dyn_cast<CallExpr>(strip(mc->getArg(0)));
      const FunctionDecl* callee = call != nullptr ? call->getDirectCallee() : nullptr;
      if (callee != nullptr && trustName(*callee) == "std::async") continue;
      return verdict = head + " gets a future that std::async did not make in " + n + " (STN-190)";
    }
    return verdict = head + uses;
  }
  // After the range of a range-for, v is not named again on any path.
  const CFG* cfg = moveCfg();
  for (const CXXForRangeStmt* loop : loops) {
    if (cfg == nullptr) return verdict = head + ": cannot tell whether it is used after the range-for (STN-190)";
    std::vector<std::pair<const CFGBlock*, unsigned>> todo;
    for (const CFGBlock* b : *cfg)
      for (unsigned i = 0; i < b->size(); ++i)
        if (auto cs = (*b)[i].getAs<CFGStmt>(); cs && cs->getStmt() == loop->getRangeStmt()) todo.push_back({b, i + 1});
    if (todo.empty()) return verdict = head + ": cannot tell whether it is used after the range-for (STN-190)";
    std::set<const CFGBlock*> visited;
    while (!todo.empty()) {
      auto [b, i] = todo.back();
      todo.pop_back();
      bool fresh = false;  // v declared again (the next turn of an enclosing loop)
      for (; i < b->size() && !fresh; ++i) {
        const Stmt* s = nullptr;
        if (auto cs = (*b)[i].getAs<CFGStmt>()) s = cs->getStmt();
        if (s == nullptr) continue;
        if (const auto* ds = dyn_cast<DeclStmt>(s); ds != nullptr && llvm::is_contained(ds->decls(), &vd)) {
          fresh = true;
          break;
        }
        bool named = false;
        std::function<void(const Stmt*)> look = [&](const Stmt* x) {
          if (x == nullptr || named) return;
          if (const auto* dr = dyn_cast<DeclRefExpr>(x); dr != nullptr && dr->getDecl() == &vd) named = true;
          for (const Stmt* c : x->children()) look(c);
        };
        // A CFG element is a whole statement or one of its parts; the parts
        // come again with the whole, so only the element itself is new.
        if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && dr->getDecl() == &vd) named = true;
        if (!isa<Expr>(s)) look(s);
        if (named)
          return verdict = "'" + localName(vd) + "' is used after the range-for that empties its futures (STN-190)";
      }
      if (fresh) continue;
      for (const CFGBlock::AdjacentBlock& succ : b->succs())
        if (const CFGBlock* n = succ.getReachableBlock(); n != nullptr && visited.insert(n).second)
          todo.push_back({n, 0});
    }
  }
  return verdict = std::nullopt;
}

// STN-210: std::vector<std::jthread> with std's allocator.
bool Checker::jthreadVector(QualType t) const {
  if (t.isNull() || t->isReferenceType()) return false;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || pork::library::projectDeclaration(*spec) ||
      spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::vector")
    return false;
  const TemplateArgumentList& args = spec->getTemplateArgs();
  if (args.size() != 2 || args[0].getKind() != TemplateArgument::Type || args[1].getKind() != TemplateArgument::Type)
    return false;
  if (!isJthread(args[0].getAsType())) return false;
  const auto* alloc = dyn_cast_or_null<ClassTemplateSpecializationDecl>(args[1].getAsType()->getAsCXXRecordDecl());
  return alloc != nullptr && alloc->getSpecializedTemplate()->getQualifiedNameAsString() == "std::allocator";
}

// STN-210: a local std::vector<std::jthread> starts a thread per
// v.emplace_back(f, args...), each checked as a local std::jthread (STN-206),
// and holds what they borrow until v.clear() or its end, which join them.
// It is built empty, not static, const or volatile, and every use is one of
// v.emplace_back(f, args...), v.size(), v.empty(), v.reserve(n) or
// v.clear(). No lambda captures it, and nothing else names it: no index, no
// element, no reference, copy, move, argument or return, so no thread is
// detached or moved out of the vector.
Reason Checker::jthreadVectorLocal(const VarDecl& vd) {
  if (auto it = jthreadVectors_.find(&vd); it != jthreadVectors_.end()) return it->second;
  Reason& verdict = jthreadVectors_[&vd];
  std::string head = "local variable '" + localName(vd) + "' of type " + types_.typeName(vd.getType());
  if (vd.isStaticLocal() || !vd.hasLocalStorage())
    return verdict = head + " is static: its threads may outlive what they borrow (STN-210)";
  if (vd.getType().isConstQualified() || vd.getType().isVolatileQualified())
    return verdict = head + " shall not be const or volatile (STN-210)";
  const auto* ce = vd.getInit() != nullptr ? dyn_cast<CXXConstructExpr>(vd.getInit()->IgnoreImplicit()) : nullptr;
  if (ce == nullptr || !ce->getConstructor()->isDefaultConstructor() || ce->getNumArgs() != 0)
    return verdict = head + " is not built empty (STN-210)";
  if (moveFunction_ == nullptr || !moveFunction_->hasBody())
    return verdict = head + ": cannot see the function's body (STN-210)";
  ASTContext& ctx = const_cast<ASTContext&>(types_.context());
  const std::string uses =
      " is used other than by emplace_back(f, args...), size(), empty(), reserve(n), clear() or a loop "
      "`for (std::jthread& t : v) t.join();`: a thread may outlive what it borrows (STN-210)";
  std::vector<const CXXMemberCallExpr*> emplaces;
  Reason bad;
  std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
    if (st == nullptr || bad) return;
    if (const auto* l = dyn_cast<LambdaExpr>(st))
      for (const LambdaCapture& c : l->captures())
        if (c.capturesVariable() && c.getCapturedVar() == &vd) {
          bad = head + " is captured by a lambda (STN-210)";
          return;
        }
    if (const auto* d = dyn_cast<DeclRefExpr>(st); d != nullptr && d->getDecl() == &vd) {
      auto ps = ctx.getParents(*d);
      while (ps.size() == 1 && ps[0].get<ImplicitCastExpr>() != nullptr &&
             ps[0].get<ImplicitCastExpr>()->getCastKind() == CK_NoOp)
        ps = ctx.getParents(*ps[0].get<ImplicitCastExpr>());
      // The range of a join loop (`auto&& __range = v;`).
      if (const auto* rv = ps.size() == 1 ? ps[0].get<VarDecl>() : nullptr; rv != nullptr && rv->isImplicit())
        if (DynTypedNodeList up = ctx.getParents(*rv); up.size() == 1)
          if (const auto* ds = up[0].get<DeclStmt>())
            if (DynTypedNodeList loop = ctx.getParents(*ds); loop.size() == 1)
              if (const auto* rf = loop[0].get<CXXForRangeStmt>(); rf != nullptr && joinLoopVector(*rf) == &vd) {
                for (const Stmt* c : st->children()) walk(c);
                return;
              }
      const auto* m = ps.size() == 1 ? ps[0].get<MemberExpr>() : nullptr;
      const auto* md = m != nullptr ? dyn_cast<CXXMethodDecl>(m->getMemberDecl()) : nullptr;
      auto cs = m != nullptr ? ctx.getParents(*m) : DynTypedNodeList(DynTypedNode());
      const auto* mc = m != nullptr && cs.size() == 1 ? cs[0].get<CXXMemberCallExpr>() : nullptr;
      std::string n = md != nullptr ? md->getNameAsString() : "";
      if (mc == nullptr || mc->getCallee()->IgnoreParens() != m) {
        bad = head + uses;
        return;
      }
      if (n == "emplace_back" && mc->getNumArgs() >= 1) {
        emplaces.push_back(mc);
      } else if (!((n == "size" || n == "empty" || n == "clear") && mc->getNumArgs() == 0) &&
                 !(n == "reserve" && mc->getNumArgs() == 1)) {
        bad = head + uses;
        return;
      }
    }
    for (const Stmt* c : st->children()) walk(c);
  };
  walk(moveFunction_->getBody());
  if (bad) return verdict = bad;
  for (const CXXMemberCallExpr* mc : emplaces) {
    // `emplace_back(std::jthread(...))` would move a thread in: only the
    // arguments of a new one.
    if (mc->getNumArgs() == 1 && isJthread(mc->getArg(0)->getType()))
      return verdict = head + " gets a std::jthread in emplace_back: only the arguments of a new thread (STN-210)";
    std::vector<std::pair<const FunctionDecl*, std::string>> tasks;
    if (auto r = asyncCall(*mc, std::vector<const Expr*>(mc->arg_begin(), mc->arg_end()), true, tasks))
      return verdict = r;
    recordTasks(tasks, true);
    jthreadEmplaces_.insert(mc);
  }
  return verdict = std::nullopt;
}

// STN-210: the name of an approved local vector of std::jthread.
bool Checker::jthreadVectorObject(const Expr* e) {
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || !vd->isLocalVarDecl() || !jthreadVector(vd->getType())) return false;
  return !jthreadVectorLocal(*vd);
}

// STN-210: the arguments of an approved emplace_back are evaluated in the
// calling thread, as for a local std::jthread (jthreadLocal).
Reason Checker::jthreadEmplace(const CXXMemberCallExpr& mc) {
  Reason r;
  for (const Expr* a : mc.arguments()) {
    if (const auto* dr = dyn_cast<DeclRefExpr>(a->IgnoreParenImpCasts()); dr != nullptr && isa<FunctionDecl>(dr->getDecl()))
      continue;
    if (const auto* c = dyn_cast<CallExpr>(a->IgnoreImplicit()); c != nullptr && c->getDirectCallee() != nullptr &&
                                                                  c->getNumArgs() == 1 &&
                                                                  c->getDirectCallee()->getQualifiedNameAsString() == "std::ref") {
      if (!r) r = expr(c->getArg(0));
      continue;
    }
    if (!r) r = expr(a);
  }
  if (r) return r;
  callees_.emplace("type std::jthread", Callee{"std::jthread", "type std::jthread", true, ""});
  return std::nullopt;
}

// STN-190: the name of an approved local vector of futures, where its use
// was checked by futureVectorLocal.
bool Checker::futureVectorObject(const Expr* e) {
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || !vd->isLocalVarDecl() || futureVectorElement(vd->getType()).isNull()) return false;
  return !futureVectorLocal(*vd);
}

// STN-190: `for (std::future<R>& f : v)` over an approved local vector of
// futures. f is a new variable each turn; get() empties it as std::move
// would, and f is not used after that in the turn.
Reason Checker::futureLoop(const CXXForRangeStmt& rf) {
  const auto* dr = dyn_cast<DeclRefExpr>(rf.getRangeInit()->IgnoreParens());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr) return std::string("range-for over a vector of futures that is not a local (STN-190)");
  if (auto r = futureVectorLocal(*vd)) return r;
  futureElements_.insert(rf.getLoopVariable());
  return stmt(rf.getBody());
}

bool Checker::specialMath(const FunctionDecl& f) {
  if (!pork::library::stdContext(*f.getDeclContext()->getRedeclContext()) &&
      f.getQualifiedNameAsString().rfind("std::", 0) != 0)
    return false;
  if (!inSystemHeader(f)) return false;
  std::string n = f.getNameAsString();
  static const std::set<std::string> names = {
      "assoc_laguerre", "assoc_legendre", "beta", "comp_ellint_1", "comp_ellint_2", "comp_ellint_3",
      "cyl_bessel_i", "cyl_bessel_j", "cyl_bessel_k", "cyl_neumann", "ellint_1", "ellint_2", "ellint_3",
      "expint", "hermite", "laguerre", "legendre", "riemann_zeta", "sph_bessel", "sph_legendre",
      "sph_neumann"};
  // The float and long double forms end in f and l (cyl_bessel_jf).
  return names.contains(n) || ((n.ends_with('f') || n.ends_with('l')) && names.contains(n.substr(0, n.size() - 1)));
}

// The class template (or class) a method of the library belongs to.
std::string Checker::templateOfParent(const CXXMethodDecl& m) {
  const CXXRecordDecl* cls = m.getParent();
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(cls))
    return spec->getSpecializedTemplate()->getQualifiedNameAsString();
  return cls->getQualifiedNameAsString();
}

// std operations in the built-in trust whose contract is narrow (a
// precondition that breaks into undefined behaviour), or that would put a
// loan where the loan model cannot follow it. The wide forms stay trusted.
// the view functions hold only inside the view block of
// rangeFor, where the preconditions and the callables are checked. A view
// in a variable, or one used with its iterators by hand (`iota(a,
// b).begin()` with a > b), is not covered. There they get the alias
// "range-for:" + name, which is what the built-in trust names; a user's
// trust file that names the function itself still trusts it everywhere.
bool Checker::viewTrust(const FunctionDecl& callee) const {
  static const std::set<std::string> names = {
      "std::ranges::views::__adaptor::operator|",
      "std::ranges::views::__adaptor::_RangeAdaptor::operator()",
      "std::ranges::views::_Iota::operator()",
      // the call forms of the adaptors (`views::reverse(r)`, `views::take(r, n)`)
      "std::ranges::views::_Reverse::operator()", "std::ranges::views::_Take::operator()",
      "std::ranges::views::_Drop::operator()",    "std::ranges::views::_Filter::operator()",
      "std::ranges::views::_Transform::operator()",
      "std::ranges::iota_view::begin",       "std::ranges::iota_view::end",
      "std::ranges::filter_view::begin",     "std::ranges::filter_view::end",
      "std::ranges::transform_view::begin",  "std::ranges::transform_view::end",
      "std::ranges::reverse_view::begin",    "std::ranges::reverse_view::end",
      "std::ranges::take_view::begin",       "std::ranges::take_view::end",
      "std::ranges::drop_view::begin",       "std::ranges::drop_view::end",
      // STN-35: views::zip and views::enumerate over const containers
      // (tupleViewFor).
      "std::ranges::views::_Zip::operator()", "std::ranges::views::_Enumerate::operator()",
      "std::ranges::zip_view::begin",        "std::ranges::zip_view::end",
      "std::ranges::enumerate_view::begin",  "std::ranges::enumerate_view::end"};
  return names.contains(trustName(callee));
}

Reason Checker::narrowStdContract(const FunctionDecl& callee) {
  const auto* m = dyn_cast<CXXMethodDecl>(&callee);
  const std::string cls = m != nullptr ? templateOfParent(*m) : "";
  const std::string shown = trustName(callee);
  // STN-35, [range.iota.view], [view.interface]: iota_view and the
  // view_interface members are trusted for an iota_view of integers only.
  // begin and end keep the range-for trust of the view functions.
  if (m != nullptr && cls == "std::ranges::iota_view" && !TypeRules::integerIotaView(m->getParent()) &&
      m->getNameAsString() != "begin" && m->getNameAsString() != "end")
    return "calls '" + shown + "' of a std::ranges::iota_view over a type other than an integer (only an "
           "iota_view of integers, with an integer bound or none, is trusted outside a range-for)";
  if (m != nullptr && cls == "std::ranges::view_interface" && !TypeRules::iotaInterfaceRead(*m))
    return "calls '" + shown + "' of a view other than a std::ranges::iota_view of integers (front, back, "
           "empty, operator bool and operator[] are trusted for that view only)";
  // [flat.set.cons], [flat.map.cons], [flat.map.modifiers]: with
  // sorted_unique or sorted_equivalent, and in replace(), the containers
  // must already be sorted (and unique); flat_map(keys, values) needs keys
  // and values of the same length.
  bool flatMap = cls == "std::flat_map" || cls == "std::flat_multimap" || cls == "std::_Flat_map_impl";
  bool flat = flatMap || cls == "std::flat_set" || cls == "std::flat_multiset" || cls == "std::_Flat_set_impl";
  if (flat) {
    for (const ParmVarDecl* p : callee.parameters())
      if (const CXXRecordDecl* t = bareType(p->getType())->getAsCXXRecordDecl()) {
        std::string n = t->getQualifiedNameAsString();
        if (n == "std::sorted_unique_t" || n == "std::sorted_equivalent_t")
          return "calls '" + shown + "' with " + n.substr(0, n.size() - 2) +
                 " (the input must already be sorted; a precondition Stone does not check)";
      }
    if (m->getNameAsString() == "replace")
      return "calls '" + shown + "' (the new containers must be sorted" + (flatMap ? " and of the same length" : "") +
             "; a precondition Stone does not check)";
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(m->getParent());
    if (flatMap && isa<CXXConstructorDecl>(m) && spec != nullptr && spec->getTemplateArgs().size() > 4 &&
        callee.getNumParams() >= 2) {
      QualType keys = bareType(spec->getTemplateArgs()[3].getAsType());
      QualType values = bareType(spec->getTemplateArgs()[4].getAsType());
      if (bareType(callee.getParamDecl(0)->getType()) == keys && bareType(callee.getParamDecl(1)->getType()) == values)
        return "calls '" + shown + "' with separate keys and values (they must have the same length; a "
               "precondition Stone does not check)";
    }
  }
  // [any.nonmembers]: any_cast of a pointer gives a pointer into the
  // std::any, null on the wrong type (the loan model's maybe-null for a std
  // call that gives a pointer). The type that std::any holds, or that any_cast takes out,
  // must be a value without loans: the loan model does not follow a loan
  // into std::any (`a = std::string_view(s)`).
  std::string fn = callee.getQualifiedNameAsString();
  bool anyCast = fn == "std::any_cast";
  if (cls == "std::any" || anyCast || fn == "std::make_any") {
    if (const TemplateArgumentList* ta = callee.getTemplateSpecializationArgs();
        ta != nullptr && ta->size() > 0 && (*ta)[0].getKind() == TemplateArgument::Type) {
      QualType t = bareType((*ta)[0].getAsType());
      if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl(); rd != nullptr && rd->getQualifiedNameAsString() == "std::any")
        return std::nullopt;
      // A class that holds a reference or a pointer borrows too (`B{x}`
      // with a member `const int& r`): its loan would leave with the
      // std::any, and its destructor could write through it.
      if (types_.isLoanValue(t) || types_.borrows(t))
        return "std::any with " + types_.typeName(t) + ", which borrows (the loan model does not follow a loan into "
               "std::any)";
      if (auto w = types_.whyNotValue(t)) return "std::any with " + types_.typeName(t) + *w;
      // std::any copies and destroys the value through its manager, a
      // function pointer that the scan of the library's code does not
      // follow: the program's copy, move and destructor are callees here.
      if (auto r = destroyed(t)) return r;
      if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition())
        for (const CXXConstructorDecl* c : rd->getDefinition()->ctors())
          if ((c->isCopyConstructor() || c->isMoveConstructor()) && !c->isTrivial() && !c->isDeleted())
            if (auto r = recordUserCode(*c)) return r;
    }
  }
  // [unord.hash]: std::hash of a scalar or a string is std's own code; for
  // other types it may call the program's hash, which the trust does not
  // cover.
  if (m != nullptr && m->getNameAsString() == "operator()" && cls == "std::hash") {
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(m->getParent());
    QualType t = spec != nullptr && spec->getTemplateArgs().size() > 0 &&
                         spec->getTemplateArgs()[0].getKind() == TemplateArgument::Type
                     ? bareType(spec->getTemplateArgs()[0].getAsType())
                     : QualType();
    if (t.isNull() || !t->isScalarType())
      return "calls '" + shown + "' (std::hash is trusted for scalars and strings only)";
  }
  return std::nullopt;
}

// [string.capacity]: s.resize_and_overwrite(n, op) calls op(p, n) with p
// the start of the string's buffer, [p, p + n] valid. p[k] with a constant
// k >= 0 on op's first parameter, when op is a lambda written right in the
// call, is read and written like *(p + k); whether k is inside is Silver's
// question, as for *p.
bool Checker::overwriteBufferAt(const ArraySubscriptExpr& a) const {
  using namespace clang;
  Expr::EvalResult r;
  const Expr* idx = a.getIdx()->IgnoreParenImpCasts();
  if (idx->isValueDependent() || !idx->EvaluateAsInt(r, types_.context()) || r.Val.getInt().isNegative()) return false;
  const auto* dr = dyn_cast<DeclRefExpr>(a.getBase()->IgnoreParenImpCasts());
  const auto* p = dr != nullptr ? dyn_cast<ParmVarDecl>(dr->getDecl()) : nullptr;
  const auto* op = p != nullptr ? dyn_cast<CXXMethodDecl>(p->getDeclContext()) : nullptr;
  if (op == nullptr || !op->getParent()->isLambda() || op->getNumParams() != 2 || op->getParamDecl(0) != p ||
      !p->getType()->isPointerType())
    return false;
  ParentMapContext& pm = const_cast<ASTContext&>(types_.context()).getParentMapContext();
  const LambdaExpr* lambda = nullptr;
  for (const DynTypedNode& n : pm.getParents(*op->getParent()))
    if (const auto* le = n.get<LambdaExpr>()) lambda = le;
  if (lambda == nullptr) return false;
  DynTypedNode at = DynTypedNode::create(*lambda);
  for (int depth = 0; depth < 4; ++depth) {
    DynTypedNodeList ps = pm.getParents(at);
    if (ps.size() != 1) return false;
    if (const auto* mc = ps[0].get<CXXMemberCallExpr>()) {
      const CXXMethodDecl* md = mc->getMethodDecl();
      return md != nullptr && md->getIdentifier() != nullptr && md->getName() == "resize_and_overwrite" &&
             library::inStdNamespace(*md->getParent()) && md->getParent()->getName() == "basic_string" &&
             mc->getNumArgs() == 2 && mc->getArg(1)->IgnoreImplicit() == lambda;
    }
    if (ps[0].get<MaterializeTemporaryExpr>() == nullptr && ps[0].get<ImplicitCastExpr>() == nullptr &&
        ps[0].get<CXXBindTemporaryExpr>() == nullptr && ps[0].get<CXXConstructExpr>() == nullptr)
      return false;
    at = ps[0];
  }
  return false;
}

}  // namespace pork::localcheck
