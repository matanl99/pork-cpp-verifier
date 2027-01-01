// The translation to C: std::unique_ptr, owning pointer fields, shared owners, pair and tuple, records, optional and expected.
#include "CObservingArray.hpp"
#include <cstdint>
#include "LibraryOrigin.hpp"
#include "LocalOwner.hpp"
#include "OwnerAssignment.hpp"
#include "PortArray.hpp"
#include "Translator.hpp"
#include "TypeRules.hpp"
#include "Lookup.hpp"

using namespace clang;

namespace pork::ctranslate {

// --- std::unique_ptr (SLV-57) ---------------------------------------------
// Kör en egen destruktor någonstans när ett T förstörs? (fält, baser,
// arrayelement och typargument till std-typer, rekursivt.)
bool Translator::runsUserDestructor(QualType t, std::set<const CXXRecordDecl*>& seen) {
  t = t.getCanonicalType().getNonReferenceType();
  while (const auto* at = ctx_.getAsArrayType(t)) t = at->getElementType().getCanonicalType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr) return false;
  rd = rd->getDefinition();
  if (rd == nullptr || !seen.insert(rd).second) return false;
  if (pork::library::systemDeclaration(*rd)) {
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
        if (a.getKind() == TemplateArgument::Type && runsUserDestructor(a.getAsType(), seen)) return true;
        if (a.getKind() == TemplateArgument::Pack)
          for (const TemplateArgument& b : a.pack_elements())
            if (b.getKind() == TemplateArgument::Type && runsUserDestructor(b.getAsType(), seen)) return true;
      }
    return false;
  }
  if (const CXXDestructorDecl* d = rd->getDestructor(); d != nullptr && d->isUserProvided()) return true;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (runsUserDestructor(b.getType(), seen)) return true;
  for (const FieldDecl* f : rd->fields())
    if (runsUserDestructor(f->getType(), seen)) return true;
  return false;
}

bool Translator::destroys(QualType t) {
  std::set<const CXXRecordDecl*> seen;
  return runsUserDestructor(t, seen);
}

// SLV-76: kör en flytt av T en egen flyttkonstruktor (i T, en bas, ett fält,
// ett arrayelement)? SLV-40: or a copy a user-provided copy constructor.
bool Translator::userMove(QualType t, int depth) {
  t = t.getCanonicalType().getNonReferenceType();
  while (const auto* at = ctx_.getAsArrayType(t)) t = at->getElementType().getCanonicalType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr || depth > 16) return false;
  if (pork::library::systemDeclaration(*rd)) {
    // SLV-76: också elementen i ett pack (std::tuple<M>, std::variant<M, int>).
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (QualType a : tupleElements(*spec))
        if (userMove(a, depth + 1)) return true;
    return false;
  }
  for (const CXXConstructorDecl* c : rd->ctors())
    if (c->isCopyOrMoveConstructor() && c->isUserProvided()) return true;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (userMove(b.getType(), depth + 1)) return true;
  for (const FieldDecl* f : rd->fields())
    if (!f->getType()->isReferenceType() && userMove(f->getType(), depth + 1)) return true;
  return false;
}

// SLV-40: does an assignment of T run a user-provided copy or move
// assignment operator (of T, a base, a field, an array element)?
bool Translator::userAssign(QualType t, int depth) {
  t = t.getCanonicalType().getNonReferenceType();
  while (const auto* at = ctx_.getAsArrayType(t)) t = at->getElementType().getCanonicalType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr || depth > 16) return false;
  if (pork::library::systemDeclaration(*rd)) {
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (QualType a : tupleElements(*spec))
        if (userAssign(a, depth + 1)) return true;
    return false;
  }
  for (const CXXMethodDecl* m : rd->methods())
    if ((m->isCopyAssignmentOperator() || m->isMoveAssignmentOperator()) && m->isUserProvided()) return true;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (userAssign(b.getType(), depth + 1)) return true;
  for (const FieldDecl* f : rd->fields())
    if (!f->getType()->isReferenceType() && userAssign(f->getType(), depth + 1)) return true;
  return false;
}

// SLV-74: en egen klass med egen destruktor vars baser och fält inte kör
// egna destruktorer: destruktionen är ett anrop av den. Annars nullptr.
const CXXDestructorDecl* Translator::directDestructor(QualType t, bool exactType) {
  const CXXRecordDecl* rd = t.getCanonicalType().getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr || pork::library::systemDeclaration(*rd))
    return nullptr;
  const CXXDestructorDecl* d = rd->getDestructor();
  // SLV-190: a virtual destructor is a direct call only for the exact
  // class, never on a pointer to a possibly more derived object.
  if (d == nullptr || !d->isUserProvided() || (d->isVirtual() && !exactType)) return nullptr;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (destroys(b.getType())) return nullptr;
  for (const FieldDecl* f : rd->fields())
    if (destroys(f->getType())) return nullptr;
  return d;
}

// SLV-74: a parameter by value of a class whose fields are all owning
// fields (STN-108) and whose destructor is direct is destroyed by the
// called function at its end. When a parameter's lifetime ends is
// implementation-defined ([expr.call]/7: at the return or at the end of the
// caller's full-expression); the destructor touches only what the
// parameter owns, which nothing else reaches, so the two are one program.
bool Translator::calleeDestroys(QualType t) {
  if (t->isReferenceType() || !destroys(t) || directDestructor(t) == nullptr) return false;
  return owning_.ownerOnly(t);
}

// SLV-74: the destruction of an object of a class without a user-provided
// destructor whose fields run user-provided ones: each such field, in
// reverse order of declaration ([class.dtor]/13), by its direct destructor
// or, for a field of such a class again, member by member. nullopt when
// some part has no such translation (a base, an array, a std type).
std::optional<std::string> Translator::memberDestruction(QualType t, const std::string& self, int depth,
                                                        bool exactType) {
  const CXXRecordDecl* rd = t.getCanonicalType().getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr || depth > 8 || rd->isUnion() ||
      pork::library::systemDeclaration(*rd))
    return std::nullopt;
  const CXXDestructorDecl* d = rd->getDestructor();
  if (d != nullptr && (d->isUserProvided() || (d->isVirtual() && !exactType))) return std::nullopt;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (destroys(b.getType())) return std::nullopt;
  std::vector<const FieldDecl*> fields(rd->field_begin(), rd->field_end());
  std::string out;
  for (auto it = fields.rbegin(); it != fields.rend(); ++it) {
    QualType ft = (*it)->getType();
    if (ft->isReferenceType() || !destroys(ft)) continue;
    if ((*it)->getName().empty()) return std::nullopt;
    std::string path = self + "." + (*it)->getNameAsString();
    if (const CXXDestructorDecl* fd = directDestructor(ft, exactType)) {
      if (exactType) out_.devirtualized.insert(usrOf(*fd));
      out += destructorCall(*fd, "&" + path);
      continue;
    }
    std::optional<std::string> inner = memberDestruction(ft, path, depth + 1, exactType);
    if (!inner) return std::nullopt;
    out += *inner;
  }
  return out;
}

// SLV-74: an owner T moved into a std container's element: a value of T
// filled by T's own move constructor from the argument, which must be a
// moved T (an xvalue), passed as an lvalue.
Text Translator::ownerMovedIn(const Expr* arg, QualType vt, const std::string& container) {
  if (!arg->isXValue() || !ctx_.hasSameUnqualifiedType(arg->getType(), vt))
    return fail(container + " over " + vt.getAsString() + " given a value other than a moved one");
  const CXXRecordDecl* rd = vt->getAsCXXRecordDecl()->getDefinition();
  const CXXConstructorDecl* move = nullptr;
  for (const CXXConstructorDecl* k : rd->ctors())
    if (k->isMoveConstructor() && k->isUserProvided() && !k->isDeleted()) move = k;
  if (move == nullptr) return fail(container + " over " + vt.getAsString() + " without a user-provided move constructor");
  TRY(ct, cType(vt));
  TRY(src, pointerArgument(move->getParamDecl(0)->getType(), arg));
  std::string mname = cFunctionName(*move);
  if (!move->isDefined()) {
    out_.externals[mname] = std::string();
    out_.contracts.emplace(mname, trustName(*move));
  }
  std::string tmp = "pork_c" + std::to_string(++loops_);
  return "({ " + ct + " " + tmp + " = " + nondet(ct) + "; " + mname + "(&" + tmp + ", " + src + "); " + tmp + "; })";
}

// SLV-74: an element type of a std::vector that the model may move on a
// reallocation without a call: an owner (calleeDestroys) of one arithmetic
// value whose move constructor only takes the source's value
// (`p(std::exchange(o.p, nullptr))`, empty body) and whose destructor only
// deletes it. Moving the elements to new storage and destroying the
// emptied old ones then changes nothing the program can see.
bool Translator::vectorOwner(QualType t) {
  if (!calleeDestroys(t)) return false;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl()->getDefinition();
  if (scalarOwnerField(rd, owning_) == nullptr) return false;
  for (const CXXConstructorDecl* k : rd->ctors())
    if (k->isMoveConstructor() && !k->isDeleted() && scalarMoveConstructor(*k, owning_) == nullptr) return false;
  return true;
}

// SLV-75: a method `T* release() { return std::exchange(f, nullptr); }` of a
// class whose single owned arithmetic value f is translated (SLV-75), proved
// a release by STN-106: it returns the owned value and leaves f empty.
// nullptr for any other function.
const FieldDecl* Translator::releasedField(const FunctionDecl& fd) {
  const auto* m = dyn_cast<CXXMethodDecl>(&fd);
  if (m == nullptr || m->isStatic() || m->isConst() || !m->getReturnType()->isPointerType() || !m->hasBody())
    return nullptr;
  const FieldDecl* f = scalarOwnerField(m->getParent(), owning_);
  if (f == nullptr || !owning_.releases(m) ||
      !ctx_.hasSameType(m->getReturnType().getCanonicalType(), f->getType().getCanonicalType()))
    return nullptr;
  const auto* body = dyn_cast<CompoundStmt>(m->getBody());
  if (body == nullptr || body->size() != 1) return nullptr;
  const auto* r = dyn_cast<ReturnStmt>(body->body_front());
  if (r == nullptr || r->getRetValue() == nullptr) return nullptr;
  const auto* call = dyn_cast<CallExpr>(r->getRetValue()->IgnoreParenImpCasts());
  if (call == nullptr || !owning_detail::literalExchange(call) || owningField(call->getArg(0)) != f ||
      !isa<CXXThisExpr>(cast<MemberExpr>(call->getArg(0)->IgnoreParenImpCasts())->getBase()->IgnoreParenImpCasts()))
    return nullptr;
  return f;
}

// SLV-75: the value a release() call hands over, to be destroyed by a
// delete-expression or taken over by a std::unique_ptr; nullopt-like
// failure when the argument is no such call.
Text Translator::releaseConsumed(const Expr* arg) {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(arg->IgnoreParenImpCasts());
  if (mc == nullptr || mc->getMethodDecl() == nullptr || releasedField(*mc->getMethodDecl()) == nullptr)
    return fail("no release()");
  releaseConsumed_.insert(mc);
  return expr(mc);
}

// The i-th argument of a call or construction initializes a parameter by
// value that the callee, user code with a body, destroys (calleeDestroys).
bool Translator::calleeDestroysArgument(const Expr* call, unsigned i) {
  const FunctionDecl* fd = nullptr;
  if (const auto* c = dyn_cast<CallExpr>(call); c != nullptr && !isa<CXXOperatorCallExpr>(c))
    fd = c->getDirectCallee();
  else if (const auto* k = dyn_cast<CXXConstructExpr>(call))
    fd = k->getConstructor();
  if (fd == nullptr || i >= fd->getNumParams() || !fd->hasBody() || pork::library::systemDeclaration(*fd))
    return false;
  if (const auto* m = dyn_cast<CXXMethodDecl>(fd); m != nullptr && m->isVirtual()) return false;
  return calleeDestroys(fd->getParamDecl(i)->getType());
}

// Temporärer och uttryckliga destruktoranrop som skulle köra en egen
// destruktor: förhandsgenomgång av kroppen (översättningen skalar på många
// ställen bort CXXBindTemporaryExpr, så kontrollen kan inte ligga i expr()).
// En prvalue som direkt initierar en variabel (eller är returvärdet) är
// variabeln (returobjektet) själv ([class.temporary]/2, C++17); clang
// binder den ändå som temporär i AST:n.
const Expr* Translator::elidedTemporary(const Expr* init, QualType target) {
  if (init == nullptr || target->isReferenceType()) return nullptr;
  const Expr* e = init;
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
  // `const T a = make();`: a qualification conversion of the same object.
  if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c && c->getCastKind() == CK_NoOp) e = c->getSubExpr();
  // `T(v)` with one argument is a functional cast around the construction;
  // as a prvalue that initializes the object it is the object too.
  if (const auto* f = dyn_cast<CXXFunctionalCastExpr>(e);
      f && f->getCastKind() == CK_ConstructorConversion && ctx_.hasSameUnqualifiedType(f->getType(), target))
    e = f->getSubExpr();
  const auto* b = dyn_cast<CXXBindTemporaryExpr>(e);
  if (b == nullptr || !ctx_.hasSameUnqualifiedType(b->getType(), target)) return nullptr;
  return b->getSubExpr();
}

// STN-83: the functions this one calls only in the operand of a
// throw. The operand is never translated (a check that the throw is not
// reached, or a jump to a handler after quietConstruction), so Silver
// does not need them in the proof. The same holds for the begin() and
// end() of a range-for over a forwarding class (SLV-234).
void Translator::throwOnlyCallees(const Stmt* body) {
  std::set<std::string> inside, outside;
  std::function<void(const Stmt*, bool)> walk = [&](const Stmt* x, bool inThrow) {
    if (x == nullptr) return;
    if (isa<CXXThrowExpr>(x)) inThrow = true;
    std::set<std::string>& into = inThrow ? inside : outside;
    auto add = [&](const Decl* d) {
      if (d == nullptr) return;
      if (std::string u = usrOf(*d); !u.empty()) into.insert(u);
    };
    if (const auto* c = dyn_cast<CallExpr>(x)) add(c->getCalleeDecl());
    if (const auto* c = dyn_cast<CXXConstructExpr>(x)) add(c->getConstructor());
    if (const auto* c = dyn_cast<CXXInheritedCtorInitExpr>(x)) add(c->getConstructor());
    if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(x)) add(b->getTemporary()->getDestructor());
    if (const auto* le = dyn_cast<LambdaExpr>(x)) {
      walk(le->getBody(), inThrow);
      return;
    }
    // SLV-234: a range-for over a forwarding class goes over its field and
    // never calls its begin() and end().
    if (const auto* rf = dyn_cast<CXXForRangeStmt>(x); rf != nullptr && forwardedRange(*rf) != nullptr) {
      for (const Stmt* c : x->children())
        walk(c, inThrow || c == rf->getBeginStmt() || c == rf->getEndStmt());
      return;
    }
    for (const Stmt* c : x->children()) walk(c, inThrow);
  };
  walk(body, false);
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd_))
    for (const CXXCtorInitializer* init : ctor->inits()) walk(init->getInit(), false);
  for (const std::string& u : inside)
    if (!outside.contains(u)) out_.throwOnly.insert(u);
}

std::optional<std::string> Translator::unsupportedDestruction(const Stmt* s) {
  if (s == nullptr) return std::nullopt;
  if (const auto* ds = dyn_cast<DeclStmt>(s)) {
    for (const Decl* d : ds->decls())
      if (const auto* vd = dyn_cast<VarDecl>(d)) {
        const Expr* init = vd->getInit();
        // SLV-190: the converting constructor moves the freshly made
        // object into the local. The temporary owner is empty. Check
        // the make_unique arguments for other temporaries as usual.
        if (const CallExpr* make = knownDynamicMake(*vd)) init = make;
        else if (const Expr* inner = elidedTemporary(init, vd->getType())) init = inner;
        if (auto r = unsupportedDestruction(init)) return r;
      }
    return std::nullopt;
  }
  if (const auto* r = dyn_cast<ReturnStmt>(s); r != nullptr && r->getRetValue() != nullptr) {
    const Expr* v = r->getRetValue();
    if (const Expr* inner = elidedTemporary(v, fd_.getReturnType())) v = inner;
    return unsupportedDestruction(v);
  }
  // p = std::make_unique<T>(...): temporären är tom efter flyttilldelningen
  // ([unique.ptr.single.asgn]), så dess förstörelse gör inget.
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(s);
      oc != nullptr && oc->getOperator() == OO_Equal && oc->getNumArgs() == 2 &&
      uniqueSpec(oc->getArg(0)->getType()) != nullptr) {
    const Expr* a = oc->getArg(1)->IgnoreParenImpCasts();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(a)) a = m->getSubExpr();
    if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(a); b != nullptr && uniqueSpec(b->getType()) != nullptr)
      a = b->getSubExpr();
    if (auto r = unsupportedDestruction(oc->getArg(0))) return r;
    return unsupportedDestruction(a);
  }
  // SLV-74: `H h{P(x)}`: a prvalue element of an aggregate initializes the
  // element itself ([dcl.init.aggr]/4.2, guaranteed elision), which is
  // destroyed with the aggregate.
  if (const auto* il = dyn_cast<InitListExpr>(s)) {
    for (const Expr* e : il->inits()) {
      if (const auto* f = dyn_cast<CXXFunctionalCastExpr>(e);
          f && (f->getCastKind() == CK_ConstructorConversion || f->getCastKind() == CK_NoOp))
        e = f->getSubExpr();  // `P(x)`, `H{...}` (SLV-77)
      if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
      if (auto r = unsupportedDestruction(e)) return r;
    }
    return std::nullopt;
  }
  // SLV-74: an argument for a parameter by value that the callee destroys.
  if (isa<CallExpr, CXXConstructExpr>(s) && !isa<CXXOperatorCallExpr>(s)) {
    const auto* call = cast<Expr>(s);
    auto args = isa<CallExpr>(s) ? cast<CallExpr>(s)->arguments() : cast<CXXConstructExpr>(s)->arguments();
    unsigned i = 0;
    for (const Expr* a : args) {
      const Expr* x = a;
      // `f(T(v))`: the functional cast around the construction (SLV-77).
      if (const auto* f = dyn_cast<CXXFunctionalCastExpr>(x);
          f && (f->getCastKind() == CK_ConstructorConversion || f->getCastKind() == CK_NoOp))
        x = f->getSubExpr();
      const auto* b = dyn_cast<CXXBindTemporaryExpr>(x);
      if (b != nullptr && calleeDestroysArgument(call, i)) {
        if (auto r = unsupportedDestruction(b->getSubExpr())) return r;
      } else if (auto r = unsupportedDestruction(a)) {
        return r;
      }
      ++i;
    }
    if (const auto* c = dyn_cast<CallExpr>(s))
      if (auto r = unsupportedDestruction(c->getCallee())) return r;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(s); mc != nullptr && isa_and_nonnull<CXXDestructorDecl>(mc->getMethodDecl()))
      return std::string("explicit destructor call");
    return std::nullopt;
  }
  if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(s); b != nullptr && destroys(b->getType()))
    return "temporary of type " + b->getType().getAsString() +
           ", whose destruction runs a user-provided destructor (not translated yet)";
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(s); mc != nullptr && isa_and_nonnull<CXXDestructorDecl>(mc->getMethodDecl()))
    return std::string("explicit destructor call");
  if (isa<CXXPseudoDestructorExpr>(s)) return std::string("explicit destructor call");
  for (const Stmt* c : s->children())
    if (auto r = unsupportedDestruction(c)) return r;
  return std::nullopt;
}

