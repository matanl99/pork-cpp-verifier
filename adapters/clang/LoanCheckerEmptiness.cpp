// The loan model's checker: statements and elements, emptiness.
#include "LibraryOrigin.hpp"
#include "FunctionPointer.hpp"
#include "LocalOwner.hpp"
#include "LoanChecker.hpp"
#include "CObservingArray.hpp"
#include "Lookup.hpp"
#include "Checker.hpp"

#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/ParentMap.h>

#include <limits>

using namespace clang;

namespace pork::loancheck {

// --- Statements and elements -----------------------------------------------
void LoanChecker::assignOrigin(const VarDecl* vd, const Expr* init, const Stmt* at, State& s) {
  QualType t = vd->getType();
  std::vector<PlaceRef> refs;
  if (t->isReferenceType()) {
    refs = places(init, s);
    rebinding(vd, s);
    // An unknown element (m[*]): the binding decides an object.
    for (PlaceRef& r : refs) {
      bool unknown = r.place.extra > 0;
      for (const FieldDecl* f : r.place.path) unknown = unknown || f == nullptr;
      if (!unknown || r.place.via != nullptr || r.place.path.size() > 255) continue;
      r.place.via = vd;
      r.place.viaDepth = static_cast<unsigned char>(r.place.path.size());
      r.place.viaExtra = r.place.extra;
      r.loan = -1;
    }
    // A temporary whose lifetime a reference extends lives as long
    // as the reference, and so do the loans it carries: `const std::span<const T>& r
    // = std::span<const T>(make_vector());` borrows the vector, which dies at the end
    // of the full expression.
    if (const MaterializeTemporaryExpr* m = extendedBy(*vd);
        m != nullptr && types_.loanBearing(m->getType())) {
      std::vector<PlaceRef> held = values(m->getSubExpr(), s);
      refs.insert(refs.end(), held.begin(), held.end());
    }
  } else if (types_.loanBearing(t)) {
    const auto* list = dyn_cast<InitListExpr>(strip(init));
    if (list != nullptr && !init->isGLValue() &&
        fd_.getASTContext().hasSameUnqualifiedType(list->getType(), t))
      refs = slottedList(list, s);
    else
      refs = init->isGLValue() ? heldBy(init, s) : values(init, s);
  } else {
    return;
  }
  s[vd] = bind(refs);
  if (!checking_ || error_) return;
  auto live = liveAt(at, s);
  if (!live.contains(vd)) return;
  for (int id : s[vd])
    if (loans_[id].place.root.kind == Root::temporary)
      return fail(at, name(vd) + " borrows a temporary that is destroyed at the end of the full-expression" +
                          temporaryText(loans_[id].place));
}

// The reference `vd` is bound anew (next round in a loop): loans taken
// through the previous binding no longer refer to the same object.
void LoanChecker::rebinding(const VarDecl* vd, State& s) {
  for (auto& [v, ids] : s) {
    std::set<int> next;
    for (int id : ids) {
      if (loans_[id].place.via != vd) {
        next.insert(id);
        continue;
      }
      Place p = loans_[id].place;
      p.via = nullptr;
      p.viaDepth = p.viaExtra = 0;
      next.insert(issue(p, loans_[id].exclusive));
    }
    ids = std::move(next);
  }
}

// A loan of something that does not outlive the function: a local variable,
// a by-value parameter or a temporary.
void LoanChecker::escape(const std::vector<PlaceRef>& refs, const Stmt* at, const char* how) {
  for (const PlaceRef& r : refs) {
    Root::Kind k = r.place.root.kind;
    if (k == Root::temporary || k == Root::extended || k == Root::object)
      return fail(at, std::string(how) + " a loan of '" + text(r.place) + "', which does not outlive the function");
  }
}

// --- Emptiness (STN-89) ----------------------------------------------------
//
// Places of type std::unique_ptr (and local pointers from get()) that may
// be empty. Parameters and *this are assumed non-empty on entry; what the
// function relies on becomes a requirement in the summary, which the caller
// is checked against. Local variables and temporaries are non-empty unless something
// has emptied them (the construction sets the state).
namespace {
// STN-191: std::next/std::prev of an array position (std::begin(a),
// std::end(a), `a + k`, or such a call again) with constant counts (1
// without one): the position it gives, when every step stays in [0, N]
// ([iterator.operations]); also std::ranges::next/prev
// ([range.iter.op.next]).
std::optional<array_positions::Position> steppedArrayPosition(const Expr* e, ASTContext& ctx) {
  e = e->IgnoreParenImpCasts();
  auto step = library::iteratorStep(e);
  if (!step) return array_positions::position(e, ctx);
  std::optional<std::int64_t> k = 1;
  if (step->count != nullptr) k = array_positions::constant(step->count, ctx);
  if (!k || *k == std::numeric_limits<std::int64_t>::min()) return std::nullopt;
  auto p = steppedArrayPosition(step->base, ctx);
  if (!p || !p->length) return std::nullopt;
  if (static_cast<std::uint64_t>(*k < 0 ? -*k : *k) > *p->length) return std::nullopt;  // no overflow below
  std::int64_t at = static_cast<std::int64_t>(p->at) + (step->next ? *k : -*k);
  if (at < 0 || static_cast<std::uint64_t>(at) > *p->length) return std::nullopt;
  p->at = static_cast<std::uint64_t>(at);
  return p;
}
// A function of the program's own that this call runs and that is defined
// in another unit: its summary there decides (the core checks the
// assumption against it).
bool otherUnit(const LoanChecker::CalleeKnowledge& k, const FunctionDecl& fd) {
  return (k.source == LoanChecker::CalleeSource::imported || k.source == LoanChecker::CalleeSource::declared) &&
         fd.getDefinition() == nullptr;
}
}  // namespace

// Over units: may (and does) the mode assume it for argument `index`?
bool LoanChecker::keptAssumption(const Expr* call, const FunctionDecl* fd, const Operand& o, std::size_t index,
                    const std::vector<PlaceRef>& places) {
  if (kept_ == nullptr || fd == nullptr || o.object || !isa<CallExpr>(call) || places.empty()) return false;
  if (!otherUnit(calleeKnowledge(fd, call), *fd)) return false;
  if (index >= fd->getNumParams()) return false;
  QualType t = fd->getParamDecl(static_cast<unsigned>(index))->getType();
  if (!t->isLValueReferenceType() || t->getPointeeType().isConstQualified() || !isUniquePtr(t)) return false;
  std::pair<const Expr*, unsigned> key{call, static_cast<unsigned>(index)};
  if (!kept_->all && !kept_->allowed.contains(key)) return false;
  kept_->used.emplace(key, KeptOwnerCall{fd, static_cast<unsigned>(index),
                                         "'" + text(norm(places.front().place)) + "' is passed to '" + calleeName(fd) +
                                             "', defined in another unit, which"});
  return true;
}

// over units, a reference argument to a function of the
// program's own without a definition here, that holds an owner which may be
// empty: assumed to require nothing of it, as a condition on the callee's
// summary (the core checks it). The call may still leave it anything.
bool LoanChecker::nothingRequiredAssumption(const Expr* call, const FunctionDecl* fd, const Operand& o, std::size_t index,
                               const Place& m) {
  return nothingRequiredOf(call, fd, o, index, "'" + text(m) + "', which may be empty,", false);
}

// the same for a pointer argument that may be null: the callee is
// assumed not to dereference it unchecked (no "requires non-null").
bool LoanChecker::nothingRequiredOf(const Expr* call, const FunctionDecl* fd, const Operand& o, std::size_t index,
                       const std::string& what, bool pointer) {
  if (kept_ == nullptr || fd == nullptr || o.object || !isa<CallExpr>(call)) return false;
  const CalleeKnowledge known = calleeKnowledge(fd, call);
  if (!otherUnit(known, *fd)) return false;
  if (index >= fd->getNumParams()) return false;
  QualType t = fd->getParamDecl(static_cast<unsigned>(index))->getType();
  if (pointer ? !t->isPointerType() : !t->isLValueReferenceType()) return false;
  // Trusted code of the program's own (pork::trusted) is not analysed: it
  // keeps the cautious rule and its reason.
  if (known.trusted) return false;
  std::pair<const Expr*, unsigned> key{call, static_cast<unsigned>(index)};
  if (!kept_->all && !kept_->allowed.contains(key)) return false;
  kept_->used.emplace(key, KeptOwnerCall{fd, static_cast<unsigned>(index),
                                         what + " is passed to '" + calleeName(fd) + "', defined in another unit, which",
                                         true});
  return true;
}

// std::unique_ptr, std::shared_ptr (STN-88), std::indirect (STN-196) or
// std::polymorphic (STN-197): an owner whose emptiness STN-89 follows.
bool LoanChecker::isUniquePtr(QualType t) {
  // elementType gives no type for a class whose first template argument is
  // not a type (std::variant's is a pack).
  if (t.isNull()) return false;
  const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (rd == nullptr) return false;
  std::string n = rd->getSpecializedTemplate()->getQualifiedNameAsString();
  // libstdc++ declares reset() and swap() in the base
  // std::__shared_ptr; the call's object is the conversion to it.
  return n == "std::unique_ptr" || n == "std::shared_ptr" || n == "std::__shared_ptr" || n == "std::indirect" ||
         n == "std::polymorphic";
}

// STN-196, STN-197: std::indirect and std::polymorphic are empty (valueless)
// only after a move from them; every other constructor makes their object
// ([indirect.ctor], [polymorphic.ctor]).
bool LoanChecker::isValuelessOwner(QualType t) {
  const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (rd == nullptr) return false;
  std::string n = rd->getSpecializedTemplate()->getQualifiedNameAsString();
  return n == "std::indirect" || n == "std::polymorphic";
}

// The type may contain a unique_ptr that it owns (fields, bases, elements in a
// std container, what a unique_ptr owns).
bool LoanChecker::containsUnique(QualType t) {
  t = t.getNonReferenceType().getCanonicalType();
  if (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) return containsUnique(a->getElementType());
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  if (auto it = uniqueMemo_.find(rd); it != uniqueMemo_.end()) return it->second;
  uniqueMemo_[rd] = false;  // recursive types: the assumption
  bool r = isUniquePtr(t);
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd); spec != nullptr && inStd(*rd))
    for (QualType a : typeArguments(*spec)) r = r || (!a->isPointerType() && containsUnique(a));
  if (!inStd(*rd)) {
    for (const CXXBaseSpecifier& b : rd->bases()) r = r || containsUnique(b.getType());
    for (const FieldDecl* f : rd->fields())
      r = r || types_.owning(f) || (!f->getType()->isReferenceType() && containsUnique(f->getType()));
  }
  return uniqueMemo_[rd] = r;
}

// The element type in a std container (the first type argument).
// The type is built only from builtin types, enums, pointers and std templates of such
// (no user code can be constructed from an argument), except
// std::reference_wrapper.
bool LoanChecker::stdOnly(QualType t) {
  if (t.isNull()) return false;
  t = t.getCanonicalType();
  if (t->isReferenceType()) return false;
  if (t->isBuiltinType() || t->isEnumeralType() || t->isPointerType()) return true;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  if (spec == nullptr || !inStd(*spec)) return false;
  // reference_wrapper<T> is built from an lvalue T& by saving the address.
  if (spec->getSpecializedTemplate()->getQualifiedNameAsString() == "std::reference_wrapper") return false;
  for (QualType a : typeArguments(*spec))
    if (!stdOnly(a)) return false;
  return true;
}

// an empty std class (std::allocator) has no state to borrow; a
// std constructor takes it as a copy.
bool LoanChecker::emptyStdClass(QualType t) {
  const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
  return rd != nullptr && rd->hasDefinition() && rd->getDefinition()->isEmpty() && inStd(*rd);
}

// The element that argument `i` builds in a std::pair or std::tuple with
// as many arguments as elements ([pairs.pair], [tuple.cnstr]); otherwise null.
QualType LoanChecker::elementFor(const CXXConstructExpr* c, unsigned i) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(c->getType()->getAsCXXRecordDecl());
  if (spec == nullptr) return {};
  std::string name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  if (name != "std::pair" && name != "std::tuple") return {};
  std::vector<QualType> elements = typeArguments(*spec);
  if (elements.size() != c->getNumArgs() || i >= elements.size()) return {};
  return elements[i];
}

// A number, an enum, nullptr (STN-148) or an empty std class (std::allocator
// as a default argument) as an argument to something that builds `built`: a copy.
bool LoanChecker::scalarCopiedInto(QualType arg, QualType built) {
  QualType a = arg.getNonReferenceType();
  const CXXRecordDecl* rd = a->getAsCXXRecordDecl();
  bool emptyStd = rd != nullptr && rd->hasDefinition() && rd->getDefinition()->isEmpty() && inStd(*rd);
  return (a->isArithmeticType() || a->isEnumeralType() || a->isNullPtrType() || emptyStd) && stdOnly(built);
}

// Copy, move and destruction of the type run no user code: a
// std type of such (stdOnly), or trivially copyable with a trivial
// destructor.
// Do copy, move, assignment and destruction of t run only code that is not
// the user's? Scalars and pointers; std templates with such type arguments
// (except reference_wrapper); own classes without own special members whose
// bases and fields satisfy the same. A recursive type is counted coinductively.
bool LoanChecker::memberwiseRunsNoUserCode(QualType t, std::set<const CXXRecordDecl*, SrcLess>& seen) {
  if (t.isNull()) return false;
  t = t.getCanonicalType();
  if (t->isReferenceType()) return false;
  while (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) t = a->getElementType().getCanonicalType();
  if (t->isBuiltinType() || t->isEnumeralType() || t->isPointerType()) return true;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  if (!seen.insert(rd).second) return true;
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd); spec != nullptr && inStd(*spec)) {
    if (spec->getSpecializedTemplate()->getQualifiedNameAsString() == "std::reference_wrapper") return false;
    for (QualType a : typeArguments(*spec))
      if (!memberwiseRunsNoUserCode(a, seen)) return false;
    return true;
  }
  if (inStd(*rd)) return false;  // other std class: unknown
  for (const CXXMethodDecl* m : rd->methods())
    if (m->isUserProvided() && (isa<CXXDestructorDecl>(m) || m->isCopyAssignmentOperator() ||
                                m->isMoveAssignmentOperator() ||
                                (isa<CXXConstructorDecl>(m) && (cast<CXXConstructorDecl>(m)->isCopyOrMoveConstructor()))))
      return false;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (b.isVirtual() || !memberwiseRunsNoUserCode(b.getType(), seen)) return false;
  for (const FieldDecl* f : rd->fields())
    if (!memberwiseRunsNoUserCode(f->getType(), seen)) return false;
  return true;
}

bool LoanChecker::elementsRunNoUserCode(QualType t) const {
  if (t.isNull()) return false;
  if (stdOnly(t)) return true;
  QualType c = t.getCanonicalType();
  const CXXRecordDecl* rd = c->getAsCXXRecordDecl();
  if (rd != nullptr && rd->hasDefinition() && c.isTriviallyCopyableType(fd_.getASTContext()) &&
      rd->getDefinition()->hasTrivialDestructor())
    return true;
  // Also a class whose copy, move and destruction field by field run only
  // std code (`struct Deep { std::vector<Deep> kids; std::string_view
  // name; }`), the same condition as for memberwise assignment (STN-105).
  std::set<const CXXRecordDecl*, SrcLess> seen;
  return memberwiseRunsNoUserCode(t, seen);
}

