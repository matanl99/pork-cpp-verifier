// The loan model's checker: known objects and positions, the effects of calls, what calls and lambdas store.
#include "LibraryOrigin.hpp"
#include "OwnerAssignment.hpp"
#include "Move.hpp"
#include "StdFunction.hpp"
#include "LoanChecker.hpp"

using namespace clang;

namespace pork::loancheck {

// Den kända vägen till behållaren som en iterator pekar in i: utan den
// sista nivån ägd lagring (elementen). nullopt om en nivå före den är okänd
// (ett element i en annan behållare, en union): m[0] och m[1] är båda
// m[*], och [*] säger inte vilket element. Nått genom en referens (via):
// vägen fram till bindningen är känd, den gäller ett objekt.
std::optional<std::vector<const FieldDecl*>> LoanChecker::knownContainer(const Place& p) {
  return known(p, true);
}

std::optional<std::vector<const FieldDecl*>> LoanChecker::known(const Place& p, bool elements) {
  if (p.extra >= kMaxExtra) return std::nullopt;
  std::size_t start = 0;
  int extra = p.extra;
  if (p.via != nullptr) {
    if (p.viaExtra > p.extra || p.viaDepth > p.path.size()) return std::nullopt;
    start = p.viaDepth;
    extra -= p.viaExtra;
  }
  std::vector<const FieldDecl*> path = p.path;
  if (elements) {
    if (extra > 0) --extra;
    else if (path.size() > start && path.back() == nullptr) path.pop_back();
  }
  if (extra != 0) return std::nullopt;
  for (std::size_t i = start; i < path.size(); ++i)
    if (path[i] == nullptr) return std::nullopt;
  if (p.via == nullptr)
    for (const FieldDecl* f : path)
      if (f == nullptr) return std::nullopt;
  return path;
}

bool LoanChecker::sameBinding(const Place& a, const Place& b) {
  return a.via == b.via && (a.via == nullptr || (a.viaDepth == b.viaDepth && a.viaExtra == b.viaExtra));
}

// Måste a och b peka in i samma objekt? (Två iteratorer i ett intervall
// eller en jämförelse.) Samma rot och samma kända väg. overlap() svarar
// på "kan"; här krävs "måste". Två rötter som kan alias:a (en
// kontextreferens och en parameter) kan också vara olika.
bool LoanChecker::mustBeSameObject(const Place& a, const Place& b) {
  if (a.root != b.root || !sameBinding(a, b)) return false;
  auto x = knownContainer(a), y = knownContainer(b);
  return x && y && *x == *y;
}

// Måste lånet `loan` peka in i objektet `object`? (STN-74.)
bool LoanChecker::mustPointInto(const Place& loan, const Place& object) {
  if (loan.root != object.root || !sameBinding(loan, object)) return false;
  auto x = knownContainer(loan), y = knownObject(object);
  return x && y && *x == *y;
}

// Villkoret i en range-for (`__begin != __end`): kompilatorns egna
// variabler, satta från samma __range och aldrig ändrade av användarkod,
// pekar in i samma objekt också när __range kan vara ett av flera.
bool LoanChecker::rangeForBounds(const Expr* a, const Expr* b) {
  auto implicitVar = [](const Expr* e, llvm::StringRef prefix) {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    return v != nullptr && v->isImplicit() && v->getName().starts_with(prefix);
  };
  return (implicitVar(a, "__begin") && implicitVar(b, "__end")) ||
         (implicitVar(a, "__end") && implicitVar(b, "__begin"));
}

// x.data() + n (LocalCheck godtar bara x.data() + x.size()).
bool LoanChecker::endPointer(const BinaryOperator* b) {
  if (b == nullptr || b->getOpcode() != BO_Add || !b->getType()->isPointerType()) return false;
  const auto* d = dyn_cast<CXXMemberCallExpr>(b->getLHS()->IgnoreParenImpCasts());
  return d != nullptr && d->getMethodDecl() != nullptr && d->getMethodDecl()->getNameAsString() == "data" &&
         b->getRHS()->getType()->isIntegerType();
}

bool LoanChecker::endPointerExpr(const Expr* e) {
  return endPointer(dyn_cast<BinaryOperator>(e->IgnoreParenImpCasts()));
}

// nullopt = alla samma; annars ett par som kan vara olika objekt.
std::optional<std::pair<std::string, std::string>> LoanChecker::differentObjects(const std::vector<PlaceRef>& a,
                                                                     const std::vector<PlaceRef>& b) {
  for (const PlaceRef& x : a)
    for (const PlaceRef& y : b)
      if (!mustBeSameObject(x.place, y.place) || manyObjects(x.place.root))
        return std::pair{text(x.place), text(y.place)};
  return std::nullopt;
}

// STN-39: the loans that a parameter (or *this) holds, as one place
// ('what 't' holds', or what a by-value class parameter points to), when
// its type may borrow from more than one object: two fields, an iterator
// pair, a container of views. Two positions there need not be in one
// object (`t.a.begin() == t.b.end()` for two std::span fields).
bool LoanChecker::manyObjects(const Root& r) {
  if (r.kind != Root::referent || r.decl == nullptr) return false;
  QualType holder;
  if (const auto* p = dyn_cast<ParmVarDecl>(r.decl)) {
    QualType t = p->getType();
    if (r.held)
      holder = t->isReferenceType() || t->isPointerType() ? t->getPointeeType() : t;
    else if (!t->isReferenceType() && !t->isPointerType())
      holder = t;  // a class parameter by value: its loans are one place
    else
      return false;  // the object a reference or a pointer refers to
  } else if (const auto* md = dyn_cast<CXXMethodDecl>(r.decl); md != nullptr && r.held) {
    holder = md->getASTContext().getCanonicalTagType(md->getParent());
  } else {
    return false;
  }
  return types_.loanObjects(holder) > 1;
}

// copy() of a std::basic_string or std::basic_string_view.
bool LoanChecker::stringCopy(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  const CXXRecordDecl* rd = md != nullptr ? md->getParent() : nullptr;
  return rd != nullptr && library::inStdNamespace(*rd) && rd->getIdentifier() != nullptr && md->getIdentifier() != nullptr &&
         md->getName() == "copy" && (rd->getName() == "basic_string" || rd->getName() == "basic_string_view");
}

// En fri funktion (eller statisk) i en systemheader, eller en niebloid i
// std::ranges: std::sort, std::copy, std::ranges::sort.
bool LoanChecker::freeStdFunction(const FunctionDecl* fd) const {
  if (fd == nullptr || !library::systemDeclaration(*fd) || !inStd(*fd)) return false;
  if (!niebloid(*fd).empty()) return true;
  const auto* md = dyn_cast<CXXMethodDecl>(fd);
  // LC2 (granskning 2026-12-04): en statisk std `operator()` (std::ranges::
  // equal_to, less, compare_three_way) anropas som en fri funktion.
  if (md != nullptr && md->isStatic() && fd->getOverloadedOperator() == OO_Call) return true;
  return (md == nullptr || md->isStatic()) && fd->getOverloadedOperator() == OO_None;
}

// Operanderna a och b (argumentnummer + firstArg) är ett intervall enligt
// sammanfattningen (interval(i,j)).
bool LoanChecker::inInterval(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg) {
  if (a < firstArg || b < firstArg) return false;
  std::size_t i = std::min(a, b) - firstArg, j = std::max(a, b) - firstArg;
  for (const auto& [x, y] : rule.intervals)
    if (x == i && y == j) return true;
  return false;
}

// The operands a and b are two arguments the function only reads through
// (bothInput(i,j)): they may point into the same object anywhere.
bool LoanChecker::bothInput(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg) {
  if (a < firstArg || b < firstArg) return false;
  std::size_t i = std::min(a, b) - firstArg, j = std::max(a, b) - firstArg;
  for (const auto& [x, y] : rule.bothInput)
    if (x == i && y == j) return true;
  return false;
}

// sameAs(i,j) och argumenten är samma uttryck: samma värde, eftersom inget
// i dem har sidoeffekt (STN-20) och anropen i dem är std-anrop.
bool LoanChecker::samePosition(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg,
                  const std::vector<Operand>& ops) const {
  if (a < firstArg || b < firstArg) return false;
  // Parametern y är då samma iterator som x: också i par med det x bildar
  // ett intervall med (result och last1).
  for (const auto& [x, y] : rule.sameAs) {
    std::size_t ax = x + firstArg, ay = y + firstArg;
    if (ay >= ops.size() || !sameExpression(ops[ax].e, ops[ay].e)) continue;
    if ((a == ax && b == ay) || (a == ay && b == ax)) return true;
    if (a == ay && inInterval(rule, ax, b, firstArg)) return true;
    if (b == ay && inInterval(rule, a, ax, firstArg)) return true;
  }
  return false;
}

// a std class template from a system header that only groups
// results of an algorithm: std::pair, or a std::ranges::*_result.
bool LoanChecker::stdPositionBundle(QualType t) const {
  const auto* sp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (sp == nullptr || !sm_.isInSystemHeader(sp->getLocation())) return false;
  std::string n = sp->getSpecializedTemplate()->getQualifiedNameAsString();
  return n == "std::pair" || (n.starts_with("std::ranges::") && n.ends_with("_result"));
}

// positionIn(x,y) or beginOf(x,y) for the operands a and b. The
// range argument is an lvalue naming the object (a variable or a field
// path): the iterator then points into what the algorithm sees as the range.
bool LoanChecker::rangePosition(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg,
                   const std::vector<Operand>& ops) const {
  if (a < firstArg || b < firstArg) return false;
  auto pair = [&](unsigned x, unsigned y) {
    std::size_t ax = x + firstArg, ay = y + firstArg;
    return ax < ops.size() && ay < ops.size() && ((a == ax && b == ay) || (a == ay && b == ax));
  };
  for (const auto& [x, y] : rule.positionIn)
    if (pair(x, y) && ops[x + firstArg].e->isGLValue()) return true;
  for (const auto& [x, y] : rule.beginOf)
    if (pair(x, y))
      if (const Expr* of = beginOperand(ops[y + firstArg].e); of != nullptr && sameExpression(of, ops[x + firstArg].e))
        return true;
  return false;
}

// `r.begin()`, `std::begin(r)` or `std::ranges::begin(r)`: r, else nullptr.
const Expr* LoanChecker::beginOperand(const Expr* e) {
  e = e->IgnoreParenImpCasts();
  if (const auto* t = dyn_cast<MaterializeTemporaryExpr>(e)) e = t->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* c = dyn_cast<CXXConstructExpr>(e); c != nullptr && c->getNumArgs() == 1)
    e = c->getArg(0)->IgnoreParenImpCasts();
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
    const CXXMethodDecl* md = mc->getMethodDecl();
    if (md != nullptr && md->getIdentifier() != nullptr && md->getName() == "begin" && mc->getNumArgs() == 0)
      return mc->getImplicitObjectArgument();
    return nullptr;
  }
  if (const auto* call = dyn_cast<CallExpr>(e); call != nullptr && call->getNumArgs() >= 1) {
    const FunctionDecl* f = call->getDirectCallee();
    if (f != nullptr && f->getIdentifier() != nullptr && f->getName() == "begin" && library::inStdNamespace(*f))
      return call->getArg(call->getNumArgs() - 1);
    // std::ranges::begin is a customization point object: operator() of it.
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(call); oc != nullptr && oc->getOperator() == OO_Call &&
                                                             oc->getNumArgs() == 2) {
      const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
      if (md != nullptr && library::inStdNamespace(*md->getParent()) &&
          md->getParent()->getQualifiedNameAsString().find("ranges::") != std::string::npos &&
          md->getParent()->getQualifiedNameAsString().find("_Begin") != std::string::npos)
        return oc->getArg(1);
    }
  }
  return nullptr;
}