std::string Translator::destructorCall(const CXXDestructorDecl& d, const std::string& self) {
  std::string name = cFunctionName(d);
  if (!d.isDefined()) {  // i en annan TU: Silver kopplar ihop via USR
    out_.externals[name] = std::string();
    out_.contracts.emplace(name, trustName(d));
  }
  return name + "(" + self + ");\n";
}

// SLV-77: förstörelsen av det en unique_ptr/ett ägande fält `o` (`{has, v}`)
// äger: T:s destruktor om T har en egen (directDestructor), annars inget.
// Fel om T kör egna destruktorer på annat sätt (fält, baser).
Text Translator::ownedDestruction(QualType t, const std::string& o) {
  // SLV-190: an object of a class derived from t: its destructor is one of
  // the program's, each of which Silver requires to be Silver.
  if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
      rd != nullptr && rd->hasDefinition() && rd->getDefinition()->isPolymorphic() &&
      !rd->getDefinition()->isEffectivelyFinal()) {
    out_.destroysPolymorphic = true;
    return std::string();
  }
  if (!destroys(t)) return std::string();
  const CXXDestructorDecl* d = directDestructor(t);
  if (d == nullptr)
    return fail("destruction of " + t.getAsString() + ", whose members or bases run user-provided destructors (not translated yet)");
  std::string call = destructorCall(*d, "&" + o + ".v");
  call.pop_back();  // ";\n"
  call.pop_back();
  return "(" + o + ".has ? (void)" + call + " : (void)0)";
}

// Destruktoranropen för lokalerna i omfången från `depth` och inåt, i omvänd ordning.
// SLV-43, STN-175: a check whose failure throws `thrown` (a std
// exception class, or empty for a plain run-time error). Inside a try
// block with a handler for it the failure jumps to the handler (after
// destroying what the try block declared); otherwise it is an assertion,
// a finding when it may fail. An expression of type void.
std::string Translator::check(const std::string& cond, const std::string& msg, const std::string& thrown,
                  const CXXRecordDecl* thrownClass) {
  if (!thrown.empty() || thrownClass != nullptr) {
    if (std::optional<std::string> jump = catchJump(thrown, thrownClass))
      return "({ if (!(" + cond + ")) { " + *jump + " } })";
    // SLV-43: without a handler here the exception leaves the function,
    // as an explicit throw does: the path ends, and nothing after the
    // call runs on it (a caller's handler may catch it).
    return "({ if (!(" + cond + ")) { __CPROVER_assert(0, " + quoted(msg) + "); __CPROVER_assume(0); } })";
  }
  return "__CPROVER_assert(" + cond + ", " + quoted(msg) + ")";
}

// The std exception classes a check throws, with their bases
// ([std.exceptions]).
std::vector<std::string> Translator::stdExceptionChain(const std::string& e) {
  if (e == "std::out_of_range" || e == "std::domain_error" || e == "std::invalid_argument" ||
      e == "std::length_error")
    return {e, "std::logic_error", "std::exception"};
  if (e == "std::bad_optional_access" || e == "std::bad_variant_access") return {e, "std::exception"};
  if (e == "std::bad_function_call") return {e, "std::exception"};
  if (e == "std::bad_any_cast") return {e, "std::bad_cast", "std::exception"};  // [any.bad.any.cast]
  // [syserr.syserr], [fs.class.filesystem.error]
  if (e == "std::system_error") return {e, "std::runtime_error", "std::exception"};
  if (e == "std::filesystem::filesystem_error" || e == "std::filesystem::__cxx11::filesystem_error")
    return {"std::filesystem::filesystem_error", "std::filesystem::__cxx11::filesystem_error", "std::system_error",
            "std::runtime_error", "std::exception"};
  if (e == "std::bad_expected_access") return {e, "std::exception"};
  return {e};
}

// The innermost handler of an enclosing try block (in this function) that
// catches the exception: a `catch (...)`, or a handler whose class is the
// exception's or a base of it. The code that leaves for it, or nothing.
std::optional<std::string> Translator::catchJump(const std::string& thrown, const CXXRecordDecl* thrownClass) {
  if (inContract_) return std::nullopt;
  std::vector<std::string> names = thrown.empty() ? std::vector<std::string>{} : stdExceptionChain(thrown);
  for (std::size_t f = tries_.size(); f-- > 0;) {
    TryFrame& frame = tries_[f];
    for (unsigned k = 0; k < frame.ts->getNumHandlers(); ++k) {
      const CXXCatchStmt* h = frame.ts->getHandler(k);
      bool match = h->getExceptionDecl() == nullptr;  // catch (...)
      if (!match) {
        QualType ht = h->getCaughtType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
        const CXXRecordDecl* hc = ht->getAsCXXRecordDecl();
        if (hc != nullptr) {
          std::string hn = hc->getQualifiedNameAsString();
          match = std::ranges::find(names, hn) != names.end();
          if (!match && thrownClass != nullptr && thrownClass->hasDefinition())
            match = thrownClass->getCanonicalDecl() == hc->getCanonicalDecl() || thrownClass->isDerivedFrom(hc);
        }
      }
      if (!match) continue;
      frame.used[k] = true;
      if (ownWhat(thrownClass)) frame.ownWhat[k] = true;
      return destroyFrom(frame.depth) + "goto pork_catch_" + std::to_string(frame.id) + "_" + std::to_string(k) + ";";
    }
  }
  return std::nullopt;
}

std::string Translator::destroyFrom(std::size_t depth) const {
  std::string out;
  for (std::size_t i = scopes_.size(); i-- > depth;)
    for (auto it = scopes_[i].rbegin(); it != scopes_[i].rend(); ++it) out += *it;
  return out;
}

// Std-kod som kan förstöra ett objekt med egen destruktor (optional::operator=,
// reset, vector::clear/pop_back/push_back, swap ...): ett icke-const anrop på
// ett sådant std-objekt, eller ett sådant argument som inte binds till const&.
std::optional<std::string> Translator::destroysInStd(const CallExpr& c, const FunctionDecl& callee) {
  const Expr* object = nullptr;
  unsigned first = 0;
  const auto* md = dyn_cast<CXXMethodDecl>(&callee);
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c)) object = mc->getImplicitObjectArgument();
  else if (md != nullptr && objectMember(md) && isa<CXXOperatorCallExpr>(&c)) {
    object = c.getArg(0);
    first = 1;
  }
  else if (md != nullptr && md->isStatic() && isa<CXXOperatorCallExpr>(&c))
    first = 1;  // STN-164: static operator(): argument 0 är objektet, ingen parameter
  // SLV-74: on a std::vector over an owner (vectorOwner), push_back and
  // emplace_back of a moved element and element access destroy nothing
  // the program can see.
  if (md != nullptr && md->getParent()->getQualifiedNameAsString() == "std::vector")
    if (const auto* vs = sequenceSpec(md->getParent()); vs != nullptr && vectorOwner(optionalValue(*vs))) {
      std::string n = memberName(*md);
      if (n == "operator[]" || n == "at" || n == "front" || n == "back" || n == "size" || n == "empty")
        return std::nullopt;
      if ((n == "push_back" || n == "emplace_back") && c.getNumArgs() - first == 1) return std::nullopt;
    }
  // SLV-77: reset, = och swap på en unique_ptr modelleras med förstörelsen.
  if (md != nullptr && uniqueSpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr) {
    std::string n = memberName(*md);
    if (n == "reset" || n == "operator=" || n == "swap") return std::nullopt;
  }
  auto why = [&](QualType t) {
    return "std::" + callee.getNameAsString() + " on " + t.getNonReferenceType().getAsString() +
           ", which may run a user-provided destructor (not translated yet)";
  };
  if (object != nullptr && md != nullptr && !md->isConst()) {
    QualType ot = object->getType();
    if (ot->isPointerType()) ot = ot->getPointeeType();  // o->reset()
    if (destroys(ot)) return why(ot);
  }
  for (unsigned i = first; i < c.getNumArgs(); ++i) {
    QualType at = c.getArg(i)->getType();
    if (!destroys(at)) continue;
    unsigned pi = i - first;
    QualType pt = pi < callee.getNumParams() ? callee.getParamDecl(pi)->getType() : QualType();
    bool constRef = !pt.isNull() && pt->isLValueReferenceType() && pt->getPointeeType().isConstQualified();
    if (!constRef) return why(at);
  }
  return std::nullopt;
}

// En medlemsvis tilldelning som kör std-kod som kan förstöra (ett fält
// std::optional<T> där T har egen destruktor).
bool Translator::destroysOnAssign(QualType t) {
  const CXXRecordDecl* rd = t.getCanonicalType().getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
  if (pork::library::systemDeclaration(*rd)) return destroys(t);
  for (const CXXBaseSpecifier& b : rd->bases())
    if (destroysOnAssign(b.getType())) return true;
  for (const FieldDecl* f : rd->fields())
    if (destroysOnAssign(f->getType())) return true;
  return false;
}

// --- Ägande pekarfält (SLV-75, STN-106) ----------------------------------
// Fältet `T* f` blir `{_Bool has; T v;}` som std::unique_ptr: new T(...) =
// {1, värdet}, en nollpekare = {0}, delete f = has = 0, *f och f->m kräver has.
// Stone garanterar att f bara används så, och bara genom this (utom i
// flyttfunktionerna).
const FieldDecl* Translator::owningField(const Expr* e) {
  if (e == nullptr) return nullptr;
  e = strip(e);
  if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_LValueToRValue)
    e = strip(c->getSubExpr());
  const auto* m = dyn_cast<MemberExpr>(e);
  const FieldDecl* f = m != nullptr ? dyn_cast<FieldDecl>(m->getMemberDecl()) : nullptr;
  return owning_.owning(f) ? f : nullptr;
}

Text Translator::ownedStruct(const FieldDecl& f) {
  QualType t = f.getType()->getPointeeType().getUnqualifiedType();
  if (arrayLength(f)) {
    TRY(elem, cType(t));
    std::string name = "struct oa_" + hash8(usrOf(f));
    if (types_.insert(name).second) {
      out_.bounded = true;
      otherBound_ = true;
      out_.assumptions.insert("owning array size <= " + std::to_string(options_.vectorBound));
      out_.decls.emplace_back(name, name + " { _Bool has; unsigned long size; " + elem +
                                    " data[" + arrayCap() + "]; };\n");
    }
    return name;
  }
  if (t->isArrayType()) return fail("owning field '" + f.getNameAsString() + "' to an array");
  if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
      rd != nullptr && rd->hasDefinition() && rd->getDefinition()->isPolymorphic())
    return fail("owning field '" + f.getNameAsString() + "' to a polymorphic type (not translated yet)");
  if (destroys(t) && directDestructor(t) == nullptr)  // SLV-77
    return fail("owning field '" + f.getNameAsString() + "' to " + t.getAsString() +
                ", whose members or bases run user-provided destructors (not translated yet)");
  TRY(vt, cType(t));
  std::string name = "struct o_" + ident(t.getCanonicalType().getAsString()) + "_" + hash8(vt);
  if (types_.insert(name).second) out_.decls.emplace_back(name, name + " {\n  _Bool has;\n  " + vt + " v;\n};\n");
  return name;
}

std::string Translator::ownedDeref(const std::string& o, const FieldDecl& f) {
  return "(*(__CPROVER_assert(" + o + ".has, " + quoted("owning field '" + f.getNameAsString() + "' is not null") +
         "), &" + o + ".v))";
}

// The value a new-expression of a single T gives its object: new T(v),
// new T{v}, new T{}, new T(), or a constructor or aggregate of a class.
Text Translator::newValue(const CXXNewExpr& n, QualType t) {
  const Expr* init = n.getInitializer();
  if (init == nullptr) return fail("new-expression without an initializer (not translated yet)");
  std::string v;
  if (const auto* pl = dyn_cast<ParenListExpr>(init)) {
    if (pl->getNumExprs() != 1) return fail("new-expression with these arguments (not translated yet)");
    init = pl->getExpr(0);
  }
  if (const auto* il = dyn_cast<InitListExpr>(init); il != nullptr && !t->isRecordType()) {
    if (il->getNumInits() == 0) {
      TRY(z, valueInit(t));
      v = z;
    } else if (il->getNumInits() == 1) {
      TRY(x, convertedTo(il->getInit(0), t));
      v = x;
    } else {
      return fail("new-expression with these arguments");
    }
  } else if (t->isRecordType()) {
    TRY(x, expr(init));
    v = x;
  } else if (isa<CXXScalarValueInitExpr, ImplicitValueInitExpr>(init)) {
    TRY(z, valueInit(t));
    v = z;
  } else {
    TRY(x, convertedTo(init, t));
    v = x;
  }
  return v;
}

// SLV-242: Stone proved (STN-244) that a local owner's allocation is
// released exactly once, and that nothing uses it after that. In C it is
// an object on the heap that the pointer points to, so its loans are
// ordinary pointers and the provers check every read through them.
bool Translator::localOwned(const Expr* e) const {
  const OwnershipFacts* facts = options_.localOwnership;
  return facts != nullptr && (facts->acquire(e) || facts->checked(e));
}

// SLV-242: the length of the local array owner, beside its pointer.
std::string Translator::localArrayLength() {
  return "pork_alen_" + varName(*options_.localOwnership->owner());
}

// SLV-242: the storage of the local array owner, declared before it:
// zeroed elements, as many as a constant length says, otherwise the
// model's capacity (SLV-75's bounded storage). Stone proved (STN-244) that
// delete[] runs once and nothing is used after it, so the storage is
// never freed in C.
Text Translator::localArrayStorage(const CXXNewExpr& n) {
  TRY(ct, cType(n.getAllocatedType().getUnqualifiedType()));
  const Expr* size = (*n.getArraySize())->IgnoreImpCasts();
  std::string elements = arrayCap();
  if (auto c = size->getIntegerConstantExpr(ctx_)) {
    const auto room = ctx_.getTypeSizeInChars(n.getAllocatedType()).getQuantity();
    // A length out of range fails its check before the storage is used.
    const bool fits = !c->isNegative() && c->getActiveBits() <= 63 &&
                      c->getZExtValue() <= static_cast<std::uint64_t>(PTRDIFF_MAX) / static_cast<std::uint64_t>(room);
    elements = fits && c->getZExtValue() > 0 ? std::to_string(c->getZExtValue()) + "ul" : "1ul";
  }
  return "unsigned long " + localArrayLength() + " = 0; " + ct + " pork_astore_" +
         varName(*options_.localOwnership->owner()) + "[" + elements + "] = {0}; ";
}

// SLV-242: new T[n]{} of an arithmetic T for the local owner: the length
// is checked first (it cannot make new throw std::bad_array_new_length),
// then bounded as an input (SLV-128: STN-244's owner is the first
// statement, so n is a parameter or a literal).
Text Translator::localArrayNew(const CXXNewExpr& n, QualType t) {
  // The length as written, before its conversion to std::size_t.
  const Expr* size = (*n.getArraySize())->IgnoreImpCasts();
  TRY(ct, cType(t));
  TRY(lt, cType(size->getType()));
  TRY(count, expr(size));
  const std::string len = "pork_n" + std::to_string(++loops_);
  const std::string length = "(unsigned long)" + len;
  const std::string nonNegative = size->getType()->isSignedIntegerOrEnumerationType() ? len + " >= 0 && " : "";
  // Assumed after its check, so that a failed check is reported once.
  const std::string fits = nonNegative + length + " <= 9223372036854775807ul / sizeof(" + ct + ")";
  // A constant length needs no bound.
  std::string bounded;
  if (!size->isIntegerConstantExpr(ctx_)) {
    out_.assumptions.insert("local array size <= " + std::to_string(options_.vectorBound));
    bounded = "__CPROVER_assume(" + length + " <= " + inputBound(false) + "); ";
  }
  return "({ " + lt + " " + len + " = " + count + "; " + check(fits, "array new length out of range") +
         "; __CPROVER_assume(" + fits + "); " + bounded + heapArrayRequest(n, length, t) + localArrayLength() +
         " = " + length + "; pork_astore_" +
         varName(*options_.localOwnership->owner()) + "; })";
}

// SLV-242: p[i] of the local array owner requires 0 <= i < n.
Text Translator::localArrayElement(const ArraySubscriptExpr& a) {
  TRY(o, expr(a.getBase()));
  TRY(index, expr(a.getIdx()));
  const std::string ix = "pork_index" + std::to_string(++loops_);
  const std::string nonNegative = a.getIdx()->getType()->isSignedIntegerOrEnumerationType() ? ix + " >= 0 && " : "";
  TRY(it, cType(a.getIdx()->getType()));
  return "(*({ " + it + " " + ix + " = " + index + "; " +
         check(nonNegative + "(unsigned long)" + ix + " < " + localArrayLength(), "array index out of bounds") +
         "; &(" + o + ")[" + nonNegative + "(unsigned long)" + ix + " < " + localArrayLength() + " ? " + ix + " : 0]; }))";
}

bool Translator::localArrayOwned(const Expr* base) const {
  const OwnershipFacts* facts = options_.localOwnership;
  const auto* ref = dyn_cast<DeclRefExpr>(base->IgnoreParenImpCasts());
  if (facts == nullptr || ref == nullptr || ref->getDecl() != facts->owner()) return false;
  const auto* n = dyn_cast<CXXNewExpr>(facts->owner()->getInit()->IgnoreParenImpCasts());
  return n != nullptr && n->isArray();
}

Text Translator::localNew(const CXXNewExpr& n) {
  QualType t = n.getAllocatedType().getUnqualifiedType();
  if (n.isArray() && n.getNumPlacementArgs() == 0 && t->isArithmeticType() && n.getArraySize() &&
      options_.localOwnership->acquire(&n) && options_.localOwnership->owner() != nullptr)
    return localArrayNew(n, t);
  if (n.isArray() || n.getNumPlacementArgs() != 0) return fail("this new-expression of a local owner (not translated yet)");
  TRY(ct, cType(t));
  TRY(v, newValue(n, t));
  out_.decls.emplace_back("proto:malloc", "void *malloc(unsigned long);\n");
  std::string k = "pork_new" + std::to_string(++loops_);
  return "({ " + heapRequest(n, heapBytes(t)) + ct + " *" + k + " = (" + ct + " *)malloc(sizeof(" + ct +
         ")); __CPROVER_assume(" + k + " != 0); *" + k + " = " + v + "; " + k + "; })";
}