// What an iterator or pointer points to (the pointer's target, the iterator's
// `reference` without the reference), or null.
QualType LoanChecker::iteratorReferent(QualType t) {
  t = t.getNonReferenceType().getCanonicalType();
  if (t->isPointerType()) return t->getPointeeType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || !isGslPointer(rd)) return {};
  for (const NamedDecl* d : lookupName(*rd->getDefinition(), "reference"))
    if (const auto* td = dyn_cast<TypedefNameDecl>(d)) {
      QualType r = td->getUnderlyingType().getCanonicalType();
      return r->isReferenceType() ? r.getNonReferenceType() : QualType{};
    }
  return {};
}

// Like iteratorReferent, but only a loan-carrying target that can be written.
QualType LoanChecker::writableReferent(QualType t) {
  // STN-117, STN-134: an insert iterator has no reference to an
  // element. Assignment stores a value in the container it holds.
  if (const auto* rd = t.getNonReferenceType()->getAsCXXRecordDecl(); rd && inStd(*rd)) {
    const auto name = rd->getNameAsString();
    if (name == "back_insert_iterator" || name == "front_insert_iterator" || name == "insert_iterator") {
      QualType container = elementType(t);
      if (container.isNull()) return {};
      QualType value = valueType(container);
      return !value.isNull() && types_.loanBearing(value) ? value : QualType{};
    }
  }
  if (!iteratorType(t)) return {};
  QualType r = iteratorReferent(t);
  if (r.isNull() || r.isConstQualified() || !types_.loanBearing(r)) return {};
  return r;
}

// `value_type` in a container (std::map: pair<const K, V>).
QualType LoanChecker::valueType(QualType t) {
  const CXXRecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return {};
  for (const NamedDecl* d : lookupName(*rd->getDefinition(), "value_type"))
    if (const auto* td = dyn_cast<TypedefNameDecl>(d)) return td->getUnderlyingType();
  return {};
}

// The argument is an element that is copied or moved into the container.
bool LoanChecker::copiesElement(QualType container, QualType arg) const {
  QualType v = valueType(container);
  if (v.isNull()) return false;
  return fd_.getASTContext().hasSameUnqualifiedType(v.getCanonicalType(),
                                                    arg.getNonReferenceType().getCanonicalType());
}

QualType LoanChecker::elementType(QualType t) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getTemplateArgs().size() == 0 ||
      spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return {};
  return spec->getTemplateArgs()[0].getAsType();
}

// The field in the closure object that captures vd, when fd_ is a lambda's
// call operator and vd belongs to an enclosing function.
const FieldDecl* LoanChecker::captureField(const VarDecl& vd) const {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd_);
  if (md == nullptr || !md->getParent()->isLambda()) return nullptr;
  llvm::DenseMap<const ValueDecl*, FieldDecl*> fields;
  FieldDecl* thisField = nullptr;
  md->getParent()->getCaptureFields(fields, thisField);
  auto it = fields.find(&vd);
  return it != fields.end() ? it->second : nullptr;
}

const FieldDecl* LoanChecker::singleTextView(const CXXRecordDecl* rd) {
  if (!rd || library::inStdNamespace(*rd) || rd->isUnion() || rd->isLambda() || rd->getNumBases() || rd->isPolymorphic())
    return nullptr;
  const FieldDecl* view = nullptr;
  for (const FieldDecl* f : rd->fields()) {
    QualType t = f->getType();
    if (t->isArithmeticType() || t->isEnumeralType()) continue;
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
    if (view || !spec || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::basic_string_view" ||
        !spec->getTemplateArgs()[0].getAsType()->isCharType())
      return nullptr;
    view = f;
  }
  return view;
}

bool LoanChecker::reachesUnique(QualType t) {
  t = t.getNonReferenceType().getCanonicalType();
  if (t->isPointerType()) return containsUnique(t->getPointeeType());
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  if (rd->isLambda()) {
    for (const FieldDecl* f : rd->fields())
      if (containsUnique(f->getType()) || (f->getType()->isReferenceType() && containsUnique(f->getType()->getPointeeType())))
        return true;
    return false;
  }
  // A string view reaches characters, never an empty unique_ptr.
  if (singleTextView(rd)) return false;
  // An own class with observing pointer fields: the loans it holds are
  // the fields' targets (and what the other loan-carrying fields hold), not an unknown element.
  if (pork::library::projectDeclaration(*rd) &&
      std::ranges::any_of(rd->fields(), [&](const FieldDecl* f) { return observingField(f) != nullptr; }) &&
      reachSeen_.insert(rd).second) {
    bool r = false;
    for (const CXXBaseSpecifier& b : rd->bases()) r = r || (types_.loanBearing(b.getType()) && reachesUnique(b.getType()));
    for (const FieldDecl* f : rd->fields()) {
      QualType ft = f->getType();
      if (ft->isReferenceType()) r = r || containsUnique(ft->getPointeeType());
      else if (ft->isPointerType()) r = r || (!types_.owning(f) && containsUnique(ft->getPointeeType()));
      else if (types_.loanBearing(ft)) r = r || reachesUnique(ft);
    }
    reachSeen_.erase(rd);
    return r;
  }
  for (const CXXMethodDecl* m : rd->methods())
    if (m->getOverloadedOperator() == OO_Star) return containsUnique(m->getReturnType());
  QualType el = elementType(t);
  return el.isNull() || containsUnique(el) || (el->isPointerType() && containsUnique(el->getPointeeType()));
}

// The expression that creates a value (construction, list, call), without wrappers.
const Expr* LoanChecker::creation(const Expr* e) {
  for (;;) {
    e = e->IgnoreParens();
    if (const auto* x = dyn_cast<ExprWithCleanups>(e)) e = x->getSubExpr();
    else if (const auto* x = dyn_cast<MaterializeTemporaryExpr>(e)) e = x->getSubExpr();
    else if (const auto* x = dyn_cast<CXXBindTemporaryExpr>(e)) e = x->getSubExpr();
    else if (const auto* x = dyn_cast<CXXFunctionalCastExpr>(e)) e = x->getSubExpr();
    else if (const auto* x = dyn_cast<CXXDefaultArgExpr>(e)) e = x->getExpr();
    else if (const auto* x = dyn_cast<CXXDefaultInitExpr>(e)) e = x->getExpr();
    else if (const auto* x = dyn_cast<ImplicitCastExpr>(e);
             x != nullptr && (x->getCastKind() == CK_NoOp || x->getCastKind() == CK_ConstructorConversion ||
                              x->getCastKind() == CK_UserDefinedConversion))
      e = x->getSubExpr();
    else return e;
  }
}

// The same temporary whichever wrapper the loan model saw.
Place LoanChecker::norm(Place p) {
  if ((p.root.kind == Root::temporary || p.root.kind == Root::extended) && p.root.stmt != nullptr)
    if (const auto* e = dyn_cast<Expr>(p.root.stmt)) p.root = rootOf(creation(e), Root::temporary);
  return p;
}

// The places a glvalue denotes, or the temporary a prvalue creates.
std::vector<Place> LoanChecker::trackedPlaces(const Expr* e, const State& s) {
  std::vector<Place> out;
  if (!e->isGLValue()) return {tempPlace(e)};
  for (const PlaceRef& r : places(e, s)) out.push_back(norm(r.place));
  return out;
}

// A determinate object (not one of several elements m[*]).
bool LoanChecker::strong(const Place& p) {
  if (p.via != nullptr) return true;
  if (p.extra != 0) return false;
  // What a pointer parameter that is never changed points to (`*r`, the
  // first step) is one object, as the referent of a reference parameter.
  // And what the one pointer field of a parameter's object points to
  // (`c.r->p`), while the field is not changed (forgetHeld).
  auto from = p.path.begin();
  if (p.root.kind == Root::referent && !p.path.empty() && p.path.front() == nullptr) {
    if (!p.root.held && fixedPointerParameter(p.root.decl)) ++from;
    else if (const auto& one = oneSlot(p.root.decl); one && one->held == p.root) ++from;
  }
  return std::find(from, p.path.end(), nullptr) == p.path.end();
}

// STN-172: the object of a parameter (by value, by reference, or behind a
// pointer parameter that is never changed) whose struct holds one pointer
// and no other loan: an observing pointer field, also in a nested struct
// member, and no base, union, array, reference or library type.
const std::optional<LoanChecker::OneSlot>& LoanChecker::oneSlot(const Decl* d) {
  if (auto it = oneSlots_.find(d); it != oneSlots_.end()) return it->second;
  std::optional<OneSlot>& out = oneSlots_[d];
  const auto* pv = dyn_cast_or_null<ParmVarDecl>(d);
  if (pv == nullptr) return out;
  QualType t = pv->getType();
  OneSlot one{Place{rootOf(pv, Root::referent), {}}, Root{Root::referent, pv, nullptr}};
  if (t->isReferenceType()) {
    one.held.held = true;
    t = t.getNonReferenceType();
  } else if (t->isPointerType()) {
    if (!fixedPointerParameter(pv)) return out;
    one.held.held = true;
    one.slot.path.push_back(nullptr);
    t = t->getPointeeType();
  } else {
    one.slot.root = rootOf(pv, Root::object);
  }
  unsigned count = 0;
  bool plain = true;
  auto walk = [&](this auto&& self, QualType type, Path path) -> void {
    const auto* rd = type->getAsRecordDecl();
    if (rd == nullptr || rd->isUnion() || (rd = rd->getDefinition()) == nullptr ||
        pork::library::systemDeclaration(*rd)) {
      plain = false;
      return;
    }
    if (const auto* cxx = dyn_cast<CXXRecordDecl>(rd); cxx != nullptr && (cxx->getNumBases() != 0 || cxx->isLambda())) {
      plain = false;
      return;
    }
    for (const FieldDecl* f : rd->fields()) {
      const QualType ft = f->getType();
      Path at = path;
      at.push_back(f);
      if (ft->isPointerType()) {
        if (observingField(f) == nullptr || ft->getPointeeType()->isFunctionType()) plain = false;
        else if (++count == 1) one.slot.path.insert(one.slot.path.end(), at.begin(), at.end());
      } else if (ft->isRecordType()) {
        self(ft, at);
      } else if (!ft->isIntegralOrEnumerationType() && !ft->isRealFloatingType()) {
        plain = false;
      }
    }
  };
  walk(t, {});
  if (plain && count == 1) out = std::move(one);
  return out;
}

// The pointer field of oneSlot changes (with all the place, or a call that
// may write it): what was known non-null under what it pointed to is gone.
void LoanChecker::forgetHeld(const Place& changed, State& s) {
  const auto& one = oneSlot(changed.root.decl);
  if (!one || changed.root != one->slot.root || !overlap(changed, one->slot)) return;
  std::erase_if(s.full, [&](const Place& f) { return f.root == one->held; });
}

void LoanChecker::forgetHeld(State& s) {
  std::erase_if(s.full, [&](const Place& f) {
    if (f.root.kind != Root::referent || f.path.empty() || f.path.front() != nullptr) return false;
    const auto& one = oneSlot(f.root.decl);
    return one && one->held == f.root;
  });
}

bool LoanChecker::fixedPointerParameter(const Decl* d) {
  const auto* pv = dyn_cast_or_null<ParmVarDecl>(d);
  if (pv == nullptr || !pv->getType()->isPointerType() || fd_.getBody() == nullptr) return false;
  if (auto it = fixedPointers_.find(d); it != fixedPointers_.end()) return it->second;
  // Every use of the parameter reads its value (lvalue-to-rvalue); any other
  // use (assignment, ++, &p, a reference to it, a lambda capture) may change it.
  struct Uses : DynamicRecursiveASTVisitor {
    const ParmVarDecl* pv;
    const ParentMap* parents = nullptr;
    bool fixed = true;
    bool VisitDeclRefExpr(DeclRefExpr* e) override {
      if (e->getDecl() != pv) return true;
      const auto* cast = dyn_cast_or_null<ImplicitCastExpr>(parents->getParent(e));
      if (cast == nullptr || cast->getCastKind() != CK_LValueToRValue) fixed = false;
      return fixed;
    }
    bool VisitLambdaExpr(LambdaExpr* l) override {
      for (const LambdaCapture& c : l->captures())
        if (c.capturesVariable() && c.getCapturedVar() == pv) fixed = false;
      return fixed;
    }
  } uses;
  uses.pv = pv;
  const ParentMap parents(fd_.getBody());
  uses.parents = &parents;
  uses.TraverseStmt(fd_.getBody());
  return fixedPointers_[d] = uses.fixed;
}

