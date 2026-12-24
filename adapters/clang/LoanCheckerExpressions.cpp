// The loan model's checker: expressions, operands, the results of calls.
#include "PorkHeader.hpp"
#include "LibraryOrigin.hpp"
#include "TaskThread.hpp"
#include "StdFunction.hpp"
#include "LocalOwner.hpp"
#include "LoanChecker.hpp"
#include "VlaPointer.hpp"
#include "Lookup.hpp"
#include "Crtp.hpp"

using namespace clang;

namespace pork::localcheck {
const clang::FieldDecl* selfLockingMutexOf(const clang::CXXRecordDecl& decl);  // STN-238, LocalCheck.cpp
}

namespace pork::loancheck {

// --- Uttryck ---------------------------------------------------------------
const Expr* LoanChecker::strip(const Expr* e) {
  for (;;) {
    e = e->IgnoreParens();
    if (const auto* c = dyn_cast<ImplicitCastExpr>(e)) {
      switch (c->getCastKind()) {
        case CK_NoOp: case CK_DerivedToBase: case CK_UncheckedDerivedToBase:
        case CK_ConstructorConversion: case CK_UserDefinedConversion:
          e = c->getSubExpr();
          continue;
        case CK_BitCast:  // STN-254: &a for a pointer to an array of variable length
          if (!vlaPointerCast(*c)) return e;
          e = c->getSubExpr();
          continue;
        default:
          return e;
      }
    }
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) { e = w->getSubExpr(); continue; }
    if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) { e = b->getSubExpr(); continue; }
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(e)) { e = d->getExpr(); continue; }
    if (const auto* d = dyn_cast<CXXDefaultInitExpr>(e)) { e = d->getExpr(); continue; }
    if (const auto* o = dyn_cast<OpaqueValueExpr>(e); o != nullptr && o->getSourceExpr()) {
      e = o->getSourceExpr();
      continue;
    }
    // `read({7})`, `const int& r = {y};`: en klammerlista som är ett lvärde
    // binder referensen till sitt enda element ([dcl.init.list]).
    if (const auto* l = dyn_cast<InitListExpr>(e); l != nullptr && l->isGLValue() && l->getNumInits() == 1) {
      e = l->getInit(0);
      continue;
    }
    // `std::span<const int>(v)`, `static_cast<std::string_view>(s)`: den
    // konstruktor eller konverteringsfunktion castet innehåller, som implicit
    // (NoOp: samma värde, t.ex. runt en implicit konvertering).
    // dynamic_cast's result is the operand's object (or null, which
    // pointerNull says): the same loans.
    if (const auto* x = dyn_cast<CXXDynamicCastExpr>(e)) {
      e = x->getSubExpr();
      continue;
    }
    // STN-7: *this as its derived class in a CRTP base: the same object.
    if (const auto* x = dyn_cast<CXXStaticCastExpr>(e); x != nullptr && crtpCast(*x)) {
      e = x->getSubExpr();
      continue;
    }
    if (const auto* x = dyn_cast<ExplicitCastExpr>(e);
        x != nullptr && isa<CXXFunctionalCastExpr, CXXStaticCastExpr>(x) &&
        (x->getCastKind() == CK_NoOp || x->getCastKind() == CK_ConstructorConversion ||
         x->getCastKind() == CK_UserDefinedConversion)) {
      e = x->getSubExpr();
      continue;
    }
    return e;
  }
}

// Det ett glvalue-uttryck betecknar.
std::vector<PlaceRef> LoanChecker::places(const Expr* e, const State& s) {
  // STN-51: an element of a port array refers out of the object, like a
  // port reference field: the referent of the array field.
  if (auto pe = portElement(e)) return {{{rootOf(pe->field, Root::referent), {}}, true}};
  // A port accessor on *this: the same element (its index is a value).
  if (const CXXMethodDecl* acc = portAccessorCall(e)) return {{{rootOf(portAccessor(*acc), Root::referent), {}}, true}};
  e = strip(e);
  bool exclusive = !e->getType().isConstQualified();
  if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
    if (const auto* b = dyn_cast<BindingDecl>(dr->getDecl())) {
      if (const Expr* be = b->getBinding()) return places(be, s);
      unsupported(e, "a structured binding");
      return {};
    }
    const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
    if (vd == nullptr) return {};  // funktion, enumkonstant: inget minne
    if (!vd->hasLocalStorage() && !isa<ParmVarDecl>(vd)) return {{{rootOf(vd, Root::staticStorage), {}}, exclusive}};
    // STN-125: i en lambdas anropsoperator är en fångad variabel ett fält i
    // closure-objektet: en referensfångst pekar ut ur det (fältets mål), en
    // värdefångst är en del av *this.
    if (const FieldDecl* f = dr->refersToEnclosingVariableOrCapture() ? captureField(*vd) : nullptr) {
      if (f->getType()->isReferenceType()) return {{{rootOf(f, Root::referent), {}}, exclusive}};
      Place p = selfPlace();
      p.path.push_back(f);
      return {{p, exclusive}};
    }
    // STN-175: en hanterares undantagsobjekt lever till slutet av
    // hanteraren ([except.throw]), som en lokal variabel: referensen är
    // objektet, och det som lånar det dör med det (CFGLifetimeEnds).
    if (vd->isExceptionVariable()) return {{{rootOf(vd, Root::object), {}}, exclusive}};
    if (vd->getType()->isReferenceType()) {
      if (auto it = s.find(vd); it != s.end()) return held(it->second, exclusive);
      if (const Expr* init = vd->getInit()) return places(init, s);  // t.ex. bindningarnas hållare
      unsupported(e, "a reference that is not bound on this path");
      return {};
    }
    return {{{rootOf(vd, Root::object), {}}, exclusive}};
  }
  if (const auto* m = dyn_cast<MemberExpr>(e))
    if (const Expr* it = flatMapElementIterator(*m)) {
      // the element the flat_map iterator points to, and its field.
      std::vector<PlaceRef> base = values(it, s);
      for (PlaceRef& r : base) {
        r.place.path.push_back(cast<FieldDecl>(m->getMemberDecl()));
        widen(r.place);
        r.loan = -1;
        r.exclusive = r.exclusive && exclusive;
      }
      return base;
    }
  if (const auto* m = dyn_cast<MemberExpr>(e)) {
    if (const auto* vd = dyn_cast<VarDecl>(m->getMemberDecl())) return {{{rootOf(vd, Root::staticStorage), {}}, exclusive}};
    const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
    if (f == nullptr) return {};
    // En referensmedlem pekar ut ur objektet: dess mål är en egen rot (ett
    // abstrakt objekt per fält, gemensamt för alla instanser: försiktigt).
    if (f->getType()->isReferenceType()) {
      // STN-158: ett referensfält i en lokal eller temporär är ett lån som
      // objektet håller.
      if (!m->isArrow() && !e->getType().isVolatileQualified())
        if (std::vector<PlaceRef> base = places(m->getBase(), s);
            !base.empty() && std::ranges::all_of(base, [&](const PlaceRef& r) { return localPlace(r.place); })) {
          for (PlaceRef& r : base) r.place.path.push_back(f), r.loan = -1;
          std::vector<PlaceRef> out = heldIn(base, f->getType(), e, s);
          for (PlaceRef& r : out) r.exclusive = r.exclusive && exclusive;
          return out;
        }
      // STN-158: i en parameter eller *this pekar lånefältet på det objektet
      // håller (som ett pekarfält): hos anroparen det operanden håller.
      if (loanField(f)) {
        std::vector<PlaceRef> base = m->isArrow() ? values(m->getBase(), s) : places(m->getBase(), s);
        if (!base.empty() && std::ranges::none_of(base, [&](const PlaceRef& r) { return holderRoot(r.place) == kOutside; })) {
          std::vector<PlaceRef> out;
          for (const PlaceRef& r : base) out.push_back({{holderRoot(r.place), {nullptr}}, r.exclusive && exclusive, -1});
          return out;
        }
      }
      return {{{rootOf(f, Root::referent), {}}, exclusive}};
    }
    std::vector<PlaceRef> base = m->isArrow() ? values(m->getBase(), s) : places(m->getBase(), s);
    const FieldDecl* step = f->getParent()->isUnion() ? nullptr : f;
    for (PlaceRef& r : base) {
      r.place.path.push_back(step);
      widen(r.place);
      r.loan = -1;
      r.exclusive = r.exclusive && exclusive;
    }
    return base;
  }
  if (const auto* u = dyn_cast<UnaryOperator>(e)) {
    if (u->getOpcode() == UO_Deref) return values(u->getSubExpr(), s);
    if (u->getOpcode() == UO_PreInc || u->getOpcode() == UO_PreDec) return places(u->getSubExpr(), s);
  }
  if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
    std::vector<PlaceRef> base = values(a->getBase(), s);
    for (PlaceRef& r : base) r.place = opened(r.place, false), r.loan = -1;
    return base;
  }
  if (const auto* b = dyn_cast<BinaryOperator>(e)) {
    if (b->isAssignmentOp()) return places(b->getLHS(), s);
    if (b->getOpcode() == BO_Comma) return places(b->getRHS(), s);
  }
  // STN-220: a throw-expression branch leaves; it yields no object.
  if (isa<CXXThrowExpr>(e)) return {};
  if (const auto* c = dyn_cast<AbstractConditionalOperator>(e)) {
    std::vector<PlaceRef> out = places(c->getTrueExpr(), s);
    for (const PlaceRef& r : places(c->getFalseExpr(), s)) out.push_back(r);
    return out;
  }
  if (const auto* t = dyn_cast<MaterializeTemporaryExpr>(e)) {
    Root::Kind k = t->getExtendingDecl() != nullptr ? Root::extended : Root::temporary;
    return {{{rootOf(t, k), {}}, exclusive}};
  }
  if (const auto* c = dyn_cast<CallExpr>(e)) return callResult(c, s);
  if (isa<StringLiteral, PredefinedExpr, CompoundLiteralExpr, CXXTypeidExpr>(e))
    return {{{rootOf(e, Root::staticStorage), {}}, false}};
  unsupported(e, "an lvalue");
  return {};
}

std::vector<PlaceRef> LoanChecker::held(const std::set<int>& ids, bool exclusive) const {
  std::vector<PlaceRef> out;
  for (int id : ids) out.push_back({loans_[id].place, loans_[id].exclusive && exclusive, id});
  return out;
}

// Lånen som objektet i ett glvalue av lånebärande typ håller.
std::vector<PlaceRef> LoanChecker::heldBy(const Expr* e, const State& s) {
  e = strip(e);
  if (!e->isGLValue()) return values(e, s);
  if (const auto* t = dyn_cast<MaterializeTemporaryExpr>(e)) return values(t->getSubExpr(), s);
  return heldIn(places(e, s), e->getType(), e, s);
}

// Ett fält eller element (ägd lagring, `cs[*]`) i en egen lokal variabel som
// inte är en referens: variabeln, som håller lånen för hela objektet (ett
// ursprung per objekt, STN-93; en behållare håller sina elements lån).
// Annars nullptr.
const VarDecl* LoanChecker::localHolder(const Place& p) const {
  const VarDecl* vd = rootVar(p);
  if (vd == nullptr || vd->getType()->isReferenceType() || !vd->hasLocalStorage() ||
      vd->getParentFunctionOrMethod() != &fd_ || p.via != nullptr)
    return nullptr;
  return vd;
}