Text Translator::localDelete(const CXXDeleteExpr& d) {
  if (d.isArrayForm()) {
    // SLV-242: the arithmetic elements have nothing to destroy.
    if (!localArrayOwned(d.getArgument()) || !d.getDestroyedType()->isArithmeticType())
      return fail("delete[] of a local owner (not translated yet)");
    TRY(x, expr(d.getArgument()));
    if (!options_.heap) return "(void)" + x;
    return "({ " + heapArrayRelease(localArrayLength(), d.getDestroyedType()) + "(void)" + x + "; })";
  }
  QualType t = d.getDestroyedType().getUnqualifiedType();
  TRY(x, expr(d.getArgument()));
  out_.decls.emplace_back("proto:free", "void free(void *);\n");
  std::string k = "pork_del" + std::to_string(++loops_);
  std::string destroy;
  if (destroys(t)) {
    const CXXDestructorDecl* dd = directDestructor(t);
    if (dd == nullptr) return fail("delete of a local owner whose members or bases run user-provided destructors (not translated yet)");
    destroy = destructorCall(*dd, k) + " ";
  }
  TRY(pt, cType(t));
  // SLV-259: deleting a null pointer releases nothing.
  const std::string release = options_.heap ? "if (" + k + ") " + heapRelease(heapBytes(t)) : "";
  return "({ " + pt + " *" + k + " = " + x + "; " + destroy + release + "free(" + k + "); (void)0; })";
}

// Värdet som ett ägande fält får: new T(...), en nollpekare.
Text Translator::ownedValue(const FieldDecl& f, const Expr* e) {
  TRY(ct, ownedStruct(f));
  QualType t = f.getType()->getPointeeType().getUnqualifiedType();
  if (const auto* d = dyn_cast<CXXDefaultInitExpr>(e->IgnoreImplicit())) e = d->getExpr();
  if (e->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull) != Expr::NPCK_NotNull)
    return "((" + ct + "){0})";
  // SLV-76: std::exchange(o.f, nullptr) i flyttkonstruktorn: värdet, o.f blir tomt.
  if (const auto* call = dyn_cast<CallExpr>(e->IgnoreImplicit());
      call != nullptr && call->getDirectCallee() != nullptr &&
      call->getDirectCallee()->getQualifiedNameAsString() == "std::exchange" && call->getNumArgs() == 2) {
    const FieldDecl* src = owningField(call->getArg(0));
    if (src == nullptr || !isPath(call->getArg(0)) ||
        call->getArg(1)->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull) == Expr::NPCK_NotNull)
      return fail("std::exchange into the owning field '" + f.getNameAsString() + "' (not translated yet)");
    TRY(q, expr(call->getArg(0)));
    std::string tmp = "pork_ox" + std::to_string(++loops_);
    const std::string clearSize = arrayLength(*src) ? q + ".size = 0; " : "";
    return "({ " + ct + " " + tmp + " = " + q + "; " + q + ".has = 0; " + clearSize + tmp + "; })";
  }
  // f(o.f) med `o.f = nullptr;` först i kroppen (STN-106): som
  // std::exchange ovan. Inget mellan stegen når o.f, så o.f töms redan här.
  if (const Expr* src = e->IgnoreParenImpCasts(); owning_.sanctioned(src) && owningField(src) != nullptr && isPath(src)) {
    TRY(q, expr(src));
    std::string tmp = "pork_ox" + std::to_string(++loops_);
    return "({ " + ct + " " + tmp + " = " + q + "; " + q + ".has = 0; " + tmp + "; })";
  }
  // The field proof guarantees a single transfer from this local.
  if (const auto* ref = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts())) {
    const auto* local = dyn_cast<VarDecl>(ref->getDecl());
    const auto* init = local && local->hasInit() ? local->getInit()->IgnoreParenImpCasts() : nullptr;
    if (isa_and_nonnull<CXXNewExpr>(init) && owning_.sanctioned(init) &&
        ctx_.hasSameType(f.getType(), local->getType()))
      return declRef(*ref);
    // ...or from a local that took over another owner (std::exchange).
    if (const auto* call = dyn_cast_or_null<CallExpr>(init);
        call && call->getNumArgs() == 2 && owning_detail::literalExchange(call) &&
        owning_.sanctioned(call->getArg(0)->IgnoreParenImpCasts()) && owningField(call->getArg(0)) == &f &&
        !arrayLength(f) && ctx_.hasSameType(f.getType(), local->getType()))
      return declRef(*ref);
  }
  const auto* n = dyn_cast<CXXNewExpr>(e->IgnoreImplicit());
  if (n == nullptr) return fail("this value of the owning field '" + f.getNameAsString() + "' (not translated yet)");
  if (n->isArray() && arrayLength(f)) {
    TRY(count, expr(*n->getArraySize()));
    return "({ unsigned long pork_len = " + count + "; PORK_LIMIT(pork_len <= " + bound() + ", " +
           quoted(vectorGrowMessage("owning array")) + "); " +
           heapArrayRequest(*n, "pork_len", n->getAllocatedType()) + "(" + ct + "){1, pork_len, {0}}; })";
  }
  if (n->isArray() || n->getNumPlacementArgs() != 0) return fail("this new-expression");
  TRY(v, newValue(*n, t));
  if (options_.heap) return "({ " + heapRequest(*n, heapBytes(t)) + "((" + ct + "){1, " + v + "}); })";
  return "((" + ct + "){1, " + v + "})";
}

// Initieraren för ett fält (standardinitierare, initieringslistan).
// SLV-117: a pointer field that is not owning is a placeholder in the C
// struct, so that a function that does not use it can be proved. Any use of
// the field (read, write, initialization, comparison) is not translated.
bool Translator::unusedPointer(const FieldDecl* f) {
  if (f == nullptr) return false;
  if (sharedSpec(f->getType()) || functionMember(f)) return true;  // SLV-118
  // std::from_chars_result::ptr has its own model.
  if (fromCharsResult(ctx_.getCanonicalTagType(f->getParent()))) return false;
  return f->getType()->isPointerType() && !owning_.owning(f) && !observedPointer(f);
}

// SLV-201: an observing pointer field `const T *` (STN-172, STN-260) to a
// complete type T that is not polymorphic is a pointer in C: null, or the
// address of an object of T that the loan keeps alive and unchanged.
bool Translator::observedPointer(const FieldDecl* f) {
  if (f == nullptr || !f->getType()->isPointerType() || f->getType().isVolatileQualified()) return false;
  if (sharedSpec(f->getType()) || owning_.owning(f)) return false;
  if (pork::library::systemDeclaration(*f->getParent())) return false;
  if (aliasedPointers_.contains(f)) return false;  // a placeholder (SLV-117)
  return observedPointee(f->getType(), true);
}

// The pointer type `const T *` of an observing pointer (or `T *` when
// writable: a field, SLV-201): T complete, not polymorphic, not void, a
// function, a pointer or an array.
bool Translator::observedPointee(QualType pointer, bool writable) {
  if (!pointer->isPointerType() || pointer.isVolatileQualified()) return false;
  QualType p = pointer->getPointeeType();
  if ((!writable && !p.isConstQualified()) || p.isVolatileQualified() || p->isIncompleteType() || p->isVoidType() ||
      p->isFunctionType() || p->isPointerType() || p->isArrayType() || p->isAtomicType() || p->isMemberPointerType())
    return false;
  const CXXRecordDecl* rd = p->getAsCXXRecordDecl();
  return rd == nullptr || !rd->getDefinition()->isPolymorphic();
}

// The field when e reads an observing pointer field (through implicit
// casts), or an element of an array of them (`r.p[k]`, STN-260).
const FieldDecl* Translator::observedPointerRead(const Expr* e) {
  if (const FieldDecl* f = observedElementRead(e)) return f;
  const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
  const FieldDecl* f = m != nullptr ? asField(m->getMemberDecl()) : nullptr;
  return observedPointer(f) ? f : nullptr;
}

// SLV-201: the field `const T *p[N]` of a struct of C when e reads one of
// its elements, `r.p[k]`.
const FieldDecl* Translator::observedElementRead(const Expr* e) {
  const auto* a = dyn_cast<ArraySubscriptExpr>(e->IgnoreParenImpCasts());
  const auto* m = a != nullptr ? dyn_cast<MemberExpr>(a->getBase()->IgnoreParenImpCasts()) : nullptr;
  const FieldDecl* f = m != nullptr ? asField(m->getMemberDecl()) : nullptr;
  if (f == nullptr || !cObservingArray(*f)) return nullptr;
  return observedPointee(ctx_.getAsConstantArrayType(f->getType())->getElementType()) ? f : nullptr;
}

// What an element of `const T *p[N]` points to: Stone leaves its
// non-null state to the caller (`requires non-empty 'r.p[*]'`), which the
// model does not assume, so the read checks it.
Text Translator::observedElementDeref(const Expr* e) {
  TRY(x, expr(e));
  TRY(t, observedPointerType(e->getType()));
  std::string q = "pork_oe" + std::to_string(++loops_);
  return "(*({ " + t + q + " = " + x + "; " + check(q + " != 0", "observing pointer element is not null") + "; " + q +
         "; }))";
}

Text Translator::observedPointerType(const FieldDecl& f) { return observedPointerType(f.getType()); }

Text Translator::observedPointerType(QualType pointer) {
  TRY(t, cType(pointer->getPointeeType().getUnqualifiedType()));
  return (pointer->getPointeeType().isConstQualified() ? "const " : "") + t + " *";
}

namespace {
QualType bare(QualType t) { return t.getNonReferenceType().getCanonicalType().getUnqualifiedType(); }
}  // namespace

// Whether an object of type outer has a part of type inner (itself, a
// field, a base, an element; a std template's arguments count as held).
bool Translator::holdsPart(QualType outer, QualType inner, int depth) {
  outer = bare(outer);
  inner = bare(inner);
  if (outer == inner) return true;
  if (depth > 8) return true;
  if (const auto* a = ctx_.getAsArrayType(outer)) return holdsPart(a->getElementType(), inner, depth + 1);
  const CXXRecordDecl* rd = outer->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd); spec != nullptr && library::systemDeclaration(*spec)) {
    for (const TemplateArgument& a : spec->getTemplateArgs().asArray())
      if (a.getKind() == TemplateArgument::Type && holdsPart(a.getAsType(), inner, depth + 1)) return true;
    return false;
  }
  for (const FieldDecl* f : rd->fields())
    if (!f->getType()->isPointerType() && !f->getType()->isReferenceType() && holdsPart(f->getType(), inner, depth + 1))
      return true;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (holdsPart(b.getType(), inner, depth + 1)) return true;
  return false;
}

// SLV-201: an input (a parameter or *this) with a writable pointer field.
// The caller may let it point to the same object as another pointer or
// reference field of the same input, or into the input itself (STN-172
// keeps it apart only from the other parameters and *this). The model
// gives each field an object of its own, so such an input is not
// translated when the field's object may be one of those: a field in an
// element of an array or container (there are several), another field
// whose object may hold or be held by it, or a part of the input's own
// value of that type.
Text Translator::writablePointerAlias(QualType root, const std::string& name) {
  struct Target {
    QualType type;
    bool writable;
    bool many;
    const FieldDecl* field;
  };
  std::vector<Target> targets;
  // A recursive type (a field holding its own class) is not translated
  // anyway; its second visit adds nothing here.
  std::set<const CXXRecordDecl*> open;
  bool recursive = false;
  std::function<void(QualType, bool, int)> walk = [&](QualType t, bool many, int depth) {
    t = bare(t);
    if (depth > 8) return;
    if (const auto* a = ctx_.getAsConstantArrayType(t)) {
      walk(a->getElementType(), many || a->getSize().getZExtValue() > 1, depth + 1);
      return;
    }
    if (const auto* a = ctx_.getAsArrayType(t)) {
      walk(a->getElementType(), true, depth + 1);
      return;
    }
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return;
    rd = rd->getDefinition();
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd); spec != nullptr && library::systemDeclaration(*spec)) {
      // Count the element once. The allocator and comparator can name
      // it again without contributing another reference field.
      if (sequenceSpec(spec)) {
        walk(optionalValue(*spec), true, depth + 1);
      } else if (const auto* assoc = assocSpec(t)) {
        if (QualType value = assocValue(*assoc); !value.isNull()) walk(value, true, depth + 1);
      } else {
        for (QualType a : typeArguments(*spec)) walk(a, true, depth + 1);
      }
      return;
    }
    if (library::systemDeclaration(*rd)) return;
    if (!open.insert(rd).second) {
      recursive = true;
      return;
    }
    for (const FieldDecl* f : rd->fields()) {
      QualType ft = f->getType();
      if (ft->isReferenceType()) {
        QualType to = ft.getNonReferenceType();
        targets.push_back({to, !to.isConstQualified(), many, f});
        walk(to, many, depth + 1);
      } else if (ft->isPointerType() && observedPointer(f)) {
        QualType to = ft->getPointeeType();
        targets.push_back({to, !to.isConstQualified(), many, f});
        walk(to, many, depth + 1);
      } else if (!ft->isPointerType()) {
        walk(ft, many, depth + 1);
      }
    }
    for (const CXXBaseSpecifier& b : rd->bases()) walk(b.getType(), many, depth + 1);
    open.erase(rd);
  };
  walk(root, false, 0);
  if (recursive) return std::string();  // its own reason follows (cType)
  for (std::size_t i = 0; i < targets.size(); ++i) {
    const Target& w = targets[i];
    // SLV-36: context references use their own storage, with sharing
    // across iterations of an element loop. Neither representation can
    // account for an alias to another field's target or to owned storage.
    // A const reference can also observe a write to an owned part.
    const CXXRecordDecl* target = w.type->getAsCXXRecordDecl();
    bool port = target != nullptr && target->hasDefinition() && target->getDefinition()->isPolymorphic();
    if (w.field->getType()->isLValueReferenceType() && !port &&
        (reads_ == nullptr || reads_->contains(w.field))) {
      std::string member = "the reference field '" + w.field->getNameAsString() +
                           (w.many ? "' in elements of " : "' of ") + name;
      if (holdsPart(root, w.type, 0))
        return fail(member + " when it may refer into the input itself (not translated yet)");
      for (std::size_t j = 0; j < targets.size(); ++j) {
        const auto& other = targets[j];
        if (j == i || (!w.writable && !other.writable)) continue;
        if (holdsPart(other.type, w.type, 0) || holdsPart(w.type, other.type, 0))
          return fail(member + " when it may share storage with '" + other.field->getNameAsString() +
                      "' (not translated yet)");
      }
    }
    if (!w.writable || !w.field->getType()->isPointerType()) continue;
    std::string why = "the writable pointer member '" + w.field->getNameAsString() + "' of " + name;
    std::string reason;
    if (w.many) {
      reason = why + " when it is in each element of an array or container, and the elements' pointers may point to the "
                     "same object (not translated yet)";
    } else if (holdsPart(root, w.type, 0)) {
      reason = why + " when it may point into " + name + " itself (not translated yet)";
    } else {
      for (std::size_t j = 0; j < targets.size() && reason.empty(); ++j)
        if (j != i && (holdsPart(targets[j].type, w.type, 0) || holdsPart(w.type, targets[j].type, 0)))
          reason = why + " when it may point to the same object as '" + targets[j].field->getNameAsString() +
                   "' (not translated yet)";
    }
    // A placeholder as before (SLV-117): a function that does not use the
    // field is still translated.
    if (!reason.empty()) aliasedPointers_.emplace(w.field, reason);
  }
  return std::string();
}

// SLV-201: an input's observing pointer is null or the address of an object
// of its own with an arbitrary valid value (what the caller lends). The
// object is allocated, so that it outlives a block of the harness (an
// element of an input's array). Two such pointers are never compared, so
// that the caller's objects may be one is not seen.
std::string Translator::observedPointerInput(QualType pointer, const std::string& field) {
  QualType t = pointer->getPointeeType().getUnqualifiedType();
  auto ct = cType(t);
  if (!ct) return "";  // the error is in out_ already (fail)
  std::string o = "pork_o" + std::to_string(++loops_);
  out_.decls.emplace_back("proto:malloc", "void *malloc(unsigned long);\n");
  return "  {\n  " + *ct + " *" + o + " = (" + *ct + " *)malloc(sizeof(" + *ct + "));\n  __CPROVER_assume(" + o +
         " != 0);\n  *" + o + " = " + nondet(*ct) + ";\n" + assumeValid(t, "(*" + o + ")") + "  " + field + " = " +
         nondet("_Bool") + " ? " + o + " : 0;\n  }\n";
}

namespace {
// A std template may hold its arguments' objects through pointers the
// fields do not show (std::vector<T>): its type arguments count, except
// for templates that only refer to objects.
bool holdsArguments(const ClassTemplateSpecializationDecl& spec) {
  if (!library::inStdNamespace(spec)) return false;
  static const std::set<std::string> refers{"span", "basic_string_view", "reference_wrapper", "less",
                                            "greater", "equal_to", "hash", "allocator", "default_delete"};
  const std::string n = spec.getName().str();
  return !refers.contains(n) && n.find("iterator") == std::string::npos;
}
}  // namespace

// SLV-118: std::shared_ptr<T>.
bool Translator::sharedSpec(QualType t) {
  if (t.isNull()) return false;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  return spec != nullptr && spec->getName() == "shared_ptr" && library::inStdNamespace(*spec);
}

// A type whose objects hold a std::shared_ptr: in a field, a base, or a
// template argument (std::vector<T>, std::optional<T>, ...).
bool Translator::holdsShared(QualType t) {
  t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
  if (sharedSpec(t)) return true;
  if (const auto* at = ctx_.getAsArrayType(t)) return holdsShared(at->getElementType());
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
  if (auto it = holdsShared_.find(rd); it != holdsShared_.end()) return it->second;
  holdsShared_[rd] = false;  // a recursive type is found through its other parts
  bool r = false;
  // The fields of a template that is not std's show what it holds.
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd); spec != nullptr && holdsArguments(*spec))
    for (QualType a : typeArguments(*spec))  // a pack too: std::tuple<std::shared_ptr<T>>
      if (holdsShared(a)) r = true;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (holdsShared(b.getType())) r = true;
  for (const FieldDecl* f : rd->fields())
    if (holdsShared(f->getType())) r = true;
  holdsShared_[rd] = r;
  return r;
}

// SLV-118: a std::function member (not a local std::function, SLV-174).
bool Translator::functionMember(const FieldDecl* f) {
  return f != nullptr && localcheck::TypeRules::stdFunction(f->getType()) && !f->getType()->isReferenceType();
}

// A type whose objects hold a std::function member: in a field, of a
// field's or base's type, or of a std template's argument (holdsShared).
bool Translator::holdsFunctionMember(QualType t) {
  t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
  if (const auto* at = ctx_.getAsArrayType(t)) return holdsFunctionMember(at->getElementType());
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
  if (auto it = holdsFunctionMember_.find(rd); it != holdsFunctionMember_.end()) return it->second;
  holdsFunctionMember_[rd] = false;  // a recursive type is found through its other parts
  bool r = false;
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd); spec != nullptr && holdsArguments(*spec))
    for (QualType a : typeArguments(*spec))
      if (holdsFunctionMember(a)) r = true;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (holdsFunctionMember(b.getType())) r = true;
  for (const FieldDecl* f : rd->fields())
    if (functionMember(f) || holdsFunctionMember(f->getType())) r = true;
  holdsFunctionMember_[rd] = r;
  return r;
}