// STN-157: before(x,y)/after(x,y) och argumentet x är argumentet y plus
// (minus) en konstant k > 0, i samma uttryck (`v.begin() + 1` och
// `v.begin()`): y ligger före (efter) x i samma objekt. Då får y överlappa
// x och det x bildar ett intervall med.
bool LoanChecker::offsetPosition(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg,
                    const std::vector<Operand>& ops) const {
  if (a < firstArg || b < firstArg) return false;
  auto check = [&](const std::vector<std::pair<unsigned, unsigned>>& pairs, bool plus) {
    for (const auto& [x, y] : pairs) {
      std::size_t ax = x + firstArg, ay = y + firstArg;
      if (ax >= ops.size() || ay >= ops.size() || !offsetOf(ops[ax].e, ops[ay].e, plus)) continue;
      if ((a == ax && b == ay) || (a == ay && b == ax)) return true;
      if (a == ay && inInterval(rule, ax, b, firstArg)) return true;
      if (b == ay && inInterval(rule, a, ax, firstArg)) return true;
    }
    return false;
  };
  return check(rule.before, true) || check(rule.after, false);
}

// e är base + k (plus) eller base - k (!plus) med k en heltalskonstant > 0.
bool LoanChecker::offsetOf(const Expr* e, const Expr* base, bool plus) const {
  e = iteratorValue(e);
  const Expr* lhs = nullptr;
  const Expr* rhs = nullptr;
  if (const auto* op = dyn_cast<CXXOperatorCallExpr>(e); op != nullptr && op->getNumArgs() == 2 &&
                                                        op->getOperator() == (plus ? OO_Plus : OO_Minus)) {
    const FunctionDecl* f = op->getDirectCallee();
    if (f == nullptr || !library::usesLibraryLoanRules(*f)) return false;
    lhs = op->getArg(0), rhs = op->getArg(1);
  } else if (const auto* bo = dyn_cast<BinaryOperator>(e);
             bo != nullptr && bo->getOpcode() == (plus ? BO_Add : BO_Sub) && bo->getType()->isPointerType()) {
    lhs = bo->getLHS(), rhs = bo->getRHS();
  } else if (const auto* call = dyn_cast<CallExpr>(e);
             call != nullptr && !isa<CXXOperatorCallExpr>(call) && (call->getNumArgs() == 1 || call->getNumArgs() == 2)) {
    // std::next(base) or std::next(base, k) (std::prev for minus): base
    // advanced by k, 1 when it is left out ([iterator.operations]).
    const FunctionDecl* f = call->getDirectCallee();
    if (f == nullptr || !library::inStdNamespace(*f) || f->getIdentifier() == nullptr ||
        f->getName() != (plus ? "next" : "prev"))
      return false;
    lhs = call->getArg(0);
    if (call->getNumArgs() == 1 || isa<CXXDefaultArgExpr>(call->getArg(1))) return sameExpression(lhs, base);
    rhs = call->getArg(1);
  } else {
    return false;
  }
  if (!rhs->getType()->isIntegerType()) return false;
  std::optional<llvm::APSInt> k = rhs->getIntegerConstantExpr(fd_.getASTContext());
  return k && k->isStrictlyPositive() && sameExpression(lhs, base);
}

bool LoanChecker::sameExpression(const Expr* a, const Expr* b) const {
  const Expr* x = iteratorValue(a);
  const Expr* y = iteratorValue(b);
  if (!onlyStdCalls(x) || !onlyStdCalls(y)) return false;
  llvm::FoldingSetNodeID fx, fy;
  x->Profile(fx, fd_.getASTContext(), true);
  y->Profile(fy, fd_.getASTContext(), true);
  return fx == fy;
}

// Genom kopior och konverteringar av iteratorn (std-konstruktorer).
const Expr* LoanChecker::iteratorValue(const Expr* e) const {
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* t = dyn_cast<CXXBindTemporaryExpr>(e)) e = t->getSubExpr();
    else if (const auto* ce = dyn_cast<CXXConstructExpr>(e);
             ce != nullptr && ce->getNumArgs() == 1 && sm_.isInSystemHeader(ce->getConstructor()->getLocation()))
      e = ce->getArg(0);
    else
      return e;
  }
}

bool LoanChecker::onlyStdCalls(const Stmt* s) const {
  if (s == nullptr) return true;
  if (const auto* c = dyn_cast<CallExpr>(s)) {
    const FunctionDecl* f = c->getDirectCallee();
    if (f == nullptr || !library::usesLibraryLoanRules(*f)) return false;
  } else if (isa<CXXConstructExpr>(s) || isa<LambdaExpr>(s)) {
    const auto* ce = dyn_cast<CXXConstructExpr>(s);
    if (ce == nullptr || !sm_.isInSystemHeader(ce->getConstructor()->getLocation())) return false;
  }
  for (const Stmt* c : s->children())
    if (!onlyStdCalls(c)) return false;
  return true;
}

// En metod i en std-behållare ([[gsl::Owner]]).
bool LoanChecker::isOwnerMethod(const CXXMethodDecl& md) const {
  return sm_.isInSystemHeader(md.getLocation()) && isGslOwner(md.getParent());
}

// Behållarens egen iteratortyp (iterator, const_iterator, local_iterator ...).
bool LoanChecker::ownIterator(const CXXRecordDecl& owner, QualType param) {
  QualType p = param.getNonReferenceType().getCanonicalType().getUnqualifiedType();
  const ASTContext& ast = owner.getASTContext();
  for (const char* n : {"iterator", "const_iterator", "local_iterator", "const_local_iterator",
                        "reverse_iterator", "const_reverse_iterator"}) {
    auto found = lookupName(owner, n);
    for (const NamedDecl* d : found)
      if (const auto* td = dyn_cast<TypedefNameDecl>(d))
        if (ast.hasSameType(td->getUnderlyingType().getCanonicalType().getUnqualifiedType(), p)) return true;
  }
  return false;
}

// A place whose root is a lambda's reference capture.
static bool capturedByLambda(const Place& p) {
  const auto* f = dyn_cast_or_null<FieldDecl>(p.root.decl);
  const auto* cls = f != nullptr ? dyn_cast<CXXRecordDecl>(f->getParent()) : nullptr;
  return cls != nullptr && cls->isLambda();
}

// STN-239: the only loan in this object is a direct writable span. In
// particular, the single held root cannot also stand for a nested loan.
static bool singleSpan(const CXXRecordDecl* rd) {
  if (rd == nullptr || !rd->hasDefinition() || library::inStdNamespace(*rd)) return false;
  rd = rd->getDefinition();
  if (rd->isUnion() || rd->getNumBases() || rd->isPolymorphic() || rd->isLambda()) return false;
  bool found = false;
  for (const FieldDecl* f : rd->fields()) {
    QualType t = f->getType();
    if (t->isArithmeticType() || t->isEnumeralType()) continue;
    const auto* sp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
    if (found || t.isConstQualified() || !sp || sp->getSpecializedTemplate()->getQualifiedNameAsString() != "std::span")
      return false;
    QualType element = sp->getTemplateArgs()[0].getAsType();
    if (element.isConstQualified() || !element->isArithmeticType()) return false;
    found = true;
  }
  return found;
}

// Slot 0 is *this. The same signature must impose the condition at the
// caller and provide it in the body, even without a write summary.
static std::vector<std::pair<unsigned, unsigned>> spanInputs(const FunctionDecl& f, Types& types) {
  std::vector<std::pair<unsigned, unsigned>> pairs;
  if (f.getNumParams() == 0 || f.isVariadic() || isa<CXXConstructorDecl>(f) || library::inStdNamespace(f)) return pairs;
  const auto* md = dyn_cast<CXXMethodDecl>(&f);
  auto slotType = [&](unsigned slot) -> QualType {
    if (slot == 0) {
      if (!md || !md->isImplicitObjectMemberFunction()) return {};
      return md->getThisType()->getPointeeType();
    }
    QualType t = f.getParamDecl(slot - 1)->getType();
    return t->isLValueReferenceType() ? t->getPointeeType() : QualType{};
  };
  for (unsigned h = 0; h <= f.getNumParams(); ++h) {
    QualType holder = slotType(h);
    if (holder.isNull() || holder.isConstQualified() || !singleSpan(holder->getAsCXXRecordDecl())) continue;
    // An owner passed by value can bring in the span's storage and
    // later transfer it to a reference argument by assignment or swap.
    for (const ParmVarDecl* p : f.parameters()) {
      QualType t = p->getType();
      if (t->isRecordType() && (t->isIncompleteType() || !t.isTriviallyCopyableType(f.getASTContext())))
        return {};
    }
    for (unsigned i = 0; i <= f.getNumParams(); ++i) {
      if (i == h) continue;
      QualType t = slotType(i);
      // Two distinct shared owners may reach the same storage. Separating
      // the owner objects at entry proves nothing about their targets.
      if (!t.isNull() && t->isRecordType() && !types.loanBearing(t) && !mayHoldShared(t))
        pairs.emplace_back(h, i);
    }
  }
  return pairs;
}