// kan ett lån i fältvägen `slot` ligga i (eller under) delobjektet
// `path` (båda från samma lokal)? Tomt slot: okänt fält, alltid. Ett element
// ([*]) i vägen: allt under det.
bool LoanChecker::slotMayHold(const std::vector<const FieldDecl*>& slot, const std::vector<const FieldDecl*>& path) {
  for (std::size_t i = 0; i < std::min(slot.size(), path.size()); ++i) {
    if (path[i] == nullptr) return true;
    if (slot[i] != path[i]) return false;
  }
  return true;
}

// STN-158: ett referensfält i ett rent dataaggregat, ett lånefält som
// lånemodellen följer (inte en kontextreferens, STN-53).
bool LoanChecker::loanField(const FieldDecl* f) {
  if (f == nullptr || !f->getType()->isLValueReferenceType()) return false;
  const auto* rd = dyn_cast<CXXRecordDecl>(f->getParent());
  return rd != nullptr && plainAggregate(*rd);
}

// En plats i en egen lokal (localHolder) eller i en temporär.
bool LoanChecker::localPlace(const Place& p) const {
  return localHolder(p) != nullptr || p.root.kind == Root::temporary || p.root.kind == Root::extended;
}

// Det ett yttre objekt håller i sina lånefält: parametern eller *this,
// annars okänt (kOutside).
Root LoanChecker::holderRoot(const Place& p) const {
  const Root& r = p.root;
  if (r.kind == Root::self) return {Root::referent, &fd_, nullptr, true};
  if (r.kind == Root::referent && !r.held && isa_and_nonnull<ParmVarDecl>(r.decl))
    return {Root::referent, r.decl, nullptr, true};
  return kOutside;
}

// Lånen som objekten på platserna håller (objektens typ: `t`).
std::vector<PlaceRef> LoanChecker::heldIn(const std::vector<PlaceRef>& objects, QualType t, const Expr* e, const State& s) {
  std::vector<PlaceRef> out;
  for (const PlaceRef& p : objects) {
    const VarDecl* vd = p.place.path.empty() ? rootVar(p.place) : localHolder(p.place);
    if (vd != nullptr) {
      // ett fält i lokalen håller bara lånen som ligger i fältet (eller
      // vars fält är okänt).
      if (auto it = s.find(vd); it != s.end())
        for (const PlaceRef& r : held(it->second, true))
          if (slotMayHold(loans_[r.loan].slot, p.place.path)) out.push_back(r);
      continue;
    }
    // En temporär, eller något i den (ett element, det en förlängd sträng
    // äger): det temporären håller, för hela objektet som för en lokal
    // (`std::string_view(make_string())` i en range-for, C++23).
    // Något inuti bara för en livstidsförlängd temporär, och
    // inte när den redan räknas ut: en operand kan peka in i anropets eget
    // resultat, och frågan gick då runt utan slut (stacköverflöd i
    // nlohmann/json med doctest, hittat 2026-12-04). Där gäller det
    // som gäller för en temporär utan förlängd livstid.
    const auto* tmp = p.place.root.kind == Root::temporary || p.place.root.kind == Root::extended
                          ? cast<MaterializeTemporaryExpr>(p.place.root.stmt)
                          : nullptr;
    // a member of a std result that bundles positions (std::pair of
    // iterators from minmax_element or mismatch, ranges::in_in_result,
    // min_max_result, in_fun_result ...): at most what the whole temporary
    // holds.
    bool stdResult = tmp != nullptr && !p.place.path.empty() && !tmpsInProgress_.contains(tmp) &&
                     stdPositionBundle(tmp->getType());
    // STN-158: a field of a temporary, through fields only (`H{x}.r`, no
    // element on the way): at most what the whole temporary holds, as for
    // a std result above. `H{42}.r` then holds the temporary 42.
    bool fieldOfTemporary = tmp != nullptr && !p.place.path.empty() && !tmpsInProgress_.contains(tmp) &&
                            std::ranges::none_of(p.place.path, [](const FieldDecl* f) { return f == nullptr; });
    if (tmp != nullptr && (p.place.path.empty() || stdResult || fieldOfTemporary ||
                           (p.place.root.kind == Root::extended && !tmpsInProgress_.contains(tmp)))) {
      tmpsInProgress_.insert(tmp);
      for (const PlaceRef& r : values(tmp->getSubExpr(), s)) out.push_back(r);
      tmpsInProgress_.erase(tmp);
      continue;
    }
    if (p.place.root.kind == Root::referent || p.place.root.kind == Root::self) {
      // Ett objekt utanför funktionen. Dess referensmedlemmar pekar på sina
      // egna rötter; annat lånebärande innehåll (en iterator) pekar på
      // något okänt utanför: ägd lagring under platsen.
      // STN-71: en inre lista i en nästlad initializer_list. Dess array är en
      // temporär hos anroparen som lever och dör med den yttre: ägd lagring
      // under platsen, som elementen i en vector<vector<int>>.
      if (types_.initializerList(t)) {
        out.push_back({opened(p.place), p.exclusive, -1});
        continue;
      }
      bool other = false;
      std::vector<PlaceRef> fields;
      const FieldDecl* last = p.place.path.empty() ? nullptr : p.place.path.back();
      if (t->isPointerType() && last != nullptr && types_.owning(last)) {
        // STN-106: ett ägande fält pekar på lagring som objektet äger.
        out.push_back({opened(p.place), p.exclusive, -1});
        continue;
      }
      if (t->isPointerType() && last != nullptr) {
        // Ett pekarfält i en parameter eller *this pekar på det den håller
        // (som för en värdeparameter): en skrivning genom det är en skrivning
        // genom parametern, och aliasregeln vid anropet ser den (G3).
        // Annars: sin egen rot (som en referensmedlem).
        bool writable = !t->getPointeeType().isConstQualified();
        if (Root h = holderRoot(p.place); !(h == kOutside))
          fields.push_back({{h, {nullptr}}, p.exclusive && writable, -1});
        else
          fields.push_back({{rootOf(last, Root::referent), {}}, p.exclusive, -1});
      } else {
        fields = referenceMembers(t, other);
      }
      out.insert(out.end(), fields.begin(), fields.end());
      // Annat lånebärande innehåll pekar på något okänt utanför, inte på
      // lagring som objektet äger (h.list kan peka på en parameter).
      if (other) out.push_back({{holderRoot(p.place), {nullptr}}, p.exclusive, -1});
      else if (fields.empty()) out.push_back({opened(p.place), p.exclusive, -1});
      continue;
    }
    // STN-172: en constexpr-pekare till en strängliteral håller ett
    // lån av statiskt minne som aldrig ändras.
    if (const auto* vd = dyn_cast_or_null<VarDecl>(p.place.root.decl);
        p.place.root.kind == Root::staticStorage && p.place.path.empty() && vd != nullptr &&
        staticStringConstant(*vd)) {
      out.push_back({{rootOf(vd, Root::staticStorage), {nullptr}}, false, -1});
      continue;
    }
    // STN-22: a constant whose addresses all point into string literals
    // (`constexpr std::string_view name = "pork";`, also an element or a
    // field of one) holds a loan of static storage that never changes.
    if (const auto* vd = dyn_cast_or_null<VarDecl>(p.place.root.decl);
        p.place.root.kind == Root::staticStorage && vd != nullptr && literalViewConstant(*vd)) {
      out.push_back({{rootOf(vd, Root::staticStorage), {nullptr}}, false, -1});
      continue;
    }
    // a constexpr object with static storage of a class without
    // data (the closure std::views::reverse) holds no loans.
    if (const auto* vd = dyn_cast_or_null<VarDecl>(p.place.root.decl);
        p.place.root.kind == Root::staticStorage && vd != nullptr && vd->isConstexpr()) {
      const CXXRecordDecl* rd = vd->getType()->getAsCXXRecordDecl();
      if (rd != nullptr && rd->hasDefinition() && rd->isEmpty()) continue;
    }
    // [expr.typeid]: a std::type_info lives until the program ends, and
    // what it holds (the name) is static and never changes.
    if (p.place.root.kind == Root::staticStorage && isa_and_nonnull<CXXTypeidExpr>(p.place.root.stmt)) {
      out.push_back({{p.place.root, {nullptr}}, false, -1});
      continue;
    }
    // A variable with static storage whose value holds some other address
    // (into a buffer, a table): what is behind it may change (STN-22).
    if (const auto* vd = dyn_cast_or_null<VarDecl>(p.place.root.decl);
        p.place.root.kind == Root::staticStorage && vd != nullptr) {
      fail(e, "variable '" + vd->getQualifiedNameAsString() +
                  "' with static storage holds an address that does not point into a string literal (STN-22)");
      continue;
    }
    unsupported(e, "a stored loan-bearing value");
  }
  return out;
}

// Målen för referensmedlemmarna i en klass (även i baser och värdefält).
// `other`: klassen bär lån på annat sätt (pekare, iterator).
std::vector<PlaceRef> LoanChecker::referenceMembers(QualType t, bool& other) {
  std::vector<PlaceRef> out;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || isGslPointer(rd) || isGslOwner(rd)) {
    other = other || types_.loanBearing(t);
    return out;
  }
  rd = rd->getDefinition();
  for (const CXXBaseSpecifier& b : rd->bases()) {
    std::vector<PlaceRef> got = referenceMembers(b.getType(), other);
    out.insert(out.end(), got.begin(), got.end());
  }
  for (const FieldDecl* f : rd->fields()) {
    QualType ft = f->getType();
    if (loanField(f)) {
      other = true;  // STN-158: det objektet håller
    } else if (ft->isReferenceType()) {
      out.push_back({{rootOf(f, Root::referent), {}}, !ft->getPointeeType().isConstQualified(), -1});
    } else if (ft->isPointerType()) {
      out.push_back({{rootOf(f, Root::referent), {}}, !ft->getPointeeType().isConstQualified(), -1});
    } else if (types_.loanBearing(ft)) {
      std::vector<PlaceRef> got = referenceMembers(ft, other);
      out.insert(out.end(), got.begin(), got.end());
    }
  }
  return out;
}

// an own exception class whose fields bear no loans; its <stdexcept>
// base copies the message. What the constructor reads is checked at the
// call (the constructor is a Stone function of its own).
bool LoanChecker::ownExceptionWithoutLoans(const Expr* op) {
  const auto* ce = dyn_cast<CXXConstructExpr>(op);
  if (ce == nullptr || !ownException(ce->getConstructor()->getParent())) return false;
  bool loans = false;
  forOwnClasses(ce->getConstructor()->getParent(), [&](const CXXRecordDecl& c) {
    for (const FieldDecl* f : c.fields()) loans = loans || f->getType()->isReferenceType() || types_.loanBearing(f->getType());
  });
  return !loans;
}