// `r.first` / `r.second` (std::pair) or `r.min` / `r.max`
// (std::ranges::min_max_result) of pointer type, where the local r is
// initialised by std::minmax_element or std::ranges::minmax_element over
// pointer iterators over a range known not to be empty (a std::array or
// a built-in array) and every use of r reads one of its members. Each
// member is then an element of the range ([alg.min.max]), as the result
// of std::min_element over the same range is.
bool LoanChecker::minmaxElementPosition(const Expr* e) {
  const auto* me = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
  if (me == nullptr || me->isArrow() || !me->getType()->isPointerType() || fd_.getBody() == nullptr) return false;
  const auto* dr = dyn_cast<DeclRefExpr>(me->getBase()->IgnoreParenImpCasts());
  const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (v == nullptr || isa<ParmVarDecl>(v) || !v->hasLocalStorage() || v->getInit() == nullptr) return false;
  if (auto it = minmaxPositions_.find(v); it != minmaxPositions_.end()) return it->second;
  bool& out = minmaxPositions_[v] = false;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(v->getType()->getAsCXXRecordDecl());
  if (spec == nullptr || !pork::library::systemDeclaration(*spec)) return false;
  const std::string tmpl = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  if (tmpl != "std::pair" && tmpl != "std::ranges::min_max_result") return false;
  const Expr* init = v->getInit()->IgnoreImplicit();
  if (const auto* ce = dyn_cast<CXXConstructExpr>(init); ce != nullptr && ce->getNumArgs() == 1 &&
                                                       ce->getConstructor()->isCopyOrMoveConstructor())
    init = ce->getArg(0)->IgnoreImplicit();
  const auto* call = dyn_cast<CallExpr>(init);
  const FunctionDecl* fd = call != nullptr ? call->getDirectCallee() : nullptr;
  if (fd == nullptr || !pork::library::systemDeclaration(*fd)) return false;
  if (!(tmpl == "std::pair" && fd->getQualifiedNameAsString() == "std::minmax_element") &&
      !(tmpl == "std::ranges::min_max_result" && niebloid(*fd) == "minmax_element"))
    return false;
  // A range known not to be empty from the program's text alone, not from
  // the state at the dereference: positions of one array with first before
  // last (`c.begin(), c.end()` of a std::array<int, 4>, `std::begin(a),
  // std::end(a)` of an int[3]), or as the one range of the std::ranges
  // form a std::array<T, N> or a T[N] with N > 0. Otherwise a member may
  // be the end or null (a std::array<T, 0>), as min_element's result.
  const unsigned skip = isa<CXXOperatorCallExpr>(call) ? 1 : 0;
  std::vector<const Expr*> given;
  for (unsigned i = skip; i < call->getNumArgs(); ++i)
    if (!isa<CXXDefaultArgExpr>(call->getArg(i))) given.push_back(call->getArg(i));
  bool nonEmpty = false;
  if (given.size() >= 2 && given[0]->getType()->isPointerType() && given[1]->getType()->isPointerType()) {
    ASTContext& ctx = fd_.getASTContext();
    auto at = [&](const Expr* x) {
      if (auto q = array_positions::position(x, ctx)) return q;
      if (auto q = array_positions::stdArrayPosition(x->IgnoreParenImpCasts(), ctx)) return q;
      return steppedArrayPosition(x, ctx);
    };
    auto f = at(given[0]);
    auto l = at(given[1]);
    nonEmpty = f && l && f->key == l->key && f->length && l->length && f->at < l->at && l->at <= *l->length;
  } else if (given.size() == 1 && tmpl == "std::ranges::min_max_result") {
    QualType r = given[0]->getType().getNonReferenceType();
    if (const auto* ca = fd_.getASTContext().getAsConstantArrayType(r)) nonEmpty = ca->getSize().isStrictlyPositive();
    else if (const CXXRecordDecl* rd = r->getAsCXXRecordDecl()) nonEmpty = nonEmptyStdArray(*rd);
  }
  if (!nonEmpty) return false;
  // Every use of r reads a member (lvalue-to-rvalue of r.first); any other
  // use (an assignment to r or to a member, &r, a reference, a capture) may
  // change what a member holds.
  struct Uses : DynamicRecursiveASTVisitor {
    const VarDecl* v = nullptr;
    const ParentMap* parents = nullptr;
    bool read = true;
    bool VisitDeclRefExpr(DeclRefExpr* e) override {
      if (e->getDecl() != v) return true;
      const auto* m = dyn_cast_or_null<MemberExpr>(parents->getParentIgnoreParens(e));
      const auto* cast = m != nullptr ? dyn_cast_or_null<ImplicitCastExpr>(parents->getParentIgnoreParens(m)) : nullptr;
      if (cast == nullptr || cast->getCastKind() != CK_LValueToRValue) read = false;
      return read;
    }
    bool VisitLambdaExpr(LambdaExpr* l) override {
      for (const LambdaCapture& c : l->captures())
        if (c.capturesVariable() && c.getCapturedVar() == v) read = false;
      return read;
    }
  } uses;
  uses.v = v;
  const ParentMap parents(fd_.getBody());
  uses.parents = &parents;
  uses.TraverseStmt(fd_.getBody());
  return out = uses.read;
}

bool LoanChecker::outsideRoot(const Place& p) {
  return p.root.kind == Root::referent && (outsideUnknown(p.root) || isa<FieldDecl>(p.root.decl));
}

// The place itself may be empty.
// STN-99, STN-22: a const variable with static storage and constant
// initialization. An owner in it (unique_ptr, vector, string) cannot have been given
// storage at constant initialization and cannot be changed: it is empty, always.
bool LoanChecker::constantStatic(const Root& r) {
  const auto* vd = dyn_cast_or_null<VarDecl>(r.decl);
  return r.kind == Root::staticStorage && vd != nullptr && !vd->hasLocalStorage() &&
         vd->getType().isConstQualified() && vd->hasConstantInitialization();
}

bool LoanChecker::maybeEmpty(const Place& p, const State& s) const {
  if (s.full.contains(p)) return false;
  if (constantStatic(p.root)) return true;
  for (const Place& e : s.empty)
    if (covers(e, p)) return true;
  return (s.outsideEmpty && outsideRoot(p)) || (s.externalEmpty && external(p.root));
}

// Something in the place (or the place) may be empty.
bool LoanChecker::anyEmpty(const Place& p, const State& s) const {
  if (s.full.contains(p)) return std::ranges::any_of(s.empty, [&](const Place& e) { return covers(p, e) && e != p; });
  if (constantStatic(p.root)) return true;
  for (const Place& e : s.empty)
    if (overlap(e, p)) return true;
  return (s.outsideEmpty && outsideRoot(p)) || (s.externalEmpty && external(p.root));
}

void LoanChecker::setEmpty(const Place& p, State& s) {
  forgetHeld(p, s);
  std::erase_if(s.full, [&](const Place& f) { return covers(p, f); });
  s.empty.insert(p);
  s.emptied.insert(p);
}

// A check says the place is empty on the branch, but the function has
// not emptied it.
void LoanChecker::testedEmpty(const Place& p, State& s) {
  std::erase_if(s.full, [&](const Place& f) { return covers(p, f); });
  s.empty.insert(p);
}

void LoanChecker::setFull(const Place& p, State& s) {
  if (!strong(p)) return;
  s.empty.erase(p);
  s.full.insert(p);
}

void LoanChecker::clearUnder(const Place& p, State& s) {
  if (!strong(p)) return;
  forgetHeld(p, s);
  std::erase_if(s.empty, [&](const Place& e) { return covers(p, e); });
  std::erase_if(s.full, [&](const Place& f) { return covers(p, f); });
}

// The place for emptiness: like slotOf, but a by-value parameter is also its own place.
std::optional<int> LoanChecker::emptySlot(const Root& r) const {
  if (r.kind == Root::object)
    if (const auto* p = dyn_cast_or_null<ParmVarDecl>(r.decl))
      for (unsigned i = 0; i < fd_.getNumParams(); ++i)
        if (fd_.getParamDecl(i) == p) return static_cast<int>(i) + 1;
  return slotOf(r);
}

Path LoanChecker::relPath(const Place& p) {
  Path rel = p.path;
  for (unsigned i = 0; i < p.extra; ++i) rel.push_back(nullptr);
  return rel;
}

// The function relies on the place (exactly, or everything in it) not being empty
// on entry.
void LoanChecker::recordRequire(const Place& p, bool all) {
  if (!checking_) return;
  std::optional<int> slot = emptySlot(p.root);
  if (!slot) return;
  if (*slot >= 0) (all ? record_.requiresAll : record_.requiresFull).insert({static_cast<unsigned>(*slot), relPath(p)});
  else if (*slot == -1) (all ? record_.requiresAllAbs : record_.requiresFullAbs).insert(absolute(p));
  else record_.known = false;
}

void LoanChecker::recordExit(const State& x, bool exceptional) {
  auto& empty = exceptional ? record_.throwEmpty : record_.exitEmpty;
  auto& absoluteEmpty = exceptional ? record_.throwEmptyAbs : record_.exitEmptyAbs;
  for (const Place& e : x.empty) {
    std::optional<int> slot = emptySlot(e.root);
    if (!slot || e.root.kind == Root::object) continue;
    // Only checked, not emptied: the place is as on entry.
    if (std::ranges::none_of(x.emptied, [&](const Place& d) { return overlap(d, e); })) continue;
    if (*slot >= 0) empty.insert({static_cast<unsigned>(*slot), relPath(e)});
    else if (*slot == -1) absoluteEmpty.insert(absolute(e));
    else record_.known = false;
  }
  if (exceptional) {
    record_.throwOutsideEmpty |= x.outsideEmpty;
    return;
  }
  for (const Place& f : x.full) {
    std::optional<int> slot = emptySlot(f.root);
    if (slot && *slot >= 0 && f.root.kind != Root::object)
      record_.exitFull.insert({static_cast<unsigned>(*slot), relPath(f)});
  }
  record_.exitOutsideEmpty = x.outsideEmpty;
}

// Dereference: the place must not be empty.
void LoanChecker::requireFull(const std::vector<Place>& ps, const Stmt* at, const State& s) {
  for (const Place& p : ps) {
    if (s.full.contains(p)) continue;
    if (maybeEmpty(p, s)) return fail(at, "dereferences '" + text(p) + "', which may be empty");
    recordRequire(p, false);
  }
}

// The paths to unique_ptrs in a type, without elements in containers ({} for a
// unique_ptr itself).
std::vector<Path> LoanChecker::trackedFields(QualType t, unsigned depth) {
  t = t.getNonReferenceType().getCanonicalType();
  if (isUniquePtr(t)) return {{}};
  std::vector<Path> out;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (depth > 4 || rd == nullptr || !rd->hasDefinition() || inStd(*rd)) return out;
  for (const Subobject& o : subobjectsOf(*rd->getDefinition())) {
    if (o.field != nullptr && types_.owning(o.field)) {  // STN-106: like a unique_ptr
      out.push_back({o.field});
      continue;
    }
    if (o.field == nullptr || o.field->getType()->isReferenceType() || !containsUnique(o.field->getType())) continue;
    for (Path q : trackedFields(o.field->getType(), depth + 1)) {
      q.insert(q.begin(), o.field);
      out.push_back(q);
    }
  }
  return out;
}

// the parts of an object of type `t` that any of its constructors
// (except copy and move) may leave empty, according to their summaries;
// nullopt if any lacks a summary or reaches something outside.
// With `via`, the std function that builds the object: only the
// constructors its instantiated body can run (UserCodeScan, STN-67), when
// every other constructor of the class is user-provided or the implicit
// default one (an inherited constructor is not seen by the scan) and the
// body runs no other user code than the class's constructors and
// destructor.
std::optional<std::vector<Path>> LoanChecker::constructorEmptyParts(QualType t, const FunctionDecl* via) {
  const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || inStd(*rd)) return std::nullopt;
  rd = rd->getDefinition();
  // Constructor templates are not among ctors(): a class with one is
  // handled only through the scan of `via`, which sees the specializations
  // its body runs (`v.emplace_back(Num{1})` with `template <class T> Box(const
  // T&)`).
  bool templates = std::ranges::any_of(rd->decls(), [](const Decl* d) {
    const auto* ft = dyn_cast<FunctionTemplateDecl>(d);
    return ft != nullptr && isa<CXXConstructorDecl>(ft->getTemplatedDecl());
  });
  std::set<const CXXConstructorDecl*> run;
  bool scanned = via != nullptr && std::ranges::all_of(rd->ctors(), [](const CXXConstructorDecl* c) {
                   return c->isDeleted() || c->isCopyOrMoveConstructor() || c->isUserProvided() ||
                          c->isDefaultConstructor();
                 });
  if (scanned) {
    localcheck::UserCodeScan scan;
    // Other user code (a conversion function that makes the element) may
    // build it with any constructor: then all of them count. A destructor
    // does not.
    bool other = false;
    auto mine = [&](const FunctionDecl* f) {
      // A destructor of any class (the old elements', a temporary's, what a
      // unique_ptr in the class owns) builds no object of the class.
      if (isa<CXXDestructorDecl>(f)) return;
      const auto* md = dyn_cast<CXXMethodDecl>(f);
      if (md == nullptr || md->getParent()->getCanonicalDecl() != rd->getCanonicalDecl() ||
          !isa<CXXConstructorDecl, CXXDestructorDecl>(md)) {
        other = true;
        return;
      }
      if (const auto* c = dyn_cast<CXXConstructorDecl>(md); c != nullptr && !c->isCopyOrMoveConstructor())
        run.insert(c->getCanonicalDecl());
    };
    for (const FunctionDecl* f : scan.from(*via)) mine(f);
    for (const CXXConstructorDecl* c : scan.implicitCtors()) mine(c);
    scanned = !other && !run.empty();
  }
  if (templates && !scanned) return std::nullopt;
  std::vector<const CXXConstructorDecl*> ctors;
  if (scanned) ctors.assign(run.begin(), run.end());
  else ctors.assign(rd->ctors().begin(), rd->ctors().end());
  std::set<Path, SrcLess> out;
  bool any = false;
  for (const CXXConstructorDecl* c : ctors) {
    if (c->isDeleted() || c->isCopyOrMoveConstructor()) continue;
    const Summary* own = ownSummary(c);
    if (own == nullptr || !own->known || own->exitOutsideEmpty || !own->exitEmptyAbs.empty()) return std::nullopt;
    any = true;
    for (const auto& [slot, path] : own->exitEmpty)
      if (slot == 0) out.insert(path);
  }
  if (!any) return std::nullopt;
  return std::vector<Path>(out.begin(), out.end());
}

// The parts of an object of type `t` in `base` that may be empty: every
// unique_ptr and owning field (STN-106), and whole fields that hold such in
// some other way (containers, std types). The whole object if the type cannot be split.
std::vector<Place> LoanChecker::emptyParts(const Place& base, QualType t, unsigned depth) {
  t = t.getNonReferenceType().getCanonicalType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  // STN-121: a default-constructed std container has no elements to
  // dereference, unless its size is fixed by its type (std::array).
  if (rd != nullptr && rd->hasDefinition() && inStd(*rd) && isGslOwner(rd) && !valueType(t).isNull() &&
      !fixedSize(*rd))
    return {};
  // STN-196, STN-197: a default-constructed std::indirect or std::polymorphic
  // owns a value-initialised object.
  if (isValuelessOwner(t)) return containsUnique(elementType(t)) ? std::vector<Place>{opened(base)} : std::vector<Place>{};
  if (isUniquePtr(t) || depth > 4 || rd == nullptr || !rd->hasDefinition() || inStd(*rd)) return {base};
  std::vector<Place> out;
  for (const Subobject& o : subobjectsOf(*rd->getDefinition())) {
    if (o.field == nullptr || o.field->getType()->isReferenceType()) continue;
    Place f = base;
    f.path.push_back(o.field);
    if (types_.owning(o.field)) out.push_back(f);
    else if (containsUnique(o.field->getType()))
      for (const Place& q : emptyParts(f, o.field->getType(), depth + 1)) out.push_back(q);
  }
  return out;
}

std::vector<LoanChecker::Subobject> LoanChecker::subobjectsOf(const CXXRecordDecl& rd) {
  std::vector<Subobject> out;
  for (const CXXBaseSpecifier& b : rd.bases())
    if (const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl(); base != nullptr && base->hasDefinition())
      for (const Subobject& o : subobjectsOf(*base->getDefinition())) out.push_back(o);
  for (const FieldDecl* f : rd.fields()) out.push_back({f});
  return out;
}