// Effekter av ett anrop: vad skrivs, och överlappar referensoperanderna (G3)?
void LoanChecker::callEffects(const Expr* call, const FunctionDecl* fd, const std::vector<Operand>& ops, State& s) {
  const LoanRule rule = libraryRuleImpl(ctx_.lib, fd);
  const Effect effect = rule.effect;
  if (effect == Effect::identity) {
    // STN-57 consumes a field of an && receiver. A pointer saved
    // before the move can read the field without mentioning *this.
    const auto* receiver = dyn_cast<CXXMethodDecl>(&fd_);
    if (!checking_ || !receiver || receiver->getRefQualifier() != RQ_RValue || receiver->isConst()) return;
    if (const Expr* arg = moveArg(call)) {
      // The address stays valid, so ordinary invalidation alone misses
      // reads of the moved object itself. Check overlapping live loans.
      const auto live = liveAt(call, s);
      for (const PlaceRef& source : places(arg, s)) {
        const Place& p = source.place;
        if (p.root.kind != Root::self || p.path.empty()) continue;
        for (const VarDecl* v : live) {
          auto it = s.find(v);
          if (it == s.end()) continue;
          for (int id : it->second)
            // STN-90 permits testing the owner itself after a move.
            if ((isUniquePtr(arg->getType()) ? invalidates : overlap)(p, loans_[id].place) &&
                !deadSlot(v, id, call, s, live))
              return failChange(call, "moves '" + text(p) + "' while " + name(v) + " borrows '" +
                                          text(loans_[id].place) + "' and is used later", v);
        }
      }
    }
    return;
  }
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(fd);
  // `it = c.erase(it)`: iteratorn i arg0 dör men skrivs över direkt.
  const VarDecl* consumed = rule.consumes ? consumedVariable(call, ops) : nullptr;
  struct Reset {
    const VarDecl*& v;
    ~Reset() { v = nullptr; }
  } reset{consumed_};
  consumed_ = consumed;
  // En flytt av ett objekt som lånar ur sig självt (`n.view = n.name;
  // Named m{std::move(n)};`): kopian får källans lån, men flytten ändrar det
  // lånet pekar in i (en std::string flyttar sina tecken; en std::vector ger
  // bort sin buffert till målet, som modellen inte vet att lånet nu gäller).
  // Detsamma när en std-funktion eller en funktion utan sammanfattning får
  // objektet genom en icke-const referens (`v.push_back(std::move(n))`,
  // `std::swap(n, m)`, `std::optional<Named>{std::move(n)}`): den kan flytta
  // det och ge lånet till något anroparen behåller. En egen funktion med
  // sammanfattning ändrar bara det sammanfattningen säger, och den ändringen
  // kontrolleras mot lånen som vanligt.
  if (checking_ && !error_ && fd != nullptr) {
    const auto* mm = dyn_cast<CXXMethodDecl>(fd);
    const auto* mc = dyn_cast_or_null<CXXConstructorDecl>(mm);
    bool move = (mc != nullptr && mc->isMoveConstructor()) || (mm != nullptr && mm->isMoveAssignmentOperator());
    bool opaque = library::usesLibraryLoanRules(*fd) || ownSummary(fd, call) == nullptr;
    for (std::size_t k = 0; k < ops.size(); ++k) {
      const Operand& src = ops[k];
      if (src.object || !types_.loanBearing(src.e->getType())) continue;
      bool moved = move && k + 1 == ops.size();
      bool byRef = !src.param.isNull() && src.param->isReferenceType() &&
                   !src.param->getPointeeType().isConstQualified();
      if (!moved && !(opaque && byRef && src.e->getType()->isRecordType())) continue;
      for (const PlaceRef& from : places(src.e, s))
        for (const PlaceRef& r : heldBy(src.e, s))
          // Bara ett lån in i samma lokala objekt: det en referensparameter
          // håller (`std::ostream& os`) är okänt, inte ett lån av den själv.
          if (from.place.root.kind == Root::object && r.place.root == from.place.root &&
              mayInvalidate(from.place, r.place)) {
            if (moved)
              return fail(call, "moves '" + text(from.place) + "' while it borrows its own '" + text(r.place) +
                                    "' (the move changes what the loan points into)");
            return fail(call, "passes '" + text(from.place) + "', which borrows its own '" + text(r.place) +
                                  "', to '" + calleeName(fd) + "', which may move it");
          }
    }
  }
  // Egen funktion med sammanfattning: exakt vad den ändrar, per operand.
  const CalleeKnowledge known = isa<CallExpr>(call) ? calleeKnowledge(fd, call) : CalleeKnowledge{};
  const Summary* own = known.summary;
  std::vector<std::vector<PlaceRef>> ownChanges(ops.size());
  std::vector<std::vector<unsigned char>> ownKeeps(ops.size());  // parallellt med ownChanges
  std::vector<char> ownDirect(ops.size(), 0), ownThrough(ops.size(), 0);
  if (own != nullptr) {
    for (const auto& [slot, path] : own->writes)
      if (const Operand* o = operandFor(ops, slot)) {
        bool viaHeld = false;
        std::vector<PlaceRef> m = mapSlot(ops, slot, path, s, &viaHeld);
        std::size_t k = static_cast<std::size_t>(o - ops.data());
        (viaHeld ? ownThrough : ownDirect)[k] = 1;
        ownChanges[k].insert(ownChanges[k].end(), m.begin(), m.end());
        ownKeeps[k].insert(ownKeeps[k].end(), m.size(), own->keepsOf(slot, path));
      }
    for (const auto& [slot, path] : own->heldWrites)
      if (const Operand* o = operandFor(ops, slot)) {
        std::vector<PlaceRef> m = heldByOperand(*o, s);
        for (PlaceRef& b : m) {
          b.loan = -1;
          if (!path.empty()) b.place.path.insert(b.place.path.end(), path.begin() + 1, path.end());
          widen(b.place);
        }
        std::size_t k = static_cast<std::size_t>(o - ops.data());
        ownThrough[k] = 1;
        ownChanges[k].insert(ownChanges[k].end(), m.begin(), m.end());
        ownKeeps[k].insert(ownKeeps[k].end(), m.size(), 0);
      }
  }
  // Operanderna som kan nå samma objekt: referensoperander (det de betecknar)
  // och lånebärande operander (det de pekar på).
  struct Reach {
    std::vector<PlaceRef> places;
    bool written;
    bool loanSet;  // ett lånebärande värde (iterator, span, lambda)
    std::size_t operand;
    bool invalidates = true;  // skrivningen ogiltigförklarar ägd lagring (inte `insert`)
    bool direct = false;      // det operanden betecknar (inte det den håller)
  };
  // Argumentets nummer (utan objektet), för `position`/`range`.
  const std::size_t firstArg = !ops.empty() && ops.front().object ? 1 : 0;
  // copies: en const T&-parameter vars värde läses innan objektet ändras.
  auto copiedIn = [&](std::size_t k) {
    return rule.copies && k >= firstArg && !ops[k].param.isNull() && ops[k].param->isLValueReferenceType() &&
           ops[k].param->getPointeeType().isConstQualified() && !operandLoanBearing(ops[k]);
  };
  // STN-168, nodeArguments: an argument that is only read while the new
  // node is built (a const T&, or a view whose loans only read).
  std::vector<char> readOnlyLoans(ops.size(), 0);
  // A view that only reads what it points to: a pointer to const,
  // std::basic_string_view, std::span<const T>, a const_iterator of a
  // contiguous container.
  auto readOnlyView = [](QualType t) {
    t = t.getNonReferenceType().getCanonicalType();
    if (t->isPointerType()) return t->getPointeeType().isConstQualified();
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
    if (spec == nullptr || !spec->getASTContext().getSourceManager().isInSystemHeader(spec->getLocation())) return false;
    std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    const TemplateArgumentList& args = spec->getTemplateArgs();
    if (n == "std::basic_string_view") return true;
    if (args.size() == 0 || args[0].getKind() != TemplateArgument::Type) return false;
    if (n == "std::span") return args[0].getAsType().isConstQualified();
    if (n == "__gnu_cxx::__normal_iterator")
      return args[0].getAsType()->isPointerType() && args[0].getAsType()->getPointeeType().isConstQualified();
    return false;
  };
  auto nodeArgument = [&](std::size_t k) {
    if (!rule.nodeArguments || k < firstArg) return false;
    if (operandLoanBearing(ops[k]) && readOnlyView(ops[k].e->getType())) return true;
    bool constRef = !ops[k].param.isNull() && ops[k].param->isLValueReferenceType() &&
                    ops[k].param->getPointeeType().isConstQualified();
    return constRef && (!operandLoanBearing(ops[k]) || readOnlyLoans[k] != 0);
  };
  auto mayPointIntoObject = [&](std::size_t k) {
    if (k < firstArg) return false;
    if (copiedIn(k) || nodeArgument(k)) return true;
    // STN-150: med `position` och interval(0,j) är j slutet på samma intervall,
    // alltså också en position i objektet (samma objekt kontrolleras för intervallet).
    bool intervalEnd = rule.position && std::ranges::any_of(rule.intervals, [&](const auto& iv) {
                         return iv.first == 0 && k == firstArg + iv.second;
                       });
    return (rule.position && k == firstArg) || intervalEnd || (rule.range && operandLoanBearing(ops[k]));
  };
  std::vector<Reach> refs;
  std::vector<PlaceRef> through;  // skrivs genom lån som operanderna håller
  std::vector<std::vector<PlaceRef>> compared;  // operander till en jämförelse
  bool port = false;
  for (std::size_t k = 0; k < ops.size(); ++k) {
    const Operand& o = ops[k];
    bool loanBearing = operandLoanBearing(o);
    bool written = false;
    std::vector<PlaceRef> held;
    bool objectPointer = o.object && o.e->getType()->isPointerType();
    QualType type = objectPointer ? o.e->getType()->getPointeeType() : o.e->getType();
    if (loanBearing)
      held = objectPointer ? heldIn(values(o.e, s), type, o.e, s)
             : o.e->isGLValue() ? heldBy(o.e, s)
                                : values(o.e, s);
    // Ett polymorft objekt, eller ett som håller en referens till ett. Inte
    // en lokal utström (STN-170 del 1): dess dynamiska typ är std:s egen,
    // och den håller inget ur programmet (ovan). STN-216: an object of a
    // final class is of that class: its own methods run, with their
    // summaries.
    // STN-258: a declared effect is all that the function does, also what
    // it reaches through the object (a call that runs that function, not
    // an override: CalleeSource::dispatched has no declared effect).
    if (const CXXRecordDecl* rd = type->getAsCXXRecordDecl();
        known.source != CalleeSource::declared && rd && rd->hasDefinition() && rd->isPolymorphic() &&
        !rd->getDefinition()->hasAttr<FinalAttr>() && localAnyStream(o.e).empty() && !ownedPolymorphic(o.e))
      port = true;
    for (const PlaceRef& r : held)
      if (const auto* f = dyn_cast_or_null<FieldDecl>(r.place.root.decl);
          f && r.place.root.kind == Root::referent && known.source != CalleeSource::declared)
        if (const CXXRecordDecl* rd = f->getType()->getPointeeCXXRecordDecl(); rd && rd->hasDefinition() && rd->isPolymorphic())
          port = true;
    if (own != nullptr) {
      written = ownDirect[k] != 0;
    } else if (o.object) {
      bool nonConst = md == nullptr || !md->isConst();
      written = effect == Effect::self || effect == Effect::writeAccess || effect == Effect::insert ||
                (effect == Effect::standard && nonConst);
    } else if (effect == Effect::standard || effect == Effect::insert) {
      bool refParam = !o.param.isNull() && o.param->isReferenceType();
      bool constRef = refParam && o.param->getPointeeType().isConstQualified();
      written = refParam && !constRef;
      if (o.param.isNull() && o.e->isGLValue()) written = true;  // variadiskt/okänt: försiktigt
    }
    // En flytt in i anropet förbrukar platsen, vad sammanfattningen än säger
    // om resten (P-d): en icke-const T&&-parameter, eller objektet i en
    // &&-kvalificerad metod, får ta innehållet (`o.value_or(std::move(v))`,
    // `std::move(o).value_or(d)`). Lån in i den ägda lagringen dör.
    if (own == nullptr && !written && !rule.forwards) {
      if (o.object)
        written = md != nullptr && md->getRefQualifier() == RQ_RValue && !md->isConst();
      else
        written = !o.param.isNull() && o.param->isRValueReferenceType() &&
                  !o.param->getPointeeType().isConstQualified();
    }
    if (byReference(o))
      refs.push_back({operandPlaces(o, s), written, false, k,
                      !(o.object && (effect == Effect::insert || appendsWithinCapacity(call, s))), true});
    if (loanBearing) {
      // En lambda (operator() const), proxy eller ett okänt anrop kan skriva
      // genom de exklusiva lånen; sammanfattningar säger när det inte händer.
      bool writesThrough = own != nullptr ? ownThrough[k] != 0
                          : effect == Effect::standard || effect == Effect::insert;
      // En std-behållares egen metod kopierar, flyttar och förstör element men
      // skriver inte genom det de lånar, om elementen inte kör användarkod.
      // Ett argument byggs in i ett element (kopieras, eller ges till dess
      // konstruktor): utan användarkod skrivs inget genom dess lån.
      if (own == nullptr && md != nullptr && inStd(*md) && !ops.empty() && ownerOperand(ops.front())) {
        QualType container = operandType(ops.front());
        QualType element = valueType(container);
        if (o.object ? elementsRunNoUserCode(element)
                     : stdOnly(element) || (elementsRunNoUserCode(element) && copiesElement(container, o.e->getType())))
          writesThrough = false;
      }
      // En implicit eller defaulted operator= kopierar eller flyttar fält för
      // fält: lånebärande fält (vyer, pekare) får nya värden, men inget skrivs
      // genom det de pekar på, om ingen användarkod körs.
      if (md != nullptr && (md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator()) &&
          !md->isUserProvided()) {
        std::set<const CXXRecordDecl*, SrcLess> seen;
        if (memberwiseRunsNoUserCode(fd_.getASTContext().getCanonicalTagType(md->getParent()), seen)) writesThrough = false;
      }
      // STN-154: en lambda som skriver det den fångar med referens skriver
      // genom sina lån också i en std-funktion som själv bara läser
      // (`find_if` är `access`): anropet kör lambdan.
      if (own == nullptr && !writesThrough)
        if (const CXXRecordDecl* lrd = type->getAsCXXRecordDecl(); lrd != nullptr && lrd->isLambda())
          writesThrough = lambdaWritesCaptures(*lrd);
      std::vector<PlaceRef> excl;
      for (const PlaceRef& r : held)
        if (r.exclusive) excl.push_back(r);
      readOnlyLoans[k] = excl.empty() && !held.empty();
      if (writesThrough && own == nullptr) through.insert(through.end(), excl.begin(), excl.end());
      // G3: a writable pointer (`int*`) copied from what a parameter holds
      // (`int* q = v[0];` with a `const std::vector<int*>& v`) borrows it
      // shared, as the read of v does, but writes through it are allowed:
      // the const of v is shallow. For the alias check it writes.
      bool heldWritable = false;
      if (type->isPointerType() && !type->getPointeeType().isConstQualified())
        for (const PlaceRef& r : held) heldWritable = heldWritable || r.place.root.held;
      // Iteratorer, vyer och pekare får överlappa varandra (ett intervall);
      // dolda referenser (lambdafångst, referensmedlem) får inte.
      const CXXRecordDecl* rd = type->getAsCXXRecordDecl();
      bool positions = type->isPointerType() || (rd != nullptr && isGslPointer(rd));
      refs.push_back({held, writesThrough && (!excl.empty() || heldWritable), positions, k});
      // En jämförelse kräver samma objekt bara för positioner (iteratorer,
      // pekare). En vy (string_view, span) är själv ett intervall, med
      // begin(): `==` jämför innehållet (pork_examples_2/10).
      bool range = rd != nullptr && rd->hasDefinition() &&
                   !lookupName(*rd->getDefinition(), "begin").empty();
      compared.push_back(range ? std::vector<PlaceRef>{} : held);
    }
  }
  // Kontrollerna nedan (STN-74, STN-77, G3) ändrar inte tillståndet och görs
  // bara i kontrollpasset. I fixpunkten gör fail ingenting, men `return
  // fail(...)` avbröt ändå överföringen och hoppade över anropets effekter:
  // fler lån in kunde ge färre ut, och fixpunkten svänga
  // (`object.emplace(k, std::move(value)); value = Node(std::move(object));`
  // när value lånar sig självt, korpus 168).
  if (checking_) {
  // A stored loan can change what an external object holds. From that
  // point the entry condition no longer proves separation, also at joins.
  auto separated = [&](const Root& a, const Root& b) {
    if (a.held == b.held || !s.heldOutside.empty() || !ownParameterOrSelf(a.held ? b : a)) return false;
    auto holder = holderSlot(a.held ? a : b);
    auto input = holderSlot(a.held ? b : a);
    if (!holder || !input) return false;
    for (auto [h, i] : spanInputs(fd_, types_))
      if (h == static_cast<unsigned>(*holder) && i == static_cast<unsigned>(*input)) return true;
    return false;
  };
  // A local owner can have acquired an external allocation by move,
  // including a move into a value parameter followed by another move.
  // Only rely on a local root for storage that moves by copying its bytes.
  auto movableStorage = [&](const Root& r) {
    if (r.kind != Root::object && r.kind != Root::temporary && r.kind != Root::extended) return false;
    QualType t = placeRootType(r);
    return t.isNull() || t->isIncompleteType() || types_.loanBearing(t) ||
           !t.isTriviallyCopyableType(fd_.getASTContext());
  };
  if (fd != nullptr) {
    for (auto [h, i] : spanInputs(*fd, types_)) {
      const Operand* holder = operandFor(ops, h);
      const Operand* input = operandFor(ops, i);
      // operands() can omit streams and format literals. In that case
      // the remaining operands need not have their formal slot numbers.
      if (ops.size() != firstArg + fd->getNumParams() || !holder || !input)
        return fail(call, "cannot identify the span and buffer arguments of '" + calleeName(fd) + "'");
      auto targets = heldByOperand(*holder, s);
      auto sources = operandPlaces(*input, s);
      if (targets.empty() || sources.empty())
        return fail(call, "cannot establish separate storage for the span and buffer in '" + calleeName(fd) + "'");
      for (const PlaceRef& target : targets)
        for (const PlaceRef& source : sources)
          // A local shared owner can be a copy or the result of weak_ptr::lock.
          // Its storage can still be what an unknown external span points
          // into, even when the owner itself is local (STN-236).
          if (target.place.root == kOutside || source.place.root == kOutside ||
              sharedForm(target.place) || sharedForm(source.place) ||
              movableStorage(target.place.root) || movableStorage(source.place.root) ||
              (mayOverlap(target.place, source.place, false) && !separated(target.place.root, source.place.root)))
            return fail(call, "the span held by " + (h == 0 ? std::string("the receiver") : "argument " + std::to_string(h)) +
                                  " of '" + calleeName(fd) + "' may point into the buffer '" + text(source.place) + "'");
    }
  }
  // STN-74: ett argument av behållarens egen iteratortyp (insert, erase,
  // emplace_hint ...) ska peka in i objektet: allt det lånar ska kunna vara
  // objektet ([sequence.reqmts]: p är en iterator i a). Oberoende av
  // summaries/std.txt: en saknad rad får inte göra modellen osund.
  // splice/splice_after tar avsiktligt iteratorer in i den andra listan:
  // bara positionen (första argumentet) gäller där.
  if (md != nullptr && !ops.empty() && ops.front().object && isOwnerMethod(*md)) {
    std::vector<PlaceRef> object = operandPlaces(ops.front(), s);
    std::string fname = md->getNameAsString();
    bool splice = fname == "splice" || fname == "splice_after";
    for (std::size_t k = firstArg; k < ops.size(); ++k) {
      if (splice && k != firstArg) continue;
      unsigned param = static_cast<unsigned>(k - firstArg);
      if (param >= md->getNumParams() || !ownIterator(*md->getParent(), md->getParamDecl(param)->getType()))
        continue;
      // STN-142: ett intervall som inte börjar i första parametern är
      // indata (s.replace(i1, i2, j1, j2): [j1, j2) var som helst,
      // [string.replace]); att det är ett intervall kontrolleras för sig.
      if (std::ranges::any_of(rule.intervals, [&](const auto& iv) {
            return iv.first >= 1 && (param == iv.first || param == iv.second);
          }))
        continue;
      // En mallparameter (insert(p, InputIt i, InputIt j)) som deducerats
      // till behållarens iteratortyp är ett intervall någon annanstans ifrån.
      if (md->getPrimaryTemplate() != nullptr)
        if (const FunctionDecl* pattern = md->getTemplateInstantiationPattern();
            pattern != nullptr && param < pattern->getNumParams() &&
            pattern->getParamDecl(param)->getType().getNonReferenceType()->getAs<TemplateTypeParmType>() != nullptr)
          continue;
      const Operand& o = ops[k];
      std::vector<PlaceRef> held = o.e->isGLValue() ? heldBy(o.e, s) : values(o.e, s);
      std::string name = calleeName(fd);
      if (held.empty() || object.empty())
        return fail(call, "the iterator argument of '" + name + "' must point into its object");
      for (const PlaceRef& h : held) {
        bool into = false;
        for (const PlaceRef& b : object) into = into || mustPointInto(h.place, b.place);
        if (!into)
          return fail(call, "the iterator argument of '" + name + "' must point into '" +
                                text(object.front().place) + "', not '" + text(h.place) + "'");
      }
    }
  }
  // Jämförelse av två iteratorer: de måste peka in i samma objekt (annars UB).
  // [type.info]: == and != between two std::type_info compare the types,
  // not positions: the objects need not be the same (STN-212).
  const auto* typeInfo = fd != nullptr && ops.size() == 2
                             ? ops[0].e->getType().getNonReferenceType()->getAsCXXRecordDecl()
                             : nullptr;
  const bool typeCompare = typeInfo != nullptr && typeInfo->getQualifiedNameAsString() == "std::type_info" &&
                           sm_.isInSystemHeader(typeInfo->getLocation());
  if (fd != nullptr && comparison(fd->getOverloadedOperator()) && compared.size() == 2 && ops.size() == 2 &&
      !typeCompare && !rangeForBounds(ops[0].e, ops[1].e)) {
    // Varje möjligt ursprung ska vara samma objekt (it = c ? v.begin() : w.begin()).
    if (!compared[0].empty() && !compared[1].empty())
      if (auto d = differentObjects(compared[0], compared[1]))
        return fail(call, "compares '" + d->first + "' with '" + d->second + "', which are not known to be the same object");
  }
  // STN-136: j - i för två iteratorer kräver samma sekvens
  // ([iterator.requirements.general]); it - n har bara en lånebärande operand.
  if (fd != nullptr && fd->getOverloadedOperator() == OO_Minus && compared.size() == 2 && ops.size() == 2 &&
      !compared[0].empty() && !compared[1].empty())
    if (auto d = differentObjects(compared[0], compared[1]))
      return fail(call, "subtracts '" + d->second + "' from '" + d->first + "', which are not known to be the same object");
  // STN-77: argumentrollerna står i summaries/std.txt (interval(i,j)). Utan
  // rad och med två eller fler iteratorer är rollerna okända: avvisas.
  if (freeStdFunction(fd)) {
    std::size_t iterators = 0;
    for (const Reach& r : refs) iterators += r.loanSet ? 1 : 0;
    if (iterators >= 2 && rule.origin.empty())
      return fail(call, "the iterator arguments of '" + calleeName(fd) +
                            "' have no roles in summaries/std.txt (interval(i,j))");
  }
  // Ett intervall (first, last) pekar in i samma objekt; std::sort(v.begin(),
  // w.end()) är inget intervall. STN-135: också en std-konstruktor med
  // interval(i,j) i sin rad (subrange{first, last}, span(first, last),
  // vector(first, last)). STN-137: också en std-medlemsfunktion med en sådan
  // rad (x.assign(first, last), x.insert(p, first, last)).
  if (freeStdFunction(fd) ||
      (fd != nullptr && sm_.isInSystemHeader(fd->getLocation()) && !rule.intervals.empty()))
    for (std::size_t i = 0; i < refs.size(); ++i)
      for (std::size_t j = i + 1; j < refs.size(); ++j) {
        if (!refs[i].loanSet || !refs[j].loanSet || !inInterval(rule, refs[i].operand, refs[j].operand, firstArg))
          continue;
        if (refs[i].places.empty() || refs[j].places.empty()) continue;
        if (auto d = differentObjects(refs[i].places, refs[j].places))
          return fail(call, "the range (first, last) of '" + calleeName(fd) + "' is '" + d->first +
                                "' to '" + d->second + "', which are not known to be the same object");
      }
  // G3 genom referensfält: anropet skriver det ett referensfält når
  // (absoluta platser, Spawner::game_). En referensoperand in i samma plats
  // ändras under anropet (`use(s, s.first())` där use gör s.clear()).
  if (own != nullptr)
    for (const Reach& r : refs) {
      if (!r.direct) continue;
      for (const Place& aw : own->absoluteWrites)
        for (const Place& w : atCaller(aw, fd, ops, call, s))
          for (const PlaceRef& a : r.places) {
            // Ett objekt utanför funktionen (en parameter) kan självt ligga i
            // det referensfältet når (`other(s, q)` med q ett element i
            // s.game_.players): inte bara lån i ägd lagring.
            if (mayInvalidate(w, a.place) || overlap(w, a.place) ||
                (external(a.place.root) && !(a.place.root == w.root) && mayAlias(w.root, a.place.root, false)))
              return fail(call, "operand '" + text(a.place) + "' of the call to '" +
                                    (calleeName(fd)) + "' may be changed by the call " +
                                    (w == aw || !capturedByLambda(aw) ? "through a reference field"
                                                                      : "through what the lambda captures by reference") +
                                    " ('" + text(w) + "')");
          }
    }
  // STN-236: the call writes the object behind a std::shared_ptr<T> through
  // some owner; an operand that borrows from the object of any owner of a T
  // may be changed under the call (`bump(sp, sp->v[0])`).
  if (own != nullptr)
    for (const Reach& r : refs) {
      if (!r.direct) continue;
      for (const Place& w : own->sharedWrites)
        for (const PlaceRef& a : r.places)
          if (mayInvalidate(w, a.place) || sharedOverlap(w, a.place))
            return fail(call, "operand '" + text(a.place) + "' of the call to '" + calleeName(fd) +
                                  "' may be changed by the call through another owner ('" + text(w) + "', STN-236)");
    }
  // [string.copy], [string.view.ops]: s.copy(d, n, pos) writes through d
  // by traits::copy, whose source and destination shall not overlap
  // ([char.traits.require]). The member is const, so the checks below see
  // only reads of s: d shall not reach what s reaches.
  if (fd != nullptr && firstArg == 1 && ops.size() > 1 && stringCopy(*fd))
    for (const Reach& a : refs)
      for (const Reach& b : refs)
        if (a.operand == 0 && b.operand == 1)
          for (const PlaceRef& x : a.places)
            for (const PlaceRef& y : b.places)
              if (mayOverlap(x.place, y.place, false))
                return fail(call, "the destination of the call to '" + calleeName(fd) +
                                      "' may point into the characters it copies ('" + text(y.place) + "')");
  // G3: två operander som kan nå samma objekt, där en skrivs. Två
  // lånebärande värden får överlappa (ett iteratorpar är ett intervall).
  for (std::size_t i = 0; i < refs.size(); ++i)
    for (std::size_t j = i + 1; j < refs.size(); ++j) {
      // two iterator parameters of one type of the program's own
      // function point into one object (the callee takes them so); the
      // arguments must, and then they are a range, not an alias.
      if (fd != nullptr && !library::usesLibraryLoanRules(*fd) && refs[i].loanSet && refs[j].loanSet && refs[i].operand >= firstArg &&
          refs[j].operand >= firstArg) {
        unsigned pi = static_cast<unsigned>(refs[i].operand - firstArg);
        unsigned pj = static_cast<unsigned>(refs[j].operand - firstArg);
        if (pi < fd->getNumParams() && pj < fd->getNumParams()) {
          const ParmVarDecl* gi = iteratorGroup(*fd, fd->getParamDecl(pi));
          if (gi != nullptr && gi == iteratorGroup(*fd, fd->getParamDecl(pj))) {
            if (refs[i].places.empty() || refs[j].places.empty())
              return fail(call, "the iterator arguments " + std::to_string(pi + 1) + " and " + std::to_string(pj + 1) +
                                    " of '" + calleeName(fd) + "' must point into the same object");
            if (auto d = differentObjects(refs[i].places, refs[j].places))
              return fail(call, "the iterator arguments " + std::to_string(pi + 1) + " and " + std::to_string(pj + 1) +
                                    " of '" + calleeName(fd) + "' are '" + d->first + "' and '" + d->second +
                                    "', which are not known to be the same object");
            continue;
          }
        }
      }
      if (!refs[i].written && !refs[j].written) continue;
      if (refs[i].operand == refs[j].operand) continue;  // samma operand
      // a position in a range argument (positionIn), or its begin
      // (beginOf), of a range form of a std::ranges algorithm.
      if (own == nullptr && rangePosition(rule, refs[i].operand, refs[j].operand, firstArg, ops)) continue;
      // STN-112: två pekare till en egen funktion är som två referenser
      // (copy(&a, &a)); bara std-iteratorer och -vyer bildar intervall.
      // LC11 (granskning 2026-12-04): likaså två vyer eller iteratorer
      // (two_spans(m, m)): den egna funktionen räknar två parametrars
      // referenter som olika objekt (mayAlias).
      bool pointerPair = fd != nullptr && !library::usesLibraryLoanRules(*fd);
      if (refs[i].loanSet && refs[j].loanSet && !pointerPair) {
        // STN-77: en std-funktion utan sammanfattning som kan skriva genom
        // iteratorerna: överlappande iteratorer måste vara ett intervall
        // (first, last). std::copy(b, e, d) med d i [b, e) är UB.
        if (own == nullptr && effect == Effect::standard && freeStdFunction(fd) &&
            !inInterval(rule, refs[i].operand, refs[j].operand, firstArg) &&
            !bothInput(rule, refs[i].operand, refs[j].operand, firstArg) &&
            !samePosition(rule, refs[i].operand, refs[j].operand, firstArg, ops) &&
            !offsetPosition(rule, refs[i].operand, refs[j].operand, firstArg, ops))
          for (const PlaceRef& a : refs[i].places)
            for (const PlaceRef& b : refs[j].places)
              if (mayOverlap(a.place, b.place, false) && !separated(a.place.root, b.place.root)) {
                std::string places = "'" + text(a.place) + "'";
                if (a.place != b.place) places += " and '" + text(b.place) + "'";
                return fail(call, "iterator arguments " + std::to_string(refs[i].operand + 1) + " and " +
                                      std::to_string(refs[j].operand + 1) + " of '" + calleeName(fd) +
                                      "' may point into the same object (" + places +
                                      "). The algorithm may write through one of them. "
                                      "Use iterators into separate objects");
              }
        continue;
      }
      // Sammanfattningen säger att argumentet får peka in i objektet (en position).
      const Operand& oi = ops[refs[i].operand];
      const Operand& oj = ops[refs[j].operand];
      if ((oi.object && mayPointIntoObject(refs[j].operand)) || (oj.object && mayPointIntoObject(refs[i].operand)))
        continue;
      // Positionen och värdet som kopieras in får båda peka in i objektet
      // (v.insert(v.begin(), v[0])).
      if ((copiedIn(refs[i].operand) && mayPointIntoObject(refs[j].operand)) ||
          (copiedIn(refs[j].operand) && mayPointIntoObject(refs[i].operand)))
        continue;
      if (distinctElements(oi.e, oj.e)) continue;  // STN-86: values[0], values[1]
      // [utility.swap]: std::swap(v[i], v[j]) of a trivially copyable
      // type is copies of the bits, defined when i == j. Not for other
      // types: a self move assignment, and std may assume an rvalue
      // reference argument is unique ([res.on.arguments]/1.3).
      if (selfSwapDefined(fd, call, oi.e, oj.e)) continue;
      if (types_.owningFields().permitsSelf(fd)) {
        const auto* lhs = dyn_cast<DeclRefExpr>(oi.e->IgnoreParens());
        const auto* rhs = dyn_cast<DeclRefExpr>(oj.e->IgnoreParens());
        const auto* local = lhs ? dyn_cast<VarDecl>(lhs->getDecl()) : nullptr;
        if (local && rhs && local == rhs->getDecl() && local->hasLocalStorage() &&
            !local->getType()->isReferenceType()) continue;
      }
      if (selfAssignDefined(fd) || guardedSelfMove(call, types_.owningFields())) continue;
      for (const PlaceRef& a : refs[i].places)
        for (const PlaceRef& b : refs[j].places)
          if (mayOverlap(a.place, b.place, false) && !separated(a.place.root, b.place.root))
            return fail(call, "operands '" + text(a.place) + "' and '" + text(b.place) + "' of the call to '" +
                                  (calleeName(fd)) +
                                  "' may be the same object and one is changed");
    }
  }
  // STN-89: det ett anrop utan egen sammanfattning kan ändra kan vara tomt
  // efteråt; nya element i en behållare kommer ur argumenten.
  if (own == nullptr && effect != Effect::identity) {
    bool stdCallee = fd != nullptr && library::usesLibraryLoanRules(*fd);
    bool anyWritten = false;
    std::vector<Place> emptied;
    for (const Reach& w : refs) {
      if (!w.written) continue;
      anyWritten = true;
      const Operand& o = ops[w.operand];
      QualType t = o.object && o.e->getType()->isPointerType() ? o.e->getType()->getPointeeType()
                                                                : o.e->getType().getNonReferenceType();
      // STN-112: en pekare som anropet skriver kan vara null efteråt
      // (std::ranges::swap(p, z) med z == nullptr). swap och exchange
      // sätter sedan det exakta tillståndet (swaps, exchanges).
      if (!w.loanSet && t->isPointerType()) {
        for (const PlaceRef& r : w.places) emptied.push_back(norm(r.place));
        continue;
      }
      if (w.loanSet) continue;
      // Ett observerande pekarfält i det anropet skriver kan vara null efteråt.
      {
        std::vector<const FieldDecl*> path;
        std::vector<std::vector<const FieldDecl*>> obs;
        observingPaths(t, path, obs);
        for (const PlaceRef& r : w.places)
          for (const auto& op : obs) {
            Place p = norm(r.place);
            p.path.insert(p.path.end(), op.begin(), op.end());
            emptied.push_back(p);
          }
      }
      if (!containsUnique(t)) continue;
      if (o.object && (rule.keepsElements || rule.insertsArguments)) {
        // value_type (std::map: pair<const K, V>), inte första mallargumentet (K).
        QualType el = valueType(t);
        if (el.isNull()) el = elementType(t);
        if (!rule.insertsArguments || el.isNull() || !containsUnique(el)) continue;
        std::vector<const Operand*> args;
        for (const Operand& a : ops)
          if (!a.object && !operandLoanBearing(a)) args.push_back(&a);
        bool newEmpty = args.empty();
        if (isValuelessOwner(el)) {
          // STN-196, STN-197: every constructor makes the object (T() without
          // arguments); only a copy or a move of one that may be valueless
          // gives one, and an owner inside T may still be empty.
          newEmpty = containsUnique(elementType(el));
          for (const Operand* a : args)
            if (isValuelessOwner(a->e->getType())) newEmpty = newEmpty || valueMaybeEmpty(a->e, s);
        } else if (!newEmpty && isUniquePtr(el)) {
          for (const Operand* a : args) newEmpty = newEmpty || valueMaybeEmpty(a->e, s);
        } else if (!newEmpty) {
          newEmpty = args.size() != 1 ||
                     !fd_.getASTContext().hasSameUnqualifiedType(args[0]->e->getType().getNonReferenceType(), el) ||
                     valueMaybeEmpty(args[0]->e, s);
        }
        // ett element som std bygger med en egen konstruktor ur argument
        // utan unique_ptr: bara de delar som någon konstruktor kan lämna tomma.
        std::optional<std::vector<Path>> parts;
        if (newEmpty && !args.empty() && !isUniquePtr(el) &&
            std::ranges::none_of(args, [&](const Operand* a) { return containsUnique(a->e->getType()); }))
          parts = constructorEmptyParts(el, fd);
        // the element appended last is the one just given.
        if (!newEmpty && appendsAtBack(call, fd))
          for (const PlaceRef& r : w.places) pushedBack_.push_back(norm(r.place));
        if (newEmpty)
          for (const PlaceRef& r : w.places) {
            Place n = opened(norm(r.place));
            if (!parts) {
              emptied.push_back(n);
              continue;
            }
            for (const Path& q : *parts) {
              Place m = n;
              m.path.insert(m.path.end(), q.begin(), q.end());
              emptied.push_back(m);
            }
          }
        continue;
      }
      // Över enheter: ett `std::unique_ptr<T>&`-argument till en egen
      // funktion utan definition här antas behållet, som ett villkor på den
      // anropades sammanfattning (kärnan prövar det).
      if (keptAssumption(call, fd, o, w.operand - firstArg, w.places)) continue;
      for (const PlaceRef& r : w.places) emptied.push_back(norm(r.place));
    }
    for (const Reach& w : refs)
      if (w.written && w.loanSet) {
        const Operand& o = ops[w.operand];
        QualType t = o.object && o.e->getType()->isPointerType() ? o.e->getType()->getPointeeType()
                                                                  : o.e->getType().getNonReferenceType();
        if (reachesUnique(t))
          for (const PlaceRef& r : w.places) emptied.push_back(norm(r.place));
      }
    for (const Place& e : emptied) setEmpty(e, s);
    if (anyWritten && !stdCallee) s.outsideEmpty = true;
  }
  if (own != nullptr) {
    for (std::size_t k = 0; k < ownChanges.size(); ++k)
      for (std::size_t i = 0; i < ownChanges[k].size(); ++i)
        changeKeeping(ownChanges[k][i].place, call, s, ownKeeps[k][i]);
    for (const Place& aw : own->absoluteWrites) {
      const unsigned char bits = own->absoluteKeepsOf(aw);
      for (const Place& p : atCaller(aw, fd, ops, call, s)) changeKeeping(p, call, s, bits);
    }
    for (const Place& sw : own->sharedWrites) change(sw, call, s);  // STN-236
    // STN-93: lånen den anropade lagrar i sina operander.
    for (const Summary::Store& st : own->stores) {
      if (error_) return;
      std::vector<PlaceRef> where = mapSlot(ops, st.slot, st.path, s);
      std::vector<PlaceRef> incoming;
      if (st.src.slot < 0) incoming = atCaller(st.src.place, st.src.exclusive, fd, ops, call, s);
      else incoming = mapRet(ops, st.src, s);
      for (PlaceRef& r : incoming) r.loan = -1;
      if (incoming.empty()) continue;
      for (const PlaceRef& w : where) {
        const VarDecl* vd = w.place.path.empty() ? rootVar(w.place) : localHolder(w.place);
        if (vd != nullptr && vd->hasLocalStorage() && !vd->getType()->isReferenceType() &&
            vd->getParentFunctionOrMethod() == &fd_) {
          growLocal(vd, incoming, call, s, false);
        } else if (w.place.root.kind == Root::referent || w.place.root.kind == Root::self) {
          escape(incoming, call, "may store");
          if (!error_) storeOutside({w}, incoming, call, s);
        } else {
          return fail(call, "cannot follow the loans the call may store in '" + text(w.place) + "'");
        }
        if (error_) return;
      }
    }
  } else {
    for (const Reach& w : refs) {
      if (!w.written || w.loanSet) continue;
      if (!w.invalidates) {
        // STN-95: insättningen behåller elementen men inte iteratorerna.
        if ((rule.invalidatesIterators || appendsWithinCapacity(call, s)) && ops[w.operand].object)
          for (const PlaceRef& r : w.places) change(r.place, call, s, false, true);
        else
          // An insertion that ends no loan (std::set::insert) still writes.
          for (const PlaceRef& r : w.places)
            changeKeeping(r.place, call, s, kKeepsPointees | kKeepsAddresses | kKeepsPositions);
        continue;
      }
      const Operand& o = ops[w.operand];
      QualType t = o.object && o.e->getType()->isPointerType() ? o.e->getType()->getPointeeType()
                                                                : o.e->getType().getNonReferenceType();
      bool keeps = fd != nullptr && library::usesLibraryLoanRules(*fd) && o.object && rule.keepsValues && isUniquePtr(elementType(t));
      // The object of a call that reaches a polymorphic object: a loan
      // that ends is reported as the call's, as changeOutside does.
      if (o.object && port && effect == Effect::standard) portCall_ = calleeName(fd);
      for (const PlaceRef& r : w.places) {
        if (keeps) change(r.place, call, s, keeps);
        else changeParts(r.place, t, call, s);  // STN-129
      }
      portCall_.clear();
    }
    // Också insättning (std::deque, std::list, std::map): de nya elementen
    // kan hålla lån ur argumenten.
    // STN-170, STN-171: std:s `<<`, `>>` och getline på en lokal ström
    // kopierar tecken och lagrar inget lån i strömmen
    // ([ostream.formatted.reqmts], [istream.formatted.reqmts], [string.io]).
    // insert_or_assign is a writeAccess that also inserts its arguments.
    if ((effect == Effect::standard || effect == Effect::insert ||
         (effect == Effect::writeAccess && rule.insertsArguments)) &&
        !localStreamCall(call)) {
      // emplace_back(args...) and the like construct the element
      // from args; an argument copied into it is not stored as a loan.
      std::vector<Operand> stored = ops;
      if (std::set<const Expr*> copied = copiedIntoElement(ops, md); !copied.empty())
        std::erase_if(stored, [&](const Operand& o) { return !o.object && copied.contains(o.e); });
      storedByCall(stored, md, rule.exchanges || rule.copiesIn, call, s, pairParts(stored, rule, md));
    }
  }
  if (md != nullptr && md->getParent()->isLambda() && !ops.empty() && ops.front().object) {
    storedByLambda(*md, ops, call, s);
    if (error_) return;
  }
  if (port && effect == Effect::standard) {
    changeOutside(call, s, calleeName(fd));
    // Implementationen kan också tömma det (`u_.reset()` genom en
    // kontextreferens); en vakt före anropet gäller inte efter det.
    std::erase_if(s.full, [](const Place& f) { return external(f.root); });
    std::erase_if(s.nonEmpty, [](const Place& f) { return external(f.root); });
    std::erase_if(s.backFull, [](const Place& f) { return external(f.root); });
    std::erase_if(s.elementsFull, [](const Place& f) { return external(f.root); });
    s.externalEmpty = true;
  }
  // insert(p, x): skrivningen genom positionen flyttar också bara elementen.
  bool keepsThrough = own == nullptr && fd != nullptr && library::usesLibraryLoanRules(*fd) &&
                      rule.keepsValues && !ops.empty() && ops.front().object &&
                      isUniquePtr(elementType(ops.front().e->getType()->isPointerType()
                                                  ? ops.front().e->getType()->getPointeeType()
                                                  : ops.front().e->getType().getNonReferenceType()));
  for (const PlaceRef& r : through) change(r.place, call, s, keepsThrough);
}