// SLV-118: a std::shared_ptr member is a placeholder, and nothing may drop
// a reference: the last one runs the target's destructor or a deleter the
// type does not show. So no object that holds a shared_ptr is created,
// copied, assigned or destroyed by the function.
std::optional<std::string> Translator::sharedLifetime() {
  // A std::function member is a placeholder too: copying it may allocate
  // and throw, and destroying it runs the target's destructor.
  std::string why;
  auto held = [&](QualType t) {
    if (holdsShared(t)) why = " of type holding a std::shared_ptr (not translated yet)";
    else if (holdsFunctionMember(t)) why = " of type holding a std::function member (not translated yet)";
    else return false;
    return true;
  };
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_);
      md != nullptr && (isa<CXXConstructorDecl>(md) || isa<CXXDestructorDecl>(md)) &&
      held(ctx_.getCanonicalTagType(md->getParent())))
    return std::string(isa<CXXConstructorDecl>(md) ? "constructor" : "destructor") + why;
  for (const ParmVarDecl* p : fd_.parameters()) {
    if (!p->getType()->isReferenceType() && held(p->getType())) return "parameter by value" + why;
    // SLV-118: an input owner would need the other owners of its object.
    if (p->getType()->isReferenceType() && exposesShared(p->getType()))
      return std::string("parameter of type holding a std::shared_ptr (not translated yet)");
  }
  if (held(fd_.getReturnType())) return "return value" + why;
  if (!fd_.hasBody()) return std::nullopt;
  std::optional<std::string> out;
  std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
    if (st == nullptr || out) return;
    // SLV-159: a task translated as a call holds no std::shared_ptr in C.
    if (const Task* task = taskStart(st)) {
      for (const Expr* a : task->args) walk(a);
      return;
    }
    if (taskQuery(st) != nullptr) return;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(st); mc != nullptr && taskVectorOf(*mc) != nullptr) {
      if (auto it = vectorTasks_.find(mc); it != vectorTasks_.end())
        for (const Expr* a : it->second.args) walk(a);
      else
        for (const Expr* a : mc->arguments()) walk(a);
      return;
    }
    if (const auto* rf = dyn_cast<CXXForRangeStmt>(st); rf != nullptr && overTaskVector(*rf)) {
      walk(rf->getBody());
      return;
    }
    if (const auto* ds = dyn_cast<DeclStmt>(st); ds != nullptr && ds->isSingleDecl())
      if (const auto* vd = dyn_cast<VarDecl>(ds->getSingleDecl()); vd != nullptr && taskVectors_.contains(vd))
        return;  // SLV-159: built empty, its elements are results in C
    if (const auto* ds = dyn_cast<DeclStmt>(st))
      for (const Decl* d : ds->decls())
        if (const auto* vd = dyn_cast<VarDecl>(d); vd != nullptr && !tasks_.contains(vd) && !taskVectors_.contains(vd) &&
                                                     !vd->getType()->isReferenceType() &&
                                                     !plainShared(vd->getType()) && held(vd->getType()))
          out = "local variable '" + vd->getNameAsString() + "'" + why;
    if (const auto* e = dyn_cast<Expr>(st)) {
      if ((isa<CXXConstructExpr>(e) || isa<MaterializeTemporaryExpr>(e) || isa<CXXBindTemporaryExpr>(e) ||
           isa<InitListExpr>(e) || isa<CXXNewExpr>(e) || isa<CXXDeleteExpr>(e)) &&
          !plainShared(e->getType()) && held(e->getType()))
        out = "object" + why;
      if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
          oc != nullptr && oc->isAssignmentOp() && !plainShared(oc->getArg(0)->getType()) &&
          held(oc->getArg(0)->getType()))
        out = "assignment to an object" + why;
      if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->isAssignmentOp() &&
                                                       !plainShared(b->getLHS()->getType()) &&
                                                       held(b->getLHS()->getType()))
        out = "assignment to an object" + why;
      if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e))
        if (const CXXMethodDecl* m = mc->getMethodDecl();
            m != nullptr && isa<CXXDestructorDecl>(m) && !plainShared(mc->getImplicitObjectArgument()->getType()) &&
            held(mc->getImplicitObjectArgument()->getType()))
          out = "destructor call" + why;
      // A library function that may change such an object (pop_back,
      // clear, erase, std::swap, sorting) may drop a reference. A function
      // of the program is checked when it is translated itself.
      if (const auto* c = dyn_cast<CallExpr>(e)) {
        const FunctionDecl* callee = c->getDirectCallee();
        // Accessors give a reference and change nothing: a change through
        // it is an assignment or call of its own, checked here.
        static const std::set<std::string> accessors{"operator[]", "at", "front", "back", "begin", "end",
                                                     "rbegin", "rend", "data", "find", "value", "operator*",
                                                     "operator->"};
        if (callee != nullptr && pork::library::systemDeclaration(*callee) &&
            !(isa<CXXMethodDecl>(callee) && accessors.contains(memberName(*cast<CXXMethodDecl>(callee))))) {
          const auto* m = dyn_cast<CXXMethodDecl>(callee);
          unsigned first = 0;
          if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) {
            if (m != nullptr && !m->isConst() && !plainShared(mc->getImplicitObjectArgument()->getType()) &&
                held(mc->getImplicitObjectArgument()->getType()))
              out = "call to '" + callee->getQualifiedNameAsString() + "' on an object" + why;
          } else if (isa<CXXOperatorCallExpr>(c) && m != nullptr && objectMember(m)) {
            first = 1;
            if (!m->isConst() && !plainShared(c->getArg(0)->getType()) && held(c->getArg(0)->getType()))
              out = "call to '" + callee->getQualifiedNameAsString() + "' on an object" + why;
          }
          for (unsigned i = first; i < c->getNumArgs(); ++i) {
            QualType at = c->getArg(i)->getType();
            QualType pt = i - first < callee->getNumParams() ? callee->getParamDecl(i - first)->getType() : QualType();
            bool mutRef = !pt.isNull() && (pt->isReferenceType() || pt->isPointerType()) &&
                          !pt->getPointeeType().isConstQualified();
            if ((mutRef || pt.isNull()) && !plainShared(at) && held(at))
              out = "call to '" + callee->getQualifiedNameAsString() + "' with an object" + why;
          }
        }
      }
    }
    if (const auto* lam = dyn_cast<LambdaExpr>(st)) walk(lam->getBody());
    for (const Stmt* c : st->children()) walk(c);
  };
  walk(fd_.getBody());
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd_))
    for (const CXXCtorInitializer* init : ctor->inits()) walk(init->getInit());
  return out;
}

std::string Translator::unusedPointerStruct() {
  std::string name = "struct pork_unused_ptr";
  if (types_.insert(name).second) out_.decls.emplace_back(name, name + " {\n  unsigned long id;\n};\n");
  return name;
}

// The field when e reads one (through implicit casts): its identity in C.
// Only null matters to the model: id 0 is null, any other id an object
// the proof knows nothing about.
const FieldDecl* Translator::unusedPointerRead(const Expr* e) {
  const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
  const FieldDecl* f = m != nullptr ? asField(m->getMemberDecl()) : nullptr;
  return unusedPointer(f) ? f : nullptr;
}

Text Translator::unusedPointerId(const Expr* e) {
  const auto* m = cast<MemberExpr>(e->IgnoreParenImpCasts());
  allowUnusedPointer_ = true;
  Text x = member(*m);
  allowUnusedPointer_ = false;
  if (!x) return x;
  return "(" + *x + ").id";
}

bool Translator::nullConstant(const Expr* e) {
  return e->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull) != Expr::NPCK_NotNull;
}

Text Translator::unusedPointerUse(const FieldDecl& f) {
  if (functionMember(&f))  // SLV-118: not called, tested, copied or assigned
    return fail("a use of the std::function member '" + f.getNameAsString() + "'");
  if (auto a = aliasedPointers_.find(&f); a != aliasedPointers_.end()) return fail(a->second);
  return fail("pointer member '" + f.getNameAsString() + "' of type " + f.getType().getAsString() +
              " (not translated yet)");
}

// SLV-201: the value an observing pointer field is given: null, `&x`,
// another observing field, or a pointer parameter. A get_if pointer is
// bound to a hidden local in C, so it is not stored.
Text Translator::observedPointerValue(const FieldDecl& f, const Expr* e) {
  return observedPointerValue(f.getNameAsString(), e);
}

Text Translator::observedPointerValue(const std::string& name, const Expr* e) {
  if (nullConstant(e)) return std::string("0");
  const Expr* v = e->IgnoreParenImpCasts();
  const auto* u = dyn_cast<UnaryOperator>(v);
  const auto* dr = dyn_cast<DeclRefExpr>(v);
  const auto* pv = dr != nullptr ? dyn_cast<ParmVarDecl>(dr->getDecl()) : nullptr;
  if (u != nullptr && u->getOpcode() == UO_AddrOf && addressOfCopy(u->getSubExpr()))
    return fail("the address of a parameter passed by copy, stored in the pointer member '" +
                name + "' (not translated)");
  if ((u != nullptr && u->getOpcode() == UO_AddrOf) || observedPointerRead(v) != nullptr ||
      (pv != nullptr && observing_.contains(pv)))
    return expr(e);
  return fail("the value of the pointer member '" + name +
              "' (use null, &x, a pointer member or a pointer parameter)");
}

// Is x (in `&x`) part of an object that is a copy in C: a `const T&`
// parameter passed as a value, or *this as a value? Its address would die
// with the function, where the C++ object lives on.
bool Translator::addressOfCopy(const Expr* e) {
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (const auto* m = dyn_cast<MemberExpr>(e)) {
      if (m->isArrow()) return isThis(m->getBase()) && !selfIsPointer();
      e = m->getBase();
    } else if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
      e = a->getBase();
    } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e); oc != nullptr && oc->getOperator() == OO_Subscript) {
      e = oc->getArg(0);
    } else {
      break;
    }
  }
  if (isThis(e)) return !selfIsPointer();
  const auto* dr = dyn_cast<DeclRefExpr>(e);
  const auto* pv = dr != nullptr ? dyn_cast<ParmVarDecl>(dr->getDecl()) : nullptr;
  return pv != nullptr && pv->getType()->isReferenceType() && !viaPointer(pv->getType(), &fd_);
}

Text Translator::fieldInit(const FieldDecl& f, const Expr* e) {
  if (observedPointer(&f)) return observedPointerValue(f, e);
  if (unusedPointer(&f)) {
    if (nullConstant(e)) return std::string("(struct pork_unused_ptr){0}");
    return unusedPointerUse(f);
  }
  if (owning_.owning(&f)) return ownedValue(f, e);
  return expr(e);
}

Text Translator::uniqueStruct(const ClassTemplateSpecializationDecl& spec) {
  const TemplateArgumentList& args = spec.getTemplateArgs();
  if (args.size() != 2 || args[0].getKind() != TemplateArgument::Type) return fail("type " + recordName(spec));
  QualType t = args[0].getAsType();
  if (t->isArrayType()) return uniqueArrayStruct(spec);
  const auto* del = dyn_cast_or_null<ClassTemplateSpecializationDecl>(args[1].getAsType()->getAsCXXRecordDecl());
  if (del == nullptr || del->getSpecializedTemplate()->getQualifiedNameAsString() != "std::default_delete")
    return fail("std::unique_ptr with a custom deleter (not translated yet)");
  if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition() &&
                                                       rd->getDefinition()->isPolymorphic() &&
                                                       !rd->getDefinition()->isEffectivelyFinal()) {
    // SLV-190: the object may be of any class derived from T. The model
    // keeps only the presence bit here. A known local also keeps the
    // actual object separately, including for destruction.
    const CXXDestructorDecl* d = rd->getDefinition()->getDestructor();
    if (d == nullptr || !d->isVirtual())
      return fail("std::unique_ptr to a polymorphic type without a virtual destructor");
    std::string name = "struct uo_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
    if (types_.contains(name)) return name;
    types_.insert(name);
    out_.decls.emplace_back(name, name + " {\n  _Bool has;\n};\n");
    return name;
  }
  if (destroys(t) && directDestructor(t) == nullptr)  // SLV-77
    return fail("std::unique_ptr to " + t.getAsString() +
                ", whose members or bases run user-provided destructors (not translated yet)");
  std::string name = "struct u_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  TRY(vt, cType(t));
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n  _Bool has;\n  " + vt + " v;\n};\n");
  return name;
}

// SLV-190: the class T of a std::unique_ptr<T> (or a reference to one) that
// may own an object of a class derived from T, or nullptr.
const CXXRecordDecl* Translator::polymorphicPointee(QualType t) {
  const auto* spec = uniqueSpec(t.getNonReferenceType());
  if (spec == nullptr || spec->getTemplateArgs().size() != 2 ||
      spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return nullptr;
  const CXXRecordDecl* rd = spec->getTemplateArgs()[0].getAsType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return nullptr;
  rd = rd->getDefinition();
  return rd->isPolymorphic() && !rd->isEffectivelyFinal() ? rd : nullptr;
}

// SLV-190: a std::unique_ptr<T> (C type ct) taking over the object of the
// std::unique_ptr<D> x, D derived from T: only whether there is one is kept.
Text Translator::polymorphicOwnerFrom(const Expr* x, const std::string& ct) {
  const auto* from = uniqueSpec(x->getType());
  if (from == nullptr) return fail("std::unique_ptr from " + x->getType().getAsString());
  if (uniqueArrayElement(*from) != nullptr) return fail("std::unique_ptr from " + x->getType().getAsString());
  TRY(v, uniqueFrom(x));
  TRY(fct, cType(x->getType().getNonReferenceType().getUnqualifiedType()));
  if (fct == ct) return v;
  std::string tmp = "pork_po" + std::to_string(++loops_);
  return "({ " + fct + " " + tmp + " = " + v + "; ((" + ct + "){" + tmp + ".has}); })";
}

// SLV-190: std::make_unique<D>(args) of a D that is not final, as statements
// that declare the C variable var and build the D in it: D's own
// constructor of the program, or D's value with no arguments.
Text Translator::polymorphicObject(const CallExpr& c, const FunctionDecl& callee, const std::string& var) {
  QualType t = uniqueSpec(c.getType())->getTemplateArgs()[0].getAsType();
  const auto* ce = makeUniqueConstruct(callee);
  const CXXConstructorDecl* ctor = ce == nullptr ? nullptr : ce->getConstructor();
  TRY(vt, cType(t));
  if (ctor != nullptr && ctor->isUserProvided() && !ctor->isCopyOrMoveConstructor() &&
      pork::library::projectDeclaration(*ctor)) {
    TRY(call, makeUniqueCall(*ctor, c, "&" + var));
    return vt + " " + var + " = " + nondet(vt) + "; " + call + ";";
  }
  if (c.getNumArgs() == 0 && ctor != nullptr && !ctor->isUserProvided()) {
    TRY(v, valueInit(t));
    return vt + " " + var + " = " + v + ";";
  }
  return fail("std::make_unique of a class that is not final with these arguments (not translated yet)");
}

// SLV-190: the std::make_unique<D> call that makes the local owner vd, when
// its object is a D for as long as vd lives: vd is a local std::unique_ptr
// to a polymorphic type, made by std::make_unique<D> of a class D of the
// program, and every use of vd is the object of `->` or `*` for a call of a
// virtual function, or a test (`if (p)`, `p == nullptr`), none in a lambda.
// Nothing else can give vd another object: no move from it, assignment,
// reset, swap or reference to it.
const CallExpr* Translator::knownDynamicMake(const VarDecl& vd) const {
  if (!vd.isLocalVarDecl() || vd.isStaticLocal() || vd.getType()->isReferenceType() || vd.getInit() == nullptr ||
      polymorphicPointee(vd.getType()) == nullptr || !fd_.hasBody())
    return nullptr;
  const Expr* e = vd.getInit();
  const CallExpr* make = nullptr;
  for (int depth = 0; depth < 8 && make == nullptr; ++depth) {
    e = e->IgnoreImplicit();
    if (const auto* ce = dyn_cast<CXXConstructExpr>(e)) {
      if (ce->getNumArgs() != 1 || !pork::library::systemDeclaration(*ce->getConstructor())) return nullptr;
      e = ce->getArg(0);
      continue;
    }
    const auto* call = dyn_cast<CallExpr>(e);
    const FunctionDecl* fd = call == nullptr ? nullptr : call->getDirectCallee();
    if (fd == nullptr || fd->getQualifiedNameAsString() != "std::make_unique" || uniqueSpec(call->getType()) == nullptr)
      return nullptr;
    make = call;
  }
  if (make == nullptr) return nullptr;
  const CXXRecordDecl* d = uniqueSpec(make->getType())->getTemplateArgs()[0].getAsType()->getAsCXXRecordDecl();
  if (d == nullptr || (d = d->getDefinition()) == nullptr || d->isAbstract() ||
      !pork::library::projectDeclaration(*d))
    return nullptr;
  struct Uses : DynamicRecursiveASTVisitor {
    const VarDecl* v = nullptr;
    std::set<const DeclRefExpr*> ok;
    bool other = false;
    int lambdas = 0;
    const DeclRefExpr* ref(const Expr* x) const {
      const auto* r = x == nullptr ? nullptr : dyn_cast<DeclRefExpr>(x->IgnoreParenImpCasts());
      return r != nullptr && r->getDecl() == v ? r : nullptr;
    }
    bool TraverseLambdaExpr(LambdaExpr* l) override {
      ++lambdas;
      bool r = DynamicRecursiveASTVisitor::TraverseLambdaExpr(l);
      --lambdas;
      return r;
    }
    bool VisitCXXMemberCallExpr(CXXMemberCallExpr* mc) override {
      const CXXMethodDecl* md = mc->getMethodDecl();
      if (md == nullptr) return true;
      const Expr* o = mc->getImplicitObjectArgument();
      if (isa<CXXConversionDecl>(md) && md->getReturnType()->isBooleanType()) {
        if (const DeclRefExpr* r = ref(o)) ok.insert(r);
        return true;
      }
      if (!md->isVirtual()) return true;
      if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(o->IgnoreParenImpCasts());
          oc != nullptr && oc->getNumArgs() == 1 && (oc->getOperator() == OO_Arrow || oc->getOperator() == OO_Star))
        if (const DeclRefExpr* r = ref(oc->getArg(0))) ok.insert(r);
      return true;
    }
    bool VisitCXXOperatorCallExpr(CXXOperatorCallExpr* oc) override {
      if ((oc->getOperator() == OO_EqualEqual || oc->getOperator() == OO_ExclaimEqual) && oc->getNumArgs() == 2)
        for (unsigned i = 0; i < 2; ++i)
          if (const DeclRefExpr* r = ref(oc->getArg(i));
              r != nullptr && oc->getArg(1 - i)->IgnoreParenImpCasts()->getType()->isNullPtrType())
            ok.insert(r);
      return true;
    }
    // `p != nullptr` (C++20): only its written form is traversed.
    bool VisitCXXRewrittenBinaryOperator(CXXRewrittenBinaryOperator* rb) override {
      CXXRewrittenBinaryOperator::DecomposedForm f = rb->getDecomposedForm();
      if (f.Opcode != BO_EQ && f.Opcode != BO_NE) return true;
      if (const DeclRefExpr* r = ref(f.LHS); r != nullptr && f.RHS->IgnoreParenImpCasts()->getType()->isNullPtrType())
        ok.insert(r);
      if (const DeclRefExpr* r = ref(f.RHS); r != nullptr && f.LHS->IgnoreParenImpCasts()->getType()->isNullPtrType())
        ok.insert(r);
      return true;
    }
    bool VisitDeclRefExpr(DeclRefExpr* r) override {
      if (r->getDecl() == v && (lambdas > 0 || !ok.contains(r))) other = true;
      return true;
    }
  } uses;
  uses.v = &vd;
  // Parents are visited before their children: the uses are known before
  // each reference is.
  uses.TraverseStmt(const_cast<Stmt*>(fd_.getBody()));
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd_))
    for (const CXXCtorInitializer* init : ctor->inits()) uses.TraverseStmt(init->getInit());
  return uses.other ? nullptr : make;
}