// The state in `src` (of type `t`) is moved or copied to `dst`. An
// assumed value (a parameter) becomes a requirement: everything in it is assumed non-empty.
void LoanChecker::copyStates(const Place& dst, const Place& src, QualType t, State& s) {
  auto rebase = [&](const Place& e) {
    Place r = dst;
    r.path.insert(r.path.end(), e.path.begin() + static_cast<long>(src.path.size()), e.path.end());
    r.extra = e.extra;
    return r;
  };
  // Widening for emptiness: a move into a field of what was moved
  // (`cur->next = std::move(prev); prev = std::move(cur);` in a loop) makes
  // the rebased path one field longer every round, and the fixpoint never
  // ends. A "may be empty" place longer than kMaxPath is cut to its prefix,
  // which covers everything it replaces (only more "may be empty"); a "full"
  // place that long is dropped (only fewer "surely full").
  auto capEmpty = [](Place p) {
    if (p.path.size() > kMaxPath) p.path.resize(kMaxPath);
    return p;
  };
  std::vector<Place> empties, fulls;
  for (const Place& e : s.empty)
    if (covers(src, e)) empties.push_back(capEmpty(rebase(e)));
    else if (covers(e, src)) empties.push_back(dst);
  for (const Place& f : s.full)
    if (covers(src, f))
      if (Place r = rebase(f); r.path.size() <= kMaxPath) fulls.push_back(r);
  if (s.outsideEmpty && outsideRoot(src)) empties.push_back(dst);
  // LC13 (review 2026-12-04): after a port call, what reaches
  // outside may be empty (`port_.poke(); auto q = std::move(u_); *q`).
  if (s.externalEmpty && external(src.root)) empties.push_back(dst);
  for (const Path& q : trackedFields(t)) {
    Place sq = src;
    sq.path.insert(sq.path.end(), q.begin(), q.end());
    if (!maybeEmpty(sq, s))
      if (Place r = rebase(sq); r.path.size() <= kMaxPath) fulls.push_back(r);
  }
  bool assumed = empties.empty();
  clearUnder(dst, s);
  for (const Place& e : empties) s.empty.insert(e), s.emptied.insert(e);
  if (strong(dst))
    for (const Place& f : fulls) setFull(f, s);
  // (Only from a place a requirement is made for, and into a local, a
  // temporary or a lifetime-extended temporary: nothing outside the
  // function sees the destination.)
  if (assumed && lenient_ != nullptr && emptySlot(src.root) &&
      (dst.root.kind == Root::object || dst.root.kind == Root::temporary || dst.root.kind == Root::extended)) {
    ++*lenient_;
    testedEmpty(dst, s);  // drops what was just set full from the source
    return;
  }
  if (assumed) recordRequire(src, true);
}

// The value of `e` (unique_ptr or a type that contains one) to `dst`.
void LoanChecker::initFrom(const Place& dst, const Expr* e, State& s) {
  const Expr* c = creation(e);
  if (isa<ImplicitValueInitExpr, CXXScalarValueInitExpr>(c) || c->isNullPointerConstant(fd_.getASTContext(), Expr::NPC_ValueDependentIsNotNull)) {
    clearUnder(dst, s);
    return setEmpty(dst, s);
  }
  if (isa<CXXConstructExpr, InitListExpr, CallExpr>(c) && !c->isGLValue())
    return copyStates(dst, tempPlace(c), c->getType(), s);
  if (c->isGLValue()) {
    std::vector<Place> src = trackedPlaces(c, s);
    if (src.size() == 1) return copyStates(dst, src.front(), c->getType(), s);
    clearUnder(dst, s);
    for (const Place& p : src)
      if (anyEmpty(p, s)) return setEmpty(dst, s);
    for (const Place& p : src) recordRequire(p, true);
    return;
  }
  clearUnder(dst, s);
  setEmpty(dst, s);
}

// The value may be empty (or contain something empty).
bool LoanChecker::valueMaybeEmpty(const Expr* e, const State& s) {
  const Expr* c = creation(e);
  if (c->isNullPointerConstant(fd_.getASTContext(), Expr::NPC_ValueDependentIsNotNull)) return true;
  std::vector<Place> ps = trackedPlaces(c, s);
  for (const Place& p : ps)
    if (anyEmpty(p, s)) return true;
  if (c->isGLValue())
    for (const Place& p : ps) recordRequire(p, true);
  return false;
}

// A construction of a type that contains a unique_ptr (before the call's
// effects: the source of a move keeps its state).
// A call that hands out a unique_ptr's pointer and empties it (a non-const
// method with resultNullIfEmpty in std.txt: release): the place where the source's
// state is saved.
std::optional<Place> LoanChecker::releaseKey(const Expr* e) {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
  const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
  if (types_.owningFields().releases(md)) return Place{rootOf(mc, Root::temporary), {}};
  if (md == nullptr || md->isConst() || !libraryRuleImpl(ctx_.lib, md).resultNullIfEmpty) return std::nullopt;
  if (!isUniquePtr(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()->getType())) return std::nullopt;
  return Place{rootOf(mc, Root::temporary), {}};
}

// std::array<T, N> with N > 0.
bool LoanChecker::nonEmptyStdArray(const CXXRecordDecl& rd) {
  auto n = array_positions::stdArrayLength(&rd);
  return n && *n > 0;
}

// std::array<T, N>: the number of elements is in the type.
bool LoanChecker::fixedSize(const CXXRecordDecl& rd) { return array_positions::stdArrayClass(&rd) != nullptr; }

// STN-89: begin() and end() on a std::array<T, 0> are the same position,
// which no step may leave ([array.zero]); the model treats them as a
// pointer that may be null (libstdc++ gives nullptr). STN-191: end() and
// cend() of any std::array are one past the end, no element either: the
// same "may be null" of the model, and `it != a.end()` tests it.
// The place is array_positions::stdArrayMemberPlace, the range check's.
bool LoanChecker::emptyArrayPosition(const Expr* e) {
  auto p = array_positions::stdArrayMemberPlace(e);
  if (!p || !p->end()) return false;
  // data() of a std::array<T, 0> is no position here: its own rule (data()).
  const auto* mc = cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
  return mc->getMethodDecl()->getName() != "data";
}

bool LoanChecker::endOfNonEmptyArray(const Expr* e) {
  if (!emptyArrayPosition(e)) return false;
  return array_positions::stdArrayMemberPlace(e)->length > 0;
}

// `--it`, `it--` on a local iterator: the local.
const VarDecl* LoanChecker::decremented(const Stmt* st) {
  const auto* u = dyn_cast<UnaryOperator>(st);
  if (u == nullptr || !u->isDecrementOp()) return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParenImpCasts());
  return dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
}

// The object an argument names: std::begin, std::end and std::data of an
// initializer_list take it by value ([support.initlist.range]), a copy that
// views the same elements, so the copy's source.
static const Expr* copiedObject(const Expr* e) {
  const Expr* x = e->IgnoreParenImpCasts();
  if (const auto* ce = dyn_cast<CXXConstructExpr>(x);
      ce != nullptr && ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor())
    return ce->getArg(0)->IgnoreParenImpCasts();
  return e;
}

// STN-89: the object c of an end whose iterator is a pointer: `c.end()`,
// `c.cend()`, std::end(c), std::cend(c), and the std::ranges objects end
// and cend of a std class ([iterator.range], [range.access.end]).
const Expr* LoanChecker::pointerEndObject(const Expr* e) const {
  if (library::pointerEndCall(e))
    return cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts())->getImplicitObjectArgument();
  const auto* call = dyn_cast_or_null<CallExpr>(e != nullptr ? e->IgnoreParenImpCasts() : nullptr);
  const FunctionDecl* callee = call != nullptr ? call->getDirectCallee() : nullptr;
  if (callee == nullptr || !call->getType()->isPointerType() || isa<CXXMemberCallExpr>(call)) return nullptr;
  std::string name = niebloid(*callee);
  if (name.empty() && !isa<CXXMethodDecl>(callee) && callee->getIdentifier() != nullptr &&
      library::inStdNamespace(*callee))
    name = callee->getName().str();
  const unsigned first = isa<CXXOperatorCallExpr>(call) ? 1 : 0;
  if ((name != "end" && name != "cend") || call->getNumArgs() != first + 1) return nullptr;
  const Expr* c = call->getArg(first);
  const CXXRecordDecl* rd = c->getType().getNonReferenceType()->getAsCXXRecordDecl();
  return rd != nullptr && library::inStdNamespace(*rd) ? copiedObject(c) : nullptr;
}

std::optional<LoanChecker::PointerStep> LoanChecker::pointerStep(const Expr* e) {
  e = e->IgnoreParens();
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->isAdditiveOp() && b->getType()->isPointerType()) {
    const bool left = b->getLHS()->getType()->isPointerType();
    const Expr* offset = left ? b->getRHS() : b->getLHS();
    if ((!left && b->getOpcode() == BO_Sub) || !offset->getType()->isIntegerType()) return std::nullopt;
    return PointerStep{left ? b->getLHS() : b->getRHS(), offset, b->getOpcode() == BO_Sub};
  }
  // [iterator.operations], [range.iter.op.next]: std::next(p, n) is
  // p + n and std::prev(p, n) is p - n.
  if (auto step = library::iteratorStep(e); step && e->getType()->isPointerType())
    return PointerStep{step->base, step->count, !step->next};
  return std::nullopt;
}

// The constant number of elements a step goes back (negative: forward),
// else none.
std::optional<std::int64_t> LoanChecker::backwards(const PointerStep& step) const {
  std::int64_t k = 1;
  if (step.offset != nullptr) {
    Expr::EvalResult r;
    if (step.offset->isValueDependent() || !step.offset->EvaluateAsInt(r, fd_.getASTContext())) return std::nullopt;
    const llvm::APSInt& v = r.Val.getInt();
    if (v.getSignificantBits() > 64 || v.getExtValue() == std::numeric_limits<std::int64_t>::min())
      return std::nullopt;
    k = v.getExtValue();
  }
  return step.back ? k : -k;
}

// STN-191: `a.end() - k` on a std::array<T, N> with a constant 1 <= k <= N
// is element N - k, also through std::end(a) and std::cend(a), and as
// std::prev(a.end(), k) ([iterator.operations]).
std::optional<bool> LoanChecker::stepBackFromEnd(const PointerStep& step) const {
  auto place = array_positions::stdArrayPlace(step.pointer->IgnoreParenImpCasts(), fd_.getASTContext());
  if (!place || !place->end()) return std::nullopt;
  std::optional<std::int64_t> k = backwards(step);
  return k && *k > 0 && static_cast<std::uint64_t>(*k) <= place->length;
}

// STN-89: `c.end() - 1` (or cend, or std::prev(c.end())) where the end is
// a pointer (a std::string_view, an initializer_list) and c is known not
// to be empty (a test, a list written with elements): the last element.
// Only 1: the model knows that c is not empty, not its size.
bool LoanChecker::lastOfNonEmpty(const PointerStep& step, const State& s) {
  const Expr* c = pointerEndObject(step.pointer);
  if (c == nullptr || backwards(step) != 1) return false;
  return knownNonEmpty(c, s);
}

void LoanChecker::constructEmptiness(const CXXConstructExpr* c, State& s) {
  if (!containsUnique(c->getType())) return;
  Place t = tempPlace(c);
  clearUnder(t, s);
  const CXXConstructorDecl* ctor = c->getConstructor();
  if (isValuelessOwner(c->getType())) {
    // [indirect.ctor], [polymorphic.ctor]: a copy or a move has the state of its source (a copy
    // of a valueless one is valueless); every other constructor makes the
    // object from its arguments, whose own owners may be empty.
    if (ctor->isCopyOrMoveConstructor() && c->getNumArgs() >= 1) return initFrom(t, c->getArg(0), s);
    if (containsUnique(elementType(c->getType()))) setEmpty(opened(t), s);
    return;
  }
  if (isUniquePtr(c->getType())) {
    // [unique.ptr.single.ctor]: default construction and nullptr give an empty one.
    if (c->getNumArgs() == 0 ||
        c->getArg(0)->isNullPointerConstant(fd_.getASTContext(), Expr::NPC_ValueDependentIsNotNull))
      return setEmpty(t, s);
    if (isUniquePtr(c->getArg(0)->getType())) return initFrom(t, c->getArg(0), s);
    if (std::optional<Place> key = releaseKey(c->getArg(0))) {  // t{o.release()} (STN-90)
      copyStates(t, *key, c->getType(), s);
      return clearUnder(*key, s);
    }
    return setEmpty(t, s);  // from a raw pointer (STN-69)
  }
  if (ctor->isCopyOrMoveConstructor() && c->getNumArgs() >= 1 && (!ctor->isUserProvided() || inStd(*ctor)))
    return initFrom(t, c->getArg(0), s);
  // [optional.ctor]: optional<unique_ptr<T>>(u) constructs the contained
  // value from u: x[*] has u's state (a non-empty make_unique, a moved
  // local), as a unique_ptr built from u would.
  if (const Expr* from = ownerIntoOptional(c->getType(), c->getNumArgs() == 1 ? c->getArg(0) : nullptr)) {
    if (inStd(*ctor) && !ctor->isCopyOrMoveConstructor()) return initFrom(opened(t), from, s);
  }
  if (inStd(*ctor)) {
    // vector(n): value-initialised elements; default construction of pair,
    // tuple, variant value-initialises the unique_ptr parts (empty). An empty
    // container has no elements to dereference (STN-121), but only if the
    // size is not fixed in the type: std::array<T, N> always has N
    // elements, which are default-initialised.
    const CXXRecordDecl* crd = c->getType()->getAsCXXRecordDecl();
    bool container = crd != nullptr && isGslOwner(crd) && !valueType(c->getType()).isNull() &&
                     !fixedSize(*crd);
    if (c->getNumArgs() != 0 || !container) setEmpty(t, s);
    return;
  }
  for (const Place& p : emptyParts(t, c->getType())) setEmpty(p, s);
  // Implicit default constructor: fields with make_unique as default initializer.
  if (ctor->isDefaultConstructor() && !ctor->isUserProvided())
    for (const FieldDecl* f : ctor->getParent()->fields())
      if (isUniquePtr(f->getType()) && f->hasInClassInitializer())
        if (const auto* call = dyn_cast<CallExpr>(creation(f->getInClassInitializer()));
            call != nullptr && libraryRuleImpl(ctx_.lib, call->getDirectCallee()).resultNonEmpty) {
          Place tf = t;
          tf.path.push_back(f);
          setFull(tf, s);
          if (containsUnique(elementType(f->getType()))) setEmpty(opened(tf), s);
        }
}

// std::optional<std::unique_ptr<T>>: the value type, else a null type.
QualType LoanChecker::ownerOptionalValue(QualType opt) {
  const auto* sp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      opt.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (sp == nullptr || !inStd(*sp) || sp->getName() != "optional" || sp->getTemplateArgs().size() != 1 ||
      sp->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return {};
  QualType value = sp->getTemplateArgs()[0].getAsType();
  return isUniquePtr(value) ? value : QualType();
}

// The unique_ptr `e` given as the value of a std::optional<unique_ptr<T>>
// `opt` (its converting constructor, its assignment): e without its
// conversions when its type is the optional's value type, else nullptr.
const Expr* LoanChecker::ownerIntoOptional(QualType opt, const Expr* e) const {
  QualType value = ownerOptionalValue(opt);
  if (e == nullptr || value.isNull()) return nullptr;
  const Expr* x = strip(e);
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(x)) x = strip(m->getSubExpr());
  if (!fd_.getASTContext().hasSameUnqualifiedType(x->getType().getNonReferenceType(), value)) return nullptr;
  return x;
}