// Ett anrop utan sammanfattning kan lagra lån i ett lånebärande objekt som det
// får ändra (`void point_at(Cursor& out, const std::string& s) { out.text = s; }`):
// efter anropet lånar objektet också det som de andra operanderna når. En
// lokal variabel får lånen; en parameter eller *this får inga lån av något som
// inte överlever funktionen, och sammanfattningen blir okänd (anroparna ser då
// samma effekt); annat kan modellen inte följa.
// STN-168: emplace(k, v) i en map (`pairArguments` i std.txt) med exakt två
// argument efter en eventuell position, och inte piecewise_construct:
// elementet är pair(k, v) ([pairs.pair]). Svaret: argumentet -> den del av
// value_type det initierar. Tomt = okänt, hela elementet (som förut).
std::map<const Expr*, QualType, SrcLess> LoanChecker::pairParts(const std::vector<Operand>& ops, const LoanRule& rule,
                                                                const CXXMethodDecl* md) const {
  if (!rule.pairArguments || ops.empty() || !ops.front().object) return {};
  std::vector<const Expr*> args;
  for (const Operand& o : ops)
    if (!o.object) args.push_back(o.e);
  if (rule.position && !args.empty()) args.erase(args.begin());
  // [map.modifiers], [unord.map.modifiers]: try_emplace(k, args...) builds
  // the key from k alone and the mapped value from args, for any number
  // of args; only k is known here unless there is exactly one more.
  bool tryEmplace = md != nullptr && md->getIdentifier() != nullptr && md->getName() == "try_emplace";
  if (tryEmplace ? args.empty() : args.size() != 2) return {};
  QualType first = args[0]->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
  if (const CXXRecordDecl* rd = first->getAsCXXRecordDecl();
      rd != nullptr && inStd(*rd) && rd->getName() == "piecewise_construct_t")
    return {};
  QualType target = ops.front().e->getType();
  if (target->isPointerType()) target = target->getPointeeType();
  const auto* pair = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      valueType(target).isNull() ? nullptr : valueType(target).getCanonicalType()->getAsCXXRecordDecl());
  if (pair == nullptr || !inStd(*pair) || pair->getName() != "pair" || pair->getTemplateArgs().size() != 2 ||
      pair->getTemplateArgs()[0].getKind() != TemplateArgument::Type ||
      pair->getTemplateArgs()[1].getKind() != TemplateArgument::Type)
    return {};
  std::map<const Expr*, QualType, SrcLess> parts{{args[0], pair->getTemplateArgs()[0].getAsType()}};
  if (args.size() == 2) parts.emplace(args[1], pair->getTemplateArgs()[1].getAsType());
  return parts;
}

