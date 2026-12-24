// The loan model's checker: statements and elements, emptiness.
#include "LibraryOrigin.hpp"
#include "FunctionPointer.hpp"
#include "LocalOwner.hpp"
#include "LoanChecker.hpp"
#include "Lookup.hpp"
#include "Checker.hpp"

using namespace clang;

namespace pork::loancheck {

// --- Satser och element ----------------------------------------------------
void LoanChecker::assignOrigin(const VarDecl* vd, const Expr* init, const Stmt* at, State& s) {
  QualType t = vd->getType();
  std::vector<PlaceRef> refs;
  if (t->isReferenceType()) {
    refs = places(init, s);
    rebinding(vd, s);
    // Ett okänt element (m[*]): bindningen bestämmer ett objekt.
    for (PlaceRef& r : refs) {
      bool unknown = r.place.extra > 0;
      for (const FieldDecl* f : r.place.path) unknown = unknown || f == nullptr;
      if (!unknown || r.place.via != nullptr || r.place.path.size() > 255) continue;
      r.place.via = vd;
      r.place.viaDepth = static_cast<unsigned char>(r.place.path.size());
      r.place.viaExtra = r.place.extra;
      r.loan = -1;
    }
    // En temporär som referensen förlänger livstiden för lever lika länge
    // som referensen, och lånen den bär med den: `const std::span<const T>& r
    // = std::span<const T>(make_vector());` lånar vektorn, som dör vid slutet
    // av det fullständiga uttrycket.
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

// Referensen `vd` binds på nytt (nästa varv i en loop): lån som togs
// genom den förra bindningen gäller inte längre samma objekt.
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

// Ett lån av något som inte överlever funktionen: lokal variabel,
// värdeparameter eller temporär.
void LoanChecker::escape(const std::vector<PlaceRef>& refs, const Stmt* at, const char* how) {
  for (const PlaceRef& r : refs) {
    Root::Kind k = r.place.root.kind;
    if (k == Root::temporary || k == Root::extended || k == Root::object)
      return fail(at, std::string(how) + " a loan of '" + text(r.place) + "', which does not outlive the function");
  }
}

// --- Tomhet (STN-89) -------------------------------------------------------
//
// Platser av typen std::unique_ptr (och lokala pekare från get()) som kan
// vara tomma. Parametrar och *this antas inte tomma vid ingången; det
// funktionen förlitar sig på blir ett krav i sammanfattningen, som anroparen
// kontrolleras mot. Lokala variabler och temporärer är inte tomma om inget
// har gjort dem tomma (konstruktionen sätter tillståndet).
namespace {
// A function of the program's own that this call runs and that is defined
// in another unit: its summary there decides (the core checks the
// assumption against it).
bool otherUnit(const LoanChecker::CalleeKnowledge& k, const FunctionDecl& fd) {
  return (k.source == LoanChecker::CalleeSource::imported || k.source == LoanChecker::CalleeSource::declared) &&
         fd.getDefinition() == nullptr;
}
}  // namespace

// Över enheter: får (och gör) körläget antagandet för argument `index`?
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

// Typen kan innehålla en unique_ptr som den äger (fält, baser, element i en
// std-behållare, det en unique_ptr äger).
bool LoanChecker::containsUnique(QualType t) {
  t = t.getNonReferenceType().getCanonicalType();
  if (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) return containsUnique(a->getElementType());
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  if (auto it = uniqueMemo_.find(rd); it != uniqueMemo_.end()) return it->second;
  uniqueMemo_[rd] = false;  // rekursiva typer: antagandet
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

// Elementtypen i en std-behållare (första typargumentet).
// Typen byggs bara av inbyggda typer, enums, pekare och std-mallar av sådana
// (ingen användarkod kan konstrueras ur ett argument), utom
// std::reference_wrapper.
bool LoanChecker::stdOnly(QualType t) {
  if (t.isNull()) return false;
  t = t.getCanonicalType();
  if (t->isReferenceType()) return false;
  if (t->isBuiltinType() || t->isEnumeralType() || t->isPointerType()) return true;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  if (spec == nullptr || !inStd(*spec)) return false;
  // reference_wrapper<T> byggs av ett lvärde T& genom att spara adressen.
  if (spec->getSpecializedTemplate()->getQualifiedNameAsString() == "std::reference_wrapper") return false;
  for (QualType a : typeArguments(*spec))
    if (!stdOnly(a)) return false;
  return true;
}

// en tom std-klass (std::allocator) har inget tillstånd att låna; en
// std-konstruktor tar den som kopia.
bool LoanChecker::emptyStdClass(QualType t) {
  const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
  return rd != nullptr && rd->hasDefinition() && rd->getDefinition()->isEmpty() && inStd(*rd);
}

// elementet som argument i bygger i en std::pair eller std::tuple med
// lika många argument som element ([pairs.pair], [tuple.cnstr]); annars null.
QualType LoanChecker::elementFor(const CXXConstructExpr* c, unsigned i) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(c->getType()->getAsCXXRecordDecl());
  if (spec == nullptr) return {};
  std::string name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  if (name != "std::pair" && name != "std::tuple") return {};
  std::vector<QualType> elements = typeArguments(*spec);
  if (elements.size() != c->getNumArgs() || i >= elements.size()) return {};
  return elements[i];
}

// Ett tal, en enum, nullptr (STN-148) eller en tom std-klass (std::allocator
// som defaultargument) som argument till något som bygger `built`: en kopia.
bool LoanChecker::scalarCopiedInto(QualType arg, QualType built) {
  QualType a = arg.getNonReferenceType();
  const CXXRecordDecl* rd = a->getAsCXXRecordDecl();
  bool emptyStd = rd != nullptr && rd->hasDefinition() && rd->getDefinition()->isEmpty() && inStd(*rd);
  return (a->isArithmeticType() || a->isEnumeralType() || a->isNullPtrType() || emptyStd) && stdOnly(built);
}

// Kopiering, flytt och destruktion av typen kör ingen användarkod: en
// std-typ av sådana (stdOnly), eller trivialt kopierbar med trivial
// destruktor.
// Kör kopiering, flytt, tilldelning och destruktion av t bara kod som inte är
// användarens? Skalärer och pekare; std-mallar med sådana typargument
// (utom reference_wrapper); egna klasser utan egna specialmedlemmar vars
// baser och fält uppfyller samma sak. En rekursiv typ räknas koinduktivt.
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
  if (inStd(*rd)) return false;  // annan std-klass: okänt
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
  // Också en klass vars kopiering, flytt och destruktion fält för fält bara
  // kör std-kod (`struct Deep { std::vector<Deep> kids; std::string_view
  // name; }`), samma villkor som för medlemsvis tilldelning (STN-105).
  std::set<const CXXRecordDecl*, SrcLess> seen;
  return memberwiseRunsNoUserCode(t, seen);
}

// Det en iterator eller pekare pekar på (pekarens mål, iteratorns
// `reference` utan referens), eller null.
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

// Som iteratorReferent, men bara ett lånebärande mål som kan skrivas.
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

// `value_type` i en behållare (std::map: pair<const K, V>).
QualType LoanChecker::valueType(QualType t) {
  const CXXRecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return {};
  for (const NamedDecl* d : lookupName(*rd->getDefinition(), "value_type"))
    if (const auto* td = dyn_cast<TypedefNameDecl>(d)) return td->getUnderlyingType();
  return {};
}

// Argumentet är ett element som kopieras eller flyttas in i behållaren.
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

// Fältet i closure-objektet som fångar vd, när fd_ är en lambdas
// anropsoperator och vd hör till en omslutande funktion.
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
  // En egen klass med observerande pekarfält: lånen den håller är
  // fältens mål (och det andra lånebärande fält håller), inget okänt element.
  if (!sm_.isInSystemHeader(rd->getLocation()) &&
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

// Uttrycket som skapar ett värde (konstruktion, lista, anrop), utan omslag.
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

// Samma temporär oavsett vilket omslag lånemodellen såg.
Place LoanChecker::norm(Place p) {
  if ((p.root.kind == Root::temporary || p.root.kind == Root::extended) && p.root.stmt != nullptr)
    if (const auto* e = dyn_cast<Expr>(p.root.stmt)) p.root = rootOf(creation(e), Root::temporary);
  return p;
}

// Platserna ett glvalue betecknar, eller temporären ett prvalue skapar.
std::vector<Place> LoanChecker::trackedPlaces(const Expr* e, const State& s) {
  std::vector<Place> out;
  if (!e->isGLValue()) return {tempPlace(e)};
  for (const PlaceRef& r : places(e, s)) out.push_back(norm(r.place));
  return out;
}

// Ett bestämt objekt (inte ett av flera element m[*]).
bool LoanChecker::strong(const Place& p) {
  if (p.via != nullptr) return true;
  if (p.extra != 0) return false;
  return std::ranges::find(p.path, nullptr) == p.path.end();
}

bool LoanChecker::outsideRoot(const Place& p) {
  return p.root.kind == Root::referent && (outsideUnknown(p.root) || isa<FieldDecl>(p.root.decl));
}

// Platsen själv kan vara tom.
// STN-99, STN-22: en const variabel med statisk lagring och konstant
// initiering. En ägare i den (unique_ptr, vector, string) kan inte ha fått
// lagring vid konstant initiering och kan inte ändras: den är tom, alltid.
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

// Något i platsen (eller platsen) kan vara tomt.
bool LoanChecker::anyEmpty(const Place& p, const State& s) const {
  if (s.full.contains(p)) return std::ranges::any_of(s.empty, [&](const Place& e) { return covers(p, e) && e != p; });
  if (constantStatic(p.root)) return true;
  for (const Place& e : s.empty)
    if (overlap(e, p)) return true;
  return (s.outsideEmpty && outsideRoot(p)) || (s.externalEmpty && external(p.root));
}

void LoanChecker::setEmpty(const Place& p, State& s) {
  std::erase_if(s.full, [&](const Place& f) { return covers(p, f); });
  s.empty.insert(p);
  s.emptied.insert(p);
}

// En kontroll säger att platsen är tom på grenen, men funktionen har
// inte tömt den.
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
  std::erase_if(s.empty, [&](const Place& e) { return covers(p, e); });
  std::erase_if(s.full, [&](const Place& f) { return covers(p, f); });
}

// Platsen för tomhet: som slotOf, men en värdeparameter är också sin plats.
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

// Funktionen förlitar sig på att platsen (exakt, eller allt i den) inte är tom
// vid ingången.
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
    // Bara kontrollerad, inte tömd: platsen är som vid ingången.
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

// Avreferering: platsen får inte vara tom.
void LoanChecker::requireFull(const std::vector<Place>& ps, const Stmt* at, const State& s) {
  for (const Place& p : ps) {
    if (s.full.contains(p)) continue;
    if (maybeEmpty(p, s)) return fail(at, "dereferences '" + text(p) + "', which may be empty");
    recordRequire(p, false);
  }
}

// Vägarna till unique_ptr i en typ, utan element i behållare ({} för en
// unique_ptr själv).
std::vector<Path> LoanChecker::trackedFields(QualType t, unsigned depth) {
  t = t.getNonReferenceType().getCanonicalType();
  if (isUniquePtr(t)) return {{}};
  std::vector<Path> out;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (depth > 4 || rd == nullptr || !rd->hasDefinition() || inStd(*rd)) return out;
  for (const Subobject& o : subobjectsOf(*rd->getDefinition())) {
    if (o.field != nullptr && types_.owning(o.field)) {  // STN-106: som en unique_ptr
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

// delarna av ett objekt av typen `t` som någon av dess konstruktorer
// (utom kopiering och flytt) kan lämna tomma, enligt deras sammanfattningar;
// nullopt om någon saknar en sammanfattning eller når något utanför.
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
    localcheck::UserCodeScan scan(rd->getASTContext().getSourceManager());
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

// Delarna av ett objekt av typen `t` i `base` som kan vara tomma: varje
// unique_ptr och ägande fält (STN-106), och hela fält som håller sådana på
// annat sätt (behållare, std-typer). Hela objektet om typen inte går att dela.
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

// Tillståndet i `src` (av typen `t`) flyttas eller kopieras till `dst`. Ett
// antaget värde (en parameter) blir ett krav: allt i det antas inte tomt.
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
  // LC13 (granskning 2026-12-04): efter ett portanrop kan det som når
  // utanför vara tomt (`port_.poke(); auto q = std::move(u_); *q`).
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

// Värdet av `e` (unique_ptr eller en typ som innehåller en) till `dst`.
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

// Värdet kan vara tomt (eller innehålla något tomt).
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

// En konstruktion av en typ som innehåller en unique_ptr (före anropets
// effekter: källan till en flytt har kvar sitt tillstånd).
// Ett anrop som lämnar ut en unique_ptrs pekare och tömmer den (en icke-const
// metod med resultNullIfEmpty i std.txt: release): platsen där källans
// tillstånd sparas.
std::optional<Place> LoanChecker::releaseKey(const Expr* e) {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
  const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
  if (types_.owningFields().releases(md)) return Place{rootOf(mc, Root::temporary), {}};
  if (md == nullptr || md->isConst() || !libraryRuleImpl(ctx_.lib, md).resultNullIfEmpty) return std::nullopt;
  if (!isUniquePtr(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()->getType())) return std::nullopt;
  return Place{rootOf(mc, Root::temporary), {}};
}

// std::array<T, N> med N > 0.
bool LoanChecker::nonEmptyStdArray(const CXXRecordDecl& rd) {
  if (!fixedSize(rd)) return false;
  const auto* spec = cast<ClassTemplateSpecializationDecl>(&rd);
  const TemplateArgumentList& args = spec->getTemplateArgs();
  return args.size() >= 2 && args[1].getKind() == TemplateArgument::Integral && args[1].getAsIntegral() > 0;
}

// std::array<T, N>: antalet element står i typen.
bool LoanChecker::fixedSize(const CXXRecordDecl& rd) {
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd);
  return spec != nullptr && spec->getSpecializedTemplate()->getName() == "array" && library::inStdNamespace(rd);
}

// STN-89: begin() and end() on a std::array<T, 0> are the same position,
// which no step may leave ([array.zero]); the model treats them as a
// pointer that may be null (libstdc++ gives nullptr). STN-191: end() and
// cend() of any std::array are one past the end, no element either: the
// same "may be null" of the model, and `it != a.end()` tests it.
bool LoanChecker::emptyArrayPosition(const Expr* e) {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
  const CXXMethodDecl* m = mc != nullptr ? mc->getMethodDecl() : nullptr;
  if (m == nullptr || !mc->getType()->isPointerType() || !fixedSize(*m->getParent())) return false;
  std::string n = m->getNameAsString();
  if (n == "end" || n == "cend") return true;
  return !nonEmptyStdArray(*m->getParent()) && (n == "begin" || n == "cbegin");
}

bool LoanChecker::endOfNonEmptyArray(const Expr* e) {
  if (!emptyArrayPosition(e)) return false;
  const auto* mc = cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
  return nonEmptyStdArray(*mc->getMethodDecl()->getParent());
}

// `--it`, `it--` on a local iterator: the local.
const VarDecl* LoanChecker::decremented(const Stmt* st) {
  const auto* u = dyn_cast<UnaryOperator>(st);
  if (u == nullptr || !u->isDecrementOp()) return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParenImpCasts());
  return dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
}

// STN-191: `a.end() - k` on a std::array<T, N> with a constant 1 <= k <= N
// is element N - k.
std::optional<bool> LoanChecker::stepBackFromEnd(const BinaryOperator& b) const {
  if (b.getOpcode() != BO_Sub || !emptyArrayPosition(b.getLHS())) return std::nullopt;
  const auto* mc = cast<CXXMemberCallExpr>(b.getLHS()->IgnoreParenImpCasts());
  const auto* spec = cast<ClassTemplateSpecializationDecl>(mc->getMethodDecl()->getParent());
  const TemplateArgumentList& args = spec->getTemplateArgs();
  Expr::EvalResult k;
  if (args.size() < 2 || args[1].getKind() != TemplateArgument::Integral || b.getRHS()->isValueDependent() ||
      !b.getRHS()->EvaluateAsInt(k, fd_.getASTContext()))
    return false;
  llvm::APSInt n = args[1].getAsIntegral();
  llvm::APSInt v = k.Val.getInt();
  return v.isStrictlyPositive() && v.getZExtValue() <= n.getZExtValue();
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
    // [unique.ptr.single.ctor]: standardkonstruktion och nullptr ger en tom.
    if (c->getNumArgs() == 0 ||
        c->getArg(0)->isNullPointerConstant(fd_.getASTContext(), Expr::NPC_ValueDependentIsNotNull))
      return setEmpty(t, s);
    if (isUniquePtr(c->getArg(0)->getType())) return initFrom(t, c->getArg(0), s);
    if (std::optional<Place> key = releaseKey(c->getArg(0))) {  // t{o.release()} (STN-90)
      copyStates(t, *key, c->getType(), s);
      return clearUnder(*key, s);
    }
    return setEmpty(t, s);  // från en rå pekare (STN-69)
  }
  if (ctor->isCopyOrMoveConstructor() && c->getNumArgs() >= 1 && (!ctor->isUserProvided() || inStd(*ctor)))
    return initFrom(t, c->getArg(0), s);
  if (inStd(*ctor)) {
    // vector(n): värdeinitierade element; standardkonstruktion av pair,
    // tuple, variant värdeinitierar unique_ptr-delarna (tomma). En tom
    // behållare har inga element att avreferera (STN-121), men bara om
    // storleken inte är fast i typen: std::array<T, N> har alltid N
    // element, som standardinitieras.
    const CXXRecordDecl* crd = c->getType()->getAsCXXRecordDecl();
    bool container = crd != nullptr && isGslOwner(crd) && !valueType(c->getType()).isNull() &&
                     !fixedSize(*crd);
    if (c->getNumArgs() != 0 || !container) setEmpty(t, s);
    return;
  }
  for (const Place& p : emptyParts(t, c->getType())) setEmpty(p, s);
  // Implicit standardkonstruktor: fält med make_unique som standardinitierare.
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

// En aggregatinitiering: fält för fält.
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

// Resultatet av ett anrop som ger en unique_ptr (eller en typ med en) som värde.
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

// Platserna för plats `slot` + `path` i en egen anropad funktion, hos anroparen.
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
  bool byValue = !o->object && !o->param.isNull() && !o->param->isReferenceType() && !o->param->isPointerType() &&
                 !types_.loanBearing(o->param);
  if (byValue) {
    Place t = tempPlace(o->e);
    t.path = path;
    return {t};
  }
  for (const PlaceRef& r : mapSlot(ops, slot, path, s)) out.push_back(norm(r.place));
  return out;
}

// Kraven i en egen anropad funktions sammanfattning.
void LoanChecker::ownRequirements(const Expr* call, const FunctionDecl* fd, const std::vector<Operand>& ops, const Summary& own,
                     const State& s) {
  std::string name = calleeName(fd);
  auto check = [&](const Place& m, bool all, unsigned slot = 0) {
    if (all ? anyEmpty(m, s) : maybeEmpty(m, s)) {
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
    // STN-112: kravet gäller pekarvärdet, inte det pekaren pekar på.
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

// Kan std-kod som får ett värde av typen `t` nå användarkod med det? Bara
// genom egna klasser i typen (deras kopiering, jämförelser, operator()).
// Genom en unique_ptr når std-kod bara pekarvärdet och destruktorn, och en
// destruktor antar ingenting om *this (STN-89).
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

// Anrop utan egen sammanfattning: allt som kan nås ska vara icke-tomt (den
// anropade antar det), och det anropet kan ändra kan vara tomt efteråt.
// std-kod avrefererar aldrig själv en unique_ptr den får; den kan anropa
// användarkod (en lambda, en jämförelse) med det en behållare innehåller.
void LoanChecker::unknownRequirements(const Expr* call, const FunctionDecl* fd, const LoanRule& rule,
                         const std::vector<Operand>& ops, const State& s) {
  if (rule.effect == Effect::identity) return;
  // STN-112: egen kod utan sammanfattning (en annan TU, betrodd egen kod,
  // ett dispatchande anrop) antas avreferera varje pekarargument. std-kodens
  // regler för pekare står i summaries/std.txt (reset(nullptr) är giltigt).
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
    if (auto p = array_positions::position(b, fd_.getASTContext()); p && !p->sized && p->at < p->n) return Null::no;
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
  // STN-39: `it + n` på en std-iterator som är en pekare: null som it.
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->isAdditiveOp() && b->getType()->isPointerType()) {
    const Expr* pointer = b->getLHS()->getType()->isPointerType() ? b->getLHS() : b->getRHS();
    const Expr* offset = pointer == b->getLHS() ? b->getRHS() : b->getLHS();
    if (auto back = stepBackFromEnd(*b)) return *back ? Null::no : Null::maybe;
    if (isStdIteratorPointer(pointer->getType()) && offset->getType()->isIntegerType())
      return pointerNull(pointer->IgnoreParenImpCasts(), s, assumed);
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
      // Som requireFull: kanske tom = kanske null; varken känd full eller
      // tom (en parameter) = antas inte tom vid ingången, ett krav.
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
  if (const VarDecl* v = localPointer(e)) {
    // Range-for över en array eller initializer_list: kompilatorns egna
    // pekare in i den (__begin, __end), aldrig null.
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
  // STN-172: ett observerande pekarfält: null tills ett test eller en
  // tilldelning säger annat, också i en parameter och i *this (inget krav).
  if (const FieldDecl* of = observingMember(e); of != nullptr && e->isGLValue()) {
    if (neverNullField(*of)) return Null::no;
    std::vector<Place> at = trackedPlaces(e, s);
    if (at.empty()) return Null::maybe;
    for (const Place& p : at)
      if (!s.full.contains(p) || maybeEmpty(p, s)) return Null::maybe;
    return Null::no;
  }
  // STN-120: ett pekarfält (i en std-typ: `pr.first`, ett tupelelement via
  // ett fält) är kanske null, också i en parameter: inget krav vid ingången,
  // eftersom anroparen inte kontrolleras mot ett sådant (förut gav
  // `b_second(PP{&a, nullptr})` och `p.first = nullptr` efter ett test
  // ett krav på anroparen). Ett test räknas inte: modellen följer inte
  // fältets värde genom tilldelning av fältet eller hela objektet.
  // Ett pekarfält i en egen typ avvisar typreglerna redan; där gäller
  // det gamla (krav vid ingången), så att lånemodellens egna skäl syns.
  if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && !m->isArrow() && e->isGLValue()) {
    std::vector<PlaceRef> at = places(e, s);
    if (at.empty()) return Null::maybe;
    bool stdField = sm_.isInSystemHeader(m->getMemberDecl()->getLocation());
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
  // Ett anrop: egna funktioner som returnerar en pekare (STN-11) och fria
  // std-funktioner kan ge null (std::get_if, strchr). std::addressof ger
  // aldrig null; std::to_address och std::launder ger argumentet
  // ([pointer.conversion], [ptr.launder]), null eller inte. En std-metod som
  // ger en pekare (begin() på en initializer_list, data()) är en iterator: om
  // den är giltig är en intervallfråga (Silver), som för std-iteratorer.
  // STN-160: ett anrop som ger en referens till en lagrad pekare (`v[0]`,
  // `*it` på en behållare av pekare): ett element, null som elementen
  // (känt icke-null efter insättning av icke-null, annars kanske null).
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
      // STN-140: en egen funktion vars alla returer är kända icke-null
      // (sammanfattningen; okänd, virtuell, utan definition, rekursion pågår:
      // kanske null).
      const Summary* own = ownSummary(callee, call);
      return own != nullptr && own->returnsNonNull ? Null::no : Null::maybe;
    }
    // Också operatorer (unique_ptr::operator->: tomheten följs för sig,
    // STN-89). En statisk medlemsfunktion är en fri funktion
    // (char_traits::find ger null när tecknet saknas).
    if (emptyArrayPosition(call)) return Null::maybe;
    if (const auto* m = dyn_cast<CXXMethodDecl>(callee); m != nullptr && objectMember(m)) {
      // data() är null för en tom vektor, vy eller span ([vector.data],
      // [string.view.cons], [span.cons]); en sträng har alltid sin NUL
      // ([string.accessors]). Raderna med resultNullIfEmpty följer
      // tomheten och har redan svarat ovan; det här är reserven för ett
      // data() som ingen rad täcker: kanske null.
      // En std::array<T, N> med N > 0 har sina element i objektet: data() är
      // deras adress ([array.overview], [array.members]), initierade eller inte.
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
    if (auto p = array_positions::position(call, fd_.getASTContext())) return p->at < p->n ? Null::no : Null::maybe;
    if ((name == "std::to_address" || name == "std::launder") && call->getNumArgs() == 1 &&
        call->getArg(0)->getType()->isPointerType())
      return pointerNull(call->getArg(0)->IgnoreParenImpCasts(), s, assumed);
    // STN-141: exchange(p, v) ger p:s gamla värde, null som p före anropet
    // (sparat vid anropet; inte sett än = kanske null).
    if (const LoanRule rule = libraryRuleImpl(ctx_.lib, callee);
        rule.exchanges && call->getNumArgs() == 2 && call->getArg(0)->getType()->isPointerType()) {
      auto it = exchangedOld_.find(call);
      if (it == exchangedOld_.end()) return Null::maybe;
      if (assumed != nullptr) assumed->insert(assumed->end(), it->second.assumed.begin(), it->second.assumed.end());
      return it->second.null;
    }
    // resultIn(i) (std::find, std::remove på pekare): en position i
    // [first, last], null bara om first är det. Bara när (first, last) är
    // ett intervall av två pekare: std::char_traits::find(p, n, c) (en
    // statisk medlem, alltså fri) ger null när tecknet saknas.
    if (!isa<CXXMethodDecl>(callee))
      if (const LoanRule rule = libraryRuleImpl(ctx_.lib, callee); rule.resultIn)
        for (const auto& [i, j] : rule.intervals)
          if (i == *rule.resultIn && j < call->getNumArgs() && call->getArg(i)->getType()->isPointerType() &&
              call->getArg(j)->getType()->isPointerType())
            return pointerNull(call->getArg(i)->IgnoreParenImpCasts(), s, assumed);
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

// Ett pekarargument till en funktion som avrefererar det (STN-112): kanske
// null avvisas, en pekarparameter som antas inte vara null blir ett krav.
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

// STN-172: ett observerande pekarfält `const T*` i en egen klass
// (inte ägande, STN-106). Typreglerna har prövat resten. Det kan vara null
// vid ingången och efter varje anrop som kan skriva det; bara ett test eller
// en tilldelning av något som inte är null gör det känt icke-null.
const FieldDecl* LoanChecker::observingField(const FieldDecl* f) {
  if (f == nullptr || !f->getType()->isPointerType()) return nullptr;
  const auto* rd = dyn_cast<CXXRecordDecl>(f->getParent());
  if (rd == nullptr || rd->isUnion() || rd->isLambda() || sm_.isInSystemHeader(rd->getLocation())) return nullptr;
  if (types_.owning(f)) return nullptr;
  return f;
}

const FieldDecl* LoanChecker::observingMember(const Expr* e) {
  const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
  return m != nullptr ? observingField(dyn_cast<FieldDecl>(m->getMemberDecl())) : nullptr;
}

// `const T* const f` som varje konstruktor initierar med något som aldrig är
// null (`&x`, `this`): aldrig null, som ett referensfält (STN-53).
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
    if (c->isCopyOrMoveConstructor() && !c->isUserProvided()) continue;  // kopierar fältet
    const CXXConstructorDecl* def = dyn_cast_or_null<CXXConstructorDecl>(c->getDefinition());
    if (def == nullptr) return false;
    if (def->isDelegatingConstructor()) continue;  // den andra konstruktorn sätter fältet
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

// Vägarna till de observerande pekarfälten i ett objekt av typen (fält och
// baser; inte genom element eller referenser).
void LoanChecker::observingPaths(QualType t, std::vector<const FieldDecl*>& path, std::vector<std::vector<const FieldDecl*>>& out,
                    int depth) {
  const CXXRecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr || depth > 8 || sm_.isInSystemHeader(rd->getLocation()))
    return;
  for (const CXXBaseSpecifier& b : rd->bases()) observingPaths(b.getType(), path, out, depth + 1);
  for (const FieldDecl* f : rd->fields()) {
    path.push_back(f);
    if (observingField(f) != nullptr) out.push_back(path);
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

// Lokala pekarvariabler som ett lvalue kan beteckna: `p`, `(c ? p : q)`,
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

void LoanChecker::assignObserving(const Expr* field, const Expr* value, State& s) {
  bool nonNull = pointerNull(value, s) == Null::no;
  for (const Place& p : trackedPlaces(field, s)) {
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
  if (null == Null::maybe) s.empty.insert(p), s.emptied.insert(p);
  if (null == Null::no) s.full.insert(p);
  if (endOfNonEmptyArray(value)) s.atEnd.insert(p);
  // STN-112: en okontrollerad pekarparameter som kopieras: kravet gäller
  // källan (försiktigt: också om kopian aldrig avrefereras).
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
  if (p == nullptr || !isStdIteratorPointer(p->getType())) return nullptr;
  return p;
}

// A std iterator that is a pointer is null in the model only as the end
// of a std::array (STN-89, STN-191): say so.
std::string LoanChecker::mayBeNull(const Expr* x) {
  return isStdIteratorPointer(x->getType()) ? ", which may be null or one past the end" : ", which may be null";
}

void LoanChecker::stepPointer(const Expr* e, const Stmt* at, const State& s) {
  const Expr* x = e->IgnoreParenImpCasts();
  // STN-191: `a.end() - k` back into the array, `--it` from the end.
  if (const auto* b = dyn_cast<BinaryOperator>(at); b != nullptr && stepBackFromEnd(*b).value_or(false)) return;
  if (const VarDecl* v = decremented(at); v != nullptr && s.atEnd.contains(Place{rootOf(v, Root::object), {}}))
    return;
  std::vector<Place> assumed;
  if (pointerNull(x, s, &assumed) == Null::maybe) {
    const VarDecl* v = localPointer(x);
    return fail(at, "steps " + (v != nullptr ? name(v) : std::string("a pointer")) + mayBeNull(x));
  }
  for (const Place& p : assumed) recordRequire(p, false);  // STN-112: krav vid ingången
}

// *b, b->x: en lokal pekare som kan vara null; p.get()->x: p kan vara tom.
void LoanChecker::derefPointer(const Expr* e, const Stmt* at, const State& s) {
  const Expr* x = e->IgnoreParenImpCasts();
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
  // STN-89/112: varje pekaruttryck, inte bara en variabel (`*(c ? nullptr : &x)`,
  // `f()->v` med en egen funktion som kan ge null).
  // Pekarfält och pekararitmetik avvisar typreglerna; aritmetiken
  // följs till sin pekare.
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
  for (const Place& p : assumed) recordRequire(p, false);  // STN-112: krav vid ingången
}

}  // namespace pork::loancheck