// An aggregate initialization: field by field.
void LoanChecker::listEmptiness(const InitListExpr* il, State& s) {
  if (!containsUnique(il->getType())) return;
  Place t = tempPlace(il);
  clearUnder(t, s);
  if (il->isTransparent() && il->getNumInits() == 1) return initFrom(t, il->getInit(0), s);
  const auto* rd = il->getType()->getAsCXXRecordDecl();
  if (rd == nullptr || rd->isUnion()) return setEmpty(t, s);
  unsigned i = 0;
  for (const CXXBaseSpecifier& b : rd->bases()) {
    if (containsUnique(b.getType())) return setEmpty(t, s);
    ++i;
  }
  for (const FieldDecl* f : rd->fields()) {
    if (i >= il->getNumInits()) break;
    const Expr* in = il->getInit(i++);
    if (!containsUnique(f->getType()) || f->getType()->isReferenceType()) continue;
    Place tf = t;
    tf.path.push_back(f);
    initFrom(tf, in, s);
  }
}

// The result of a call that gives a unique_ptr (or a type with one) as a value.
void LoanChecker::resultEmptiness(const CallExpr* c, const LoanRule& rule, const Summary* own, State& s) {
  QualType rt = c->getCallReturnType(fd_.getASTContext());
  if (rt->isReferenceType() || !containsUnique(rt)) return;
  Place t = tempPlace(c);
  clearUnder(t, s);
  if (rule.resultNonEmpty) {
    if (isUniquePtr(rt) && containsUnique(elementType(rt))) setEmpty(opened(t), s);
    return;
  }
  if (own != nullptr && !own->returnsMaybeEmpty) return;
  setEmpty(t, s);
}

// The places for place `slot` + `path` in an own callee, at the caller.
std::vector<Place> LoanChecker::targetsFor(const Expr* call, const std::vector<Operand>& ops, unsigned slot, const Path& path,
                              const State& s) {
  std::vector<Place> out;
  if (slot == 0 && isa<CXXConstructExpr>(call)) {
    Place t = tempPlace(cast<Expr>(call));
    t.path = path;
    return {t};
  }
  const Operand* o = operandFor(ops, slot);
  if (o == nullptr) return {};
  // STN-260: a struct of C by value is a copy in the caller's temporary,
  // which has the states of what it copies (stmt), loans or not.
  const RecordDecl* cStruct = o->param.isNull() ? nullptr : o->param->getAsRecordDecl();
  bool byValue = !o->object && !o->param.isNull() && !o->param->isReferenceType() && !o->param->isPointerType() &&
                 (!types_.loanBearing(o->param) ||
                  (cStruct != nullptr && (!isa<CXXRecordDecl>(cStruct) || holdsObservingArray(o->param))));
  if (byValue) {
    Place t = tempPlace(o->e);
    t.path = path;
    return {t};
  }
  for (const PlaceRef& r : mapSlot(ops, slot, path, s)) out.push_back(norm(r.place));
  return out;
}

// The requirements in an own callee's summary.
void LoanChecker::ownRequirements(const Expr* call, const FunctionDecl* fd, const std::vector<Operand>& ops, const Summary& own,
                     const State& s) {
  std::string name = calleeName(fd);
  auto check = [&](const Place& m, bool all, unsigned slot = 0) {
    if (all ? anyEmpty(m, s) : maybeEmpty(m, s) || !entryOrNonNull(m, s)) {
      std::string why = "passes '" + text(m) + "', which may be empty, to '" + name + "', which assumes it is not";
      const auto* md = dyn_cast<CXXMethodDecl>(fd);
      if (md && md->getParent()->isLambda() && slot && slot <= fd->getNumParams() &&
          isUniquePtr(fd->getParamDecl(slot - 1)->getType().getNonReferenceType())) {
        PresumedLoc loc = sm_.getPresumedLoc(md->getParent()->getBeginLoc());
        if (loc.isValid())
          why += ". Check the pointer before dereferencing it in the lambda at " + std::string(loc.getFilename()) +
                 ":" + std::to_string(loc.getLine()) + ":" + std::to_string(loc.getColumn());
      }
      fail(call, why);
      return;
    }
    if (all || !s.full.contains(m)) recordRequire(m, all);
  };
  for (const auto& [slot, path] : own.requiresFull) {
    // STN-112: the requirement applies to the pointer value, not to what the pointer points to.
    if (slot >= 1 && slot <= fd->getNumParams() && path.empty() &&
        fd->getParamDecl(slot - 1)->getType()->isPointerType()) {
      if (const Operand* o = operandFor(ops, slot)) requireNonNull(o->e, call, name, s);
      continue;
    }
    for (const Place& m : targetsFor(call, ops, slot, path, s)) check(m, false, slot);
  }
  for (const auto& [slot, path] : own.requiresAll)
    for (const Place& m : targetsFor(call, ops, slot, path, s)) check(m, true);
  for (const Place& a : own.requiresFullAbs)
    for (const Place& m : atCaller(a, fd, ops, call, s)) check(m, false);
  for (const Place& a : own.requiresAllAbs)
    for (const Place& m : atCaller(a, fd, ops, call, s)) check(m, true);
}

void LoanChecker::ownExit(const Expr* call, const FunctionDecl* fd, const std::vector<Operand>& ops, const Summary& own, State& s) {
  // Map the callee's intermediate states before applying normal exit
  // guarantees. Forward them through wrappers even without a local catch.
  if (!own.throwEmpty.empty() || !own.throwEmptyAbs.empty() || own.throwOutsideEmpty) {
    State edge = s;
    for (const auto& [slot, path] : own.throwEmpty)
      for (const Place& m : targetsFor(call, ops, slot, path, s)) setEmpty(m, edge);
    for (const Place& a : own.throwEmptyAbs)
      for (const Place& m : atCaller(a, fd, ops, call, s)) setEmpty(m, edge);
    edge.outsideEmpty |= own.throwOutsideEmpty;
    exceptionEdge(call, edge);
  }
  for (const auto& [slot, path] : own.exitEmpty)
    for (const Place& m : targetsFor(call, ops, slot, path, s)) setEmpty(m, s);
  for (const auto& [slot, path] : own.exitFull) {
    std::vector<Place> ms = targetsFor(call, ops, slot, path, s);
    if (ms.size() == 1) setFull(ms.front(), s);
  }
  for (const Place& a : own.exitEmptyAbs)
    for (const Place& m : atCaller(a, fd, ops, call, s)) setEmpty(m, s);
  if (own.exitOutsideEmpty) s.outsideEmpty = true;
}

// Can std code that gets a value of type `t` reach user code with it? Only
// through own classes in the type (their copy, comparisons, operator()).
// Through a unique_ptr std code reaches only the pointer value and the destructor, and a
// destructor assumes nothing about *this (STN-89).
// STN-196, STN-197: a std::indirect or std::polymorphic is copied deeply,
// through the copy of its object's class.
bool LoanChecker::userCodeIn(QualType t, unsigned depth) {
  t = t.getNonReferenceType().getCanonicalType();
  while (t->isPointerType() || t->isArrayType())
    t = t->isPointerType() ? t->getPointeeType() : QualType(t->getArrayElementTypeNoTypeQual(), 0);
  if (isUniquePtr(t) && !isValuelessOwner(t)) return false;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr) return false;
  if (depth > 6 || !inStd(*rd)) return true;
  if (const auto* sp = dyn_cast<ClassTemplateSpecializationDecl>(rd))
    for (QualType a : typeArguments(*sp))
      if (userCodeIn(a, depth + 1)) return true;
  return false;
}

// A copy or a move of a value of type `t` runs no user code that could
// rely on a part being non-empty: its class and the classes of its bases
// and fields (recursively) have no user-provided copy or move constructor,
// and std types in it reach no user code (userCodeIn). An implicit copy or
// move carries each part's state, an empty one too (STN-89).
bool LoanChecker::copiedImplicitly(QualType t, unsigned depth) {
  t = t.getNonReferenceType().getCanonicalType();
  while (t->isArrayType()) t = QualType(t->getArrayElementTypeNoTypeQual(), 0);
  if (t->isScalarType()) return true;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || depth > 6) return false;
  if (inStd(*rd)) return !userCodeIn(t);
  rd = rd->getDefinition();
  if (rd == nullptr || rd->isUnion() || rd->isPolymorphic()) return false;
  for (const CXXConstructorDecl* c : rd->ctors())
    if ((c->isCopyConstructor() || c->isMoveConstructor()) && c->isUserProvided()) return false;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (!copiedImplicitly(b.getType(), depth + 1)) return false;
  for (const FieldDecl* f : rd->fields())
    if (f->getType()->isReferenceType() || !copiedImplicitly(f->getType(), depth + 1)) return false;
  return true;
}

// STN-89: std::make_unique<T>(args) is `new T(std::forward<Args>(args)...)`
// ([unique.ptr.create]). An argument of type T is copied or moved into the
// new object; an aggregate T without constructors of its own is built from
// its arguments field by field ([dcl.init.general]/16.6.2.2). When that
// runs no user code (copiedImplicitly), the argument may be empty in parts:
// the new object holds them as they were, and the result's object may be
// empty in its parts (resultNonEmpty) as after any other construction.
bool LoanChecker::madeImplicitly(const CallExpr* call, QualType argument) {
  const FunctionDecl* fd = call->getDirectCallee();
  if (fd == nullptr || fd->getQualifiedNameAsString() != "std::make_unique") return false;
  QualType rt = call->getCallReturnType(fd_.getASTContext());
  if (!isUniquePtr(rt)) return false;
  QualType made = elementType(rt).getCanonicalType().getUnqualifiedType();
  const CXXRecordDecl* rd = made->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
  QualType a = argument.getNonReferenceType().getCanonicalType().getUnqualifiedType();
  bool same = fd_.getASTContext().hasSameType(a, made);
  bool aggregate = rd->isAggregate() && !rd->hasUserDeclaredConstructor();
  return (same || aggregate) && copiedImplicitly(made) && copiedImplicitly(a);
}

// A call without its own summary: everything that can be reached must be non-empty (the
// callee assumes it), and what the call can change may be empty afterwards.
// std code never dereferences a unique_ptr it gets itself; it may call
// user code (a lambda, a comparison) with what a container holds.
void LoanChecker::unknownRequirements(const Expr* call, const FunctionDecl* fd, const LoanRule& rule,
                         const std::vector<Operand>& ops, const State& s) {
  if (rule.effect == Effect::identity) return;
  // STN-112: own code without a summary (another TU, trusted own code,
  // a dispatching call) is assumed to dereference every pointer argument. The
  // rules of std code for pointers are in summaries/std.txt (reset(nullptr) is valid).
  if (fd == nullptr || !library::usesLibraryLoanRules(*fd)) {
    std::string callee = calleeName(fd);
    const std::size_t first = !ops.empty() && ops.front().object ? 1 : 0;
    for (std::size_t k = 0; k < ops.size(); ++k) {
      const Operand& o = ops[k];
      if (o.object || !o.e->getType()->isPointerType()) continue;
      // over units, a pointer that may be null to a function that
      // does not dereference it unchecked (the core checks it).
      if (k >= first && pointerNull(o.e, s) == Null::maybe &&
          nothingRequiredOf(call, fd, o, k - first, pointerText(o.e) + ", which may be null,", true))
        continue;
      requireNonNull(o.e, call, callee, s);
    }
  }
  bool stdCallee = fd != nullptr && library::usesLibraryLoanRules(*fd);
  bool observer = isa_and_nonnull<CXXMethodDecl>(fd) &&
                  (rule.effect == Effect::reads || rule.effect == Effect::access) && !rule.origin.empty();
  std::string name = calleeName(fd);
  const std::size_t firstArg = !ops.empty() && ops.front().object ? 1 : 0;
  for (std::size_t k = 0; k < ops.size(); ++k) {
    const Operand& o = ops[k];
    bool objectPointer = o.object && o.e->getType()->isPointerType();
    QualType t = objectPointer ? o.e->getType()->getPointeeType() : o.e->getType().getNonReferenceType();
    bool loanBearing = operandLoanBearing(o);
    if (loanBearing ? !reachesUnique(t) : !containsUnique(t)) continue;
    if (stdCallee && (isUniquePtr(t) || t->isPointerType() || t->isNullPtrType() || observer)) continue;
    if (stdCallee && o.object && (rule.keepsElements || rule.insertsArguments) && isUniquePtr(elementType(t)))
      continue;
    if (stdCallee && !userCodeIn(t)) continue;
    if (stdCallee && !o.object && isa<CallExpr>(call) && madeImplicitly(cast<CallExpr>(call), t)) continue;
    std::vector<Place> reached;
    if (loanBearing)
      for (const PlaceRef& r : heldByOperand(o, s)) reached.push_back(norm(r.place));
    else if (byReference(o))
      for (const PlaceRef& r : operandPlaces(o, s)) reached.push_back(norm(r.place));
    else
      reached.push_back(tempPlace(o.e));
    bool assumed = false;
    for (const Place& m : reached)
      if (anyEmpty(m, s)) {
        if (k >= firstArg && byReference(o) && nothingRequiredAssumption(call, fd, o, k - firstArg, m)) {
          assumed = true;
          break;
        }
        return fail(call, "passes '" + text(m) + "', which may be empty, to '" + name + "'");
      }
    if (assumed) continue;
    for (const Place& m : reached) recordRequire(m, true);
  }
}