// emplace_back/emplace_front(args...) of vector, deque, list and
// forward_list, emplace(pos, args...) of the first three, and
// optional::emplace(args...): the arguments copied into the new element.
std::set<const Expr*> LoanChecker::copiedIntoElement(const std::vector<Operand>& ops, const CXXMethodDecl* md) {
  if (md == nullptr || !inStd(*md) || ops.empty() || !ops.front().object) return {};
  std::string cls = md->getParent()->getNameAsString();
  std::string name = md->getNameAsString();
  bool sequence = cls == "vector" || cls == "deque" || cls == "list" || cls == "forward_list";
  unsigned skip = 0;
  if (sequence && (name == "emplace_back" || name == "emplace_front")) skip = 0;
  else if (sequence && cls != "forward_list" && name == "emplace") skip = 1;
  else if (cls == "optional" && name == "emplace") skip = 0;
  else return {};
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(md->getParent());
  if (spec == nullptr || spec->getTemplateArgs().size() == 0 ||
      spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return {};
  std::vector<const Expr*> args;
  for (const Operand& o : ops)
    if (!o.object) args.push_back(o.e);
  if (args.size() <= skip) return {};
  args.erase(args.begin(), args.begin() + skip);
  return copiedIntoBuilt(md, spec->getTemplateArgs()[0].getAsType(), args);
}

void LoanChecker::storedByCall(const std::vector<Operand>& ops, const CXXMethodDecl* md, bool exchanges, const Expr* call,
                  State& s, const std::map<const Expr*, QualType, SrcLess>& parts) {
  for (std::size_t k = 0; k < ops.size(); ++k) {
    const Operand& o = ops[k];
    QualType target;
    std::vector<PlaceRef> where;
    if (o.object) {
      if (md != nullptr && md->isConst()) continue;
      target = o.e->getType()->isPointerType() ? o.e->getType()->getPointeeType() : o.e->getType();
      where = operandPlaces(o, s);
    } else if (!o.param.isNull() && o.param->isLValueReferenceType()) {
      if (o.param->getPointeeType().isConstQualified()) continue;
      target = o.param->getPointeeType();
      where = places(o.e, s);
    } else if (!o.param.isNull() && o.param->isPointerType()) {
      if (o.param->getPointeeType().isConstQualified()) continue;
      target = o.param->getPointeeType();
      where = values(o.e, s);
    } else if (o.param.isNull() && o.e->isGLValue()) {  // variadiskt/okänt
      target = o.e->getType();
      where = places(o.e, s);
    } else if (QualType r = writableReferent(o.e->getType()); !r.isNull()) {
      // STN-117: en iterator eller pekare som värde (std::fill(first, last, w),
      // utdata till std::copy): det den pekar på kan få lånen.
      target = r;
      where = values(o.e, s);
    } else {
      continue;
    }
    if (!types_.loanBearing(target)) continue;
    // STN-93: a string copies characters from a span. The forwarding
    // reference does not let the string rebind the source span. The call
    // still checks overlap and invalidates loans into the string.
    if (!o.object && md != nullptr && md->getIdentifier() != nullptr &&
        (md->getName() == "append_range" || md->getName() == "assign_range") &&
        md->getParent()->getNameAsString() == "basic_string" && inStd(*md) &&
        sm_.isInSystemHeader(md->getLocation())) {
      const auto* span = dyn_cast_or_null<ClassTemplateSpecializationDecl>(target->getAsCXXRecordDecl());
      if (span != nullptr && span->getSpecializedTemplate()->getQualifiedNameAsString() == "std::span" &&
          span->getTemplateArgs()[0].getAsType()->isAnyCharacterType())
        continue;
    }
    // STN-117: en algoritm som bara kopierar element av målets typ (fill,
    // copy, move, swap_ranges; inga anropsbara argument): målet får det
    // källan håller, inte ett lån av källan själv.
    bool elementCopy = false;
    if (!o.object && !writableReferent(o.e->getType()).isNull() && md == nullptr) {
      auto sameType = [&](QualType t) {
        return !t.isNull() && fd_.getASTContext().hasSameUnqualifiedType(t.getCanonicalType(),
                                                                         target.getCanonicalType());
      };
      elementCopy = true;
      for (std::size_t j = 0; j < ops.size(); ++j) {
        if (j == k) continue;
        QualType t = ops[j].e->getType().getNonReferenceType();
        bool ok = (iteratorType(t) && sameType(iteratorReferent(t))) || sameType(t) || t->isIntegralOrEnumerationType();
        elementCopy = elementCopy && ok;
      }
    }
    std::vector<PlaceRef> incoming;
    // own[i]: incoming[i] comes from an iterator of a std container that
    // points into the object the member function is called on
    // (`v.insert(v.begin(), x)`, `v.insert(v.end(), v.begin(), v.end())`):
    // a position in the object, or what its own elements already hold.
    // Neither is a new loan of the object's storage (STN-92).
    std::vector<bool> own;
    auto intoObject = [&](const Operand& other) {
      if (!o.object || md == nullptr || !inStd(*md)) return false;
      const CXXRecordDecl* rd = other.e->getType().getNonReferenceType()->getAsCXXRecordDecl();
      if (rd == nullptr || !inStd(*rd) || rd->getNameAsString().find("iterator") == std::string::npos) return false;
      std::vector<PlaceRef> at = values(other.e, s);
      if (at.empty()) return false;
      for (const PlaceRef& r : at) {
        bool inside = false;
        for (const PlaceRef& w : where)
          inside = inside || (w.place.root == r.place.root && w.place.path.size() <= r.place.path.size() &&
                              std::equal(w.place.path.begin(), w.place.path.end(), r.place.path.begin()));
        if (!inside) return false;
      }
      return true;
    };
    bool fromOwn = false;  // of the operand whose loans are being added
    for (std::size_t j = 0; j < ops.size(); ++j) {
      own.resize(incoming.size(), fromOwn);
      fromOwn = false;
      if (j == k) continue;
      const Operand& other = ops[j];
      fromOwn = intoObject(other);
      // STN-199, [func.wrap.func.con]: `f = callable` keeps a copy of a
      // callable that holds no loans (LocalCheck allows no other).
      if (o.object && md != nullptr && stdFunctionConversion(*md) != nullptr) continue;
      // STN-168: en del av elementet vars typ inte bär lån kan inte referera
      // till något (`m.emplace(std::string_view(s), v)` i map<std::string, V>).
      if (o.object)
        if (auto part = parts.find(other.e); part != parts.end() && !types_.loanBearing(part->second)) continue;
      bool copied = elementCopy && iteratorType(other.e->getType());
      if (elementCopy && !copied) {
        // Ett värde av målets typ (fill): det det håller, inte det självt.
        if (operandLoanBearing(other)) {
          auto held = other.e->isGLValue() ? heldBy(other.e, s) : values(other.e, s);
          incoming.insert(incoming.end(), held.begin(), held.end());
        }
        continue;
      }
      if (copied) {
        if (QualType r = iteratorReferent(other.e->getType()); !r.isNull()) {
          auto inner = heldIn(values(other.e, s), r, other.e, s);
          incoming.insert(incoming.end(), inner.begin(), inner.end());
        }
        continue;
      }
      if (operandLoanBearing(other)) {
        auto held = other.object && other.e->getType()->isPointerType()
                        ? heldIn(values(other.e, s), other.e->getType()->getPointeeType(), other.e, s)
                    : other.e->isGLValue() ? heldBy(other.e, s)
                                           : values(other.e, s);
        incoming.insert(incoming.end(), held.begin(), held.end());
        // En lambda kan ge en vy in i det den fångar med referens
        // (`[&v] { return View{v}; }`): också det under fångsten.
        if (const CXXRecordDecl* lrd = other.e->getType().getNonReferenceType()->getAsCXXRecordDecl();
            lrd != nullptr && lrd->isLambda())
          for (PlaceRef r : held) {
            r.place = opened(r.place);
            incoming.push_back(r);
          }
        // STN-117: det elementen en iterator pekar på håller (källan till std::copy).
        if (QualType r = iteratorReferent(other.e->getType()); !r.isNull() && types_.loanBearing(r)) {
          auto inner = heldIn(values(other.e, s), r, other.e, s);
          incoming.insert(incoming.end(), inner.begin(), inner.end());
        }
      }
      // Ett argument av behållarens elementtyp kopieras in (push_back(x),
      // insert({k, v})): elementet håller det argumentet håller, inte ett
      // lån av argumentet självt (som kan vara en temporär).
      if (o.object && operandLoanBearing(other) && copiesElement(target, other.e->getType())) continue;
      // STN-168: ett argument av samma typ som delen det initierar kopieras in.
      if (auto part = parts.find(other.e);
          part != parts.end() && operandLoanBearing(other) &&
          fd_.getASTContext().hasSameUnqualifiedType(part->second.getCanonicalType(),
                                                     other.e->getType().getNonReferenceType().getCanonicalType()))
        continue;
      // En implicit eller std-tilldelning av ett lånebärande objekt
      // (`cs[0] = Cursor{t, 0}`): en medlemsvis kopia av det argumentet håller.
      if (o.object && md != nullptr && (md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator()) &&
          (!md->isUserProvided() || inStd(*md)) && operandLoanBearing(other) &&
          fd_.getASTContext().hasSameUnqualifiedType(target.getCanonicalType(),
                                                     other.e->getType().getNonReferenceType().getCanonicalType()))
        continue;
      // Ett tal eller en enum som kopieras in i element av bara inbyggda och
      // std-typer (`m.emplace(1, s)`): inget i elementet kan referera till det.
      if (o.object && scalarCopiedInto(other.e->getType(), valueType(target))) continue;
      // STN-141/142: exchange(obj, v) och *bi = v kopierar eller flyttar v
      // in: målet håller det v håller (ovan), inte v självt.
      if (exchanges) continue;
      if (byReference(other))
        for (PlaceRef r : operandPlaces(other, s)) {
          r.place = opened(r.place);
          r.loan = -1;
          incoming.push_back(r);
        }
    }
    own.resize(incoming.size(), fromOwn);
    if (incoming.empty()) continue;
    storeIn(where, incoming, call, s, own);
    if (error_) return;
  }
}

// Lånen `incoming` kan ha lagrats i `where`: en lokal variabel får dem, en
// parameter eller *this får inga lån av något som inte överlever funktionen.
void LoanChecker::storeIn(const std::vector<PlaceRef>& where, const std::vector<PlaceRef>& incoming, const Expr* call,
             State& s, const std::vector<bool>& own) {
  for (const PlaceRef& w : where) {
    const auto* vd = dyn_cast_or_null<VarDecl>(w.place.root.decl);
    if ((w.place.root.kind == Root::object && w.place.path.empty() && vd != nullptr && vd->hasLocalStorage() &&
         !vd->getType()->isReferenceType()) ||
        localHolder(w.place) != nullptr) {
      vd = localHolder(w.place) != nullptr ? localHolder(w.place) : vd;
      growLocal(vd, incoming, call, s, false);
    } else if (w.place.root.kind == Root::referent || w.place.root.kind == Root::self) {
      if (checking_) record_.known = false;
      escape(incoming, call, "may store");
      // STN-92: also through a std call (`nodes_.push_back(n)` with n a view
      // into `buffer_`) the object would hold a loan of its own storage.
      for (std::size_t i = 0; i < incoming.size(); ++i) {
        if (i < own.size() && own[i]) continue;
        // What an object holds is not its own storage: views taken over
        // from another object (`views_.insert(views_.end(), o.views_.begin(),
        // o.views_.end())`), or the object's own views moved within it.
        if (incoming[i].place.root.held) continue;
        if (error_ || selfReference({w}, incoming[i], call, false)) return;
      }
      if (!error_)
        for (int id : bind(incoming)) s.heldOutside[id] = w.place;  // STN-92
    } else {
      fail(call, "cannot follow the loans the call may store in '" + text(w.place) + "'");
    }
    if (error_) return;
  }
}

// STN-125: en absolut plats i en lambdas sammanfattning kan vara rotad i
// målet för ett av dess fångstfält. Vid anropet är det det fångstens
// initierare betecknar hos anroparen (`[&p]` -> p). Andra absoluta platser
// gäller som de är.
std::vector<PlaceRef> LoanChecker::atCaller(const Place& m, bool exclusive, const FunctionDecl* fd,
                               const std::vector<Operand>& ops, const Expr* call, const State& s) {
  const auto* f = dyn_cast_or_null<FieldDecl>(m.root.decl);
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(fd);
  const auto* cls = f != nullptr ? dyn_cast<CXXRecordDecl>(f->getParent()) : nullptr;
  if (m.root.kind == Root::referent && !m.root.held && cls != nullptr && !cls->isLambda() &&
      f->getType()->isLValueReferenceType())
    return contextAtCaller(m, exclusive, *cls, ops, s);
  if (m.root.kind != Root::referent || m.root.held || cls == nullptr || !cls->isLambda())
    return {{m, exclusive, -1}};

  bool callOfLambda = md != nullptr && md->getParent() == cls;
  // the closure as the lambda's own object, or as an argument of a
  // user function that calls it (a closure parameter).
  const Operand* closure = nullptr;
  if (callOfLambda) {
    if (!ops.empty() && ops.front().object) closure = &ops.front();
  } else {
    for (const Operand& o : ops)
      if (o.e->getType().getNonReferenceType()->getAsCXXRecordDecl() == cls) closure = &o;
    if (closure == nullptr) return {{m, exclusive, -1}};
  }
  // Through a closure parameter: what its capture refers to, here as there
  // (closureParamCapture).
  if (closure != nullptr)
    if (const auto* dr = dyn_cast<DeclRefExpr>(closure->e->IgnoreParenImpCasts());
        dr != nullptr && isa<ParmVarDecl>(dr->getDecl()))
      return {{m, exclusive, -1}};
  const LambdaExpr* le = closure != nullptr ? lambdaOf(closure->e) : nullptr;
  const Expr* init = nullptr;
  if (le != nullptr) {
    llvm::DenseMap<const ValueDecl*, FieldDecl*> fields;
    FieldDecl* thisField = nullptr;
    cls->getCaptureFields(fields, thisField);
    auto it = le->capture_init_begin();
    for (const LambdaCapture& c : le->captures()) {
      const Expr* e = it != le->capture_init_end() ? *it : nullptr;
      ++it;
      if (c.capturesVariable() && fields.lookup(c.getCapturedVar()) == f) init = e;
    }
  }
  if (init == nullptr) {
    fail(call, "cannot follow what the lambda captures by reference");
    return {};
  }
  std::vector<PlaceRef> out;
  for (PlaceRef r : places(init, s)) {
    for (unsigned i = 0; i < r.place.extra; ++i) r.place.path.push_back(nullptr);
    r.place.extra = 0;
    r.place.path.insert(r.place.path.end(), m.path.begin(), m.path.end());
    r.place.extra = m.extra;
    r.exclusive = r.exclusive && exclusive;
    r.loan = -1;
    out.push_back(r);
  }
  return out;
}

// STN-158: what a context reference (STN-53) of class C refers to, at the
// caller. For an operand that is a local object or a temporary of a type
// that reaches C, that is what the object holds (the loan its reference
// field took, `C c(v)`), with the place's path below it. The context
// reference's own root stays as well: it stands for every other object of
// type C the call may reach (a parameter of the caller, an object a local
// one borrows), whose target the caller's callers keep apart (STN-161).
std::vector<PlaceRef> LoanChecker::contextAtCaller(const Place& m, bool exclusive, const CXXRecordDecl& cls,
                                                   const std::vector<Operand>& ops, const State& s) {
  std::vector<PlaceRef> out;
  QualType target = fd_.getASTContext().getCanonicalTagType(&cls);
  for (const Operand& o : ops) {
    QualType t = operandType(o).getNonReferenceType();
    if (!types_.reaches(t, target)) continue;
    for (const PlaceRef& p : operandPlaces(o, s)) {
      if (!localPlace(p.place)) continue;
      for (PlaceRef r : heldIn({p}, t, o.e, s)) {
        for (unsigned i = 0; i < r.place.extra; ++i) r.place.path.push_back(nullptr);
        r.place.extra = 0;
        r.place.path.insert(r.place.path.end(), m.path.begin(), m.path.end());
        r.place.extra = m.extra;
        r.exclusive = r.exclusive && exclusive;
        r.loan = -1;
        out.push_back(r);
      }
    }
  }
  out.push_back({m, exclusive, -1});  // last: a message names the local target first
  return out;
}

std::vector<Place> LoanChecker::atCaller(const Place& m, const FunctionDecl* fd, const std::vector<Operand>& ops,
                            const Expr* call, const State& s) {
  std::vector<Place> out;
  for (const PlaceRef& r : atCaller(m, true, fd, ops, call, s)) out.push_back(norm(r.place));
  return out;
}

const LambdaExpr* LoanChecker::lambdaOf(const Expr* e) {
  for (int depth = 0; e != nullptr && depth < 16; ++depth) {
    e = e->IgnoreParenImpCasts();
    if (const auto* l = dyn_cast<LambdaExpr>(e)) return l;
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* c = dyn_cast<CXXConstructExpr>(e); c != nullptr && c->getNumArgs() == 1) e = c->getArg(0);
    else if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
      const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
      if (vd == nullptr || vd->getType()->isReferenceType() || !vd->hasLocalStorage()) return nullptr;
      e = vd->getInit();
    } else {
      return nullptr;
    }
  }
  return nullptr;
}