// SLV-190: a dispatching call p->f(...) or (*p).f(...) through a local owner
// whose object is known to be a D (knownDynamic_): D's own f on that object,
// after the check that p owns one. Only an f that D itself declares, with no
// pointer parameter or pointer result; std::nullopt otherwise, and the call
// uses the interface contract.
std::optional<Text> Translator::knownDynamicCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object,
                                                 unsigned first) {
  if (object == nullptr) return std::nullopt;
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(object->IgnoreParenImpCasts());
  if (oc == nullptr || oc->getNumArgs() != 1) return std::nullopt;
  const auto* r = dyn_cast<DeclRefExpr>(oc->getArg(0)->IgnoreParenImpCasts());
  const auto* vd = r == nullptr ? nullptr : dyn_cast<VarDecl>(r->getDecl());
  auto it = vd == nullptr ? knownDynamic_.end() : knownDynamic_.find(vd);
  if (it == knownDynamic_.end()) return std::nullopt;
  auto useContract = [&]() -> std::optional<Text> {
    // The interface contract does not update the kept D. If the call
    // can change what its destructor reads, keep the general check.
    if (!md.isConst() && destroys(ctx_.getCanonicalTagType(it->second.type))) out_.destroysPolymorphic = true;
    return std::nullopt;
  };
  const CXXMethodDecl* ov = md.getCorrespondingMethodInClass(it->second.type, /*MayBeBase=*/false);
  if (ov == nullptr || ov->isPureVirtual() || ov->getParent() != it->second.type || isTrustedCallee(*ov) ||
      returnsPath(*ov) || ov->getReturnType()->isPointerType() || ov->getNumParams() + first != c.getNumArgs())
    return useContract();
  for (const ParmVarDecl* p : ov->parameters())
    if (p->getType()->isPointerType() || p->getType()->isFunctionPointerType()) return useContract();
  TRY(owned, polymorphicReceiver(object));
  const std::string& o = it->second.object;
  std::string args = ov->isConst() && !constSelfPointer(*ov) ? o : "&" + o;
  for (unsigned i = first; i < c.getNumArgs(); ++i) {
    QualType pt = ov->getParamDecl(i - first)->getType();
    if (const StringLiteral* lit = stringLiteralArg(c.getArg(i), pt)) {
      args += ", " + cStringLiteral(*lit);
    } else if (viaPointer(pt, ov)) {
      TRY(a, pointerArgument(pt, c.getArg(i)));
      args += ", " + a;
    } else {
      TRY(a, expr(c.getArg(i)));
      args += ", " + a;
    }
  }
  std::string name = cFunctionName(*ov);
  if (inContract_) out_.contractCallees.insert(usrOf(*ov));
  if (!ov->isDefined()) {
    externalCall(*ov, name);
    out_.contractUsrs.emplace(name, usrOf(*ov));
  }
  out_.devirtualized.insert(usrOf(*ov));
  return Text("(" + owned + name + "(" + args + "))");
}

// SLV-190: the receiver p->f() or (*p).f() of a dispatching call through a
// std::unique_ptr<T> that may own a derived object: the check that p owns
// one, as for operator-> and operator*; "" for any other receiver.
Text Translator::polymorphicReceiver(const Expr* object) {
  if (object == nullptr) return std::string();
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(object->IgnoreParenImpCasts());
  if (oc == nullptr || oc->getNumArgs() != 1 || (oc->getOperator() != OO_Arrow && oc->getOperator() != OO_Star))
    return std::string();
  if (polymorphicPointee(oc->getArg(0)->getType()) == nullptr) return std::string();
  if (!isPath(oc->getArg(0))) return fail("std::unique_ptr::operator-> on a temporary");
  TRY(o, expr(oc->getArg(0)));
  std::string member = oc->getOperator() == OO_Arrow ? "operator->" : "operator*";
  return "__CPROVER_assert((" + o + ").has, " +
         quoted("precondition of 'std::unique_ptr::" + member + "': get() != nullptr") + "), ";
}

// SLV-146: std::unique_ptr<T[]> owns an array whose number of elements the
// type does not carry. The model carries it: has, size and the elements, at
// most the bound like a std::vector. Element types that run no destructor.
const Type* Translator::uniqueArrayElement(const ClassTemplateSpecializationDecl& spec) {
  const TemplateArgumentList& args = spec.getTemplateArgs();
  if (args.size() != 2 || args[0].getKind() != TemplateArgument::Type) return nullptr;
  const auto* at = dyn_cast<IncompleteArrayType>(args[0].getAsType().getCanonicalType().getTypePtr());
  return at == nullptr ? nullptr : at->getElementType().getTypePtr();
}

Text Translator::uniqueArrayStruct(const ClassTemplateSpecializationDecl& spec) {
  const TemplateArgumentList& args = spec.getTemplateArgs();
  const auto* at = dyn_cast<IncompleteArrayType>(args[0].getAsType().getCanonicalType().getTypePtr());
  if (at == nullptr) return fail("std::unique_ptr to an array of known bound");
  const auto* del = dyn_cast_or_null<ClassTemplateSpecializationDecl>(args[1].getAsType()->getAsCXXRecordDecl());
  if (del == nullptr || del->getSpecializedTemplate()->getQualifiedNameAsString() != "std::default_delete")
    return fail("std::unique_ptr with a custom deleter (not translated yet)");
  QualType et = at->getElementType();
  if (destroys(et) || et->isArrayType())
    return fail("std::unique_ptr<T[]> with elements of type " + et.getAsString() + " (not translated yet)");
  std::string name = "struct ua_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  TRY(ect, cType(et));
  types_.insert(name);
  out_.assumptions.insert(std::string(kUniqueArray) + " size <= " + std::to_string(options_.vectorBound));
  out_.bounded = true;
  otherBound_ = true;
  out_.decls.emplace_back(name, name + " {\n  _Bool has;\n  unsigned long size;\n  " + ect + " data[" + arrayCap() +
                                    "];\n};\n");
  return name;
}

// buf[i] ([unique.ptr.runtime.observers]): get() != nullptr, and i less than
// the number of elements of the array. The index is computed once; after a
// failed check (the prover goes on) the slot stays inside the C array.
Text Translator::uniqueArrayIndex(const std::string& o, const Expr* index) {
  TRY(i, expr(index));
  std::string ix = "pork_uai" + std::to_string(++loops_);
  std::string op = std::string(kUniqueArray) + "::operator[]";
  return "(*({ unsigned long " + ix + " = (unsigned long)(" + i + "); " +
         check(o + ".has", "precondition of '" + op + "': get() != nullptr") + "; " +
         check(ix + " < " + o + ".size && " + ix + " < " + arrayCap(),
               "precondition of '" + op + "': index < number of elements") +
         "; &" + o + ".data[" + ix + " < " + arrayCap() + " ? " + ix + " : 0]; }))";
}

// std::make_unique<T[]>(n): n value-initialized elements; n more than the
// bound is a finding, as for a std::vector of n elements.
Text Translator::uniqueArrayMake(const CallExpr& c, QualType elem) {
  if (c.getNumArgs() != 1) return fail("std::make_unique<T[]> with these arguments (not translated yet)");
  if (auto big = tooLarge(kUniqueArray, c.getArg(0))) return fail(*big);
  TRY(ct, cType(c.getType()));
  TRY(n, expr(c.getArg(0)));
  TRY(v, valueInit(elem));
  std::string k = std::to_string(++loops_);
  std::string t = "pork_ua" + k, count = "pork_uan" + k, i = "pork_uak" + k;
  return "({ unsigned long " + count + " = (unsigned long)(" + n + "); " + ct + " " + t + " = ((" + ct + "){0}); " +
         "PORK_LIMIT(" + count + " <= " + bound() + ", " + quoted(vectorGrowMessage(kUniqueArray)) + "); " +
         heapArrayRequest(c, count, elem) +
         "for (unsigned long " + i + " = 0; " + i + " < " + count + " && " + i + " < " + bound() + "; ++" + i + ") " +
         t + ".data[" + i + "] = " + v + "; " + t + ".has = 1; " + t + ".size = " + count + " <= " + bound() + " ? " +
         count + " : " + bound() + "; " + t + "; })";
}

// Har en flyttad T delar med ett bestämt värde efteråt? En flyttad
// std::unique_ptr är tom ([unique.ptr.single.ctor], [unique.ptr.single.asgn]),
// också som fält i en klass med implicit flytt, i en pair/tuple eller i en
// optional.
bool Translator::hasUniqueParts(QualType t, int depth) {
  t = t.getCanonicalType().getNonReferenceType().getUnqualifiedType();
  if (depth > 16) return false;
  if (uniqueSpec(t) != nullptr || indirectSpec(t) != nullptr) return true;
  if (depth == 0 && sharedOwnerSpec(t) != nullptr) return true;  // SLV-118: a local owner, moved from
  if (const auto* at = ownedArray(t)) return hasUniqueParts(at->getElementType(), depth + 1);
  if (const auto* spec = optionalSpec(t)) return hasUniqueParts(optionalValue(*spec), depth + 1);
  if (const auto* spec = tupleSpec(t)) {
    for (QualType e : tupleElements(*spec))
      if (hasUniqueParts(e, depth + 1)) return true;
    return false;
  }
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  if (pork::library::systemDeclaration(*rd)) {
    // Andra std-typer (vector<unique_ptr<T>> ...): flyttade har ospecificerat
    // innehåll, som Stone inte låter läsas; inga delar att tömma här.
    return false;
  }
  for (const FieldDecl* f : allFields(*rd))
    if (!f->getType()->isReferenceType() && hasUniqueParts(f->getType(), depth + 1)) return true;
  return false;
}

// C-satser som tömmer unique_ptr-delarna i den flyttade vägen `path`.
Text Translator::clearMoved(QualType t, const std::string& path, int depth) {
  t = t.getCanonicalType().getNonReferenceType().getUnqualifiedType();
  if (depth > 16) return fail("move of a deeply nested type");
  if (uniqueSpec(t) != nullptr || indirectSpec(t) != nullptr) return path + ".has = 0; ";
  if (depth == 0 && sharedOwnerSpec(t) != nullptr) return path + ".p = 0; ";  // SLV-118
  if (const auto* at = ownedArray(t)) {
    if (!hasUniqueParts(at->getElementType())) return std::string();
    std::string k = "pork_mk" + std::to_string(++loops_);
    TRY(inner, clearMoved(at->getElementType(), path + ".v[" + k + "]", depth + 1));
    return "for (unsigned long " + k + " = 0; " + k + " < " + llvm::toString(at->getSize(), 10, false) + "ul; ++" +
           k + ") { " + inner + "} ";
  }
  if (const auto* spec = optionalSpec(t)) return clearMoved(optionalValue(*spec), path + ".v", depth + 1);
  std::string out;
  if (const auto* spec = tupleSpec(t)) {
    std::vector<QualType> els = tupleElements(*spec);
    for (std::size_t i = 0; i < els.size(); ++i) {
      TRY(x, clearMoved(els[i], path + "." + tupleField(*spec, i), depth + 1));
      out += x;
    }
    return out;
  }
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || pork::library::systemDeclaration(*rd->getDefinition())) return out;
  for (const FieldDecl* f : allFields(*rd->getDefinition()))
    if (!f->getType()->isReferenceType()) {
      TRY(x, clearMoved(f->getType(), path + "." + cField(*f), depth + 1));
      out += x;
    }
  return out;
}

// Källan till en flytt (std::move(x) eller static_cast<T&&>(x)), om den är
// en väg; annars nullptr.
const Expr* Translator::movedPath(const Expr* arg) {
  const Expr* e = arg->IgnoreImplicit();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr()->IgnoreImplicit();
  if (const auto* c = dyn_cast<CallExpr>(e)) {
    const FunctionDecl* f = c->getDirectCallee();
    if (f != nullptr && f->getQualifiedNameAsString() == "std::move" && c->getNumArgs() == 1)
      return isPath(c->getArg(0)) ? c->getArg(0) : nullptr;
  }
  if (const auto* sc = dyn_cast<CXXStaticCastExpr>(e); sc != nullptr && sc->getType()->isRValueReferenceType())
    return isPath(sc->getSubExpr()) ? sc->getSubExpr() : nullptr;
  return nullptr;
}

// Värdet av en flytt ur arg (konstruktor eller tilldelning, T&&): har T
// unique_ptr-delar töms de i källan efter kopian.
Text Translator::movedValue(const Expr* arg) {
  QualType t = arg->getType().getNonReferenceType().getUnqualifiedType();
  if (!arg->isXValue() || !hasUniqueParts(t)) return expr(arg);
  // En temporär läses aldrig efter flytten (förstörelsen av en sådan med egen
  // destruktor avvisas, utom en tom unique_ptr): inget att tömma.
  if (isa<MaterializeTemporaryExpr>(arg->IgnoreParenNoopCasts(ctx_))) return expr(arg);
  const Expr* src = movedPath(arg);
  if (src == nullptr) return fail("move of " + t.getAsString() + " from this expression (not translated yet)");
  TRY(ct, cType(t));
  TRY(q, expr(src));
  TRY(clear, clearMoved(t, q));
  std::string tmp = "pork_um" + std::to_string(++loops_);
  return "({ " + ct + " " + tmp + " = " + q + "; " + clear + tmp + "; })";
}

std::string Translator::uniqueDeref(const std::string& o, const std::string& member) {
  return "(*(__CPROVER_assert(" + o + ".has, " +
         quoted("precondition of 'std::unique_ptr::" + member + "': get() != nullptr") + "), &" + o + ".v))";
}

// Ett nytt unique_ptr-värde ur x: en flytt ur en väg (std::move(q)) tömmer q
// ([unique.ptr.single.ctor]: u.get() == nullptr efteråt).
Text Translator::uniqueFrom(const Expr* x) {
  if (uniqueSpec(x->getType()) == nullptr) return fail("std::unique_ptr from " + x->getType().getAsString());
  if (x->isLValue()) return fail("std::unique_ptr from an lvalue");
  return movedValue(x);
}

Text Translator::uniqueConstruct(const CXXConstructExpr& c) {
  std::vector<const Expr*> args;
  for (const Expr* a : c.arguments())
    if (!isa<CXXDefaultArgExpr>(a)) args.push_back(a);
  TRY(ct, cType(c.getType()));
  if (args.empty() || (args.size() == 1 && args[0]->getType()->isNullPtrType())) return "((" + ct + "){0})";
  if (args.size() == 1 && uniqueSpec(args[0]->getType()) == uniqueSpec(c.getType())) return uniqueFrom(args[0]);
  if (args.size() == 1 && polymorphicPointee(c.getType()) != nullptr && uniqueSpec(args[0]->getType()) != nullptr)
    return polymorphicOwnerFrom(args[0], ct);  // SLV-190
  // SLV-75: `std::unique_ptr<T> u{o.release()}`: u takes over o's value.
  if (const auto* mc = args.size() == 1 ? dyn_cast<CXXMemberCallExpr>(args[0]->IgnoreParenImpCasts()) : nullptr;
      mc != nullptr && mc->getMethodDecl() != nullptr && releasedField(*mc->getMethodDecl()) != nullptr &&
      polymorphicPointee(c.getType()) == nullptr &&
      ctx_.hasSameType(uniqueSpec(c.getType())->getTemplateArgs()[0].getAsType().getCanonicalType(),
                       releasedField(*mc->getMethodDecl())->getType()->getPointeeType().getCanonicalType())) {
    TRY(owned, ownedStruct(*releasedField(*mc->getMethodDecl())));
    TRY(x, releaseConsumed(args[0]));
    std::string tmp = "pork_rel" + std::to_string(++loops_);
    return "({ " + owned + " " + tmp + " = " + x + "; (" + ct + "){" + tmp + ".has, " + tmp + ".v}; })";
  }
  return fail("constructor of " + recordName(*uniqueSpec(c.getType())) + " (not translated yet)");
}

Text Translator::uniqueCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
  std::string member = memberName(md);
  unsigned nargs = c.getNumArgs() - first;
  TRY(o, objectExpr(object));
  if (member == "operator bool" && nargs == 0) return "(" + o + ").has";
  if (!isPath(object)) return fail("std::unique_ptr::" + member + " on a temporary");
  if (uniqueArrayElement(*uniqueSpec(object->getType())) != nullptr) {  // SLV-146
    if (member == "operator[]" && nargs == 1) return uniqueArrayIndex(o, c.getArg(first));
    if (member == "get" || member == "release" || member == "operator*" || member == "operator->")
      return fail(std::string(kUniqueArray) + "::" + member + " (not translated yet)");
  }
  // SLV-190: the object, of an unknown class derived from T, is not in the
  // model; only a dispatching call reaches it (polymorphicReceiver).
  if (polymorphicPointee(object->getType()) != nullptr &&
      (member == "operator*" || member == "operator->" || member == "get" || member == "release"))
    return fail("std::unique_ptr::" + member + " of a std::unique_ptr to a polymorphic type, other than for a "
                "dispatching call (not translated yet)");
  if (member == "operator*" && nargs == 0) return uniqueDeref(o, member);
  // p->f(): objektet för f är *p (ett lvalue i C, med kontrollen).
  if (member == "operator->" && nargs == 0) return uniqueDeref(o, member);
  if (member == "get" && nargs == 0) {
    QualType t = uniqueSpec(object->getType())->getTemplateArgs()[0].getAsType();
    TRY(vt, cType(t));
    return "(" + o + ".has ? &" + o + ".v : (" + vt + "*)0)";
  }
  QualType pointee = uniqueSpec(object->getType())->getTemplateArgs()[0].getAsType();
  if (member == "reset" && (nargs == 0 || (nargs == 1 && (isa<CXXDefaultArgExpr>(c.getArg(first)) ||
                                                         c.getArg(first)->getType()->isNullPtrType())))) {
    TRY(destroy, ownedDestruction(pointee, o));  // SLV-77
    return "(" + (destroy.empty() ? "" : destroy + ", ") + o + ".has = 0, (void)0)";
  }
  if (member == "operator=" && nargs == 1) {
    const Expr* a = c.getArg(first);
    TRY(destroy, ownedDestruction(pointee, o));  // SLV-77: det gamla objektet
    if (a->getType()->isNullPtrType())
      return "(" + (destroy.empty() ? "" : destroy + ", ") + o + ".has = 0, " + o + ")";
    TRY(oct, cType(object->getType().getNonReferenceType().getUnqualifiedType()));
    TRY(x, polymorphicPointee(object->getType()) != nullptr ? polymorphicOwnerFrom(a, oct) : uniqueFrom(a));
    if (destroy.empty()) return "(" + o + " = " + x + ")";
    // [unique.ptr.single.asgn]: reset(u.release()): det nya värdet tas först, sedan förstörs det gamla.
    TRY(ct, cType(object->getType().getNonReferenceType().getUnqualifiedType()));
    std::string tmp = "pork_ua" + std::to_string(++loops_);
    return "({ " + ct + " " + tmp + " = " + x + "; " + destroy + "; " + o + " = " + tmp + "; " + o + "; })";
  }
  if (member == "swap" && nargs == 1) return swapPaths(object, c.getArg(first), "std::unique_ptr::swap");
  return fail("std::unique_ptr::" + member + " (not translated yet)");
}