LoanChecker::Null LoanChecker::pointerNull(const Expr* e, const State& s, std::vector<Place>* assumed) {
  e = e->IgnoreParenImpCasts();
  if (ownership_.acquire(e)) return Null::no;
  if (e->isNullPointerConstant(fd_.getASTContext(), Expr::NPC_ValueDependentIsNotNull)) return Null::maybe;
  // dynamic_cast<T*> is null when the dynamic type does not fit.
  if (isa<CXXDynamicCastExpr>(e)) return Null::maybe;
  // STN-191: a step to an element of an owned array (`a + 1`,
  // `std::end(a) - 1`) is that element's address, never null.
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->isAdditiveOp())
    if (auto p = array_positions::position(b, fd_.getASTContext()); p && p->readable()) return Null::no;
  // The same step as a call: std::prev(std::end(a)), std::next(std::begin(a), 2).
  if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && c->isPRValue())
    if (auto p = steppedArrayPosition(c, fd_.getASTContext()); p && p->readable()) return Null::no;
  // STN-89: a static_cast or functional cast from one pointer type to
  // another keeps a null pointer null and any other pointer non-null
  // ([conv.ptr]/3, [expr.static.cast]/11 and /14): the operand's state.
  // A functional cast that is a reinterpret_cast (an unrelated type) is
  // not among these kinds.
  if (const auto* x = dyn_cast<ExplicitCastExpr>(e);
      x != nullptr && isa<CXXStaticCastExpr, CXXFunctionalCastExpr>(x) && x->getType()->isPointerType() &&
      x->getSubExpr()->getType()->isPointerType()) {
    CastKind k = x->getCastKind();
    bool keeps = k == CK_NoOp || k == CK_DerivedToBase || k == CK_UncheckedDerivedToBase ||
                 k == CK_BaseToDerived || (k == CK_BitCast && isa<CXXStaticCastExpr>(x));
    if (keeps) return pointerNull(x->getSubExpr(), s, assumed);
  }
  if (const auto* c = dyn_cast<AbstractConditionalOperator>(e)) {
    Null a = pointerNull(c->getTrueExpr(), s, assumed), b = pointerNull(c->getFalseExpr(), s, assumed);
    return std::max(a, b);
  }
  if (isa<CXXThisExpr>(e) || isa<StringLiteral>(e)) return Null::no;
  // STN-203: a local function pointer given only names of functions.
  if (const auto* d = dyn_cast<DeclRefExpr>(e))
    if (const auto* v = dyn_cast<VarDecl>(d->getDecl());
        v != nullptr && localFunctionPointer(*v) && (openFunctionPointer(*v) || pointerTargets(*v)))
      return Null::no;  // STN-234: every caller gives a function
  // STN-39: `it + n` on a std iterator that is a pointer: null like it;
  // also std::next(it, n) and std::prev(it, n) (pointerStep).
  if (auto step = pointerStep(e)) {
    // A constant step of a std::array iterator to its end or beyond is no
    // element: one past the end, as the end itself (STN-191).
    if (auto q = array_positions::stdArrayConstantPlace(e, fd_.getASTContext());
        q && (q->at < 0 || static_cast<std::uint64_t>(q->at) >= q->length))
      return Null::maybe;
    if (auto back = stepBackFromEnd(*step)) return *back ? Null::no : Null::maybe;
    if (lastOfNonEmpty(*step, s)) return Null::no;
    if (isStdIteratorPointer(step->pointer->getType())) return pointerNull(step->pointer->IgnoreParenImpCasts(), s, assumed);
  }
  if (const auto* dr = dyn_cast<DeclRefExpr>(e); dr != nullptr && dr->getType()->isArrayType()) return Null::no;
  // STN-191: an array field or a row (`this->v`, `m[1]`) is never null either;
  // a `q->v` checks q where it is dereferenced.
  if (isa<MemberExpr, ArraySubscriptExpr>(e) && e->getType()->isConstantArrayType()) return Null::no;
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_AddrOf) return Null::no;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e); viewData(mc))
    return knownNonEmpty(mc->getImplicitObjectArgument(), s) ? Null::no : Null::maybe;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
    if (libraryRuleImpl(ctx_.lib, mc->getMethodDecl()).resultNullIfEmpty) {
      if (backKnownFull(mc->getImplicitObjectArgument(), s)) return Null::no;
      // Like requireFull: maybe empty = maybe null; neither known full nor
      // empty (a parameter) = assumed non-empty on entry, a requirement.
      Null out = Null::no;
      for (const Place& p : trackedPlaces(mc->getImplicitObjectArgument(), s)) {
        if (s.full.contains(p)) continue;
        if (maybeEmpty(p, s)) return Null::maybe;
        out = Null::assumed;
        if (assumed != nullptr) assumed->push_back(p);
      }
      return out;
    }
  }
  if (minmaxElementPosition(e)) return Null::no;
  if (const VarDecl* v = localPointer(e)) {
    // Range-for over an array or initializer_list: the compiler's own
    // pointers into it (__begin, __end), never null.
    if (v->isImplicit() || v->getName().starts_with("__")) return Null::no;
    Place p{rootOf(v, Root::object), {}};
    if (s.full.contains(p)) return Null::no;
    if (maybeEmpty(p, s)) return Null::maybe;
    if (!isa<ParmVarDecl>(v)) return Null::no;
    if (assumed != nullptr) assumed->push_back(p);
    return Null::assumed;
  }
  if (types_.owningFields().owningMember(e) != nullptr && e->isGLValue()) {  // STN-106
    Null out = Null::no;
    for (const Place& p : trackedPlaces(e, s)) {
      if (s.full.contains(p)) continue;
      if (maybeEmpty(p, s)) return Null::maybe;
      if (assumed != nullptr) assumed->push_back(p);
      out = Null::assumed;
    }
    return out;
  }
  // STN-260: an element of `const T *p[N]` in a struct of C, the place
  // p[*] of all of them: non-null when every element is (initialised so,
  // or required of the caller); a test of one element says nothing of the
  // place, and a write of a null one makes it maybe null.
  if (observingElement(e) && e->isGLValue()) {
    std::vector<Place> at = trackedPlaces(e, s);
    if (at.empty()) return Null::maybe;
    // A lambda's copy of such a struct (`[r] { return r.p[0]->n; }`): the
    // closure's copy does not get the states of what it copies, so a
    // requirement on it would not be checked against them.
    const auto* md = dyn_cast<CXXMethodDecl>(&fd_);
    bool lambda = md != nullptr && md->getParent()->isLambda();
    Null out = Null::no;
    for (const Place& p : at) {
      if (s.full.contains(p)) continue;
      if (maybeEmpty(p, s) || (lambda && p.root.kind == Root::self)) return Null::maybe;
      if (p.root.kind != Root::referent && p.root.kind != Root::self && !isa_and_nonnull<ParmVarDecl>(p.root.decl))
        return Null::maybe;
      out = Null::assumed;
      if (assumed != nullptr) assumed->push_back(p);
    }
    return out;
  }
  // STN-172: an observing pointer field: null until a test or an
  // assignment says otherwise, also in a parameter and in *this (no requirement).
  if (const FieldDecl* of = observingMember(e); of != nullptr && e->isGLValue()) {
    if (neverNullField(*of)) return Null::no;
    std::vector<Place> at = trackedPlaces(e, s);
    if (at.empty()) return Null::maybe;
    for (const Place& p : at)
      if (!s.full.contains(p) || maybeEmpty(p, s)) return Null::maybe;
    return Null::no;
  }
  // STN-120: a pointer field (in a std type: `pr.first`, a tuple element via
  // a field) is maybe null, also in a parameter: no requirement on entry,
  // since the caller is not checked against such (before, `b_second(PP{&a, nullptr})`
  // and `p.first = nullptr` after a test gave a requirement on the caller).
  // A test does not count: the model does not follow the field's value through
  // assignment of the field or of the whole object.
  // A pointer field in an own type is already rejected by the type rules; there the
  // old rule applies (requirement on entry), so that the loan model's own reasons show.
  if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && !m->isArrow() && e->isGLValue()) {
    std::vector<PlaceRef> at = places(e, s);
    if (at.empty()) return Null::maybe;
    bool stdField = pork::library::systemDeclaration(*m->getMemberDecl());
    Null out = Null::no;
    for (const PlaceRef& r : at) {
      Place p = norm(r.place);
      if (s.full.contains(p)) continue;
      if (stdField || maybeEmpty(p, s)) return Null::maybe;
      if (p.root.kind != Root::referent && p.root.kind != Root::self) {
        const auto* pv = dyn_cast_or_null<ParmVarDecl>(p.root.decl);
        if (pv == nullptr) return Null::maybe;
      }
      out = Null::assumed;
      if (assumed != nullptr) assumed->push_back(p);
    }
    return out;
  }
  // A call: own functions that return a pointer (STN-11) and free
  // std functions can give null (std::get_if, strchr). std::addressof never
  // gives null; std::to_address and std::launder give the argument
  // ([pointer.conversion], [ptr.launder]), null or not. A std method that
  // gives a pointer (begin() on an initializer_list, data()) is an iterator: whether
  // it is valid is a range question (Silver), as for std iterators.
  // STN-160: a call that gives a reference to a stored pointer (`v[0]`,
  // `*it` on a container of pointers): an element, null like the elements
  // (known non-null after insertion of non-null, otherwise maybe null).
  if (const auto* call = dyn_cast<CallExpr>(e); call != nullptr && call->isGLValue()) {
    std::vector<PlaceRef> at = places(e, s);
    if (at.empty()) return Null::maybe;
    for (const PlaceRef& r : at) {
      Place p = norm(r.place);
      if (s.full.contains(p) || elementKnownNonNull(p, s)) continue;
      return Null::maybe;
    }
    return Null::no;
  }
  if (const auto* call = dyn_cast<CallExpr>(e)) {
    const FunctionDecl* callee = call->getDirectCallee();
    if (callee == nullptr) return Null::maybe;
    bool stdCallee = library::usesLibraryLoanRules(*callee);
    if (!stdCallee) {
      // STN-140: an own function whose returns are all known non-null
      // (the summary; unknown, virtual, without definition, recursion in progress:
      // maybe null).
      const Summary* own = ownSummary(callee, call);
      return own != nullptr && own->returnsNonNull ? Null::no : Null::maybe;
    }
    // [variant.get]: get_if<T>(&v) is null exactly when v does not hold T.
    if (heldGetIf(call, s)) return Null::no;
    // Also operators (unique_ptr::operator->: the emptiness is followed separately,
    // STN-89). A static member function is a free function
    // (char_traits::find gives null when the character is missing).
    if (emptyArrayPosition(call)) return Null::maybe;
    // end() and cend() of any std class whose iterator is a pointer (a
    // std::string_view, an initializer_list): one past the last element,
    // the model's null, as for a std::array (`it != s.end()` tests it).
    if (library::pointerEndCall(call)) return Null::maybe;
    // std::ranges::next/prev are function objects, so their call is an
    // operator() on an object, not a method of the iterator's object: the
    // same step as std::next/prev, which the free-function rules below
    // answer (an element of an array is non-null, anything else maybe null).
    if (isa<CXXOperatorCallExpr>(call) && library::iteratorStep(call)) {
      if (auto p = steppedArrayPosition(call, fd_.getASTContext())) return p->readable() ? Null::no : Null::maybe;
      return Null::maybe;
    }
    // std::data(c): c.data() of a vector, span or view (viewData).
    if (const Expr* c = emptyDataObject(call)) return knownNonEmpty(c, s) ? Null::no : Null::maybe;
    // A function object in std::ranges (`std::ranges::data(v)` calls the
    // operator() of a CPO) answers as the spelling it stands for, not as a
    // member of that object: std::ranges::data and cdata are std::data
    // ([range.prim.data]), null for an empty container and non-null for an
    // array with elements or a string; std::ranges::begin and end (and
    // cbegin, cend) are std::begin and std::end of an array, and begin()
    // and end() of a std::array (emptyArrayPosition) or of another std
    // range; of a class of the program's own, maybe null.
    // std::begin(c) and its siblings, and std::data(c) ([iterator.range]),
    // answer as the std::ranges object of the same name (a std::data whose
    // c.data() follows c's emptiness has answered above).
    std::string object = niebloid(*callee);
    if (object.empty() && !isa<CXXMethodDecl>(callee) && callee->getIdentifier() != nullptr &&
        library::inStdNamespace(*callee) &&
        (callee->getName() == "begin" || callee->getName() == "cbegin" || callee->getName() == "end" ||
         callee->getName() == "cend" || callee->getName() == "data"))
      object = callee->getName().str();
    if (object == "data" || object == "cdata" || object == "begin" || object == "cbegin" || object == "end" ||
        object == "cend") {
      const unsigned first = isa<CXXOperatorCallExpr>(call) ? 1 : 0;  // the object's operator()
      if (call->getNumArgs() != first + 1) return Null::maybe;
      QualType r = call->getArg(first)->getType().getNonReferenceType();
      const bool end = object == "end" || object == "cend";
      const bool data = object == "data" || object == "cdata";
      if (const auto* a = fd_.getASTContext().getAsConstantArrayType(r))
        return end || a->getSize().isZero() ? Null::maybe : Null::no;
      const CXXRecordDecl* rd = r->getAsCXXRecordDecl();
      if (rd != nullptr && fixedSize(*rd)) return end || !nonEmptyStdArray(*rd) ? Null::maybe : Null::no;
      if (data)
        return rd != nullptr && library::inStdNamespace(*rd) && rd->getName() == "basic_string" ? Null::no
                                                                                               : Null::maybe;
      if (rd == nullptr || !library::inStdNamespace(*rd)) return Null::maybe;
      // STN-89: a std range whose iterator is a pointer (a std::string_view,
      // an initializer_list) answers as its members do (viewData):
      // end() is one past the last element, and begin() is null for an
      // empty range unless the range is known not to be empty
      // ([range.access.begin]: r.begin(), [range.access.end]: r.end()).
      if (call->getType()->isPointerType())
        return !end && knownNonEmpty(copiedObject(call->getArg(first)), s) ? Null::no : Null::maybe;
      // An iterator of another std range, as its begin() member gives
      // (a class, not a pointer: whether it is valid is Silver's).
      return Null::no;
    }
    // STN-77: a std::ranges algorithm that returns a position of the range
    // it takes (std::ranges::find, lower_bound, min_element: the rule of
    // its iterator form has interval(i,j) and resultIn(i)). Its iterator
    // form is a position as the std one is (rangePositionNull); its range
    // form may be the range's end too (the value is not found).
    if (isa<CXXOperatorCallExpr>(call) && !object.empty()) {
      if (auto n = rangePositionNull(callee, call, 1, s, assumed)) return *n;
      // std::ranges::min_element(c) over a built-in array or a std::array
      // whose length is nonzero ([alg.min.max]): an element.
      if (choosesElement(*callee) && call->getNumArgs() >= 2) {
        QualType r = call->getArg(1)->getType().getNonReferenceType();
        if (const auto* a = fd_.getASTContext().getAsConstantArrayType(r); a != nullptr && !a->getSize().isZero())
          return Null::no;
        if (const CXXRecordDecl* rd = r->getAsCXXRecordDecl(); rd != nullptr && nonEmptyStdArray(*rd))
          return Null::no;
      }
      // STN-39: otherwise a position of the range, null only if the
      // range's begin may be: a built-in array or a std::array<T, N> with
      // N > 0, or a range known not to be empty, has a non-null begin.
      // Whether the position is the end is Silver's, as for a class
      // iterator (a note says so).
      if (rangeFormPosition(*callee)) {
        if (call->getNumArgs() < 2) return Null::maybe;
        const Expr* range = call->getArg(1);
        QualType r = range->getType().getNonReferenceType();
        const auto* a = fd_.getASTContext().getAsConstantArrayType(r);
        const CXXRecordDecl* rd = r->getAsCXXRecordDecl();
        const bool begins = (a != nullptr && !a->getSize().isZero()) || (rd != nullptr && nonEmptyStdArray(*rd)) ||
                            knownNonEmpty(copiedObject(range), s);
        if (!begins) return Null::maybe;
        endPositions_.insert(call);
        return Null::no;
      }
    }
    if (const auto* m = dyn_cast<CXXMethodDecl>(callee); m != nullptr && objectMember(m)) {
      // data() is null for an empty vector, view or span ([vector.data],
      // [string.view.cons], [span.cons]); a string always has its NUL
      // ([string.accessors]). The rows with resultNullIfEmpty follow the
      // emptiness and have already answered above; this is the fallback for a
      // data() that no row covers: maybe null.
      // A std::array<T, N> with N > 0 has its elements in the object: data() is
      // their address ([array.overview], [array.members]), initialised or not.
      if (m->getNameAsString() == "data" && m->getParent()->getName() != "basic_string" &&
          !nonEmptyStdArray(*m->getParent()))
        return Null::maybe;
      return Null::no;
    }
    std::string name = callee->getQualifiedNameAsString();
    if (name == "std::addressof") return Null::no;
    // STN-191: std::begin(a) on an array is its address, never null.
    // std::end(a) is one past the end: no element to dereference
    // (LocalCheck permits it only as a bound).
    if (auto p = array_positions::position(call, fd_.getASTContext())) return p->readable() ? Null::no : Null::maybe;
    if ((name == "std::to_address" || name == "std::launder") && call->getNumArgs() == 1 &&
        call->getArg(0)->getType()->isPointerType())
      return pointerNull(call->getArg(0)->IgnoreParenImpCasts(), s, assumed);
    // STN-141: exchange(p, v) gives p's old value, null like p before the call
    // (saved at the call; not seen yet = maybe null).
    if (const LoanRule rule = libraryRuleImpl(ctx_.lib, callee);
        rule.exchanges && call->getNumArgs() == 2 && call->getArg(0)->getType()->isPointerType()) {
      auto it = exchangedOld_.find(call);
      if (it == exchangedOld_.end()) return Null::maybe;
      if (assumed != nullptr) assumed->insert(assumed->end(), it->second.assumed.begin(), it->second.assumed.end());
      return it->second.null;
    }
    // resultIn(i) (std::find, std::remove on pointers): a position in
    // [first, last], which may be last (the value is not found, the range
    // is empty, [alg.find], [lower.bound]): no element unless last is one,
    // and then neither null nor past the end only if first is not either
    // (`std::find(a, a + 3, x)` in an int[4]). `*std::find(a, a + 4, 9)`
    // reads one past the end. Only when (first, last) is a range of two
    // pointers: std::char_traits::find(p, n, c) (a static member, hence
    // free) gives null when the character is missing.
    if (!isa<CXXMethodDecl>(callee))
      if (auto n = rangePositionNull(callee, call, 0, s, assumed)) return *n;
    return Null::maybe;
  }
  return Null::maybe;
}