bool LoanChecker::stdExceptionFromMessage(const Expr* op) {
  static const std::set<std::string> types = {
      "std::logic_error",  "std::domain_error", "std::invalid_argument", "std::length_error",
      "std::out_of_range", "std::runtime_error", "std::range_error",     "std::overflow_error",
      "std::underflow_error"};
  const auto* ce = dyn_cast<CXXConstructExpr>(op);
  if (ce == nullptr || ce->getNumArgs() != 1) return false;
  const CXXRecordDecl* rd = ce->getConstructor()->getParent();
  if (!types.contains(rd->getQualifiedNameAsString()) ||
      !rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation()))
    return false;
  QualType param = ce->getConstructor()->getParamDecl(0)->getType().getNonReferenceType();
  if (param->isPointerType()) return isa<StringLiteral>(ce->getArg(0)->IgnoreParenImpCasts());
  const CXXRecordDecl* str = param->getAsCXXRecordDecl();
  return str != nullptr && inStd(*str) && str->getName() == "basic_string";
}

// Det ett lånebärande värde pekar på (lånen värdet håller).
std::vector<PlaceRef> LoanChecker::values(const Expr* e, const State& s) {
  e = strip(e);
  if (const auto* c = dyn_cast<ImplicitCastExpr>(e)) {
    switch (c->getCastKind()) {
      case CK_LValueToRValue: return heldBy(c->getSubExpr(), s);
      case CK_ArrayToPointerDecay: {
        std::vector<PlaceRef> out = places(c->getSubExpr(), s);
        for (PlaceRef& r : out) r.place = opened(r.place), r.loan = -1;
        return out;
      }
      case CK_NullToPointer: case CK_FunctionToPointerDecay: case CK_IntegralToPointer:
        return {};
      default:
        unsupported(e, "a cast");
        return {};
    }
  }
  if (e->isGLValue() && !e->getType()->isReferenceType() && types_.loanBearing(e->getType()))
    return heldBy(e, s);
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_AddrOf)
    return places(u->getSubExpr(), s);
  if (const auto* t = dyn_cast<CXXThisExpr>(e)) {
    bool exclusive = !t->getType()->getPointeeType().isConstQualified();
    return {{{rootOf(&fd_, Root::self), {}}, exclusive}};
  }
  if (const auto* t = dyn_cast<MaterializeTemporaryExpr>(e)) return values(t->getSubExpr(), s);
  if (const auto* il = dyn_cast<CXXStdInitializerListExpr>(e)) {  // pekar på den temporära arrayen
    std::vector<PlaceRef> out = places(il->getSubExpr(), s);
    for (PlaceRef& r : out) r.place = opened(r.place), r.loan = -1;
    return out;
  }
  // Give the scalar a place inside its unique owner. Pointer copies and
  // reference bindings then use the ordinary loan IDs and origins.
  if (ownership_.acquire(e) && ownership_.produces()) return {};
  if (ownership_.acquire(e))
    return {{{rootOf(ownership_.owner(), Root::object), {nullptr}}, false}};
  // STN-244: a fresh scalar given straight to a consumer borrows nothing.
  if (isa<CXXNewExpr>(e) && ownership_.checked(e)) return {};
  // The field proof tracks this allocation through a temporary until
  // installation. Fresh storage has no loan on a pre-existing object.
  if (isa<CXXNewExpr>(e) && types_.owningFields().transitions(&fd_) &&
      types_.owningFields().sanctioned(e)) return {};
  if (const auto* c = dyn_cast<CallExpr>(e)) return callResult(c, s);
  if (const auto* c = dyn_cast<CXXConstructExpr>(e)) return constructResult(c, s);
  if (const auto* l = dyn_cast<InitListExpr>(e)) {
    std::vector<PlaceRef> out;
    for (const Expr* i : l->inits()) {
      // STN-158: ett glvalue i listan binds till ett referensfält (ett fält
      // som är ett värde initieras av ett prvalue: kopia, lvalue-till-rvalue),
      // också när det refererade bär lån.
      if (i->isGLValue()) {
        std::vector<PlaceRef> got = places(i, s);
        out.insert(out.end(), got.begin(), got.end());
        continue;
      }
      collectInit(i, out, s);
    }
    return out;
  }
  if (const auto* l = dyn_cast<LambdaExpr>(e)) {
    std::vector<PlaceRef> out;
    auto init = l->capture_init_begin();
    for (const LambdaCapture& capture : l->captures()) {
      const auto* i = *init++;
      if (!i) continue;
      collectInit(i, out, s);
      // A reference to a view observes subsequent assignments to the
      // view object. Keep that identity even across callable erasure.
      if (!guards_.empty() && capture.getCaptureKind() == LCK_ByRef &&
          i->isGLValue() && types_.loanBearing(i->getType())) {
        auto refs = places(i, s);
        out.insert(out.end(), refs.begin(), refs.end());
      }
    }
    return out;
  }
  if (isa<CXXThrowExpr>(e)) return {};  // STN-220, as in places()
  if (const auto* c = dyn_cast<AbstractConditionalOperator>(e)) {
    std::vector<PlaceRef> out = values(c->getTrueExpr(), s);
    for (const PlaceRef& r : values(c->getFalseExpr(), s)) out.push_back(r);
    return out;
  }
  // STN-75: range-for över en inbyggd array räknar ut slutet som
  // `__range + N`. Pekaren pekar in i samma lagring som `__range`. Bara för
  // kompilatorns egna loopvariabler, inte för pekararitmetik i koden.
  if (const auto* b = dyn_cast<BinaryOperator>(e);
      b != nullptr && (b->getOpcode() == BO_Add || b->getOpcode() == BO_Sub) && b->getType()->isPointerType()) {
    const Expr* pointer = b->getLHS()->getType()->isPointerType() ? b->getLHS() : b->getRHS();
    const Expr* offset = pointer == b->getLHS() ? b->getRHS() : b->getLHS();
    const auto* dr = dyn_cast<DeclRefExpr>(strip(pointer));
    if (const auto* c = dyn_cast<ImplicitCastExpr>(strip(pointer)); dr == nullptr && c != nullptr)
      dr = dyn_cast<DeclRefExpr>(strip(c->getSubExpr()));
    const auto* vd = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (vd != nullptr && vd->isImplicit() && offset->getType()->isIntegerType()) return values(pointer, s);
    // STN-39: `it + n` på en std-behållares iterator som är en pekare
    // (std::array): samma lån som it, som operator+ på en iteratorklass.
    if (isStdIteratorPointer(pointer->getType()) && offset->getType()->isIntegerType()) return values(pointer, s);
    // STN-39: slutpekaren x.data() + x.size() lånar x
    // som x.data(). Formen (samma x, bara som intervall eller i ==, !=, -)
    // prövar LocalCheck.
    if (endPointer(b)) return values(pointer, s);
    // STN-191: `a + k` in an owned array (LocalCheck permits only the
    // forms that stay inside it): the same loan as `a`.
    if (array_positions::position(b, fd_.getASTContext())) return values(pointer, s);
    // STN-173: `data_ + n` på en vytyps eget pekarfält (LocalCheck
    // godtar det bara i S-medlemmar): samma lån som fältet.
    if (const auto* m = dyn_cast<MemberExpr>(strip(pointer));
        m != nullptr && isa<FieldDecl>(m->getMemberDecl()) && isa<CXXThisExpr>(strip(m->getBase())) &&
        offset->getType()->isIntegerType())
      return values(pointer, s);
  }
  if (isa<CXXNullPtrLiteralExpr, IntegerLiteral, GNUNullExpr>(e)) return {};
  // T() / {} för en pekare: en nollpekare (`reset(pointer p = pointer())`).
  // Ett värdeinitierat aggregat eller en array (`int* v[2]` i `{}`) har
  // bara nollpekare: inga lån.
  if (isa<CXXScalarValueInitExpr>(e) && e->getType()->isPointerType()) return {};
  if (isa<ImplicitValueInitExpr>(e)) return {};
  if (isa<SourceLocExpr, StringLiteral, PredefinedExpr>(e)) return {{{rootOf(e, Root::staticStorage), {}}, false}};
  // STN-29: `std::format("n = {}", n)`. Formatsträngen är en
  // konstant std::format_string från en literal; den lånar bara literalen.
  if (formatStringFromLiteral(e)) return {{{rootOf(e, Root::staticStorage), {}}, false}};
  if (!types_.loanBearing(e->getType())) return {};
  unsupported(e, "a loan-bearing value");
  return {};
}

// Initierare av ett fält/en fångst: referens = lån av platsen, lånebärande
// värde = dess lån, annars inget.
// lånen i klammerlistan för en lokal av listans egen typ, som
// values() ger dem, märkta med fältet (fältvägen i nästlade listor) där de
// hamnar. Bara en vanlig klass utan baser där listan har ett element per
// fält; annars omärkta (hela objektet).
std::vector<PlaceRef> LoanChecker::slottedList(const InitListExpr* l, const State& s) {
  const auto* rd = l->getType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || rd->isUnion() || rd->getNumBases() != 0 || l->hasArrayFiller() ||
      static_cast<std::size_t>(std::distance(rd->field_begin(), rd->field_end())) != l->getNumInits())
    return values(l, s);
  std::vector<PlaceRef> out;
  unsigned i = 0;
  for (const FieldDecl* f : rd->fields()) {
    const Expr* init = l->getInit(i++);
    std::vector<PlaceRef> got;
    const auto* inner = dyn_cast<InitListExpr>(init->IgnoreParens());
    if (inner != nullptr && !f->getType()->isReferenceType() &&
        fd_.getASTContext().hasSameUnqualifiedType(inner->getType(), f->getType())) {
      got = slottedList(inner, s);
    } else if (init->isGLValue()) {  // som i values(): ett referensfält
      got = places(init, s);
    } else {
      collectInit(init, got, s);
    }
    for (PlaceRef& r : got) r.slot.insert(r.slot.begin(), f);
    out.insert(out.end(), got.begin(), got.end());
  }
  return out;
}

void LoanChecker::collectInit(const Expr* i, std::vector<PlaceRef>& out, const State& s) {
  std::vector<PlaceRef> got;
  if (i->isGLValue() && !types_.loanBearing(i->getType()))
    got = places(i, s);  // referensfångst / referensfält
  else if (types_.loanBearing(i->getType()))
    got = values(i, s);
  out.insert(out.end(), got.begin(), got.end());
}

// STN-86: två element i samma ägda array med olika konstanta index är skilda
// objekt (`write_pair(values[0], values[1])`). Platserna har bara [*], så det
// avgörs på uttrycken: samma form (samma fält, lika många index, samma
// variabel eller *this) och på någon nivå två heltalskonstanta index som
// skiljer sig. Ett index utanför arrayen är UB som Silver ska fånga, inte
// lånemodellen. Allt annat (ett variabelt index, en referens, std::array) är
// samma plats.
// std::swap of two lvalues of a trivially copyable (non-class or
// trivially copyable class) type: a swap with itself is defined.
bool LoanChecker::selfSwapDefined(const FunctionDecl* fd, const Stmt* call, const Expr* a, const Expr* b) const {
  if (fd == nullptr || !sm_.isInSystemHeader(fd->getLocation()) || fd->getQualifiedNameAsString() != "std::swap")
    return false;
  const auto* c = dyn_cast<CallExpr>(call);
  if (c == nullptr || c->getNumArgs() != 2 || a == nullptr || b == nullptr) return false;
  QualType ta = a->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
  QualType tb = b->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
  return ta == tb && !ta->isArrayType() && ta.isTriviallyCopyableType(fd->getASTContext());
}