// STN-116: en lambda som anropas kan lagra lån i det den fångar med
// referens (`[&w, &v] { w.s = v; }`): efter anropet kan varje sådan
// lånebärande fångst låna det lambdan når (de andra fångsterna, och det de
// håller). Lambdans egen sammanfattning ser bara sina referensfält.
void LoanChecker::storedByLambda(const CXXMethodDecl& op, const std::vector<Operand>& ops, const Expr* call, State& s) {
  const Operand& closure = ops.front();
  const CXXRecordDecl* cls = op.getParent();
  bool refCapture = false;
  for (const LambdaCapture& c : cls->captures())
    refCapture = refCapture || c.getCaptureKind() == LCK_ByRef;
  if (!refCapture) return;
  const LambdaExpr* le = lambdaOf(closure.e);
  // called through a closure parameter, or through a local that holds the
  // closure a function returned (STN-225). Nothing it captures by
  // reference can take a loan or be emptied, and no argument can take one
  // of what it captures: then it stores nothing.
  if (const auto* dr = dyn_cast<DeclRefExpr>(closure.e->IgnoreParenImpCasts());
      le == nullptr && dr != nullptr &&
      isa<VarDecl>(dr->getDecl())) {
    bool stores = false;
    for (const FieldDecl* f : cls->fields()) {
      QualType t = f->getType();
      if (!t->isReferenceType()) continue;
      QualType pt = t.getNonReferenceType();
      stores = stores || (!pt.isConstQualified() && (types_.loanBearing(pt) || containsUnique(pt)));
    }
    for (std::size_t j = 1; j < ops.size(); ++j) {
      const Operand& a = ops[j];
      stores = stores || (!a.param.isNull() && a.param->isLValueReferenceType() &&
                          !a.param->getPointeeType().isConstQualified() && types_.loanBearing(a.param->getPointeeType()));
    }
    if (!stores) return;
  }
  if (le == nullptr) {
    fail(call, "cannot follow the loans the lambda may store in what it captures by reference");
    return;
  }
  // Källor: det referensfångsterna och argumenten pekar på (öppnat) och det
  // de, och värdefångsterna, håller. Mål: lånebärande icke-const
  // referensfångster och T&-argument.
  std::vector<PlaceRef> sources = heldBy(closure.e, s);
  std::vector<std::vector<PlaceRef>> targets;
  // STN-139: en känd sammanfattning utan skrivningar genom referensfält
  // (absoluta platser), genom det något håller eller i closure-objektet
  // betyder att kroppen inte skriver det den fångar: en skrivning till en
  // fångad variabel gör sammanfattningen okänd (rot i en annan funktion).
  // Då lagras inget i fångsterna; argumenten är mål som förut.
  bool capturesWritten = true;
  if (const Summary* own = ownSummary(&op)) {
    bool selfWritten = false;
    for (const auto& [slot, path] : own->writes) selfWritten = selfWritten || slot == 0;
    for (const Summary::Store& st : own->stores) selfWritten = selfWritten || st.slot == 0;
    capturesWritten = selfWritten || !own->absoluteWrites.empty() || !own->heldWrites.empty() ||
                      !own->sharedWrites.empty();
  }
  auto addSource = [&](const Expr* e, bool reference) {
    if (reference)
      for (PlaceRef r : places(e, s)) {
        r.place = opened(r.place);
        sources.push_back(r);
      }
    if (types_.loanBearing(e->getType().getNonReferenceType())) {
      auto h = e->isGLValue() ? heldBy(e, s) : values(e, s);
      sources.insert(sources.end(), h.begin(), h.end());
    }
  };
  auto init = le->capture_init_begin();
  for (const LambdaCapture& c : le->captures()) {
    const Expr* e = init != le->capture_init_end() ? *init : nullptr;
    ++init;
    if (e == nullptr || c.getCaptureKind() != LCK_ByRef) continue;
    // STN-116: lambdan kan också tömma det den fångar med referens
    // (`[&p] { p.reset(); }`), som ett anrop med T&-argument.
    if (!e->getType().isConstQualified() && containsUnique(e->getType()))
      for (const PlaceRef& r : places(e, s)) setEmpty(norm(r.place), s);
    addSource(e, true);
    QualType t = e->getType();
    if (capturesWritten && !t.isConstQualified() && types_.loanBearing(t)) targets.push_back(places(e, s));
  }
  for (std::size_t j = 1; j < ops.size(); ++j) {
    const Operand& a = ops[j];
    addSource(a.e, byReference(a));
    if (!a.param.isNull() && a.param->isLValueReferenceType() && !a.param->getPointeeType().isConstQualified() &&
        types_.loanBearing(a.param->getPointeeType()))
      targets.push_back(operandPlaces(a, s));
  }
  for (const std::vector<PlaceRef>& where : targets) {
    std::vector<PlaceRef> incoming;
    for (PlaceRef r : sources) {
      bool same = false;
      for (const PlaceRef& w : where) same = same || (r.place.root.decl != nullptr && r.place.root.decl == w.place.root.decl);
      if (same) continue;
      r.loan = -1;
      incoming.push_back(r);
    }
    if (incoming.empty()) continue;
    storeIn(where, incoming, call, s);
    if (error_) return;
  }
}

}  // namespace pork::loancheck