// make_unique<T>(): värdeinitierat T; make_unique<T>(x) med x av typen T
// (eller ett tal): en kopia. ==/!= mot nullptr.
std::optional<Text> Translator::uniqueFunction(const CallExpr& c, const FunctionDecl& callee) {
  std::string n = callee.getQualifiedNameAsString();
  if (n == "std::make_unique" && uniqueSpec(c.getType()) != nullptr) {
    QualType t = uniqueSpec(c.getType())->getTemplateArgs()[0].getAsType();
    if (const Type* et = uniqueArrayElement(*uniqueSpec(c.getType())))  // SLV-146
      return uniqueArrayMake(c, QualType(et, 0));
    auto ct = cType(c.getType());
    if (!ct) return Text(std::unexpected(ct.error()));
    // SLV-259: make_unique<T> requests sizeof(T) ([unique.ptr.create]: new T).
    const std::string request = heapRequest(c, heapBytes(t));
    auto counted = [&](std::string text) { return request.empty() ? text : "({ " + request + text + "; })"; };
    // SLV-190: the owner keeps only that it owns an object, so the object
    // is built (its constructor runs, with its precondition) and dropped.
    if (polymorphicPointee(c.getType()) != nullptr) {
      auto built = polymorphicObject(c, callee, "pork_mu" + std::to_string(++loops_));
      if (!built) return built;
      return Text(counted("({ " + *built + " ((" + *ct + "){1}); })"));
    }
    // SLV-77: en egen konstruktor av T med argumenten.
    if (const auto* ce = makeUniqueConstruct(callee); ce != nullptr && ce->getConstructor()->isUserProvided() &&
                                                     !ce->getConstructor()->isCopyOrMoveConstructor() &&
                                                     pork::library::projectDeclaration(*ce->getConstructor())) {
      auto vt = cType(t);
      if (!vt) return Text(std::unexpected(vt.error()));
      std::string tmp = "pork_mu" + std::to_string(++loops_);
      auto call = makeUniqueCall(*ce->getConstructor(), c, "&" + tmp);
      if (!call) return call;
      // Konstruktorn fyller i temporären; före den har den ett godtyckligt
      // värde, aldrig ett oinitierat (cbmc 6.11.0, unionkopior).
      return Text(counted("({ " + *vt + " " + tmp + " = " + nondet(*vt) + "; " + *call + "; ((" + *ct + "){1, " +
                          tmp + "}); })"));
    }
    if (c.getNumArgs() == 0) {
      auto v = valueInit(t);
      if (!v) return v;
      return Text(counted("((" + *ct + "){1, " + *v + "})"));
    }
    if (c.getNumArgs() == 1) {
      QualType at = c.getArg(0)->getType().getNonReferenceType().getUnqualifiedType();
      if (ctx_.hasSameType(at.getCanonicalType(), t.getCanonicalType()) ||
          (t->isArithmeticType() && at->isArithmeticType())) {
        auto v = optionalPayload(c.getArg(0), t);
        if (!v) return v;
        return Text(counted("((" + *ct + "){1, " + *v + "})"));
      }
    }
    return Text(fail("std::make_unique with these arguments (not translated yet)"));
  }
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
  OverloadedOperatorKind op = oc->getOperator();
  if (op != OO_EqualEqual && op != OO_ExclaimEqual) return std::nullopt;
  const Expr* a = c.getArg(0);
  const Expr* b = c.getArg(1);
  if (uniqueSpec(a->getType()) == nullptr) std::swap(a, b);
  if (uniqueSpec(a->getType()) == nullptr) return std::nullopt;
  if (!b->getType()->isNullPtrType()) return Text(fail("comparison of two std::unique_ptr (not translated yet)"));
  auto o = expr(a);
  if (!o) return o;
  return Text(std::string(op == OO_EqualEqual ? "!" : "") + "(" + *o + ").has");
}

// --- std::indirect (SLV-148) ------------------------------------------------
// `{has, v}` as std::unique_ptr: has is false exactly when the object is
// valueless (after a move from it, [indirect.ctor]). A copy copies v (C
// copies are bitwise; types with a user-provided copy are not translated,
// SLV-40). T may not run a user-provided destructor (not translated yet).
Text Translator::indirectStruct(const ClassTemplateSpecializationDecl& spec) {
  const TemplateArgumentList& args = spec.getTemplateArgs();
  if (args.size() < 1 || args[0].getKind() != TemplateArgument::Type) return fail("type " + recordName(spec));
  QualType t = args[0].getAsType();
  if (destroys(t))
    return fail("std::indirect to " + t.getAsString() + ", which runs a user-provided destructor (not translated yet)");
  std::string name = "struct ind_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  TRY(vt, cType(t));
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n  _Bool has;\n  " + vt + " v;\n};\n");
  return name;
}

std::string Translator::indirectDeref(const std::string& o, const std::string& member) {
  return "(*(__CPROVER_assert(" + o + ".has, " +
         quoted("precondition of 'std::indirect::" + member + "': !valueless_after_move()") + "), &" + o + ".v))";
}

// [indirect.ctor]: a copy has the state of its source, a move takes it and
// leaves the source valueless; otherwise the object is made: value-initialised
// without arguments, from a value of T (or a number), or in place from one.
Text Translator::indirectConstruct(const CXXConstructExpr& c) {
  std::vector<const Expr*> args;
  for (const Expr* a : c.arguments())
    if (!isa<CXXDefaultArgExpr>(a)) args.push_back(a);
  TRY(ct, cType(c.getType()));
  QualType t = indirectSpec(c.getType())->getTemplateArgs()[0].getAsType();
  if (args.empty()) {
    TRY(v, valueInit(t));
    return "((" + ct + "){1, " + v + "})";
  }
  if (c.getConstructor()->isCopyOrMoveConstructor() && args.size() == 1) return movedValue(args[0]);
  const Expr* a = args.back();
  const CXXRecordDecl* tag = args[0]->getType().getNonReferenceType()->getAsCXXRecordDecl();
  bool inPlace = args.size() == 2 && tag != nullptr && tag->getQualifiedNameAsString() == "std::in_place_t";
  QualType at = a->getType().getNonReferenceType().getUnqualifiedType();
  if ((args.size() == 1 || inPlace) && (ctx_.hasSameType(at.getCanonicalType(), t.getCanonicalType()) ||
                                        (t->isArithmeticType() && at->isArithmeticType()))) {
    TRY(v, optionalPayload(a, t));
    return "((" + ct + "){1, " + v + "})";
  }
  return fail("constructor of " + recordName(*indirectSpec(c.getType())) + " with these arguments (not translated yet)");
}

Text Translator::indirectCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
  std::string member = memberName(md);
  unsigned nargs = c.getNumArgs() - first;
  TRY(o, objectExpr(object));
  if (member == "valueless_after_move" && nargs == 0) return "(!(" + o + ").has)";
  if (!isPath(object)) return fail("std::indirect::" + member + " on a temporary");
  if ((member == "operator*" || member == "operator->") && nargs == 0) return indirectDeref(o, member);
  if (member == "operator=" && nargs == 1) {
    const Expr* a = c.getArg(first);
    if (indirectSpec(a->getType()) != indirectSpec(object->getType()))
      return fail("std::indirect::operator= from " + a->getType().getAsString() + " (not translated yet)");
    // [indirect.assign]: self-assignment changes nothing; otherwise the
    // state of the source (a move leaves it valueless).
    TRY(x, movedValue(a));
    return "(" + o + " = " + x + ")";
  }
  if (member == "swap" && nargs == 1) return swapPaths(object, c.getArg(first), "std::indirect::swap");
  return fail("std::indirect::" + member + " (not translated yet)");
}

// [indirect.relops]: two valueless ones are equal, one valueless is not
// equal to one that is not, otherwise the objects are compared.
std::optional<Text> Translator::indirectFunction(const CallExpr& c, const FunctionDecl& callee) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  if (oc == nullptr || c.getNumArgs() != 2 || isa<CXXMethodDecl>(callee)) return std::nullopt;
  OverloadedOperatorKind op = oc->getOperator();
  const Expr* a = c.getArg(0);
  const Expr* b = c.getArg(1);
  if (indirectSpec(a->getType()) == nullptr) return std::nullopt;
  if ((op != OO_EqualEqual && op != OO_ExclaimEqual) || indirectSpec(b->getType()) != indirectSpec(a->getType()))
    return Text(fail("std::indirect " + callee.getNameAsString() + " (not translated yet)"));
  if (!isPath(a) || !isPath(b)) return Text(fail("comparison of a temporary std::indirect (not translated yet)"));
  auto x = expr(a);
  if (!x) return x;
  auto y = expr(b);
  if (!y) return y;
  auto eq = elementEq(indirectSpec(a->getType())->getTemplateArgs()[0].getAsType(), *x + ".v", *y + ".v");
  if (!eq) return eq;
  std::string r = "((" + *x + ").has && (" + *y + ").has ? (" + *eq + ") : (" + *x + ").has == (" + *y + ").has)";
  return Text(op == OO_EqualEqual ? r : "!" + r);
}

// --- std::pair och std::tuple (SLV-56) -------------------------------------
Text Translator::tupleStruct(const ClassTemplateSpecializationDecl& spec) {
  std::string name = "struct t_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  std::string fields;
  std::vector<QualType> els = tupleElements(spec);
  for (std::size_t i = 0; i < els.size(); ++i) {
    if (els[i]->isReferenceType()) return fail(recordName(spec) + " with a reference element (not translated yet)");
    TRY(t, cType(els[i]));
    fields += "  " + t + " " + tupleField(spec, i) + ";\n";
  }
  if (fields.empty()) fields = "  char pork_empty;\n";
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n" + fields + "};\n");
  return name;
}

// (T){x0, x1, ...} ur argumenten, var och en konverterad till elementets typ.
Text Translator::tupleOf(QualType t, const std::vector<const Expr*>& args) {
  const auto* spec = tupleSpec(t);
  std::vector<QualType> els = tupleElements(*spec);
  if (args.size() != els.size()) return fail("constructor of " + recordName(*spec) + " with " +
                                             std::to_string(args.size()) + " arguments");
  TRY(ct, cType(t.getNonReferenceType().getUnqualifiedType()));
  std::string parts;
  for (std::size_t i = 0; i < els.size(); ++i) {
    const Expr* a = args[i];
    if (const auto* lit = dyn_cast<StringLiteral>(a->IgnoreParenImpCasts()); lit != nullptr && stringSpec(els[i])) {
      TRY(x, stringLiteral(*stringSpec(els[i]), *lit));
      parts += (i ? ", " : "") + x;
      continue;
    }
    if (els[i]->getAsCXXRecordDecl() != nullptr &&
        !ctx_.hasSameType(a->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType(),
                          els[i].getCanonicalType()) &&
        !isa<CXXConstructExpr>(a->IgnoreImplicit()))
      return fail("element of " + recordName(*spec) + " converted from " + a->getType().getAsString());
    TRY(x, optionalPayload(a, els[i]));
    parts += (i ? ", " : "") + x;
  }
  return "((" + ct + "){" + parts + "})";
}

Text Translator::tupleConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec) {
  const CXXConstructorDecl* ctor = c.getConstructor();
  std::vector<const Expr*> args;
  for (const Expr* a : c.arguments())
    if (!isa<CXXDefaultArgExpr>(a)) args.push_back(a);
  if (args.size() == 1 && tupleSpec(args[0]->getType()) == &spec) return movedValue(args[0]);  // kopia, flytt
  if (args.empty()) {  // pair(), tuple(): värdeinitierade element
    TRY(ct, cType(c.getType()));
    std::string parts;
    std::vector<QualType> els = tupleElements(spec);
    for (std::size_t i = 0; i < els.size(); ++i) {
      TRY(x, valueInit(els[i]));
      parts += (i ? ", " : "") + x;
    }
    return "((" + ct + "){" + (parts.empty() ? "0" : parts) + "})";
  }
  (void)ctor;
  // SLV-72: från en annan pair/tuple med lika många element (pair<long, long>
  // ur pair<int, int>, tuple ur pair): element för element, konverterat som
  // en implicit konvertering (SLV-71). Källan räknas ut en gång.
  if (args.size() == 1) {
    if (const ClassTemplateSpecializationDecl* from = tupleSpec(args[0]->getType())) {
      std::vector<QualType> to = tupleElements(spec), els = tupleElements(*from);
      if (to.size() != els.size())
        return fail("constructor of " + recordName(spec) + " from " + recordName(*from));
      for (QualType e : to)
        if (e->getAsCXXRecordDecl() != nullptr) return fail("constructor of " + recordName(spec) + " from another tuple");
      TRY(ft, cType(args[0]->getType().getNonReferenceType().getUnqualifiedType()));
      TRY(ct, cType(c.getType()));
      TRY(x, expr(args[0]));
      std::string v = "pork_tc" + std::to_string(++loops_), parts;
      for (std::size_t i = 0; i < to.size(); ++i) {
        TRY(e, convertedValue(els[i], to[i], v + "." + tupleField(*from, i)));
        parts += (i ? ", " : "") + e;
      }
      return "({ " + ft + " " + v + " = " + x + "; (" + ct + "){" + parts + "}; })";
    }
  }
  for (const Expr* a : args)
    if (tupleSpec(a->getType()) != nullptr) return fail("constructor of " + recordName(spec) + " from another tuple");
  return tupleOf(c.getType(), args);
}

// Index för std::get<I> eller std::get<T> på en pair/tuple.
std::optional<std::size_t> Translator::tupleIndex(const FunctionDecl& callee, const ClassTemplateSpecializationDecl& spec) {
  const TemplateArgumentList* targs = callee.getTemplateSpecializationArgs();
  if (targs == nullptr || targs->size() == 0) return std::nullopt;
  const TemplateArgument& a = targs->get(0);
  if (a.getKind() == TemplateArgument::Integral) return a.getAsIntegral().getZExtValue();
  if (a.getKind() != TemplateArgument::Type) return std::nullopt;
  std::vector<QualType> els = tupleElements(spec);
  std::optional<std::size_t> hit;
  for (std::size_t i = 0; i < els.size(); ++i)
    if (ctx_.hasSameType(els[i].getCanonicalType(), a.getAsType().getCanonicalType())) {
      if (hit) return std::nullopt;
      hit = i;
    }
  return hit;
}

// a == b elementvis: tal, enum, std::string och nästlade par/tupler.
Text Translator::elementEq(QualType t, const std::string& a, const std::string& b) {
  t = t.getCanonicalType().getUnqualifiedType();
  if (t->isArithmeticType() || t->isEnumeralType()) return "(" + a + " == " + b + ")";
  if (const auto* spec = stringSpec(t)) {
    TRY(name, cType(ctx_.getCanonicalTagType(spec)));
    return optionalHelper(name) + "__eq(" + a + ", " + b + ")";
  }
  if (const auto* spec = tupleSpec(t)) {
    std::vector<QualType> els = tupleElements(*spec);
    std::string out = "1";
    for (std::size_t i = 0; i < els.size(); ++i) {
      std::string f = "." + tupleField(*spec, i);
      TRY(e, elementEq(els[i], a + f, b + f));
      out += " && " + e;
    }
    return "(" + out + ")";
  }
  return fail("comparison of " + t.getAsString() + " (not translated yet)");
}

// Lexikografisk ordning för heltal, enum och nästlade par/tupler: -1, 0, 1.
Text Translator::elementOrder(QualType t, const std::string& a, const std::string& b) {
  t = t.getCanonicalType().getUnqualifiedType();
  if (t->isIntegralOrEnumerationType())
    return "(" + a + " < " + b + " ? -1 : " + b + " < " + a + " ? 1 : 0)";
  if (const auto* spec = tupleSpec(t)) {
    std::vector<QualType> els = tupleElements(*spec);
    std::string out = "0";
    for (std::size_t i = els.size(); i-- > 0;) {
      std::string f = "." + tupleField(*spec, i);
      TRY(e, elementOrder(els[i], a + f, b + f));
      out = "(" + e + " != 0 ? " + e + " : " + out + ")";
    }
    return out;
  }
  return fail("ordering of " + t.getAsString() + " (not translated yet)");
}

// Fria funktioner: make_pair, make_tuple, get, ==, !=.
std::optional<Text> Translator::tupleFunction(const CallExpr& c, const FunctionDecl& callee) {
  std::string n = callee.getQualifiedNameAsString();
  if ((n == "std::make_pair" || n == "std::make_tuple") && tupleSpec(c.getType()) != nullptr) {
    std::vector<const Expr*> args(c.arg_begin(), c.arg_end());
    return tupleOf(c.getType(), args);
  }
  if (n == "std::get" && c.getNumArgs() == 1) {
    const auto* spec = tupleSpec(c.getArg(0)->getType());
    if (spec == nullptr) return std::nullopt;
    auto i = tupleIndex(callee, *spec);
    if (!i) return Text(fail("std::get on " + recordName(*spec)));
    auto o = expr(c.getArg(0));
    if (!o) return o;
    return Text(*o + "." + tupleField(*spec, *i));
  }
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
  OverloadedOperatorKind op = oc->getOperator();
  if (op != OO_EqualEqual && op != OO_ExclaimEqual) return std::nullopt;
  const auto* spec = tupleSpec(c.getArg(0)->getType());
  if (spec == nullptr || tupleSpec(c.getArg(1)->getType()) != spec) return std::nullopt;
  auto ct = cType(ctx_.getCanonicalTagType(spec));
  if (!ct) return Text(std::unexpected(ct.error()));
  auto x = expr(c.getArg(0));
  if (!x) return x;
  auto y = expr(c.getArg(1));
  if (!y) return y;
  std::string k = std::to_string(++loops_);
  std::string a = "pork_ta" + k, b = "pork_tb" + k;
  auto eq = elementEq(ctx_.getCanonicalTagType(spec), a, b);
  if (!eq) return eq;
  return Text("({ " + *ct + " " + a + " = " + *x + "; " + *ct + " " + b + " = " + *y + "; " +
              (op == OO_ExclaimEqual ? "!" : "") + *eq + "; })");
}

std::optional<Text> Translator::tupleRelational(const CXXRewrittenBinaryOperator& rw) {
  CXXRewrittenBinaryOperator::DecomposedForm d = rw.getDecomposedForm();
  if (!BinaryOperator::isRelationalOp(d.Opcode)) return std::nullopt;
  const auto* spec = tupleSpec(d.LHS->getType());
  if (spec == nullptr || tupleSpec(d.RHS->getType()) != spec) return std::nullopt;
  auto ct = cType(ctx_.getCanonicalTagType(spec));
  if (!ct) return Text(std::unexpected(ct.error()));
  auto x = expr(d.LHS);
  if (!x) return x;
  auto y = expr(d.RHS);
  if (!y) return y;
  std::string k = std::to_string(++loops_);
  std::string a = "pork_ta" + k, b = "pork_tb" + k;
  auto ord = elementOrder(ctx_.getCanonicalTagType(spec), a, b);
  if (!ord) return ord;
  return Text("({ " + *ct + " " + a + " = " + *x + "; " + *ct + " " + b + " = " + *y + "; (" + *ord + " " +
              BinaryOperator::getOpcodeStr(d.Opcode).str() + " 0); })");
}