// a trivial copy or move assignment (implicit or `= default`, with
// trivial members) copies the object representation, so `a = a` leaves the
// object unchanged, as `x = x` does for an int. It reads the argument's
// representation, never what it points to, so a view field (a std::span)
// copied in an implicit operator= is no alias of its own elements either.
// A user-provided or non-trivial operator= is still checked:
// self-assignment is a classic bug there.
bool LoanChecker::selfAssignDefined(const FunctionDecl* fd) {
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(fd);
  return md != nullptr && (md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator()) && md->isTrivial();
}

bool LoanChecker::distinctElements(const Expr* a, const Expr* b) const {
  const ASTContext& ctx = fd_.getASTContext();
  bool differ = false;
  for (;;) {
    a = a->IgnoreParenImpCasts();
    b = b->IgnoreParenImpCasts();
    const auto* sa = dyn_cast<ArraySubscriptExpr>(a);
    const auto* sb = dyn_cast<ArraySubscriptExpr>(b);
    if (sa != nullptr && sb != nullptr) {
      const Expr* ba = sa->getBase()->IgnoreParenImpCasts();
      const Expr* bb = sb->getBase()->IgnoreParenImpCasts();
      if (!ba->getType()->isConstantArrayType() || !bb->getType()->isConstantArrayType()) return false;
      Expr::EvalResult ia, ib;
      if (sa->getIdx()->EvaluateAsInt(ia, ctx) && sb->getIdx()->EvaluateAsInt(ib, ctx) &&
          !llvm::APSInt::isSameValue(ia.Val.getInt(), ib.Val.getInt()))
        differ = true;
      a = ba;
      b = bb;
      continue;
    }
    if (sa != nullptr || sb != nullptr) return false;
    const auto* ma = dyn_cast<MemberExpr>(a);
    const auto* mb = dyn_cast<MemberExpr>(b);
    if (ma != nullptr && mb != nullptr) {
      if (ma->getMemberDecl() != mb->getMemberDecl() || !isa<FieldDecl>(ma->getMemberDecl())) return false;
      a = ma->getBase();
      b = mb->getBase();
      if ((ma->isArrow() || mb->isArrow()) &&
          !(isa<CXXThisExpr>(a->IgnoreParenImpCasts()) && isa<CXXThisExpr>(b->IgnoreParenImpCasts())))
        return false;
      continue;
    }
    if (ma != nullptr || mb != nullptr) return false;
    if (isa<CXXThisExpr>(a) && isa<CXXThisExpr>(b)) return differ;
    const auto* da = dyn_cast<DeclRefExpr>(a);
    const auto* db = dyn_cast<DeclRefExpr>(b);
    return da != nullptr && db != nullptr && da->getDecl() == db->getDecl() && isa<VarDecl>(da->getDecl()) && differ;
  }
}

// Parametertypen för argument i: som deklarerad, utom en forwarding-referens
// (U&&) i en std-konstruktor som instansierats som `T&` med T aritmetisk
// eller enum, i en klass som inte håller lån (pair<int, int>, inte
// reference_wrapper<int>): konstruktorn kopierar bara värdet och når ingen
// användarkod, så det är en läsning (`const T&`, STN-25). Likaså när T är ett
// lånevärde av bara std-typer (string_view, en iterator) och klassen består av
// bara std-typer (pair<string_view, int>): konstruktorn kopierar vyn, och
// det vyn lånar följer med i resultatet (`constructResult`).
// std::make_pair och std::make_tuple bygger sitt resultat (returtypen) på
// samma sätt; med std::ref håller resultatet en referens, alltså lån.
QualType LoanChecker::paramType(const FunctionDecl* fd, unsigned i) {
  if (fd == nullptr || i >= fd->getNumParams()) return {};
  QualType t = fd->getParamDecl(i)->getType();
  const auto* ref = t->getAs<LValueReferenceType>();
  const auto* ctor = dyn_cast<CXXConstructorDecl>(fd);
  if (ref == nullptr || !inStd(*fd)) return t;
  bool maker = ctor == nullptr && (fd->getQualifiedNameAsString() == "std::make_pair" ||
                                   fd->getQualifiedNameAsString() == "std::make_tuple");
  if (ctor == nullptr && !maker) return t;
  QualType built = ctor != nullptr ? fd->getASTContext().getCanonicalTagType(ctor->getParent())
                                   : fd->getReturnType().getCanonicalType();
  QualType pointee = ref->getPointeeType();
  if (pointee.isConstQualified() || pointee.isVolatileQualified()) return t;
  bool scalar = (pointee->isArithmeticType() || pointee->isEnumeralType()) && !types_.loanBearing(built);
  bool view = types_.loanBearing(pointee) && stdOnly(pointee) && stdOnly(built);
  if (!scalar && !view) return t;
  const FunctionDecl* pattern = fd->getTemplateInstantiationPattern();
  if (pattern == nullptr || pattern->getNumParams() == 0) return t;
  // Ett parameterpaket (`tuple(UTypes&&...)`) är mönstrets sista parameter.
  const ParmVarDecl* pp = nullptr;
  if (i < pattern->getNumParams() && !pattern->getParamDecl(i)->isParameterPack()) pp = pattern->getParamDecl(i);
  else if (const ParmVarDecl* last = pattern->getParamDecl(pattern->getNumParams() - 1); last->isParameterPack() &&
           i + 1 >= pattern->getNumParams())
    pp = last;
  if (pp == nullptr) return t;
  QualType pt = pp->getType();
  if (const auto* pe = pt->getAs<PackExpansionType>()) pt = pe->getPattern();
  const auto* rr = pt->getAs<RValueReferenceType>();
  if (rr == nullptr || rr->getPointeeType().hasQualifiers() ||
      rr->getPointeeType()->getAs<TemplateTypeParmType>() == nullptr)
    return t;
  ASTContext& ctx = fd->getASTContext();
  return ctx.getLValueReferenceType(pointee.withConst());
}

std::vector<LoanChecker::Operand> LoanChecker::operands(const CallExpr* c, const FunctionDecl* fd) {
  std::vector<Operand> out;
  unsigned first = 0;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) {
    if (!formatStateOutsideProgram(mc) && !streamStateOutsideProgram(mc)) out.push_back({mc->getImplicitObjectArgument(), {}, true});
  } else if (isa_and_nonnull<CXXMethodDecl>(fd) && cast<CXXMethodDecl>(fd)->isExplicitObjectMemberFunction()) {
    // LC1 (granskning 2026-12-04): `this E& self` är parameter 0 och
    // objektet argument 0: argument och parametrar i samma ordning.
  } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c);
             oc != nullptr && isa_and_nonnull<CXXMethodDecl>(fd) && objectMember(cast<CXXMethodDecl>(fd))) {
    // En niebloid är en fri funktion: objektet saknar tillstånd. STN-170:
    // strömmen i `std::cout << 1` är ingen plats i programmets data.
    if (niebloid(*fd).empty() && !streamOutsideProgram(oc)) out.push_back({streamOperand(oc), {}, true});
    first = 1;
  } else if (oc != nullptr && isa_and_nonnull<CXXMethodDecl>(fd) && cast<CXXMethodDecl>(fd)->isStatic()) {
    // STN-164: C++23 statisk medlemsoperator (`static operator()`,
    // `static operator[]`): argument 0 är objektet, som inte är en parameter
    // (det utvärderas som en egen CFG-nod).
    first = 1;
  }
  for (unsigned i = first; i < c->getNumArgs(); ++i) {
    unsigned p = i - first;
    // STN-170: formatsträngen är en konstant som bara lånar en literal:
    // inga lån av programmets data, inget som kan vara tomt.
    if (formatStringFromLiteral(withoutConversions(c->getArg(i)))) continue;
    // STN-170, STN-171: `std::cout << a`, `std::cin >> x`, getline(in, s):
    // strömmen (eller kedjan till vänster) är ingen plats i programmets
    // data; LocalCheck har prövat hela satsen. En lokal ström är en plats
    // som anropet ändrar (lån in i den, `view()` på trust-vägen, dör).
    if (i == 0 && streamOutsideProgram(c)) continue;
    // STN-170: `std::println(stderr, ...)`: strömmen är ingen plats i
    // programmets data (LocalCheck har prövat att den är stdout/stderr).
    // `std::println(std::cout, ...)`, `std::print(os, ...)` med en
    // std::ostream&-parameter: strömmen är ingen plats heller (som för `<<`).
    if (i == 0 && fd != nullptr &&
        (standardFile(c->getArg(0)) || !standardStream(c->getArg(0)).empty() ||
         !streamParameter(c->getArg(0)).empty()) &&
        sm_.isInSystemHeader(fd->getLocation()) &&
        (fd->getQualifiedNameAsString() == "std::print" || fd->getQualifiedNameAsString() == "std::println" ||
         fd->getQualifiedNameAsString() == "fmt::print" || fd->getQualifiedNameAsString() == "fmt::println" ||
         (fd->getIdentifier() != nullptr && fd->getName() == "fprintf" && standardFile(c->getArg(0)))))
      continue;
    // std::cout, std::cerr, std::clog or std::cin for a stream
    // parameter is no place in the program's data either.
    if (fd != nullptr && !sm_.isInSystemHeader(fd->getLocation()) && p < fd->getNumParams() &&
        (isOutputStreamRef(fd->getParamDecl(p)->getType()) || isInputStreamRef(fd->getParamDecl(p)->getType())) &&
        (!standardStream(c->getArg(i)).empty() || inputStream(c->getArg(i)) == "std::cin"))
      continue;
    out.push_back({i == 0 ? streamOperand(c) : c->getArg(i), paramType(fd, p), false});
  }
  return out;
}

bool LoanChecker::localStreamCall(const Expr* e) {
  const auto* c = dyn_cast<CallExpr>(e);
  const FunctionDecl* fd = c != nullptr ? c->getDirectCallee() : nullptr;
  // STN-230: str(value) on a local string stream copies (or moves) the
  // string into the buffer ([stringbuf.members]).
  if (const auto* mc = dyn_cast_or_null<CXXMemberCallExpr>(c);
      mc != nullptr && fd != nullptr && inSystem(*fd) && fd->getNameAsString() == "str" && mc->getNumArgs() == 1)
    return !localAnyStream(mc->getImplicitObjectArgument()).empty();
  if (fd == nullptr || c->getNumArgs() < 2 || !inSystem(*fd)) return false;
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(c);
  bool step = oc != nullptr && (oc->getOperator() == OO_LessLess || oc->getOperator() == OO_GreaterGreater);
  if (!step && fd->getQualifiedNameAsString() != "std::getline") return false;
  return !localAnyStream(streamChainRoot(c->getArg(0))).empty();
}

// STN-170, STN-171: i ett steg av `f << a << b` eller `in >> a >> b` över
// en lokal ström är vänsterledet strömmen själv (varje steg returnerar
// sin vänstra operand), inte ett lån ur det inre anropet.
const Expr* LoanChecker::streamOperand(const CallExpr* c) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(c);
  if (oc == nullptr || oc->getNumArgs() != 2) return c->getArg(0);
  const Expr* root = streamChainRoot(oc->getArg(0));
  return localAnyStream(root).empty() ? c->getArg(0) : root;
}