// the object a std::unique_ptr<B> owns (`p->f()`, `(*p).f()`). Stone
// allows unique_ptr<B> only for a polymorphic base whose fields are value
// types, and the conversion from unique_ptr<D> only for a D with value
// fields only (LocalCheck): it holds no port, so a call on it reaches none.
bool LoanChecker::ownedPolymorphic(const Expr* e) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(e->IgnoreParenImpCasts());
  if (oc == nullptr || oc->getNumArgs() < 1 ||
      (oc->getOperator() != OO_Arrow && oc->getOperator() != OO_Star))
    return false;
  QualType owner = oc->getArg(0)->getType().getNonReferenceType();
  if (!isUniquePtr(owner)) return false;
  const auto* sp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(owner.getCanonicalType()->getAsCXXRecordDecl());
  if (sp == nullptr || sp->getTemplateArgs().size() < 1) return false;
  const CXXRecordDecl* b = sp->getTemplateArgs()[0].getAsType()->getAsCXXRecordDecl();
  const CXXDestructorDecl* d = b != nullptr && b->hasDefinition() ? b->getDefinition()->getDestructor() : nullptr;
  return d != nullptr && d->isVirtual();
}

// A pointer argument to a function that dereferences it (STN-112): maybe
// null is rejected, a pointer parameter assumed not to be null becomes a requirement.
std::string LoanChecker::pointerText(const Expr* arg) {
  const Expr* x = arg->IgnoreParenImpCasts();
  if (x->isNullPointerConstant(fd_.getASTContext(), Expr::NPC_ValueDependentIsNotNull)) return "nullptr";
  if (const VarDecl* v = localPointer(x)) return name(v);
  return "the argument";
}

void LoanChecker::requireNonNull(const Expr* arg, const Expr* call, const std::string& callee, const State& s) {
  std::vector<Place> assumed;
  if (pointerNull(arg, s, &assumed) == Null::maybe)
    return fail(call, "passes " + pointerText(arg) + mayBeNull(arg->IgnoreParenImpCasts()) + ", to '" + callee +
                          "', which dereferences it");
  for (const Place& p : assumed) recordRequire(p, false);
}

// STN-172: an observing pointer field `const T*` in an own class
// (not owning, STN-106). The type rules have checked the rest. It may be null
// on entry and after every call that can write it; only a test or
// an assignment of something that is not null makes it known non-null.
const FieldDecl* LoanChecker::observingField(const FieldDecl* f) {
  if (f == nullptr || !f->getType()->isPointerType()) return nullptr;
  // STN-260: a pointer field of a struct of C is an observing one (the
  // type rules allow only `const T *` there).
  if (const RecordDecl* c = f->getParent(); !isa<CXXRecordDecl>(c))
    return c->isUnion() || pork::library::systemDeclaration(*c) ? nullptr : f;
  const auto* rd = dyn_cast<CXXRecordDecl>(f->getParent());
  if (rd == nullptr || rd->isUnion() || rd->isLambda() || pork::library::systemDeclaration(*rd)) return nullptr;
  if (types_.owning(f)) return nullptr;
  return f;
}

// STN-260: the place p[*] of a field `const T *p[N]` (cObservingArray).
bool LoanChecker::observingArrayPlace(const Place& p) {
  return p.extra == 0 && p.path.size() >= 2 && p.path.back() == nullptr && p.path[p.path.size() - 2] != nullptr &&
         cObservingArray(*p.path[p.path.size() - 2]);
}

// STN-260: a requirement on the place p[*] holds when the place is known
// non-null, or when it comes from the function's entry (a parameter, a
// referent, *this outside a lambda), which then requires it in turn. Any
// other place p[*] has only the states its sources gave, and the sources
// are not all followed (an array of structs, a container's elements): no
// state is no proof. Places of other kinds keep maybeEmpty alone.
bool LoanChecker::entryOrNonNull(const Place& m, const State& s) {
  if (!observingArrayPlace(m) || s.full.contains(m)) return true;
  const auto* md = dyn_cast<CXXMethodDecl>(&fd_);
  if (m.root.kind == Root::self && md != nullptr && md->getParent()->isLambda()) return false;
  if (!emptySlot(m.root)) return false;
  recordRequire(m, false);
  return true;
}

// STN-260: the places p[*] in dst, a copy of src (nullptr: of something
// not followed) of type t. p[*] is weak, which copyStates does not set:
// the copy's is non-null when the source's is known so, or comes from the
// function's entry (then required of the caller); else it may be null.
void LoanChecker::copyObservingArrays(const Place& dst, const Place* src, QualType t, State& s) {
  setObservingArrays(observingArrayCopy(dst, src, t, s), s);
}

// What copyObservingArrays sets, worked out before the copy changes the
// states (the source may be under the destination): each place p[*] of
// dst, and whether it is non-null.
std::vector<std::pair<Place, bool>> LoanChecker::observingArrayCopy(const Place& dst, const Place* src, QualType t,
                                                                    const State& s) {
  std::vector<std::pair<Place, bool>> out;
  std::vector<const FieldDecl*> path;
  std::vector<std::vector<const FieldDecl*>> obs;
  observingPaths(t, path, obs);
  for (const auto& q : obs) {
    Place to = dst;
    to.path.insert(to.path.end(), q.begin(), q.end());
    if (!observingArrayPlace(to)) continue;
    bool nonNull = false;
    if (src != nullptr) {
      Place from = *src;
      from.path.insert(from.path.end(), q.begin(), q.end());
      nonNull = !maybeEmpty(from, s) && entryOrNonNull(from, s);
    }
    out.emplace_back(to, nonNull);
  }
  return out;
}

void LoanChecker::setObservingArrays(const std::vector<std::pair<Place, bool>>& states, State& s) {
  for (const auto& [to, nonNull] : states) {
    if (nonNull) {
      s.empty.erase(to);
      s.full.insert(to);
    } else {
      setEmpty(to, s);
    }
  }
}

// STN-260: a struct of C, or a C++ aggregate that is one, with a field
// `const T *p[N]`, also in a struct field at any depth. A struct cannot
// hold itself, and each struct is looked at once (a type made of many
// copies of one struct would otherwise be walked once per copy).
bool LoanChecker::holdsObservingArray(QualType t) {
  std::map<const RecordDecl*, bool> done;
  return holdsObservingArray(t, done);
}

bool LoanChecker::holdsObservingArray(QualType t, std::map<const RecordDecl*, bool>& done) {
  const RecordDecl* rd = t.getCanonicalType()->getAsRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
  if (auto it = done.find(rd); it != done.end()) return it->second;
  bool holds = std::ranges::any_of(
      rd->fields(), [&](const FieldDecl* f) { return cObservingArray(*f) || holdsObservingArray(f->getType(), done); });
  done.emplace(rd, holds);
  return holds;
}

// STN-260: `r.p[k]` for a field `const T *p[N]` of a struct of C.
bool LoanChecker::observingElement(const Expr* e) {
  const auto* a = dyn_cast<ArraySubscriptExpr>(e->IgnoreParenImpCasts());
  const auto* m = a != nullptr ? dyn_cast<MemberExpr>(a->getBase()->IgnoreParenImpCasts()) : nullptr;
  const auto* f = m != nullptr ? dyn_cast<FieldDecl>(m->getMemberDecl()) : nullptr;
  return f != nullptr && cObservingArray(*f);
}

const FieldDecl* LoanChecker::observingMember(const Expr* e) {
  const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
  return m != nullptr ? observingField(dyn_cast<FieldDecl>(m->getMemberDecl())) : nullptr;
}

// `const T* const f` that every constructor initializes with something that is never
// null (`&x`, `this`): never null, like a reference field (STN-53).
bool LoanChecker::neverNullField(const FieldDecl& f) {
  if (!f.getType().isConstQualified()) return false;
  const auto* rd = dyn_cast<CXXRecordDecl>(f.getParent());
  if (rd == nullptr || !rd->hasDefinition()) return false;
  auto nonNull = [](const Expr* e) {
    e = e->IgnoreParenImpCasts();
    if (isa<CXXThisExpr>(e)) return true;
    const auto* u = dyn_cast<UnaryOperator>(e);
    return u != nullptr && u->getOpcode() == UO_AddrOf;
  };
  if (const Expr* d = f.getInClassInitializer(); d != nullptr && !nonNull(d)) return false;
  bool any = false;
  for (const CXXConstructorDecl* c : rd->getDefinition()->ctors()) {
    if (c->isDeleted()) continue;
    if (c->isCopyOrMoveConstructor() && !c->isUserProvided()) continue;  // copies the field
    const CXXConstructorDecl* def = dyn_cast_or_null<CXXConstructorDecl>(c->getDefinition());
    if (def == nullptr) return false;
    if (def->isDelegatingConstructor()) continue;  // the other constructor sets the field
    bool set = false;
    for (const CXXCtorInitializer* i : def->inits())
      if (i->getMember() == &f && i->isWritten()) set = nonNull(i->getInit());
    if (!set && (f.getInClassInitializer() == nullptr)) return false;
    if (!set && f.getInClassInitializer() != nullptr) set = true;
    if (!set) return false;
    any = true;
  }
  return any;
}

// The paths to the observing pointer fields in an object of the type (fields and
// bases; not through elements or references). Up to eight levels: there is
// one path per field in the object, which grows exponentially with the
// depth of a type made of copies of one struct. The paths add the fields
// a write may leave null to a place the write empties as a whole.
void LoanChecker::observingPaths(QualType t, std::vector<const FieldDecl*>& path, std::vector<std::vector<const FieldDecl*>>& out,
                    int depth) {
  // A struct of C as well (STN-260), which has no bases.
  const RecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr || depth > 8 || pork::library::systemDeclaration(*rd))
    return;
  if (const auto* cxx = dyn_cast<CXXRecordDecl>(rd))
    for (const CXXBaseSpecifier& b : cxx->bases()) observingPaths(b.getType(), path, out, depth + 1);
  for (const FieldDecl* f : rd->fields()) {
    path.push_back(f);
    if (cObservingArray(*f)) {  // STN-260: the elements' place p[*]
      path.push_back(nullptr);
      out.push_back(path);
      path.pop_back();
    } else if (observingField(f) != nullptr) out.push_back(path);
    else if (!f->getType()->isReferenceType() && !f->getType()->isPointerType())
      observingPaths(f->getType(), path, out, depth + 1);
    path.pop_back();
  }
}

const VarDecl* LoanChecker::localPointer(const Expr* e) const {
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (v == nullptr || !v->hasLocalStorage() || !v->getType()->isPointerType()) return nullptr;
  return v;
}

// Local pointer variables that an lvalue can denote: `p`, `(c ? p : q)`,
// `(x, p)`, `(p = q)`.
std::vector<const VarDecl*> LoanChecker::assignedPointers(const Expr* e) const {
  e = e->IgnoreParens();
  if (const auto* c = dyn_cast<ConditionalOperator>(e)) {
    auto a = assignedPointers(c->getTrueExpr());
    auto b = assignedPointers(c->getFalseExpr());
    a.insert(a.end(), b.begin(), b.end());
    return a;
  }
  if (const auto* b = dyn_cast<BinaryOperator>(e)) {
    if (b->getOpcode() == BO_Comma) return assignedPointers(b->getRHS());
    if (b->isAssignmentOp()) return assignedPointers(b->getLHS());
  }
  if (const VarDecl* v = localPointer(e)) return {v};
  return {};
}

// STN-172: a braced initializer of a local (`Ref r{&v, 1};`, in C
// `struct Ref r = {&v, 1};`, also a compound literal) gives each observing pointer field it holds,
// also in a nested struct, what its element gives: not null for `&x`.
void LoanChecker::listObserving(const Place& at, const Expr* init, State& s) {
  if (init == nullptr) return;
  init = init->IgnoreImplicit();
  if (const auto* cl = dyn_cast<CompoundLiteralExpr>(init->IgnoreParens())) init = cl->getInitializer();  // STN-260
  const auto* list = dyn_cast<InitListExpr>(init->IgnoreImplicit());
  if (list == nullptr || list->isTransparent()) return;
  const RecordDecl* rd = list->getType()->getAsRecordDecl();
  if (rd == nullptr || rd->isUnion() || (rd = rd->getDefinition()) == nullptr) return;
  if (const auto* cxx = dyn_cast<CXXRecordDecl>(rd); cxx != nullptr && cxx->getNumBases() != 0) return;
  unsigned i = 0;
  for (const FieldDecl* f : rd->fields()) {
    if (f->isUnnamedBitField()) continue;
    if (i >= list->getNumInits()) break;
    const Expr* e = list->getInit(i++);
    Place p = at;
    p.path.push_back(f);
    if (observingField(f) != nullptr && pointerNull(e, s) == Null::no) setFull(p, s);
    else if (cObservingArray(*f)) {
      // STN-260: `{&a, &b}` for `const T *p[2]`: p[*] is non-null when every
      // element is given and none may be null (a missing one is zero).
      p.path.push_back(nullptr);
      const auto* elements = dyn_cast<InitListExpr>(e->IgnoreImplicit());
      const auto* type = f->getASTContext().getAsConstantArrayType(f->getType());
      bool full = elements != nullptr && type != nullptr && !elements->hasArrayFiller() &&
                  elements->getNumInits() == type->getSize().getZExtValue();
      for (unsigned k = 0; full && k < elements->getNumInits(); ++k)
        full = pointerNull(elements->getInit(k), s) == Null::no;
      // p[*] is weak, which setFull leaves alone: "full" here says that
      // every element is non-null, until a write of one that may be null.
      if (full) {
        s.empty.erase(p);
        s.full.insert(p);
      } else {
        setEmpty(p, s);
      }
    } else if (!f->getType()->isPointerType()) listObserving(p, e, s);
  }
}