Text Translator::tupleCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
  std::string member = memberName(md);
  unsigned nargs = c.getNumArgs() - first;
  if (member == "operator=" && nargs == 1 && tupleSpec(c.getArg(first)->getType()) == tupleSpec(object->getType())) {
    if (!isPath(object)) return fail(recordName(*tupleSpec(object->getType())) + "::operator= on a temporary");
    TRY(o, objectExpr(object));
    TRY(x, movedValue(c.getArg(first)));
    return "(" + o + " = " + x + ")";
  }
  if (member == "swap" && nargs == 1) return swapPaths(object, c.getArg(first), recordName(*md.getParent()) + "::swap");
  return fail(recordName(*md.getParent()) + "::" + member + " (not translated yet)");
}

Text Translator::record(const CXXRecordDecl& decl) {
  const CXXRecordDecl* rd = decl.getDefinition();
  if (rd == nullptr) return fail("incomplete type " + recordName(decl));
  if (rd->isUnion() && !pork::library::systemDeclaration(*rd)) return unionStruct(*rd);  // SLV-254
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
      spec != nullptr && pork::library::systemDeclaration(*rd))  // SLV-76
    for (QualType a : tupleElements(*spec))  // också ett pack (tuple, variant)
      // SLV-74: std::optional<T> over an owner T (calleeDestroys): its
      // construction from a T moves by T's constructor, its destruction
      // runs T's destructor, and every non-const operation on it is
      // refused (destroysInStd).
      if ((userMove(a) || userAssign(a)) && !(optionalSpec(rd) != nullptr && calleeDestroys(a)) &&
          !(rd->getQualifiedNameAsString() == "std::vector" && sequenceSpec(rd) != nullptr &&
            vectorOwner(optionalValue(*sequenceSpec(rd))) &&
            (vectorOwner(a) || (a->getAsCXXRecordDecl() != nullptr &&
                                a->getAsCXXRecordDecl()->getQualifiedNameAsString() == "std::allocator"))))
        return fail("type " + recordName(*rd) + " over " + a.getAsString() +
                    ", whose copy, move or assignment runs a user-provided one (not translated yet)");
  if (const auto* spec = optionalSpec(rd)) return optionalStruct(*spec);
  if (const auto* spec = expectedSpec(ctx_.getCanonicalTagType(rd))) return expectedStruct(*spec);
  if (const auto* spec = unexpectedSpec(ctx_.getCanonicalTagType(rd))) return unexpectedStruct(*spec);
  if (const auto* spec = sequenceSpec(rd)) return vectorStruct(*spec);
  // SLV-185: a local std::valarray has the sequence struct (valarrayUse
  // keeps it out of inputs, outputs and fields).
  if (const auto* spec = valarraySpec(ctx_.getCanonicalTagType(rd))) return vectorStruct(*spec);
  // SLV-187: a local std::initializer_list is its length and a pointer to
  // its backing array, a C array of its own (local() declares it).
  if (const auto* spec = initListSpec(ctx_.getCanonicalTagType(rd))) {
    std::string name = "struct il_" + ident(recordName(*spec)) + "_" + hash8(usrOf(*spec));
    if (types_.contains(name)) return name;
    TRY(et, cType(spec->getTemplateArgs()[0].getAsType()));
    types_.insert(name);
    out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n  const " + et + " *data;\n};\n");
    return name;
  }
  if (const auto* spec = priorityQueueSpec(rd)) return priorityQueueStruct(*spec);
  if (QualType c = adaptedContainer(ctx_.getCanonicalTagType(rd)); !c.isNull()) return cType(c);  // SLV-168
  if (const auto* spec = variantSpec(rd)) return variantStruct(*spec);
  if (const auto* spec = tupleSpec(rd)) return tupleStruct(*spec);
  if (const auto* spec = durationSpec(ctx_.getCanonicalTagType(rd))) return chronoStruct(*spec);  // SLV-232
  if (const auto* spec = timePointSpec(ctx_.getCanonicalTagType(rd))) return chronoStruct(*spec);
  if (const auto* spec = uniqueSpec(ctx_.getCanonicalTagType(rd))) {
    // All ordinary owner translations (including parameters, temporaries
    // and moves) may destroy an unknown object. A local with a kept D
    // requests just the layout and schedules its own destruction.
    if (polymorphicPointee(ctx_.getCanonicalTagType(rd))) out_.destroysPolymorphic = true;
    return uniqueStruct(*spec);
  }
  if (const auto* spec = sharedOwnerSpec(ctx_.getCanonicalTagType(rd))) return sharedStruct(*spec);  // SLV-118
  if (const auto* spec = indirectSpec(ctx_.getCanonicalTagType(rd))) return indirectStruct(*spec);
  if (const auto* spec = assocSpec(ctx_.getCanonicalTagType(rd))) return assocStruct(*spec);
  if (const auto* spec = silverSpanSpec(ctx_.getCanonicalTagType(rd))) return spanStruct(*spec);
  if (const auto* spec = viewSpec(ctx_.getCanonicalTagType(rd))) return viewStruct(*spec);
  if (pathDecl(ctx_.getCanonicalTagType(rd)) != nullptr) return pathStruct();
  if (QualType rt = ctx_.getCanonicalTagType(rd);
      randomEngineSpec(rt) != nullptr || uniformSpec(rt) != nullptr || bernoulliType(rt))
    return randomStruct(rt);  // SLV-238
  if (const auto* spec = mdspanSpec(ctx_.getCanonicalTagType(rd))) return mdspanStruct(*spec);  // SLV-239
  if (anyType(ctx_.getCanonicalTagType(rd))) return anyStruct();  // SLV-235
  if (const auto* spec = complexSpec(ctx_.getCanonicalTagType(rd))) return complexStruct(*spec);  // SLV-236
  if (errorCodeType(ctx_.getCanonicalTagType(rd))) return errorCodeStruct();  // SLV-237
  if (fromCharsResult(ctx_.getCanonicalTagType(rd))) {  // ptr as an index into the text
    std::string name = "struct pork_fcr";
    if (!types_.contains(name)) {
      types_.insert(name);
      out_.decls.emplace_back(name, name + " {\n  unsigned long pos;\n  int ec;\n};\n");
    }
    return name;
  }
  if (isOutputStreamRecord(*rd)) return streamStruct();  // SLV-138
  if (isInputStreamRecord(*rd)) return inputStreamStruct();  // SLV-152
  if (rd->getQualifiedNameAsString() == "std::monostate") return unitStruct();  // SLV-25
  // SLV-35: std::allocator<T> is stateless ([default.allocator]): one value.
  if (isStdAllocator(*rd)) return unitStruct();
  // SLV-158: a std::stop_token carries nothing that the proof follows:
  // whether a stop was requested is an unknown value at every query.
  if (rd->getQualifiedNameAsString() == "std::stop_token" && pork::library::systemDeclaration(*rd))
    return unitStruct();
  if (isSourceLocation(*rd)) return sourceLocationStruct();  // SLV-198
  if (pork::library::systemDeclaration(*rd))
    return fail("type " + recordName(*rd) + " (trusted type) is not supported yet");
  // SLV-40: i C är en kopia alltid bitvis. En egen kopierings-/flyttfunktion
  // (STN-72) körs i C++ vid varje kopia, också i ett yttre objekts implicita
  // kopiering; översättningen vore inte exakt (SLV-2). SLV-76: en egen
  // flyttkonstruktor anropas där den körs (construct); en implicit flytt som
  // skulle köra den, och std-typer över klassen, översätts inte.
  // Only closed owner protocols have a translated move assignment.
  for (const CXXMethodDecl* m : rd->methods())
    if (m->isMoveAssignmentOperator() && m->isUserProvided() &&
        !translatedAssignment(*m, owning_))
      return fail("type " + recordName(*rd) + " with a user-provided move assignment (not translated yet)");
  std::string name = "struct s_" + ident(recordName(*rd)) + "_" + hash8(usrOf(*rd));
  if (recordsInProgress_.contains(name)) return fail("recursive type " + recordName(*rd) + " (not translated yet)");
  if (!types_.insert(name).second) return name;
  recordsInProgress_.insert(name);
  struct Leave {
    std::set<std::string>& s;
    std::string n;
    ~Leave() { s.erase(n); }
  } leave{recordsInProgress_, name};
  std::string fields;
  std::set<std::string> names;
  for (const FieldDecl* f : allFields(*rd)) {
    // SLV-66: ett bitfält med bredd w <= int:s bredd blir `int`/`unsigned
    // int`/`_Bool` med samma bredd och tecken: befordran är densamma i C
    // (6.3.1.1) som i C++ ([conv.prom]/5): till int om int rymmer alla
    // värden, annars unsigned int. Ett namnlöst bitfält är bara utfyllnad.
    if (f->isBitField()) {
      if (f->isUnnamedBitField()) continue;
      QualType ft = f->getType().getCanonicalType();
      unsigned width = f->getBitWidthValue();
      uint64_t intBits = ctx_.getTypeSize(ctx_.IntTy);
      if (ft->isBooleanType()) {
        fields += "  _Bool " + cField(*f) + " : " + std::to_string(width) + ";\n";
      } else if (ft->isIntegerType() && !ft->isEnumeralType() && width >= 1 && width <= intBits &&
                 width <= ctx_.getTypeSize(ft)) {
        fields += std::string("  ") + (ft->isSignedIntegerType() ? "int " : "unsigned int ") + cField(*f) +
                  " : " + std::to_string(width) + ";\n";
      } else {
        return fail("bit-field '" + cField(*f) + "' of type " + f->getType().getAsString() + " and width " +
                    std::to_string(width));
      }
      if (!names.insert(cField(*f)).second)
        return fail("field '" + cField(*f) + "' of " + recordName(*rd) + " hides a base class field");
      continue;
    }
    if (!names.insert(cField(*f)).second)
      return fail("field '" + cField(*f) + "' of " + recordName(*rd) + " hides a base class field");
    std::string ft;
    if (const auto* ref = f->getType()->getAs<LValueReferenceType>()) {
      // Referensfält: en kontextreferens blir en pekare (harnessen pekar på
      // ett eget objekt), en portreferens en pekare som aldrig används
      // (anrop genom den översätts inte, SLV-34).
      const CXXRecordDecl* target = ref->getPointeeType()->getAsCXXRecordDecl();
      if (target != nullptr && target->hasDefinition() && target->getDefinition()->isPolymorphic()) {
        ft = "void*";
      } else {
        TRY(pt, cType(ref->getPointeeType().getUnqualifiedType()));
        ft = pt + "*";
      }
    } else if (const auto* method = dyn_cast<CXXMethodDecl>(&fd_);
               method && method->isConst() && method->getParent() == rd && reads_ && !reads_->contains(f) &&
               !portArrayTarget(f->getType()).isNull()) {
      // SLV-98: no access to the array, including through helpers and
      // invariants. Give it a slot in the record without inventing targets.
      ft = "unsigned char";
    } else if (owning_.owning(f)) {
      TRY(t, ownedStruct(*f));
      ft = t;
    } else if (observedPointer(f)) {
      TRY(t, observedPointerType(*f));
      ft = t;
    } else if (unusedPointer(f)) {
      ft = unusedPointerStruct();
    } else if (exposesShared(f->getType())) {  // SLV-118: only locals are owners in the model
      return fail("field '" + cField(*f) + "' of type holding a std::shared_ptr (not translated yet)");
    } else {
      TRY(t, cType(f->getType()));
      ft = t;
    }
    fields += "  " + ft + " " + cField(*f) + ";\n";
  }
  if (fields.empty()) fields = "  char pork_empty;\n";
  out_.decls.emplace_back(name, name + " {\n" + fields + "};\n");
  return name;
}

// Fälten i en klass med baserna först (C-structen är platt: en metod i den
// härledda klassen når basens fält som self->f). Ett namnlöst bitfält är
// bara utfyllnad och finns inte i C-structen (record()); SLV-87: varje
// uppräkning av structens fält går härigenom.
std::vector<const FieldDecl*> allFields(const CXXRecordDecl& rd) {
  std::vector<const FieldDecl*> out;
  for (const CXXBaseSpecifier& b : rd.bases())
    if (const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl(); base != nullptr && base->hasDefinition())
      for (const FieldDecl* f : allFields(*base->getDefinition())) out.push_back(f);
  for (const FieldDecl* f : rd.fields())
    if (!f->isUnnamedBitField()) out.push_back(f);
  return out;
}

// SLV-87: den implicita standardkonstruktorn kör basernas: en virtuell bas
// eller en bas med egen standardkonstruktor översätts inte (än).
std::optional<std::string> Translator::baseConstructorProblem(const CXXRecordDecl& rd) {
  for (const CXXBaseSpecifier& b : rd.bases()) {
    if (b.isVirtual()) return "virtual base class of " + recordName(rd) + " (not translated yet)";
    const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl();
    if (base == nullptr || (base = base->getDefinition()) == nullptr)
      return "incomplete base class of " + recordName(rd);
    if (base->hasUserProvidedDefaultConstructor())
      return "user-provided constructor of " + recordName(*base) + " (not translated yet)";
    if (auto p = baseConstructorProblem(*base)) return p;
  }
  return std::nullopt;
}

// std::optional<T> -> struct { _Bool has; T v; } plus value_or-hjälpare.
Text Translator::optionalStruct(const ClassTemplateSpecializationDecl& spec) {
  std::string name = "struct o_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  TRY(vt, cType(optionalValue(spec)));
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n  _Bool has;\n  " + vt + " v;\n};\n");
  std::string helper = optionalHelper(name);
  out_.decls.emplace_back(helper + "__value_or",
                          "static " + vt + " " + helper + "__value_or(" + name + " o, " + vt +
                              " d) { return o.has ? o.v : d; }\n");
  for (const char* op : {"operator*", "value"})
    out_.decls.emplace_back(
        helper + "__" + ident(op),
        "static " + vt + " " + helper + "__" + ident(op) + "(" + name + " o)\n{\n  __CPROVER_assert(o.has, " +
            quoted(std::string("precondition of 'std::optional::") + op + "': has_value()") +
            ");\n  return o.v;\n}\n");
  return name;
}

// *o på en väg: ett lvalue med kontrollen vid anropet, så att fyndet får
// anropets rad och skrivningar (*o = x, o->f = x) fungerar.
std::string Translator::optionalDeref(const std::string& o, const std::string& member) {
  return "(*(" + optionalCheck(o + ".has", member) + ", &" + o + ".v))";
}

// [optional.observe]: operator* and operator-> have the precondition
// has_value(); value() throws std::bad_optional_access, which an enclosing
// handler may catch (SLV-43).
std::string Translator::optionalCheck(const std::string& cond, const std::string& member) {
  if (member == "value")
    return check(cond, "std::optional::value throws std::bad_optional_access: !has_value()",
                 "std::bad_optional_access");
  return check(cond, "precondition of 'std::optional::" + member + "': has_value()");
}

std::string Translator::optionalHelper(const std::string& structName) {
  return ident(structName.substr(std::string("struct ").size()));
}

// Värde av typen T i en optional<T>: skalärer castas (int -> long), structar inte.
Text Translator::optionalPayload(const Expr* arg, QualType valueType) {
  if (optionalSpec(arg->getType())) return fail("std::optional converted from another std::optional");
  // std::optional<std::variant<A, B>> from a B: the variant holding it
  // ([optional.ctor]/23 constructs the value from the argument).
  if (const auto* spec = variantSpec(valueType);
      spec != nullptr && !ctx_.hasSameUnqualifiedType(arg->getType().getNonReferenceType(), valueType)) {
    auto k = altIndex(*spec, arg->getType());
    if (!k) return std::unexpected(k.error());
    TRY(x, expr(arg));
    return variantOf(*spec, *k, x);
  }
  return convertedTo(arg, valueType);
}

// SLV-71: ett argument som std-koden konverterar till T (pair/tuple/optional-
// konstruktorer: `std::pair<int, int> p(d, 0)`). Konverteringen sker inne i
// std utan en ImplicitCastExpr hos anroparen, men har samma regler: flyttal
// -> heltal utanför intervallet och ett smalare flyttal som svämmar över är
// odefinierat, och --silver-strict kontrollerar heltal som tappar värdet.
Text Translator::convertedTo(const Expr* arg, QualType to) {
  TRY(x, expr(arg));
  return convertedValue(arg->getType(), to, x, arg);
}

// [expr.arith.conv]: typen för `a + b` med aritmetiska a och b (enum som
// sin underliggande typ).
QualType Translator::arithmeticCommon(QualType a, QualType b) const {
  a = a.getCanonicalType().getUnqualifiedType();
  b = b.getCanonicalType().getUnqualifiedType();
  if (const auto* e = a->getAs<EnumType>()) a = e->getDecl()->getIntegerType().getCanonicalType();
  if (const auto* e = b->getAs<EnumType>()) b = e->getDecl()->getIntegerType().getCanonicalType();
  if (a->isRealFloatingType() || b->isRealFloatingType()) {
    if (!b->isRealFloatingType()) return a;
    if (!a->isRealFloatingType()) return b;
    return ctx_.getFloatingTypeOrder(a, b) >= 0 ? a : b;
  }
  if (ctx_.isPromotableIntegerType(a)) a = ctx_.getPromotedIntegerType(a);
  if (ctx_.isPromotableIntegerType(b)) b = ctx_.getPromotedIntegerType(b);
  if (ctx_.hasSameType(a, b)) return a;
  bool ua = a->isUnsignedIntegerType(), ub = b->isUnsignedIntegerType();
  int order = ctx_.getIntegerTypeOrder(a, b);
  if (ua == ub) return order >= 0 ? a : b;
  QualType u = ua ? a : b, sgn = ua ? b : a;
  if ((ua ? order : -order) >= 0) return u;  // unsigned med rang >= den signerade
  if (ctx_.getTypeSize(sgn) > ctx_.getTypeSize(u)) return sgn;
  return ctx_.getCorrespondingUnsignedType(sgn);
}