// Platserna en referensoperand betecknar (objektet via pekare: this, p->).
std::vector<PlaceRef> LoanChecker::operandPlaces(const Operand& o, const State& s) {
  if (o.object && o.e->getType()->isPointerType()) return values(o.e, s);
  return places(o.e, s);
}

bool LoanChecker::byReference(const Operand& o) const {
  return o.object || (!o.param.isNull() && o.param->isReferenceType()) ||
         (o.param.isNull() && o.e->isGLValue());
}

// Typen på det operanden betecknar: objektet bakom pekaren för `p->f()`.
QualType LoanChecker::operandType(const Operand& o) {
  return o.object && o.e->getType()->isPointerType() ? o.e->getType()->getPointeeType() : o.e->getType();
}

// En std-klass som varken är [[gsl::Owner]] eller [[gsl::Pointer]]
// och bär lån bara genom sina egna fält, inte genom mallargumenten
// (std::basic_ostringstream<char>, std::basic_stringbuf<char>) och har en
// egen destruktor: fälten pekar in i lagring som objektet äger.
bool LoanChecker::internalStorage(QualType t) {
  const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || !library::inStdNamespace(*rd) || isGslPointer(rd) || isGslOwner(rd)) return false;
  // En ägare frigör lagringen i sin destruktor; en vy (std::initializer_list,
  // STN-71) har en trivial destruktor och äger inget.
  if (!rd->hasDefinition() || rd->getDefinition()->hasTrivialDestructor()) return false;
  if (!types_.loanBearing(t.getNonReferenceType())) return false;
  if (const auto* sp = dyn_cast<ClassTemplateSpecializationDecl>(rd))
    for (QualType a : typeArguments(*sp))
      if (types_.loanBearing(a)) return false;
  return true;
}

// En typ som själv är en vy (pekare, gsl::Pointer): det den lånar är det den
// håller. Annat lånebärande (en behållare av vyer, en egen klass med ett
// vyfält) har också egen lagring som ett resultat kan peka in i.
bool LoanChecker::viewLike(QualType t) {
  t = t.getNonReferenceType().getCanonicalType();
  if (t->isPointerType()) return true;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  return rd != nullptr && isGslPointer(rd);
}

// Har typen egen lagring som ett resultat kan peka in i: en ägare
// (gsl::Owner) eller en egen klass. Vyer (pekare, gsl::Pointer,
// initializer_list) och std-klasser som pair lånar bara det de håller.
bool LoanChecker::ownsStorage(QualType t) {
  const CXXRecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  return rd != nullptr && (isGslOwner(rd) || !inStd(*rd));
}

// Platserna ett resultat utan sammanfattning lånar i p: opened(p). LC6
// (granskning 2026-12-04): i en egen klass med fält också ett mättat lån,
// vilket fält som helst på vilket djup som helst, så att en ändring av
// `h.names` dödar det. Bara som tillägg: en skrivning genom en mättad plats
// ogiltigförklarar mindre (invalidates), så den vanliga finns kvar.
std::vector<Place> LoanChecker::openedIn(const Place& p, QualType t, bool nested) {
  std::vector<Place> out{opened(p, nested)};
  widen(out.front());
  const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
  if (rd != nullptr && out.front().extra < kMaxExtra && rd->hasDefinition() && hasParts(rd->getDefinition()) &&
      !inStd(*rd)) {
    Place deep = out.front();
    deep.extra = kMaxExtra;
    out.push_back(std::move(deep));
  }
  return out;
}

bool LoanChecker::hasParts(const CXXRecordDecl* rd) {
  auto [it, fresh] = ctx_.hasParts.try_emplace(rd, false);
  if (fresh) it->second = !rd->field_empty() || rd->getNumBases() > 0;
  return it->second;
}

// Objektet i anropet är en behållare eller annan ägare (gsl::Owner).
bool LoanChecker::ownerOperand(const Operand& o) {
  if (!o.object) return false;
  const CXXRecordDecl* rd = operandType(o).getNonReferenceType()->getAsCXXRecordDecl();
  return rd != nullptr && isGslOwner(rd);
}

// STN-154: skriver lambdans anropsoperator (varje instans) något utanför
// closure-objektet, alltså det den fångar med referens? Utan sammanfattning: ja.
bool LoanChecker::lambdaWritesCaptures(const CXXRecordDecl& rd) {
  std::vector<const FunctionDecl*> ops;
  if (const FunctionTemplateDecl* t = rd.getDependentLambdaCallOperator()) {
    for (const FunctionDecl* spec : t->specializations()) ops.push_back(spec);
  } else if (const CXXMethodDecl* op = rd.getLambdaCallOperator()) {
    ops.push_back(op);
  }
  if (ops.empty()) return true;
  for (const FunctionDecl* op : ops) {
    const Summary* sum = ownSummary(op);
    if (sum == nullptr || !sum->absoluteWrites.empty() || !sum->heldWrites.empty() || !sum->sharedWrites.empty())
      return true;
    for (const auto& [slot, path] : sum->writes)
      if (slot == 0) return true;
  }
  return false;
}

namespace {
// Does the call run exactly `fd`, whatever the object's dynamic type? Only
// a member call by qualified name (`b.Base::f()`), as the language says.
bool staticDispatch(const Expr* call) {
  const auto* mc = dyn_cast_or_null<CXXMemberCallExpr>(call);
  const auto* me = mc != nullptr ? dyn_cast<MemberExpr>(mc->getCallee()->IgnoreParens()) : nullptr;
  return me != nullptr && me->hasQualifier();
}
}  // namespace

// The summary of a called function, or nullptr (std, a virtual call, no body
// in the unit, recursion, or the model rejects it), and where it comes from.
LoanChecker::CalleeKnowledge LoanChecker::calleeKnowledge(const FunctionDecl* fd, const Expr* call) {
  CalleeKnowledge k;
  if (fd == nullptr) return k;
  if (library::usesLibraryLoanRules(*fd)) {
    k.source = CalleeSource::library;
    return k;
  }
  k.trusted = hasAnnotation(*fd, Annotation::trusted);
  if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && md->isVirtual() && !staticDispatch(call)) {
    k.source = CalleeSource::dispatched;
    return k;
  }
  // STN-258: a trusted function's declared effect, as a summary from
  // another unit would be.
  if (k.trusted)
    if (const Summary* d = ctx_.declared(*fd)) {
      k.source = CalleeSource::declared;
      k.summary = d;
      return k;
    }
  const FunctionDecl* def = fd->getDefinition();
  // STN-62: defined in another unit: its summary from there, if any.
  if (def == nullptr) {
    k.source = CalleeSource::imported;
    k.summary = ctx_.imported(*fd);
    return k;
  }
  if (!def->hasBody() || def->isTemplated()) return k;
  k.source = CalleeSource::analysed;
  k.summary = ctx_.summary(*def);
  return k;
}

// Operanden för plats `slot` (0 = objektet, i+1 = argument i), eller nullptr.
const LoanChecker::Operand* LoanChecker::operandFor(const std::vector<Operand>& ops, unsigned slot) {
  unsigned arg = 0;
  for (const Operand& o : ops) {
    if (o.object) {
      if (slot == 0) return &o;
      continue;
    }
    if (++arg == slot) return &o;
  }
  return nullptr;
}

bool LoanChecker::pointerLike(const Operand& o) const {
  if (o.object && o.e->getType()->isPointerType()) return false;  // *this via pekare: objektet
  QualType t = o.e->getType();
  if (t->isPointerType()) return true;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  return rd != nullptr && (isGslPointer(rd) || rd->isLambda());
}

std::vector<PlaceRef> LoanChecker::heldByOperand(const Operand& o, const State& s) {
  bool objectPointer = o.object && o.e->getType()->isPointerType();
  if (objectPointer) return heldIn(values(o.e, s), o.e->getType()->getPointeeType(), o.e, s);
  return o.e->isGLValue() ? heldBy(o.e, s) : values(o.e, s);
}

// En väg relativt en plats i sammanfattningen, hos anroparen.
// `viaHeld`: vägen går genom det operanden pekar på, inte operanden själv.
std::vector<PlaceRef> LoanChecker::mapSlot(const std::vector<Operand>& ops, unsigned slot, const Path& path, const State& s,
                              bool* viaHeld) {
  const Operand* o = operandFor(ops, slot);
  if (o == nullptr) return {};
  std::vector<PlaceRef> base;
  auto rest = path.begin();
  bool held = !path.empty() && path.front() == nullptr &&
              (pointerLike(*o) || (!byReference(*o) && operandLoanBearing(*o)));
  if (viaHeld != nullptr) *viaHeld = held;
  if (held) {
    base = heldByOperand(*o, s);
    ++rest;
  } else if (byReference(*o)) {
    base = operandPlaces(*o, s);
  }
  for (PlaceRef& b : base) {
    if (rest != path.end()) b.loan = -1;
    b.place.path.insert(b.place.path.end(), rest, path.end());
    widen(b.place);
  }
  return base;
}

// Ett lån i sammanfattningen (slot >= 0), hos anroparen. `held`: det
// operanden håller, sedan resten av vägen.
std::vector<PlaceRef> LoanChecker::mapRet(const std::vector<Operand>& ops, const Summary::Ret& r, const State& s) {
  if (!r.held) return mapSlot(ops, static_cast<unsigned>(r.slot), r.place.path, s);
  const Operand* o = operandFor(ops, static_cast<unsigned>(r.slot));
  if (o == nullptr) return {};
  std::vector<PlaceRef> base = heldByOperand(*o, s);
  for (PlaceRef& b : base) {
    if (r.place.path.size() > 1) b.loan = -1;
    b.place.path.insert(b.place.path.end(), r.place.path.begin() + 1, r.place.path.end());
    widen(b.place);
  }
  return base;
}

// Samma anrop frågas många gånger inom en fråga: i `out << a << b << c` är
// objektet i varje led nästa anrop, och varje led läser sin operand på flera
// sätt (platser, lån som hålls, värden). Utan minne blir det exponentiellt i
// kedjans längd. Inom en fråga ändras varken tillståndet eller lånen (bara
// fail()), så svaret för (anrop, tillstånd) är detsamma; minnet töms när en
// ny fråga börjar.
std::vector<PlaceRef> LoanChecker::callResult(const CallExpr* c, const State& s) {
  if (callDepth_ == 0) callMemo_.clear();
  auto key = std::pair(c, &s);
  if (auto it = callMemo_.find(key); it != callMemo_.end()) return it->second;
  // Skydd mot samma slags cykel som i heldIn (json, 2026-12-04): ett anrop
  // som frågar efter sitt eget resultat. Okänt = inte godtaget, aldrig en
  // gissning.
  if (!callsInProgress_.insert(key).second) {
    unsupported(c, "a call whose result depends on itself");
    return {};
  }
  ++callDepth_;
  std::vector<PlaceRef> out = callResultUncached(c, s);
  --callDepth_;
  callsInProgress_.erase(key);
  // Samma ställe kan nås genom flera operander (objektet och ett argument
  // som pekar in i det): en gång räcker, annars växer svaret i varje led.
  std::set<std::tuple<Place, bool, int, std::vector<const FieldDecl*>>> seen;
  std::vector<PlaceRef> unique;
  for (const PlaceRef& r : out)
    if (seen.emplace(r.place, r.exclusive, r.loan, r.slot).second) unique.push_back(r);
  out = std::move(unique);
  callMemo_.emplace(key, out);
  return out;
}