void LoanChecker::assignObserving(const Expr* field, const Expr* value, State& s) {
  bool nonNull = pointerNull(value, s) == Null::no;
  // STN-260: one element of p[*]: a value that may be null makes the place
  // maybe null; a non-null one leaves what the other elements are.
  if (observingElement(field)) {
    if (!nonNull)
      for (const Place& p : trackedPlaces(field, s)) setEmpty(p, s);
    return;
  }
  for (const Place& p : trackedPlaces(field, s)) {
    forgetHeld(p, s);  // the field points elsewhere
    if (nonNull) setFull(p, s);
    else setEmpty(p, s);
  }
}

void LoanChecker::assignPointer(const VarDecl* v, const Expr* value, State& s) {
  Place p{rootOf(v, Root::object), {}};
  std::vector<Place> assumed;
  Null null = pointerNull(value, s, &assumed);
  s.empty.erase(p);
  s.full.erase(p);
  s.atEnd.erase(p);
  s.mayBeEnd.erase(p);
  if (null == Null::maybe) s.empty.insert(p), s.emptied.insert(p);
  if (null == Null::no) s.full.insert(p);
  // STN-39: a position that may be the end, or a copy of a local holding one.
  if (const auto* c = dyn_cast<CallExpr>(value->IgnoreImplicit()->IgnoreParenImpCasts());
      null != Null::maybe && c != nullptr && endPositions_.contains(c))
    s.mayBeEnd.insert(p);
  if (const VarDecl* w = localPointer(value);
      null != Null::maybe && w != nullptr && s.mayBeEnd.contains(Place{rootOf(w, Root::object), {}}))
    s.mayBeEnd.insert(p);
  if (endOfNonEmptyArray(value)) s.atEnd.insert(p);
  // STN-112: an unchecked pointer parameter that is copied: the requirement applies to
  // the source (cautiously: also if the copy is never dereferenced).
  if (null == Null::assumed) {
    for (const Place& a : assumed) recordRequire(a, false);
    s.full.insert(p);
  }
}

// STN-89: a step on a std iterator pointer (STN-39), `++it`, `--it`,
// `it += n`, `it - n`, with an offset that is not the constant 0: the
// stepped pointer. `nullptr + n` is undefined for n != 0 ([expr.add]/4).
const Expr* LoanChecker::steppedIterator(const Stmt* st) const {
  ASTContext& ast = fd_.getASTContext();
  auto zero = [&](const Expr* n) {
    Expr::EvalResult r;
    return !n->isValueDependent() && n->EvaluateAsInt(r, ast) && r.Val.getInt() == 0;
  };
  const Expr* p = nullptr;
  const Expr* n = nullptr;
  if (const auto* u = dyn_cast<UnaryOperator>(st); u != nullptr && u->isIncrementDecrementOp())
    p = u->getSubExpr();
  else if (const auto* b = dyn_cast<BinaryOperator>(st);
           b != nullptr && (b->isAdditiveOp() || b->getOpcode() == BO_AddAssign || b->getOpcode() == BO_SubAssign)) {
    bool left = b->getLHS()->getType()->isPointerType();
    p = left ? b->getLHS() : b->getRHS();
    n = left ? b->getRHS() : b->getLHS();
    if (!n->getType()->isIntegerType() || zero(n)) return nullptr;
  }
  // The same steps as calls: std::next(it, n), std::prev(it, n)
  // (pointerStep) and std::advance(it, n), `it += n`.
  if (const auto* e = dyn_cast<Expr>(st); p == nullptr && e != nullptr && isa<CallExpr>(e)) {
    if (auto step = pointerStep(e)) p = step->pointer, n = step->offset;
    else if (auto adv = library::iteratorAdvance(e)) p = adv->iterator, n = adv->count;
    if (n != nullptr && zero(n)) return nullptr;
  }
  if (p == nullptr || !isStdIteratorPointer(p->getType())) return nullptr;
  return p;
}

// resultIn(i) with interval(i,j) over two pointers (`std::find(first, last,
// x)`, also as std::ranges::find with the object's argument first:
// `skip` 1): the result is a position of [first, last], not null when
// first is not. nullopt: no such rule.
std::optional<LoanChecker::Null> LoanChecker::rangePositionNull(const FunctionDecl* callee, const CallExpr* call,
                                                               unsigned skip, const State& s,
                                                               std::vector<Place>* assumed) {
  const LoanRule rule = libraryRuleImpl(ctx_.lib, callee);
  if (!rule.resultIn) return std::nullopt;
  for (const auto& [i, j] : rule.intervals) {
    if (i != *rule.resultIn || j + skip >= call->getNumArgs()) continue;
    const Expr* first = call->getArg(i + skip);
    const Expr* last = call->getArg(j + skip);
    if (!first->getType()->isPointerType() || !last->getType()->isPointerType()) continue;
    // [alg.min.max]: min_element and max_element return last only for an
    // empty range. Over known positions of one array with first before
    // last (`std::min_element(a, a + 4)`, `c.begin(), c.end()` of a
    // std::array<int, 4>) the result is an element.
    if (choosesElement(*callee)) {
      ASTContext& ctx = fd_.getASTContext();
      auto at = [&](const Expr* e) {
        if (auto q = array_positions::position(e, ctx)) return q;
        if (auto q = array_positions::stdArrayPosition(e->IgnoreParenImpCasts(), ctx)) return q;
        return steppedArrayPosition(e, ctx);
      };
      auto f = at(first);
      auto l = at(last);
      if (f && l && f->key == l->key && f->length && l->length && f->at < l->at && l->at <= *l->length)
        return Null::no;
    }
    // STN-39: the result is a position of [first, last], as a class
    // iterator's would be. The loan model requires first and last to point
    // into the same object, so it is null only if first is (a
    // std::array<T, 0>, `std::find(p, p, x)` with p null). Whether it is
    // last, one past the end, is Silver's question, as `*it` of a
    // std::vector iterator is; the end of a std::array, which the model
    // takes as maybe null (STN-191), says nothing of it.
    std::vector<Place> both;
    if (pointerNull(first->IgnoreParenImpCasts(), s, &both) == Null::maybe) return Null::maybe;
    if (assumed != nullptr) assumed->insert(assumed->end(), both.begin(), both.end());
    endPositions_.insert(call);
    return Null::no;
  }
  return std::nullopt;
}

// [alg.min.max]: std::min_element and std::max_element, also as
// std::ranges function objects: they return last only for an empty range.
bool LoanChecker::choosesElement(const FunctionDecl& callee) {
  std::string name = niebloid(callee);
  if (name.empty() && !isa<CXXMethodDecl>(callee) && library::inStdNamespace(callee) && callee.getIdentifier() != nullptr)
    name = callee.getName().str();
  return name == "min_element" || name == "max_element";
}

// A std::ranges algorithm's range form (`std::ranges::find(r, x)`) whose
// iterator form returns a position of its range (interval(i,j) and
// resultIn(i): std::find).
bool LoanChecker::rangeFormPosition(const FunctionDecl& callee) const {
  const std::string object = niebloid(callee);
  if (object.empty() || callee.getNumParams() == 0 || !rangeType(callee.getParamDecl(0)->getType())) return false;
  using Param = LoanSummaries::Param;
  LoanSummaries::Query q{LoanSummaries::Category::free, {}, object, {Param::iterator, Param::iterator}, false};
  std::optional<LoanRule> iteratorForm = ctx_.lib.find(q);
  return iteratorForm && iteratorForm->resultIn && !iteratorForm->intervals.empty();
}

// A std iterator that is a pointer is null in the model only as the end
// of a std::array (STN-89, STN-191): say so. The same for the position a
// std algorithm returns in a range of pointers (resultIn: std::find), or a
// local initialised with one.
std::string LoanChecker::mayBeNull(const Expr* x) const {
  auto rangePosition = [&](const Expr* e) {
    const auto* c = e != nullptr ? dyn_cast<CallExpr>(e->IgnoreImplicit()->IgnoreParenImpCasts()) : nullptr;
    const FunctionDecl* fd = c != nullptr ? c->getDirectCallee() : nullptr;
    if (fd == nullptr || (isa<CXXMethodDecl>(fd) && niebloid(*fd).empty())) return false;
    const LoanRule rule = libraryRuleImpl(ctx_.lib, fd);
    return (rule.resultIn && !rule.intervals.empty()) || rangeFormPosition(*fd);
  };
  const VarDecl* v = localPointer(x);
  if (isStdIteratorPointer(x->getType()) || rangePosition(x) || (v != nullptr && rangePosition(v->getInit())))
    return ", which may be null or one past the end";
  return ", which may be null";
}

void LoanChecker::stepPointer(const Expr* e, const Stmt* at, const State& s) {
  const Expr* x = e->IgnoreParenImpCasts();
  // STN-191: `a.end() - k` back into the array, `--it` from the end.
  if (const auto* ae = dyn_cast<Expr>(at))
    if (auto step = pointerStep(ae); step && (stepBackFromEnd(*step).value_or(false) || lastOfNonEmpty(*step, s)))
      return;
  if (const VarDecl* v = decremented(at); v != nullptr && s.atEnd.contains(Place{rootOf(v, Root::object), {}}))
    return;
  std::vector<Place> assumed;
  if (pointerNull(x, s, &assumed) == Null::maybe) {
    const VarDecl* v = localPointer(x);
    return fail(at, "steps " + (v != nullptr ? name(v) : std::string("a pointer")) + mayBeNull(x));
  }
  for (const Place& p : assumed) recordRequire(p, false);  // STN-112: requirement on entry
}

// *b, b->x: a local pointer that may be null; p.get()->x: p may be empty.
// std::data(c) is c.data() ([iterator.range]), and so is
// std::ranges::data(c) or cdata(c) of a container that has data()
// ([range.prim.data]): where that data() follows c's emptiness (a
// resultNullIfEmpty row), c; else null. One rule, every spelling.
const Expr* LoanChecker::emptyDataObject(const Expr* e) const {
  const auto* call = dyn_cast_or_null<CallExpr>(e != nullptr ? e->IgnoreParenImpCasts() : nullptr);
  const FunctionDecl* callee = call != nullptr ? call->getDirectCallee() : nullptr;
  if (callee == nullptr) return nullptr;
  const bool free = !isa<CXXMethodDecl>(callee) && library::inStdNamespace(*callee) &&
                    callee->getIdentifier() != nullptr && callee->getName() == "data";
  const std::string object = free ? "" : niebloid(*callee);
  const unsigned first = isa<CXXOperatorCallExpr>(call) ? 1 : 0;
  if (!(free || object == "data" || object == "cdata") || call->getNumArgs() != first + 1) return nullptr;
  const Expr* c = call->getArg(first);
  const CXXRecordDecl* rd = c->getType().getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || isUniquePtr(c->getType().getNonReferenceType())) return nullptr;
  // [support.initlist.range]: std::data(il) is il.begin().
  const bool list = free && rd->getQualifiedNameAsString() == "std::initializer_list";
  for (const NamedDecl* d : rd->getDefinition()->lookup(&fd_.getASTContext().Idents.get(list ? "begin" : "data")))
    if (const auto* m = dyn_cast<CXXMethodDecl>(d);
        m != nullptr && m->getNumParams() == 0 && libraryRuleImpl(ctx_.lib, m).resultNullIfEmpty)
      return copiedObject(c);
  return nullptr;
}

void LoanChecker::derefPointer(const Expr* e, const Stmt* at, const State& s) {
  const Expr* x = e->IgnoreParenImpCasts();
  // STN-39, STN-191: a constant step of a std::array iterator to its end
  // or beyond (`*(a.begin() + 3)` or `*std::next(a.begin(), 3)` of a
  // std::array<int, 3>): there is no element there ([array.overview]).
  if (pointerStep(x))
    if (auto q = array_positions::stdArrayConstantPlace(x, fd_.getASTContext());
        q && (q->at < 0 || static_cast<std::uint64_t>(q->at) >= q->length))
      return fail(at, "dereferences position " + std::to_string(q->at) + " of a std::array of " +
                          std::to_string(q->length) + ": no element there, past the end (STN-191)");
  // `*std::data(v)`: as `*v.data()` below.
  if (const Expr* c = emptyDataObject(x)) {
    if (!knownNonEmpty(c, s)) fail(at, "dereferences a pointer, which may be null");
    return;
  }
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(x); viewData(mc)) {
    if (!knownNonEmpty(mc->getImplicitObjectArgument(), s)) fail(at, "dereferences a pointer, which may be null");
    return;
  }
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(x);
      mc != nullptr && libraryRuleImpl(ctx_.lib, mc->getMethodDecl()).resultNullIfEmpty) {
    if (!backKnownFull(mc->getImplicitObjectArgument(), s))
      requireFull(trackedPlaces(mc->getImplicitObjectArgument(), s), at, s);
    return;
  }
  if (types_.owningFields().owningMember(x) != nullptr) {
    requireFull(trackedPlaces(x, s), at, s);  // STN-106
    return;
  }
  // STN-89/112: every pointer expression, not just a variable (`*(c ? nullptr : &x)`,
  // `f()->v` with an own function that may give null).
  // Pointer fields and pointer arithmetic are rejected by the type rules; the arithmetic
  // is followed to its pointer.
  while (const auto* b = dyn_cast<BinaryOperator>(x)) {
    if (!b->isAdditiveOp()) break;
    if (pointerNull(b, s) == Null::no) return;  // STN-191: an element of an owned array
    x = (b->getLHS()->getType()->isPointerType() ? b->getLHS() : b->getRHS())->IgnoreParenImpCasts();
  }
  if (!x->getType()->isPointerType()) return;
  std::vector<Place> assumed;
  if (pointerNull(x, s, &assumed) == Null::maybe) {
    const VarDecl* v = localPointer(x);
    return fail(at, "dereferences " + (v != nullptr ? name(v) : std::string("a pointer")) + mayBeNull(x));
  }
  for (const Place& p : assumed) recordRequire(p, false);  // STN-112: requirement on entry
  noteEndLeftToSilver(x, at, s);
}

// STN-39: `*std::find(a.begin(), a.end(), x)`, also through a local the
// call initialised: the position may be the end, which Stone leaves to
// Silver as it does for a class iterator. The report says so in a note,
// not after a test against an end (`if (r != a.end())`, State::mayBeEnd).
void LoanChecker::noteEndLeftToSilver(const Expr* x, const Stmt* at, const State& s) {
  if (!checking_ || at == nullptr) return;
  auto call = [](const Expr* e) {
    return e != nullptr ? dyn_cast<CallExpr>(e->IgnoreImplicit()->IgnoreParenImpCasts()) : nullptr;
  };
  const CallExpr* c = call(x);
  const VarDecl* v = c == nullptr ? localPointer(x) : nullptr;
  if (v != nullptr ? !s.mayBeEnd.contains(Place{rootOf(v, Root::object), {}})
                   : c == nullptr || !endPositions_.contains(c))
    return;
  const SourceManager& sm = fd_.getASTContext().getSourceManager();
  PresumedLoc p = sm.getPresumedLoc(sm.getExpansionLoc(at->getBeginLoc()));
  if (p.isValid()) ctx_.endsLeftToSilver[&fd_].insert({p.getLine(), p.getColumn()});
}

}  // namespace pork::loancheck