// Samma för ett värde i C (`constant` = uttrycket, om det kan vara en konstant).
// `accumulated`: the sum in std::accumulate converted back to the init
// type, which is `acc += x`; as for op= only --silver-strict checks it.
Text Translator::convertedValue(QualType from, QualType to, const std::string& x, const Expr* constant,
                    bool accumulated) {
  to = to.getNonReferenceType().getUnqualifiedType().getCanonicalType();
  if (to->getAsCXXRecordDecl() != nullptr) return x;
  from = from.getNonReferenceType().getUnqualifiedType().getCanonicalType();
  if (ctx_.hasSameType(from, to)) return x;
  if (from->isRealFloatingType() && to->isIntegralOrEnumerationType() && !to->isBooleanType())
    return floatToInt(from, to, x);
  if (from->isRealFloatingType() && to->isRealFloatingType()) return floatCast(from, to, x, constant);
  if (options_.strict && from->isIntegralOrEnumerationType() && to->isIntegralOrEnumerationType() &&
      !to->isBooleanType() && !fits(from, to) && (constant == nullptr || !constantFits(*constant, to)))
    return intToInt(from, to, x);
  // SLV-121: these conversions happen inside std, without a cast written by
  // the caller, so they are implicit and checked in every Silver run.
  if (!accumulated && from->isIntegralOrEnumerationType() && to->isIntegralOrEnumerationType() &&
      !to->isBooleanType() && !fits(from, to) && (constant == nullptr || !constant->isIntegerConstantExpr(ctx_)))
    return implicitIntToInt(from, to, x);
  TRY(t, cType(to));
  return "((" + t + ")" + x + ")";
}

Text Translator::optionalConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec) {
  TRY(name, cType(c.getType()));
  if (c.getNumArgs() == 0 || isNullopt(c.getArg(0)->getType())) return "(" + name + "){0}";
  if (c.getNumArgs() != 1) return fail("constructor of " + recordName(spec));
  // SLV-74: an owner value moved in: T's own move constructor fills the
  // payload (a prvalue argument is a temporary, refused before).
  if (QualType vt = optionalValue(spec); calleeDestroys(vt)) {
    TRY(v, ownerMovedIn(c.getArg(0), vt, "std::optional"));
    return "(" + name + "){1, " + v + "}";
  }
  TRY(v, optionalPayload(c.getArg(0), optionalValue(spec)));
  return "(" + name + "){1, " + v + "}";
}

// Objektet i ett anrop till en modellerad std-typ. Genom en pekare
// (`p->size()`, `p->has_value()`) är objektet pekarens mål.
// `u->push_back(x)` med en unique_ptr: operator-> översätts redan till målet.
// The type of that object: the pointer's target through a pointer.
QualType Translator::objectType(const Expr* object) {
  QualType t = object->getType().getNonReferenceType();
  if (t->isPointerType()) t = t->getPointeeType();
  return t.getUnqualifiedType();
}

Text Translator::objectExpr(const Expr* object) {
  if (object != nullptr && object == boundObject_.first) return boundObject_.second;
  TRY(o, expr(object));
  const auto* arrow = dyn_cast<CXXOperatorCallExpr>(strip(object));
  if (object->getType()->isPointerType() && (arrow == nullptr || arrow->getOperator() != OO_Arrow))
    return "(*" + o + ")";
  return o;
}

// SLV-113: std::expected<T, E> as {has, v, e} ({has, e} for T void),
// std::unexpected<E> as {e}.
QualType Translator::expectedValue(const ClassTemplateSpecializationDecl& spec) {
  return spec.getTemplateArgs()[0].getAsType();
}

QualType Translator::expectedError(const ClassTemplateSpecializationDecl& spec) {
  return spec.getTemplateArgs()[1].getAsType();
}

Text Translator::expectedStruct(const ClassTemplateSpecializationDecl& spec) {
  std::string name = "struct x_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  QualType vt = expectedValue(spec);
  std::string fields = "  _Bool has;\n";
  if (!vt->isVoidType()) {
    TRY(v, cType(vt));
    fields += "  " + v + " v;\n";
  }
  TRY(e, cType(expectedError(spec)));
  fields += "  " + e + " e;\n";
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n" + fields + "};\n");
  return name;
}

Text Translator::unexpectedStruct(const ClassTemplateSpecializationDecl& spec) {
  std::string name = "struct u_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  TRY(e, cType(spec.getTemplateArgs()[0].getAsType()));
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n  " + e + " e;\n};\n");
  return name;
}

Text Translator::unexpectedConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec) {
  TRY(name, cType(c.getType()));
  if (c.getNumArgs() != 1) return fail("constructor of " + recordName(spec) + " with these arguments");
  TRY(e, convertedTo(c.getArg(0), spec.getTemplateArgs()[0].getAsType()));
  return "(" + name + "){" + e + "}";
}

// A value: from a T, from a std::unexpected<G> (the error, converted to
// E), or the default (T value-initialised, for a scalar T or void).
Text Translator::expectedConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec) {
  TRY(name, cType(c.getType()));
  QualType vt = expectedValue(spec);
  if (c.getNumArgs() == 0) {
    if (!vt->isVoidType() && !vt->isScalarType())
      return fail("default constructor of " + recordName(spec) + " (not translated yet)");
    return "(" + name + "){1}";
  }
  // [expected.object.cons]: (std::unexpect, e) makes the error from e,
  // (std::in_place, v) the value from v, (std::in_place) of
  // std::expected<void, E> a value.
  auto tag = [&](const Expr* a) -> std::string {
    const CXXRecordDecl* rd = a->getType().getNonReferenceType()->getAsCXXRecordDecl();
    return rd != nullptr && library::inStdNamespace(*rd) ? rd->getName().str() : std::string();
  };
  if (c.getNumArgs() == 2 && tag(c.getArg(0)) == "unexpect_t") {
    TRY(e, convertedTo(c.getArg(1), expectedError(spec)));
    return "(" + name + "){.has = 0, .e = " + e + "}";
  }
  if (c.getNumArgs() == 2 && tag(c.getArg(0)) == "in_place_t" && !vt->isVoidType()) {
    TRY(v, convertedTo(c.getArg(1), vt));
    return "(" + name + "){.has = 1, .v = " + v + "}";
  }
  if (c.getNumArgs() == 1 && tag(c.getArg(0)) == "in_place_t" && vt->isVoidType()) return "(" + name + "){1}";
  if (c.getNumArgs() != 1) return fail("constructor of " + recordName(spec) + " with these arguments");
  const Expr* a = c.getArg(0);
  if (unexpectedSpec(a->getType()) != nullptr) {
    TRY(u, expr(a));
    std::string err = "(" + u + ").e";
    TRY(e, convertedValue(unexpectedSpec(a->getType())->getTemplateArgs()[0].getAsType(), expectedError(spec), err));
    return "(" + name + "){.has = 0, .e = " + e + "}";
  }
  if (expectedSpec(a->getType()) != nullptr) return expectedConverted(a, spec);
  if (vt->isVoidType()) return fail("constructor of " + recordName(spec) + " with these arguments");
  TRY(v, convertedTo(a, vt));
  return "(" + name + "){.has = 1, .v = " + v + "}";
}

// An expected<T, E> from an expected<U, G> ([expected.object.cons]): the
// value or the error converted, each with its own checks on its own path.
Text Translator::expectedConverted(const Expr* from, const ClassTemplateSpecializationDecl& to) {
  const auto* src = expectedSpec(from->getType());
  QualType fv = expectedValue(*src), tv = expectedValue(to);
  if (fv->isVoidType() != tv->isVoidType()) return fail("std::expected converted between void and a value");
  TRY(name, cType(ctx_.getCanonicalTagType(&to)));
  TRY(x, expr(from));
  std::string t = "pork_xc" + std::to_string(++loops_);
  TRY(e, convertedValue(expectedError(*src), expectedError(to), t + ".e"));
  std::string value = "(" + name + "){.has = 1}";
  if (!tv->isVoidType()) {
    TRY(v, convertedValue(fv, tv, t + ".v"));
    value = "(" + name + "){.has = 1, .v = " + v + "}";
  }
  TRY(srcName, cType(from->getType().getNonReferenceType()));
  return "({ " + srcName + " " + t + " = " + x + "; " + t + ".has ? " + value + " : (" + name +
         "){.has = 0, .e = " + e + "}; })";
}

Text Translator::expectedCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                  const ClassTemplateSpecializationDecl& spec) {
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  if (isThis(object)) return fail("std::expected as 'this'");
  std::string member = memberName(md);
  unsigned nargs = c.getNumArgs() - first;
  QualType vt = expectedValue(spec);
  TRY(o, objectExpr(object));
  std::string k = std::to_string(++loops_);
  if ((member == "operator bool" || member == "has_value") && nargs == 0) return "(" + o + ").has";
  // [expected.object.obs]: operator* and error() have the precondition;
  // value() throws std::bad_expected_access (SLV-43).
  auto access = [&](const std::string& cond, const std::string& what, const std::string& thrown) -> std::string {
    std::string chk = thrown.empty() ? check(cond, "precondition of 'std::expected::" + what + "': " +
                                                       (cond.find('!') == 0 ? std::string("!has_value()")
                                                                            : std::string("has_value()")))
                                     : check(cond, "std::expected::value throws std::bad_expected_access: "
                                                   "!has_value()",
                                             thrown);
    return chk;
  };
  if ((member == "operator*" || member == "value") && nargs == 0) {
    const std::string thrown = member == "value" ? "std::bad_expected_access" : "";
    if (vt->isVoidType()) {
      if (!isPath(object)) return "({ " + name + " pork_x" + k + " = " + o + "; " +
                                  access("pork_x" + k + ".has", member, thrown) + "; (void)0; })";
      return "({ " + access(o + ".has", member, thrown) + "; (void)0; })";
    }
    if (isPath(object)) return "(*(" + access(o + ".has", member, thrown) + ", &" + o + ".v))";
    return "({ " + name + " pork_x" + k + " = " + o + "; " + access("pork_x" + k + ".has", member, thrown) +
           "; pork_x" + k + ".v; })";
  }
  if (member == "operator->" && nargs == 0 && !vt->isVoidType()) {
    if (!isPath(object)) return fail("std::expected::operator-> on a temporary (not translated yet)");
    // The target object, as for the other modelled std types (objectExpr).
    return "(*(" + access(o + ".has", member, "") + ", &" + o + ".v))";
  }
  if (member == "error" && nargs == 0) {
    if (isPath(object)) return "(*(" + access("!" + o + ".has", "error", "") + ", &" + o + ".e))";
    return "({ " + name + " pork_x" + k + " = " + o + "; " + access("!pork_x" + k + ".has", "error", "") +
           "; pork_x" + k + ".e; })";
  }
  if (member == "value_or" && nargs == 1 && !vt->isVoidType()) {
    TRY(d, convertedTo(c.getArg(first), vt));
    return "({ " + name + " pork_x" + k + " = " + o + "; pork_x" + k + ".has ? pork_x" + k + ".v : " + d + "; })";
  }
  if (member == "operator=" && nargs == 1 && isPath(object)) {
    const Expr* a = c.getArg(first);
    if (unexpectedSpec(a->getType()) != nullptr) {
      TRY(u, expr(a));
      TRY(e, convertedValue(unexpectedSpec(a->getType())->getTemplateArgs()[0].getAsType(), expectedError(spec),
                            "(" + u + ").e"));
      return "(" + o + " = (" + name + "){.has = 0, .e = " + e + "})";
    }
    if (const auto* from = expectedSpec(a->getType())) {
      if (from != &spec) {
        TRY(x, expectedConverted(a, spec));
        return "(" + o + " = " + x + ")";
      }
      TRY(x, movedValue(a));
      return "(" + o + " = " + x + ")";
    }
    if (vt->isVoidType()) return fail("std::expected<void, E>::operator= with these arguments");
    TRY(v, convertedTo(a, vt));
    return "(" + o + " = (" + name + "){.has = 1, .v = " + v + "})";
  }
  // [expected.object.emplace]: emplace(v) with a value of the type
  // destroys the value or the error and makes v the value, as o = v; the
  // result is the value, an lvalue. Of std::expected<void, E>, emplace()
  // makes it hold a value.
  if (member == "emplace" && isPath(object, true)) {
    std::string t = "pork_em" + k;
    if (vt->isVoidType() && nargs == 0)
      return "({ " + name + " *" + t + " = &(" + o + "); " + t + "->has = 1; (void)0; })";
    if (!vt->isVoidType() && nargs == 1) {
      QualType want = vt.getCanonicalType().getUnqualifiedType();
      QualType at = c.getArg(first)->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
      if (at != want) return fail("std::expected::emplace with an argument of another type (not translated yet)");
      TRY(v, convertedTo(c.getArg(first), vt));
      // The object once, before the write (as std::optional::emplace).
      return "(*({ " + name + " *" + t + " = &(" + o + "); *" + t + " = (" + name + "){.has = 1, .v = " + v +
             "}; &" + t + "->v; }))";
    }
  }
  if (member == "and_then" || member == "transform" || member == "or_else" || member == "transform_error" ||
      member == "error_or")
    return monadicCall(c, member, object, first, true);
  return fail("std::expected::" + member + " is not supported");
}

// [expected.object.eq], [expected.void.eq]: == and != of a std::expected
// with another, with a value, or with a std::unexpected. Two expecteds are
// equal when both hold a value and the values are equal (both void: no
// value to compare), or both hold an error and the errors are equal; a
// value needs a value equal to it; a std::unexpected needs an error equal
// to its own. Values and errors of a scalar type only.
std::optional<Text> Translator::expectedCompare(const CallExpr& c) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
  OverloadedOperatorKind op = oc->getOperator();
  if (op != OO_EqualEqual && op != OO_ExclaimEqual) return std::nullopt;
  const Expr* a = c.getArg(0);
  const Expr* b = c.getArg(1);
  if (expectedSpec(a->getType()) == nullptr) std::swap(a, b);
  const auto* spec = expectedSpec(a->getType());
  if (spec == nullptr) return std::nullopt;
  QualType vt = expectedValue(*spec);
  auto scalar = [](QualType t) { return t->isVoidType() || t->isScalarType(); };
  if (!scalar(vt) || !expectedError(*spec)->isScalarType())
    return Text(fail("std::expected comparison of class values (not translated yet)"));
  TRY(x, expr(a));
  TRY(y, expr(b));
  std::string k = std::to_string(++loops_);
  std::string l = "pork_xq" + k, r = "pork_yq" + k;
  TRY(lt, cType(a->getType().getNonReferenceType().getUnqualifiedType()));
  std::string eq;
  if (const auto* other = expectedSpec(b->getType())) {
    QualType ov = expectedValue(*other);
    if (vt->isVoidType() != ov->isVoidType() || !scalar(ov) || !expectedError(*other)->isScalarType())
      return Text(fail("std::expected comparison of these types (not translated yet)"));
    TRY(rt, cType(b->getType().getNonReferenceType().getUnqualifiedType()));
    std::string values = vt->isVoidType() ? "1" : l + ".v == " + r + ".v";
    eq = "({ " + lt + " " + l + " = " + x + "; " + rt + " " + r + " = " + y + "; " + l + ".has == " + r +
         ".has && (" + l + ".has ? " + values + " : " + l + ".e == " + r + ".e); })";
  } else if (const auto* u = unexpectedSpec(b->getType())) {
    if (!u->getTemplateArgs()[0].getAsType()->isScalarType())
      return Text(fail("std::expected comparison of these types (not translated yet)"));
    eq = "({ " + lt + " " + l + " = " + x + "; !" + l + ".has && " + l + ".e == (" + y + ").e; })";
  } else {
    if (vt->isVoidType() || !b->getType().getNonReferenceType()->isScalarType())
      return Text(fail("std::expected comparison of these types (not translated yet)"));
    eq = "({ " + lt + " " + l + " = " + x + "; " + l + ".has && " + l + ".v == " + y + "; })";
  }
  return Text(op == OO_EqualEqual ? eq : "(!" + eq + ")");
}

// Anrop till en medlem i std::optional, modellerat direkt.
Text Translator::optionalCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                  const ClassTemplateSpecializationDecl& spec) {
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  std::string helper = optionalHelper(name);
  auto objectValue = [&]() -> Text {
    if (isThis(object)) return fail("std::optional as 'this'");
    return objectExpr(object);
  };
  std::string member = memberName(md);
  if (member == "operator bool" || member == "has_value") {
    TRY(o, objectValue());
    return o + ".has";
  }
  if (member == "operator*" || member == "value") {
    TRY(o, objectValue());
    if (!isPath(object)) {
      // Kontrollen vid anropet (inte i en hjälpfunktion), så att fyndet får källraden.
      std::string t = "pork_opt" + std::to_string(++loops_);
      return "({ " + name + " " + t + " = " + o + "; " + optionalCheck(t + ".has", member) + "; " + t + ".v; })";
    }
    return optionalDeref(o, member);
  }
  // o->m(...): the value, as (*o).m(...), with the same check
  // ([optional.observe]: operator-> has the precondition has_value()). The
  // call on it takes it as its object (objectExpr), as a unique_ptr's.
  if (member == "operator->" && c.getNumArgs() == first) {
    if (!isPath(object)) return fail("std::optional::operator-> on a temporary");
    TRY(o, objectValue());
    return optionalDeref(o, member);
  }
  if (member == "value_or" && c.getNumArgs() == first + 1) {
    TRY(o, objectValue());
    TRY(d, optionalPayload(c.getArg(first), optionalValue(spec)));
    return helper + "__value_or(" + o + ", " + d + ")";
  }
  // The three writes below evaluate the object once, so an element of a
  // std::array may hold it too (`a[i].f = v`).
  if (member == "reset" && isPath(object, true)) {
    TRY(o, objectValue());
    return "(" + o + " = (" + name + "){0})";
  }
  if (member == "operator=" && c.getNumArgs() == first + 1 && isPath(object, true)) {
    TRY(o, objectValue());
    if (isNullopt(c.getArg(first)->getType())) return "(" + o + " = (" + name + "){0})";
    if (optionalSpec(c.getArg(first)->getType())) {  // optional = optional
      QualType from = c.getArg(first)->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
      QualType to = object->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
      if (from != to)
        return fail("assignment from " + recordName(*from->getAsCXXRecordDecl()) + " to " +
                    recordName(*to->getAsCXXRecordDecl()) + " (not translated yet)");
      TRY(x, movedValue(c.getArg(first)));
      return "(" + o + " = " + x + ")";
    }
    TRY(v, optionalPayload(c.getArg(first), optionalValue(spec)));
    return "(" + o + " = (" + name + "){1, " + v + "})";
  }
  // emplace(v) with a value of the type: the new value, as o = v. The
  // result is the value, an lvalue ([optional.assign]).
  if (member == "emplace" && c.getNumArgs() == first + 1 && isPath(object, true)) {
    QualType vt = optionalValue(spec).getCanonicalType().getUnqualifiedType();
    QualType at = c.getArg(first)->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
    if (at != vt) return fail("std::optional::emplace with an argument of another type (not translated yet)");
    TRY(o, objectValue());
    TRY(v, optionalPayload(c.getArg(first), optionalValue(spec)));
    // The object once, before the write: its index may read what the
    // write changes (`a[a[0].has_value() ? 1 : 0].emplace(7)`).
    std::string t = "pork_em" + std::to_string(++loops_);
    return "(*({ " + name + " *" + t + " = &(" + o + "); *" + t + " = (" + name + "){1, " + v + "}; &" + t +
           "->v; }))";
  }
  if (member == "and_then" || member == "transform" || member == "or_else")
    return monadicCall(c, member, object, first, false);
  // [optional.swap]: o.swap(p) exchanges the two, as std::swap(o, p).
  if (member == "swap" && c.getNumArgs() == first + 1) return swapPaths(object, c.getArg(first), "std::optional::swap");
  return fail("std::optional::" + member + " is not supported");
}

}  // namespace pork::ctranslate