// std code that constructs a T from forwarded arguments
// (std::make_unique<T>, emplace_back, optional(in_place, ...)) reaches,
// through its instantiated bodies, one construction of T whose n
// arguments are all std::forward(...): `::new (p) T(std::forward<Args>(
// args)...)`. An argument that initializes a by-value parameter of T's
// constructor there, or (parenthesized aggregate initialization) a field
// of T, whose type cannot carry a loan is copied: what is built cannot
// borrow it. Of `args` (the n arguments, in order), those that are copied.
// Nothing when no such construction, or more than one constructor, is
// found.
std::set<const Expr*> LoanChecker::copiedIntoBuilt(const FunctionDecl* fd, QualType t, const std::vector<const Expr*>& args) {
  std::set<const Expr*> out;
  if (fd == nullptr || t.isNull() || args.empty() || !inStd(*fd)) return out;
  const unsigned n = static_cast<unsigned>(args.size());
  t = t.getCanonicalType().getUnqualifiedType();
  // std::forward<A>(x) with A the type of the call's argument i (the
  // forwarded pack, not a move of an element when the storage grows).
  auto bare = [](QualType q) { return q.getNonReferenceType().getCanonicalType().getUnqualifiedType(); };
  auto forwardedAt = [&](const Expr* a, unsigned i) {
    const auto* call = dyn_cast<CallExpr>(a->IgnoreImplicit());
    const FunctionDecl* f = call != nullptr ? call->getDirectCallee() : nullptr;
    return f != nullptr && inStd(*f) && f->getNameAsString() == "forward" &&
           bare(call->getType()) == bare(args[i]->getType());
  };
  auto allForwarded = [&](auto first, auto last) {
    unsigned i = 0;
    for (auto it = first; it != last; ++it, ++i)
      if (!forwardedAt(*it, i)) return false;
    return true;
  };
  std::vector<const Expr*> found;
  std::set<const FunctionDecl*> seen;
  std::function<void(const FunctionDecl*, int)> visit;
  std::function<void(const Stmt*, int)> walk = [&](const Stmt* x, int depth) {
    if (x == nullptr) return;
    if (const auto* ce = dyn_cast<CXXConstructExpr>(x)) {
      if (ce->getType().getCanonicalType().getUnqualifiedType() == t && ce->getNumArgs() == n &&
          allForwarded(ce->arg_begin(), ce->arg_end()))
        found.push_back(ce);
      visit(ce->getConstructor(), depth + 1);
    }
    if (const auto* pl = dyn_cast<CXXParenListInitExpr>(x)) {
      auto inits = pl->getUserSpecifiedInitExprs();
      if (pl->getType().getCanonicalType().getUnqualifiedType() == t && inits.size() == n &&
          allForwarded(inits.begin(), inits.end()))
        found.push_back(pl);
    }
    if (const auto* call = dyn_cast<CallExpr>(x)) visit(call->getDirectCallee(), depth + 1);
    for (const Stmt* k : x->children()) walk(k, depth);
  };
  visit = [&](const FunctionDecl* f, int depth) {
    if (f == nullptr || depth > 10 || !inStd(*f) || !f->hasBody() || !seen.insert(f).second) return;
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(f)) {
      if (ctor->isInheritingConstructor()) visit(ctor->getInheritedConstructor().getConstructor(), depth + 1);
      for (const CXXCtorInitializer* init : ctor->inits()) walk(init->getInit(), depth);
    }
    walk(f->getBody(), depth);
  };
  visit(fd, 0);
  if (found.empty()) return out;
  // One constructor (or aggregate initialization) for all of them.
  for (const Expr* e : found) {
    const auto* a = dyn_cast<CXXConstructExpr>(e);
    const auto* b = dyn_cast<CXXConstructExpr>(found.front());
    if ((a == nullptr) != (b == nullptr)) return out;
    if (a != nullptr && a->getConstructor()->getCanonicalDecl() != b->getConstructor()->getCanonicalDecl()) return out;
  }
  auto copied = [&](QualType p) { return !p->isReferenceType() && !types_.loanBearing(p); };
  if (const auto* ce = dyn_cast<CXXConstructExpr>(found.front())) {
    const CXXConstructorDecl* ctor = ce->getConstructor();
    if (ctor->getNumParams() != n) return out;  // a parameter pack in T's constructor: not followed
    for (unsigned i = 0; i < n; ++i) {
      if (copied(ctor->getParamDecl(i)->getType())) out.insert(args[i]);
    }
  } else {
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || rd->getNumBases() != 0) return out;
    unsigned i = 0;
    for (const FieldDecl* f : rd->fields()) {
      if (i >= n) break;
      if (copied(f->getType())) out.insert(args[i]);
      ++i;
    }
  }
  return out;
}

// std::make_unique<T>(args...): the arguments copied into the T.
std::set<const Expr*> LoanChecker::copiedIntoMadeObject(const CallExpr* c, const FunctionDecl* fd) {
  if (fd == nullptr || !inStd(*fd) || fd->getNameAsString() != "make_unique") return {};
  const TemplateArgumentList* targs = fd->getTemplateSpecializationArgs();
  if (targs == nullptr || targs->size() == 0 || targs->get(0).getKind() != TemplateArgument::Type) return {};
  QualType t = targs->get(0).getAsType();
  if (t->isArrayType()) return {};
  std::vector<const Expr*> args(c->arg_begin(), c->arg_end());
  return copiedIntoBuilt(fd, t, args);
}

// STN-192: std::async copies the callable and every argument into the task
// in the calling thread ([futures.async]/3.1). The task borrows only what an
// argument that is itself a loan (std::cref, a span, a view, a pointer to
// const) borrows, and only to read it (LocalCheck): shared loans.
std::vector<PlaceRef> LoanChecker::asyncLoans(const std::vector<const Expr*>& args, const State& s) {
  std::vector<PlaceRef> out;
  for (const std::vector<PlaceRef>& p : taskParameters(args, s)) out.insert(out.end(), p.begin(), p.end());
  for (PlaceRef& r : sharedTaskLoans(args)) out.push_back(std::move(r));  // STN-237
  return out;
}

// STN-237: the T of every shared owner in a value of type t: its fields
// (also references, which a lambda's capture by reference is), bases,
// template arguments and array elements, and inside each T again.
void LoanChecker::sharedTypesIn(QualType t, std::set<const Type*>& out, std::set<const Type*>& seen) {
  if (t.isNull()) return;
  t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
  if (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) return sharedTypesIn(a->getElementType(), out, seen);
  if (!seen.insert(t.getTypePtr()).second) return;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return;
  rd = rd->getDefinition();
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd)) {
    const CXXRecordDecl* p = patternOf(rd);
    bool owner = (p->getName() == "shared_ptr" || p->getName() == "__shared_ptr" || p->getName() == "weak_ptr" ||
                  p->getName() == "__weak_ptr") &&
                 inStd(*p);
    for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
      if (a.getKind() == TemplateArgument::Type) {
        if (const CXXRecordDecl* e = a.getAsType()->getAsCXXRecordDecl();
            owner && &a == &spec->getTemplateArgs()[0] &&
            (e == nullptr || localcheck::selfLockingMutexOf(*e) == nullptr))  // STN-238: it locks
          out.insert(a.getAsType().getCanonicalType().getUnqualifiedType().getTypePtr());
        sharedTypesIn(a.getAsType(), out, seen);
      } else if (a.getKind() == TemplateArgument::Pack) {
        for (const TemplateArgument& q : a.pack_elements())
          if (q.getKind() == TemplateArgument::Type) sharedTypesIn(q.getAsType(), out, seen);
      }
    }
    if (inStd(*rd)) return;
  }
  for (const CXXBaseSpecifier& b : rd->bases()) sharedTypesIn(b.getType(), out, seen);
  for (const FieldDecl* f : rd->fields()) sharedTypesIn(f->getType(), out, seen);
}

std::vector<PlaceRef> LoanChecker::sharedTaskLoans(const std::vector<const Expr*>& args) {
  std::set<const Type*> types, seen;
  const FunctionDecl* task = nullptr;
  bool known = false;
  for (const Expr* a : args) {
    if (a == nullptr) continue;
    const Expr* e = a->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr()->IgnoreImplicit();
    if (!known) {
      if (const auto* le = dyn_cast<LambdaExpr>(e)) {
        task = le->getCallOperator();
        known = true;
      } else if (const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts())) {
        if (const auto* f = dyn_cast<FunctionDecl>(dr->getDecl())) {
          task = f->getDefinition() != nullptr ? f->getDefinition() : f;
          known = true;
          continue;
        }
      }
    }
    sharedTypesIn(a->getType(), types, seen);
  }
  std::vector<PlaceRef> out;
  if (types.empty()) return out;
  const Summary* sum = task != nullptr ? ownSummary(task) : nullptr;
  for (const Type* t : types) {
    bool writes = sum == nullptr || !sum->known;
    if (!writes)
      for (const Place& w : sum->sharedWrites)
        if (w.root.type == nullptr || w.root.type == t) writes = true;
    Place p;
    p.root.kind = Root::shared;
    p.root.type = t;
    out.push_back(PlaceRef{p, writes, -1});
  }
  return out;
}

// The loans of a task, one list per parameter of its function: an
// argument, or a capture by reference of a lambda (STN-209), which the
// lambda's body sees as a reference of its own.
std::vector<std::vector<PlaceRef>> LoanChecker::taskParameters(const std::vector<const Expr*>& args,
                                                               const State& s) {
  std::vector<std::vector<PlaceRef>> params;
  for (const Expr* a : args) {
    // STN-209: a lambda that captures by reference lends the task each
    // variable it captures so: to write when the lambda writes a capture
    // (lambdaWritesCaptures, for every capture alike) and the variable is
    // not const, to read otherwise.
    const Expr* e = a;
    for (;;) {
      e = e->IgnoreImplicit();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
      else if (const auto* ce = dyn_cast<CXXConstructExpr>(e);
               ce != nullptr && ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor())
        e = ce->getArg(0);
      else break;
    }
    if (const auto* le = dyn_cast<LambdaExpr>(e)) {
      const bool writes = lambdaWritesCaptures(*le->getLambdaClass());
      auto init = le->capture_init_begin();
      for (const LambdaCapture& c : le->captures()) {
        const Expr* i = init != le->capture_init_end() ? *init : nullptr;
        ++init;
        if (i == nullptr) continue;
        std::vector<PlaceRef> p;
        if (c.getCaptureKind() == LCK_ByRef) {
          for (PlaceRef r : places(i, s)) {
            r.exclusive = writes && !i->getType().isConstQualified();
            if (!r.exclusive) r.loan = -1;  // a loan of its own, not a writing one it goes through
            p.push_back(std::move(r));
          }
        } else if (types_.loanBearing(i->getType().getNonReferenceType())) {
          for (PlaceRef r : values(i, s)) {
            r.exclusive = false;
            p.push_back(std::move(r));
          }
        }
        params.push_back(std::move(p));
      }
      continue;
    }
    std::vector<PlaceRef> out;
    if (!types_.loanBearing(a->getType().getNonReferenceType())) continue;
    // STN-205: a std::span<T>, T not const, lends the task its part to write.
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        a->getType().getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
    // STN-206: so does std::ref (std::reference_wrapper<T>), for a std::jthread.
    const bool writes = spec != nullptr &&
                        (spec->getSpecializedTemplate()->getQualifiedNameAsString() == "std::span" ||
                         spec->getSpecializedTemplate()->getQualifiedNameAsString() == "std::reference_wrapper") &&
                        spec->getTemplateArgs().size() >= 1 &&
                        spec->getTemplateArgs()[0].getKind() == TemplateArgument::Type &&
                        !spec->getTemplateArgs()[0].getAsType().isConstQualified();
    for (PlaceRef r : values(a, s)) {
      r.exclusive = writes;
      // A task that only reads gets a loan of its own to read: not the
      // writing loan of a reference or view it goes through (bind would
      // take that one, `std::cref(r)` with `int& r = a`).
      if (!writes) r.loan = -1;
      out.push_back(std::move(r));
    }
    params.push_back(std::move(out));
  }
  return params;
}

// STN-205: while the task of a local future may write what it borrows, the
// function neither reads nor writes it: a use of the variable that holds it,
// other than to make a part for std::async, races with the task. The loan
// model does not tell elements apart: any use of the array counts.
void LoanChecker::futureWrites(const Expr& d, const State& s) {
  if (!checking_ || error_) return;
  // A variable, or this (a field or a method of *this, also implicit).
  const VarDecl* var = nullptr;
  if (const auto* dr = dyn_cast<DeclRefExpr>(&d)) {
    var = dyn_cast<VarDecl>(dr->getDecl());
    if (var == nullptr) return;
  } else if (!isa<CXXThisExpr>(d)) {
    return;
  }
  // A future is only waited for (futureUse): get() ends its loans.
  if (var != nullptr && futureLocal(var)) return;
  ASTContext& ctx = fd_.getASTContext();
  // A part made for std::async: Stone checks that the parts are disjoint.
  for (const Stmt* e = &d;;) {
    DynTypedNodeList ps = ctx.getParents(*e);
    if (ps.size() != 1) break;
    const auto* x = ps[0].get<Expr>();
    if (x == nullptr) break;
    if (const auto* c = dyn_cast<CallExpr>(x); c != nullptr && !isa<CXXMemberCallExpr>(x)) {
      const FunctionDecl* f = c->getDirectCallee();
      if (f != nullptr && library::inStdNamespace(*f) && f->getQualifiedNameAsString() == "std::async") return;
      break;
    }
    // STN-206: the same for a std::jthread's arguments; std::ref(a) is a
    // call and stops the walk above, so a second loan of a is a use.
    if (const auto* ce = dyn_cast<CXXConstructExpr>(x);
        ce != nullptr && pork::taskThreadRecord(ce->getType()->getAsCXXRecordDecl()))  // and STN-249
      return;
    if (!isa<ParenExpr, ImplicitCastExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, ExprWithCleanups,
             CXXConstructExpr, CXXFunctionalCastExpr, CXXMemberCallExpr, MemberExpr>(x))
      break;
    e = x;
  }
  // size() and empty() of a span read no element (readsOwnSize; the object
  // reaches the const method through a cast to const): only the variable
  // itself is used, not what it borrows. A container the task changes is
  // the variable itself (its size changes with it), and so is a span the
  // task binds again.
  bool shapeOnly = false;
  const Stmt* obj = &d;
  for (DynTypedNodeList ps = ctx.getParents(*obj); ps.size() == 1; ps = ctx.getParents(*obj)) {
    const auto* ic = ps[0].get<ImplicitCastExpr>();
    if (ps[0].get<ParenExpr>() == nullptr && (ic == nullptr || ic->getCastKind() != CK_NoOp)) break;
    obj = ps[0].get<Expr>();
  }
  if (DynTypedNodeList ps = ctx.getParents(*obj); ps.size() == 1)
    if (const auto* m = ps[0].get<MemberExpr>(); m != nullptr && var != nullptr) shapeOnly = readsOwnSize(*m);
  // The variable itself, and what it borrows (a span, a lambda, an object
  // that holds a view of the array).
  // this is a pointer: what it points to, *this.
  std::vector<PlaceRef> used = var != nullptr ? places(&d, s) : values(&d, s);
  if (auto held = var != nullptr && !shapeOnly ? s.find(var) : s.end(); held != s.end())
    for (int id : held->second) used.push_back(PlaceRef{loans_[id].place});
  // STN-237: an owner of a T whose object a task may write is not used
  // until the task is waited for: what it reaches is that object, and a
  // call it goes to may read it.
  std::set<const Type*> ownedTypes;
  if (var != nullptr || isa<CXXThisExpr>(d)) {
    std::set<const Type*> seenTypes;
    QualType vt = var != nullptr ? var->getType() : cast<CXXThisExpr>(d).getType()->getPointeeType();
    sharedTypesIn(vt, ownedTypes, seenTypes);
  }
  for (const auto& [v, ids] : s) {
    if (!futureLocal(v)) continue;
    for (int id : ids) {
      if (!loans_[id].exclusive) continue;
      if (const Place& lp = loans_[id].place; lp.root.kind == Root::shared && !ownedTypes.empty() &&
                                              (lp.root.type == nullptr || ownedTypes.contains(lp.root.type)))
        return fail(&d, "uses '" + (var != nullptr ? var->getNameAsString() : std::string("*this")) +
                            "', which holds a std::shared_ptr to what the task of " + name(v) + " may write ('" +
                            text(lp) + "') (STN-237)");
      for (const PlaceRef& u : used)
        if (u.place.root == loans_[id].place.root || mayOverlap(u.place, loans_[id].place))
          return fail(&d, "uses '" + text(u.place) + "' while the task of " + name(v) + " may write '" +
                              text(loans_[id].place) + "' (" +
                              (loans_[id].place.root.kind == Root::shared               ? "STN-237"
                               : threadVector(v)                                          ? "STN-210"
                               : v->getType()->getAsCXXRecordDecl()->getName() == "jthread" ? "STN-206"
                               : refFutures_.contains(v)                               ? "STN-208"
                               : lambdaFutures_.contains(v)                            ? "STN-209"
                                                                                       : "STN-205") + ")");
    }
  }
}

std::vector<PlaceRef> LoanChecker::callResultUncached(const CallExpr* c, const State& s) {
  const FunctionDecl* fd = c->getDirectCallee();
  const LoanRule rule = libraryRuleImpl(ctx_.lib, fd);
  Effect effect = rule.effect;
  std::vector<Operand> ops = operands(c, fd);
  if (const Summary* own = ownSummary(fd, c)) {
    std::vector<PlaceRef> out;
    for (const Summary::Ret& r : own->returns) {
      if (r.slot < 0) {
        for (const PlaceRef& m : atCaller(r.place, r.exclusive, fd, ops, c, s)) out.push_back(m);
        continue;
      }
      for (PlaceRef& m : mapRet(ops, r, s)) {
        m.exclusive = m.exclusive && r.exclusive;
        out.push_back(m);
      }
    }
    return out;
  }
  if (effect == Effect::identity) return ops.empty() ? std::vector<PlaceRef>{} : places(ops.front().e, s);
  // STN-170, STN-171: a standard `<<` or `>>` on a stream returns the
  // stream, its left operand, and holds nothing of what it writes or reads
  // ([ostream.formatted.reqmts], [istream.formatted.reqmts], [string.io]).
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c);
      oc != nullptr && fd != nullptr && sm_.isInSystemHeader(fd->getLocation()) && oc->getNumArgs() == 2 &&
      (oc->getOperator() == OO_LessLess || oc->getOperator() == OO_GreaterGreater)) {
    QualType st = c->getCallReturnType(fd_.getASTContext());
    if (isOutputStreamRef(st) || isInputStreamRef(st)) {
      if (ops.empty() || ops.front().e != streamOperand(c)) return {};  // std::cout: no place
      return places(ops.front().e, s);
    }
  }
  // STN-141: exchange(obj, v) ger obj:s gamla värde, det obj höll. Efter
  // anropet håller obj också v:s lån (storeIn lägger till), så också när
  // resultatet räknas efter effekterna är det en övermängd.
  if (rule.exchanges && ownSummary(fd, c) == nullptr) {
    if (ops.empty() || !operandLoanBearing(ops.front())) return {};
    return ops.front().e->isGLValue() ? heldBy(ops.front().e, s) : values(ops.front().e, s);
  }
  // resultIn(i): en position i det parameter i pekar in i (std::remove ger
  // slutet på det nya intervallet), inget annat.
  if (rule.resultIn && ownSummary(fd, c) == nullptr) {
    const Operand* o = operandFor(ops, *rule.resultIn + 1);
    if (o != nullptr && operandLoanBearing(*o) && !o->object) return values(o->e, s);
    // a range form (ranges::remove(v, x)): the position is in the
    // container's owned storage, and borrows nothing else.
    const CXXRecordDecl* range = o != nullptr ? o->e->getType().getNonReferenceType()->getAsCXXRecordDecl() : nullptr;
    if (o != nullptr && !o->object && range != nullptr && isGslOwner(range) && o->e->isGLValue()) {
      std::vector<PlaceRef> in;
      for (PlaceRef r : operandPlaces(*o, s)) {
        Place p = opened(r.place);
        if (p != r.place) r.loan = -1;
        r.place = std::move(p);
        in.push_back(std::move(r));
      }
      return in;
    }
  }
  // Resultatet pekar bara in i objektet (eller arg0): åtkomst, insättning
  // (iteratorn/referensen till det insatta elementet).
  bool onlyFirst = effect == Effect::access || effect == Effect::writeAccess || effect == Effect::insert;
  QualType rt = c->getCallReturnType(fd_.getASTContext());
  bool constResult = rt->isReferenceType() ? rt->getPointeeType().isConstQualified()
                     : rt->isPointerType() ? rt->getPointeeType().isConstQualified()
                                           : false;
  std::vector<PlaceRef> out;
  const std::set<const Expr*> copied = copiedIntoMadeObject(c, fd);
  for (const Operand& o : ops) {
    if (copied.contains(o.e)) continue;
    std::vector<PlaceRef> got;
    // En behållare med lånebärande element (gsl::Owner) är ingen pekare:
    // resultatet (vs[0], vs.begin()) lånar dess ägda lagring, inte det
    // elementen håller.
    bool pointerLike = operandLoanBearing(o) && !ownerOperand(o);
    if (pointerLike) {
      // En iterator e.d.: resultatet pekar dit operanden pekar.
      got = o.object && !o.e->getType()->isPointerType() ? heldBy(o.e, s) : values(o.e, s);
      // En std-klass som bär lån bara genom sina egna fält (en
      // strängström: pekare in i sin egen buffert) äger också lagring;
      // `os.view()` lånar den, som en behållare.
      if (o.object && internalStorage(operandType(o)))
        for (PlaceRef& r : operandPlaces(o, s)) {
          Place p = opened(r.place, true);
          widen(p);
          if (p != r.place) r.loan = -1;
          r.place = std::move(p);
          r.exclusive = r.exclusive && !constResult;
          out.push_back(r);
        }
      // LC5 (granskning 2026-12-04): en referensoperand som inte själv är
      // en vy (std::begin(names) med names en vector<string_view>, en egen
      // struct med en sådan) har egen lagring som resultatet kan peka in i.
      if (byReference(o) && ownsStorage(operandType(o)) && !internalStorage(operandType(o)))
        for (const PlaceRef& r : operandPlaces(o, s))
          for (Place& p : openedIn(r.place, operandType(o), true)) {
            PlaceRef q = r;
            if (p != q.place) q.loan = -1;
            q.place = std::move(p);
            q.exclusive = q.exclusive && !constResult;
            out.push_back(q);
          }
    } else if (byReference(o)) {
      got = operandPlaces(o, s);
    }
    // Resultatet lånar ägd lagring i det operanden betecknar eller pekar på
    // (get_if(&v) pekar in i varianten, *it in i behållaren).
    bool nested = !pointerLike;
    // En skalär har ingen ägd lagring: resultatet kan bara vara den själv
    // (std::max(a, b) ger a eller b), som en referens bunden till a.
    bool scalar = byReference(o) && !pointerLike && operandType(o)->isScalarType();
    // STN-134 (holdsWhole): back_inserter(c) håller c självt; att skriva
    // genom resultatet gör push_back, som kan flytta allt c äger.
    scalar = scalar || (rule.holdsWhole && byReference(o) && !pointerLike);
    for (PlaceRef& r : got) {
      if (scalar) {
        r.exclusive = r.exclusive && !constResult;
        out.push_back(r);
        continue;
      }
      for (Place& p : openedIn(r.place, operandType(o), nested)) {
        PlaceRef q = r;
        if (p != q.place) q.loan = -1;
        q.place = std::move(p);
        q.exclusive = q.exclusive && !constResult;
        out.push_back(q);
      }
    }
    if (onlyFirst) break;
  }
  return out;
}

std::vector<PlaceRef> LoanChecker::constructResult(const CXXConstructExpr* c, const State& s) {
  const CXXConstructorDecl* ctor = c->getConstructor();
  // En kopia håller samma lån; inte en egen kopierings- eller
  // flyttkonstruktor, som kan låna källans egen lagring (LC8, granskning
  // 2026-12-04: `Snap(const Snap& o) : v(o.own)`).
  if ((ctor->isCopyConstructor() || ctor->isMoveConstructor()) && c->getNumArgs() >= 1 &&
      (!ctor->isUserProvided() || inStd(*ctor)))
    return heldBy(c->getArg(0), s);
  std::vector<PlaceRef> out;
  // STN-199, [func.wrap.func.con]: a std::function keeps a copy of the
  // callable (moved from an rvalue), not a reference to it; the checks
  // allow only callables that hold no loans.
  if (stdFunctionConversion(*ctor) != nullptr) {
    for (unsigned i = 0; i < c->getNumArgs(); ++i)
      if (types_.loanBearing(c->getArg(i)->getType()))
        for (PlaceRef& m : c->getArg(i)->isGLValue() ? heldBy(c->getArg(i), s) : values(c->getArg(i), s))
          out.push_back(std::move(m));
    return out;
  }
  // STN-170: std::ostream_iterator<T>(std::cout, "sep") holds the stream
  // and the literal: neither is a place in the program's data.
  if (ostreamIteratorCtor(*ctor)) return out;
  // STN-93: a constructor of the project with a summary: the object holds
  // the loans the constructor stores in *this, and nothing else (not every
  // field of an argument).
  if (const Summary* own = ownSummary(ctor); own != nullptr && own->known) {
    std::vector<Operand> ops;
    for (unsigned i = 0; i < c->getNumArgs(); ++i) ops.push_back({c->getArg(i), paramType(ctor, i), false});
    for (const Summary::Store& st : own->stores) {
      if (st.slot != 0) continue;
      if (st.src.slot < 0) {
        for (PlaceRef m : atCaller(st.src.place, st.src.exclusive, ctor, ops, c, s)) out.push_back(std::move(m));
        continue;
      }
      if (st.src.slot == 0) return heldByEveryArgument(c, s);  // *this's own loans: not followed
      for (PlaceRef& m : mapRet(ops, st.src, s)) {
        m.exclusive = m.exclusive && st.src.exclusive;
        out.push_back(m);
      }
    }
    return out;
  }
  return heldByEveryArgument(c, s);
}

// The list of `{a, b}` given as a std::initializer_list argument, written
// in place (not a named list), or nullptr.
const InitListExpr* LoanChecker::listWrittenInPlace(const Expr* a) {
  const Expr* e = a->IgnoreParenImpCasts();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr()->IgnoreParenImpCasts();
  const auto* l = dyn_cast<CXXStdInitializerListExpr>(e);
  if (l == nullptr) return nullptr;
  e = l->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr()->IgnoreParenImpCasts();  // elements with a destructor
  return dyn_cast<InitListExpr>(e);
}

// The loans an object built by `c` may hold when the constructor's stores
// are not known: what every argument holds, and for a reference parameter
// what it refers to (any field of it).
std::vector<PlaceRef> LoanChecker::heldByEveryArgument(const CXXConstructExpr* c, const State& s) {
  const CXXConstructorDecl* ctor = c->getConstructor();
  std::vector<PlaceRef> out;
  // [std.exceptions]: a std exception type keeps a copy of its message
  // (what() equals the argument after the constructor), not a reference.
  if (inStd(*ctor)) {
    const CXXRecordDecl* rd = ctor->getParent()->getDefinition();
    bool exception = rd != nullptr && rd->getQualifiedNameAsString() == "std::exception";
    if (rd != nullptr && !exception)
      rd->forallBases([&](const CXXRecordDecl* b) {
        exception = exception || b->getQualifiedNameAsString() == "std::exception";
        return true;
      });
    if (exception) return out;
  }
  // std::optional<T>(std::in_place, args...) constructs its T from
  // args; the in_place tag borrows nothing.
  std::set<const Expr*> copied;
  if (inStd(*ctor) && ctor->getParent()->getName() == "optional" && c->getNumArgs() >= 2 &&
      emptyStdClass(c->getArg(0)->getType()))
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(ctor->getParent());
        spec != nullptr && spec->getTemplateArgs().size() == 1)
      copied = copiedIntoBuilt(ctor, spec->getTemplateArgs()[0].getAsType(),
                               std::vector<const Expr*>(c->arg_begin() + 1, c->arg_end()));
  for (unsigned i = 0; i < c->getNumArgs(); ++i) {
    const Expr* a = c->getArg(i);
    if (copied.contains(a)) continue;
    QualType param = i < ctor->getNumParams() ? ctor->getParamDecl(i)->getType() : QualType();
    std::vector<PlaceRef> got;
    // STN-71: a std owner (`std::vector<const int*> v{&x, &y}`) built from
    // a list written in place copies the elements ([sequence.reqmts]): it
    // holds what they hold, not the list's temporary array.
    if (const InitListExpr* il = inStd(*ctor) && isGslOwner(c->getType()->getAsCXXRecordDecl()) ? listWrittenInPlace(a) : nullptr) {
      for (const Expr* init : il->inits())
        if (types_.loanBearing(init->getType()))
          for (PlaceRef& r : init->isGLValue() ? heldBy(init, s) : values(init, s)) out.push_back(std::move(r));
      continue;
    }
    if (types_.loanBearing(a->getType())) {
      got = a->isGLValue() ? heldBy(a, s) : values(a, s);
      // LC5: span(names) lånar också names egen lagring, inte bara det
      // elementen håller.
      // Bara när det som byggs är en vy eller en egen klass: std::pair och
      // std::optional kopierar eller flyttar argumentet.
      if (a->isGLValue() && !param.isNull() && param->isReferenceType() && ownsStorage(a->getType()) &&
          !internalStorage(a->getType()) && (viewLike(c->getType()) || !inStd(*ctor)))
        for (const PlaceRef& r : places(a, s))
          for (Place& p : openedIn(r.place, a->getType(), true)) {
            PlaceRef q = r;
            q.place = std::move(p);
            q.loan = -1;
            got.push_back(q);
          }
    } else if (inStd(*ctor) && scalarCopiedInto(a->getType(), c->getType()))
      continue;  // `std::pair<const int, std::string_view>{1, s}`: en kopia av talet
    else if (inStd(*ctor) && (emptyStdClass(a->getType()) || scalarCopiedInto(a->getType(), elementFor(c, i))))
      continue;  // en allokator kopieras; pair/tuple: argument i bygger element i
    else if (!param.isNull() && param->isReferenceType())
      for (const PlaceRef& r : places(a, s))
        for (Place& p : openedIn(r.place, a->getType(), true)) {
          PlaceRef q = r;
          q.place = std::move(p);
          q.loan = -1;
          got.push_back(q);
        }
    out.insert(out.end(), got.begin(), got.end());
  }
  return out;
}

// `consumes`: arg0 är en lokal variabel V och anropet tilldelas direkt
// tillbaka till V (`it = c.erase(it)`). Annars nullptr: då gäller den
// vanliga kontrollen (V får inte användas efter anropet).
const VarDecl* LoanChecker::consumedVariable(const Expr* call, const std::vector<Operand>& ops) {
  const Operand* arg0 = nullptr;
  for (const Operand& o : ops)
    if (!o.object) {
      arg0 = &o;
      break;
    }
  if (arg0 == nullptr) return nullptr;
  auto local = [&](const Expr* e) -> const VarDecl* {
    for (;;) {
      e = strip(e);
      if (const auto* c = dyn_cast<CXXConstructExpr>(e); c && c->getNumArgs() == 1) {
        e = c->getArg(0);  // iterator -> const_iterator, kopia
        continue;
      }
      if (const auto* t = dyn_cast<MaterializeTemporaryExpr>(e)) {
        e = t->getSubExpr();
        continue;
      }
      if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) {
        e = b->getSubExpr();
        continue;
      }
      break;
    }
    const auto* dr = dyn_cast<DeclRefExpr>(e);
    const auto* vd = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    return vd && vd->hasLocalStorage() && !vd->getType()->isReferenceType() ? vd : nullptr;
  };
  const VarDecl* v = local(arg0->e);
  if (v == nullptr) return nullptr;
  // Gå uppåt genom omslag till tilldelningen.
  ASTContext& ctx = fd_.getASTContext();
  const Stmt* cur = call;
  for (;;) {
    auto parents = ctx.getParents(*cur);
    if (parents.size() != 1) return nullptr;
    const Stmt* up = parents[0].get<Stmt>();
    if (up == nullptr) return nullptr;
    if (isa<ImplicitCastExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, ExprWithCleanups, ParenExpr>(up) ||
        (isa<CXXConstructExpr>(up) && cast<CXXConstructExpr>(up)->getNumArgs() == 1)) {
      cur = up;
      continue;
    }
    if (const auto* b = dyn_cast<BinaryOperator>(up); b && b->getOpcode() == BO_Assign && b->getRHS() == cur)
      return local(b->getLHS()) == v ? v : nullptr;
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(up);
        oc && oc->getOperator() == OO_Equal && oc->getNumArgs() == 2 && oc->getArg(1) == cur)
      return local(oc->getArg(0)) == v ? v : nullptr;
    return nullptr;
  }
}

}  // namespace pork::loancheck
