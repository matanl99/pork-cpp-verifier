// Lånemodellen för Stone (docs/stone_model.md), steg 1: en funktion i taget.
//
// Platser: en rot (lokal variabel, det en parameter refererar till, *this,
// en temporär) och en väg av fält. Ett steg nullptr är ägd lagring (element i
// en behållare, alternativet i en variant, det en referensmedlem pekar på):
// den kan försvinna när ägaren ändras. Fält ligger inline och överlever.
//
// Ett lån är en plats. Lånebärande värden (referenser, pekare, iteratorer,
// span, lambdor med referensfångst, structar som innehåller sådana) håller
// lån; för lokala variabler följs vilka lån de håller genom CFG:n.
//
// Kontrollerna:
//  G2  en ändring av plats P ogiltigförklarar lån som ligger i ägd lagring
//      under P. Lever en variabel som håller ett sådant lån (clangs
//      LiveVariables) är det ett fel. Samma när P dör (scope, temporär).
//  G3  två referensoperander till samma anrop överlappar inte om en av dem
//      skrivs.
//  En funktion returnerar eller lagrar aldrig ett lån av något lokalt.
//
// Effekter av anrop kommer från sammanfattningar (summaryOf). Utan
// sammanfattning: icke-const metod skriver objektet, T&-argument skrivs,
// lånebärande argument kan skriva genom sina lån, resultatet lånar ägd
// lagring i alla referensoperander. Det är sunt men oprecist; precision
// kommer från sammanfattningar, inte från fler regler här.

#include "LoanCheck.hpp"
#include "CompositionRoot.hpp"
#include "MainArgs.hpp"
#include "OwnException.hpp"
#include "StdOutput.hpp"
#include "PortArray.hpp"
#include "StringLiteralArg.hpp"
#include "TemplateArgs.hpp"
#include "Assert.hpp"
#include "StdIterator.hpp"
#include "ArrayPositions.hpp"

#include "EnumSwitch.hpp"
#include "TryPaths.hpp"
#include "Memset.hpp"
#include "HintAttributes.hpp"
#include "LocalCheck.hpp"
#include "Lookup.hpp"
#include "OwningField.hpp"
#include "PlainAggregate.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/StmtCXX.h>
#include <clang/Analysis/Analyses/LiveVariables.h>
#include <clang/Lex/Lexer.h>
#include <clang/Analysis/Analyses/PostOrderCFGView.h>
#include <clang/Analysis/AnalysisDeclContext.h>
#include <clang/Analysis/CFG.h>
#include <clang/Basic/SourceManager.h>

#include <map>
#include <set>
#include <tuple>
#include <string>
#include <vector>

using namespace clang;

namespace pork {

namespace {

// --- A stable order -----------------------------------------------------------

// Places and the containers of the loan model are ordered by position in the
// source, not by address: the order of iteration decides which loan a reason
// names, and addresses differ between runs. The address only breaks a tie
// (two implicit declarations at the same place).
std::strong_ordering order(SourceLocation a, SourceLocation b) { return a.getRawEncoding() <=> b.getRawEncoding(); }
std::strong_ordering order(unsigned a, unsigned b) { return a <=> b; }

std::strong_ordering order(const Decl* a, const Decl* b) {
  if (a == b) return std::strong_ordering::equal;
  if (a == nullptr || b == nullptr) return a == nullptr ? std::strong_ordering::less : std::strong_ordering::greater;
  if (auto c = order(a->getLocation(), b->getLocation()); c != 0) return c;
  if (auto c = order(a->getBeginLoc(), b->getBeginLoc()); c != 0) return c;
  if (auto c = a->getKind() <=> b->getKind(); c != 0) return c;
  const auto* na = dyn_cast<NamedDecl>(a);
  const auto* nb = dyn_cast<NamedDecl>(b);
  if (na != nullptr && nb != nullptr)
    if (auto c = na->getNameAsString() <=> nb->getNameAsString(); c != 0) return c;
  return std::compare_three_way{}(a, b);
}

std::strong_ordering order(const Stmt* a, const Stmt* b) {
  if (a == b) return std::strong_ordering::equal;
  if (a == nullptr || b == nullptr) return a == nullptr ? std::strong_ordering::less : std::strong_ordering::greater;
  if (auto c = order(a->getBeginLoc(), b->getBeginLoc()); c != 0) return c;
  if (auto c = order(a->getEndLoc(), b->getEndLoc()); c != 0) return c;
  if (auto c = a->getStmtClass() <=> b->getStmtClass(); c != 0) return c;
  return std::compare_three_way{}(a, b);
}

std::strong_ordering order(const CFGBlock* a, const CFGBlock* b) {
  if (a == b) return std::strong_ordering::equal;
  if (auto c = a->getBlockID() <=> b->getBlockID(); c != 0) return c;
  return std::compare_three_way{}(a, b);
}

std::strong_ordering order(const std::vector<const FieldDecl*>& a, const std::vector<const FieldDecl*>& b) {
  for (std::size_t i = 0; i < a.size() && i < b.size(); ++i)
    if (auto c = order(a[i], b[i]); c != 0) return c;
  return a.size() <=> b.size();
}

template <class A, class B>
std::strong_ordering order(const std::pair<A, B>& a, const std::pair<A, B>& b) {
  if (auto c = order(a.first, b.first); c != 0) return c;
  return order(a.second, b.second);
}

// For std::set and std::map keyed by declarations, statements, blocks and
// field paths.
struct SrcLess {
  template <class T>
  bool operator()(const T& a, const T& b) const {
    return order(a, b) < 0;
  }
};

// --- Platser och lån ---------------------------------------------------------

struct Root {
  // object: lokal variabel/värdeparameter (decl); referent: det en parameter
  // refererar/pekar till (decl); self: *this; temporary: dör vid
  // fullständiga uttryckets slut (stmt); extended: livstidsförlängd temporär
  // (stmt); staticStorage: global/statisk/literal (decl eller stmt).
// referent utan decl: något utanför funktionen, okänt vad (det en pekare,
// iterator eller lambda i ett yttre objekt pekar på).
  enum Kind : unsigned char { object, referent, self, temporary, extended, staticStorage };
  Kind kind = object;
  const Decl* decl = nullptr;
  const Stmt* stmt = nullptr;
  // referent, held: det objektet utanför funktionen (parametern `decl`, eller
  // *this när `decl` är funktionen) håller i sina lånefält. Hos anroparen:
  // lånen som operanden håller (STN-93). Utanför sammanfattningar som kOutside.
  bool held = false;
  std::strong_ordering operator<=>(const Root& o) const {  // a stable order (order() above)
    if (auto c = kind <=> o.kind; c != 0) return c;
    if (auto c = order(decl, o.decl); c != 0) return c;
    if (auto c = order(stmt, o.stmt); c != 0) return c;
    return held <=> o.held;
  }
  bool operator==(const Root&) const = default;
};

Root rootOf(const Decl* d, Root::Kind k) { return {k, d, nullptr}; }
Root rootOf(const Stmt* st, Root::Kind k) { return {k, nullptr, st}; }
const Root kOutside{Root::referent, nullptr, nullptr};

// Något okänt utanför funktionen: kOutside, eller det ett yttre objekt håller.
bool outsideUnknown(const Root& r) { return r.kind == Root::referent && (r.decl == nullptr || r.held); }


struct Place {
  Root root;
  std::vector<const FieldDecl*> path;  // nullptr = ägd lagring / okänt delobjekt
  // Nivåer ägd lagring som slogs ihop med det sista steget (elementen i m[0]
  // i en vector<vector<int>> är m[*] med extra 1; vägarna växer inte i
  // loopar). Då är behållaren okänd: m[0].begin() och m[1].end() är båda
  // m[*]. Mättas vid kMaxExtra (okänt hur många).
  unsigned char extra = 0;
  // Nådd genom referensvariabeln `via`, bunden till platsen med väglängd
  // viaDepth och extra viaExtra. En referens binds inte om: allt som nås
  // genom samma bindning utgår från samma objekt (row.begin(), row.end() i
  // `for (auto& row : m)`). Tas bort när variabeln binds på nytt.
  const VarDecl* via = nullptr;
  unsigned char viaDepth = 0;
  unsigned char viaExtra = 0;
  std::strong_ordering operator<=>(const Place& o) const {  // a stable order (order() above)
    if (auto c = root <=> o.root; c != 0) return c;
    if (auto c = order(path, o.path); c != 0) return c;
    if (auto c = extra <=> o.extra; c != 0) return c;
    if (auto c = order(via, o.via); c != 0) return c;
    if (auto c = viaDepth <=> o.viaDepth; c != 0) return c;
    return viaExtra <=> o.viaExtra;
  }
  bool operator==(const Place&) const = default;
};

// Den absoluta formen (för sammanfattningar): det ett objekt håller är okänt.
Place absolute(Place p) {
  if (p.root.held) p.root = kOutside;
  return p;
}

// Den lokala variabeln som är roten, om någon.
const VarDecl* rootVar(const Place& p) {
  return p.root.kind == Root::object ? dyn_cast_or_null<VarDecl>(p.root.decl) : nullptr;
}

bool overlap(const Place& a, const Place& b) {
  if (a.root != b.root) return false;
  std::size_t n = std::min(a.path.size(), b.path.size());
  for (std::size_t i = 0; i < n; ++i)
    if (a.path[i] != nullptr && b.path[i] != nullptr && a.path[i] != b.path[i]) return false;
  return true;
}

constexpr unsigned char kMaxExtra = 3;

// G2: en ändring av `changed` gör lånet av `loan` ogiltigt om lånet ligger i
// ägd lagring under den ändrade platsen: en [*] i lånet på ett djup större än
// den ändrade platsens. `extra` (hopslagna nivåer) står för fler [*] efter
// någon [*] i vägen, oftast den sista (*v[0] är v[*] extra 1, v[0]->value är
// v[*].value extra 1, alltså v[*][*].value). Här räknas de så djupt som
// möjligt, så att osäkerheten ger en ogiltigförklaring; ett mättat extra
// (kMaxExtra) kan vara hur många som helst.
bool invalidates(const Place& changed, const Place& loan) {
  if (!overlap(changed, loan)) return false;
  auto last = std::find(loan.path.rbegin(), loan.path.rend(), nullptr);
  if (last == loan.path.rend()) return false;
  std::size_t lastNull = static_cast<std::size_t>(loan.path.rend() - last) - 1;
  if (loan.extra >= kMaxExtra) return true;
  return lastNull + loan.extra >= changed.path.size() + changed.extra;
}

// Platsen dör: alla lån av den eller av något i den.
bool ends(const Place& dead, const Place& loan) {
  return overlap(dead, loan) && loan.path.size() >= dead.path.size();
}

// `nested`: p är ett objekt (en behållare) och resultatet dess element. Är p
// redan ägd lagring (m[0] i en vector<vector<int>>) är det en ny nivå som
// slås ihop (merged). Annars pekar p redan in i lagringen (en iterator, en
// span, en pekare) och resultatet är samma nivå (*it, it + 1, s.begin()).
Place opened(Place p, bool nested = true) {
  if (p.path.empty() || p.path.back() != nullptr) p.path.push_back(nullptr);
  else if (nested && p.extra < kMaxExtra) ++p.extra;
  return p;
}

// Vidgning: en väg längre än kMaxPath kortas av till ett prefix som slutar
// med [*] och mättat extra, "någonstans i den ägda lagringen under prefixet".
// Annars växer vägen i en loop som går nedåt i en rekursiv struktur
// (`p = &p->front()` ger j.kids[*].kids[*]...) och fixpunkten nås aldrig. Den
// kortare platsen överlappar allt den ersätter ([*] passar alla fält) och
// ogiltigförklaras av varje ändring som överlappar (mättat extra): bara fler
// fel, aldrig färre. Bara för lån: tomhet (empty/full) kortas inte av.
constexpr std::size_t kMaxPath = 10;

void widen(Place& p) {
  if (p.path.size() <= kMaxPath) return;
  p.path.resize(kMaxPath);
  p.path.back() = nullptr;
  p.extra = kMaxExtra;
}

// `slot` är fältvägen i hållaren (den lokala variabeln) där lånet
// ligger, satt bara där den är känd (en klammerlista för variabelns egen typ,
// en lagring i ett fält). Tom = hela objektet, som för allt annat.
struct Loan {
  Place place;
  bool exclusive = false;
  std::vector<const FieldDecl*> slot;
};

// Ett ställe som ett uttryck betecknar eller pekar på. `loan` >= 0 när det
// kommer från ett lån som en variabel redan håller (en kopia behåller lånet).
struct PlaceRef {
  Place place;
  bool exclusive = false;
  int loan = -1;
  std::vector<const FieldDecl*> slot{};  // se Loan
};

// --- Typer -------------------------------------------------------------------

const CXXRecordDecl* patternOf(const CXXRecordDecl* rd) {
  if (const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(rd))
    return s->getSpecializedTemplate()->getTemplatedDecl();
  return rd;
}

bool inStd(const Decl& d);

// [template.valarray]: std::valarray owns its elements as std::vector does,
// but clang does not mark it [[gsl::Owner]].
static bool stdValarray(const CXXRecordDecl* rd) {
  const CXXRecordDecl* p = patternOf(rd);
  return p->getName() == "valarray" && inStd(*p) &&
         p->getASTContext().getSourceManager().isInSystemHeader(p->getLocation());
}
// STN-88: std::shared_ptr owns its object as std::unique_ptr does (for the
// loan model the copies are separate owners; only reads reach the object).
// libstdc++ gives operator* and get() in its bases __shared_ptr_access and
// __shared_ptr.
static bool stdSharedPtr(const CXXRecordDecl* rd) {
  const CXXRecordDecl* p = patternOf(rd);
  llvm::StringRef n = p->getName();
  return (n == "shared_ptr" || n == "__shared_ptr" || n == "__shared_ptr_access") && inStd(*p) &&
         p->getASTContext().getSourceManager().isInSystemHeader(p->getLocation());
}
// [flat.set], [flat.map]: the flat containers own their elements in
// containers (std::vector) of their own, but clang does not mark them
// [[gsl::Owner]]. libstdc++ declares the members in the bases _Flat_set_impl
// and _Flat_map_impl.
static bool stdFlatContainer(const CXXRecordDecl* rd) {
  const CXXRecordDecl* p = patternOf(rd);
  llvm::StringRef n = p->getName();
  return (n == "flat_set" || n == "flat_multiset" || n == "flat_map" || n == "flat_multimap" ||
          n == "_Flat_set_impl" || n == "_Flat_map_impl") &&
         inStd(*p) && p->getASTContext().getSourceManager().isInSystemHeader(p->getLocation());
}
bool isGslOwner(const CXXRecordDecl* rd) {
  return rd->hasAttr<OwnerAttr>() || patternOf(rd)->hasAttr<OwnerAttr>() || stdValarray(rd) || stdSharedPtr(rd) ||
         stdFlatContainer(rd);
}
// [flat.map.overview]: flat_map's iterator (libstdc++:
// _Flat_map_impl::_Iterator) is a position in the map, as a std::map
// iterator; clang does not mark it [[gsl::Pointer]].
static bool stdFlatMapIterator(const CXXRecordDecl* rd) {
  const CXXRecordDecl* p = patternOf(rd);
  const auto* outer = dyn_cast<CXXRecordDecl>(p->getDeclContext());
  return p->getName() == "_Iterator" && outer != nullptr && patternOf(outer)->getName() == "_Flat_map_impl" &&
         inStd(*patternOf(outer)) && p->getASTContext().getSourceManager().isInSystemHeader(p->getLocation());
}
// in `it->second` or `(*it).first` on a std::flat_map iterator, the
// iterator: its operator* gives a pair of references into the key and value
// containers (operator-> a proxy holding that pair), so the member is the
// element the iterator points to, as on a std::map iterator; otherwise
// nullptr.
static const Expr* flatMapElementIterator(const MemberExpr& m) {
  const auto* field = dyn_cast<FieldDecl>(m.getMemberDecl());
  if (field == nullptr || (field->getName() != "first" && field->getName() != "second")) return nullptr;
  auto strip = [](const Expr* e) {
    for (;;) {
      e = e->IgnoreParens();
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(e); ic != nullptr && ic->getCastKind() == CK_NoOp)
        e = ic->getSubExpr();
      else if (const auto* mt = dyn_cast<MaterializeTemporaryExpr>(e))
        e = mt->getSubExpr();
      else
        return e;
    }
  };
  auto onIterator = [](const Expr* e, OverloadedOperatorKind op) -> const Expr* {
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
    if (oc == nullptr || oc->getOperator() != op || oc->getNumArgs() != 1) return nullptr;
    const CXXRecordDecl* rd = oc->getArg(0)->getType().getNonReferenceType()->getAsCXXRecordDecl();
    return rd != nullptr && stdFlatMapIterator(rd) ? oc->getArg(0) : nullptr;
  };
  const Expr* base = strip(m.getBase());
  if (!m.isArrow()) return onIterator(base, OO_Star);
  const auto* proxy = dyn_cast<CXXOperatorCallExpr>(base);
  if (proxy == nullptr || proxy->getOperator() != OO_Arrow || proxy->getNumArgs() != 1) return nullptr;
  const auto* pmd = dyn_cast_or_null<CXXMethodDecl>(proxy->getDirectCallee());
  if (pmd == nullptr || pmd->getParent()->getName() != "pointer") return nullptr;
  return onIterator(strip(proxy->getArg(0)), OO_Arrow);
}

bool isGslPointer(const CXXRecordDecl* rd) {
  return rd->hasAttr<PointerAttr>() || patternOf(rd)->hasAttr<PointerAttr>() || isStdIteratorWrapper(*rd) ||
         stdFlatMapIterator(rd);
}

static bool stdIteratorParam(QualType t) {
  if (t->isReferenceType()) return false;
  const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || !isGslPointer(rd)) return false;
  if (!rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation())) return false;
  std::string n = rd->getQualifiedNameAsString();
  if (!n.starts_with("std::") && !n.starts_with("__gnu_cxx::")) return false;
  return !rd->lookup(&rd->getASTContext().Idents.get("iterator_category")).empty();
}

const ParmVarDecl* iteratorGroup(const FunctionDecl& fd, const ParmVarDecl* p) {
  if (p == nullptr || !stdIteratorParam(p->getType())) return nullptr;
  if (fd.getASTContext().getSourceManager().isInSystemHeader(fd.getLocation()) || inStd(fd)) return nullptr;
  const ParmVarDecl* first = nullptr;
  unsigned count = 0;
  for (const ParmVarDecl* q : fd.parameters())
    if (fd.getASTContext().hasSameType(q->getType().getCanonicalType().getUnqualifiedType(),
                                       p->getType().getCanonicalType().getUnqualifiedType())) {
      if (first == nullptr) first = q;
      ++count;
    }
  return count >= 2 ? first : nullptr;
}

// a by-value parameter of a std iterator type (a std::vector or
// std::string iterator, a flat_map iterator, ...) of a function of the
// program, when another parameter has the same type: the first such
// parameter, which all of them share as the object they point into (the
// callers check that they do). Otherwise nullptr.
const ParmVarDecl* iteratorGroup(const FunctionDecl& fd, const ParmVarDecl* p);

bool inStd(const Decl& d) {
  for (const DeclContext* dc = d.getDeclContext(); dc != nullptr; dc = dc->getParent())
    // `extern "C++" { namespace std {` (libstdc++:s <cmath>/<math.h>
    // öppnar namnrymden så först) är också på toppnivå: länkspecifikationen
    // är transparent.
    if (const auto* ns = dyn_cast<NamespaceDecl>(dc);
        ns != nullptr && ns->getParent()->getRedeclContext()->isTranslationUnit())
      return ns->getName() == "std" || ns->getName() == "__gnu_cxx";
  return false;
}

// Namnet på en anropad funktion i ett meddelande: en niebloid i std::ranges
// med algoritmens namn (`std::ranges::copy`, inte
// `std::ranges::__copy_fn::operator()`), som i trust-listan (STN-24).
std::string calleeName(const FunctionDecl* fd) {
  if (fd == nullptr) return "?";
  if (std::string n = niebloid(*fd); !n.empty()) return "std::ranges::" + n;
  return fd->getQualifiedNameAsString();
}

class Types {
 public:
  // Bär ett värde av typen lån? Referenser hanteras för sig (bindning).
  // Kan ett objekt av typen `outer` innehålla ett objekt av typen `inner`
  // (samma typ, fält, baser, element i en ägande behållare)?
  bool reaches(QualType outer, QualType inner) {
    std::set<const CXXRecordDecl*, SrcLess> active;
    return reaches(outer, inner.getCanonicalType().getUnqualifiedType(), active);
  }

  // `active`: som i loanBearing. En typ som når sig själv (`struct A { B b;
  // X x; }` med `struct B { std::vector<A> as; }`) räknas som false på vägen
  // tillbaka till sig själv, och ett false längre ner (B) kan bero på en typ
  // ovanför (A) som inte är avgjord än. Sparat gav det fel svar på en senare
  // fråga om B (eller en typ som når B) i samma funktion: en falsk Stone i
  // mayAlias. Därför sparas false bara överst; true är alltid slutgiltigt.
  bool reaches(QualType outer, QualType inner, std::set<const CXXRecordDecl*, SrcLess>& active) {
    outer = outer.getCanonicalType().getUnqualifiedType();
    if (outer == inner) return true;
    const CXXRecordDecl* rd = outer->getAsCXXRecordDecl();
    if (const auto* a = outer->getAsArrayTypeUnsafe()) return reaches(a->getElementType(), inner, active);
    if (rd == nullptr || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    auto key = std::make_pair(rd, inner.getAsOpaquePtr());
    if (auto it = reach_.find(key); it != reach_.end()) return it->second;
    if (!active.insert(rd).second) return false;  // avgörs av typen ovanför
    bool result = false;
    if (const auto* sp = dyn_cast<ClassTemplateSpecializationDecl>(rd); sp != nullptr && isGslOwner(rd))
      for (QualType a : typeArguments(*sp)) result = result || reaches(a, inner, active);
    for (const CXXBaseSpecifier& b : rd->bases()) result = result || reaches(b.getType(), inner, active);
    for (const FieldDecl* f : rd->fields())
      result = result || (!f->getType()->isReferenceType() && reaches(f->getType(), inner, active)) ||
               (owning(f) && reaches(f->getType()->getPointeeType(), inner, active));  // STN-106
    active.erase(rd);
    if (result || active.empty()) reach_[key] = result;
    return result;
  }

  static bool initializerList(QualType t) {
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
    return spec != nullptr && spec->getSpecializedTemplate()->getQualifiedNameAsString() == "std::initializer_list";
  }

  // std::variant lagrar alternativen i en rå buffert (libstdc++:
  // __aligned_membuf), som fälten inte visar: den bär lån om ett alternativ gör det.
  static bool storesAlternatives(const CXXRecordDecl* rd) {
    const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    return s != nullptr && s->getSpecializedTemplate()->getQualifiedNameAsString() == "std::variant";
  }

  bool loanBearing(QualType t) {
    std::set<const CXXRecordDecl*, SrcLess> active;
    return loanBearing(t, active);
  }

  // `active`: typerna som håller på att avgöras i det här uppslaget. En typ
  // som når sig själv (`struct Node { std::map<std::string, Node> kids;
  // std::string_view tag; }`) räknas som false på vägen tillbaka till sig
  // själv. Det är bara rätt för typen överst: ett false längre ner kan bero på
  // en typ ovanför som inte är avgjord än (map<string, Node> avgörs före tag),
  // och sparat gjorde det svaret beroende av i vilken ordning typerna frågades.
  // Därför sparas false bara överst, där hela grafen under typen är
  // genomgången; true är alltid slutgiltigt.
  bool loanBearing(QualType t, std::set<const CXXRecordDecl*, SrcLess>& active) {
    t = t.getCanonicalType().getUnqualifiedType();
    if (t->isReferenceType()) return true;
    if (t->isPointerType() || t->isBlockPointerType()) return true;
    if (const auto* a = t->getAsArrayTypeUnsafe()) return loanBearing(a->getElementType(), active);
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (auto it = memo_.find(rd); it != memo_.end()) return it->second;
    if (!active.insert(rd).second) return false;  // avgörs av typen ovanför
    bool result = false;
    // STN-174: std::error_code och std::error_condition pekar på sin kategori,
    // ett statiskt objekt (generic_category(), system_category()) eller en egen
    // kategori, som LocalCheck spärrar för message() och category(). Pekaren
    // är inget lån som modellen behöver följa. Katalogiteratorerna delar sin
    // position (shared_ptr) och äger en kopia av sökvägen; de lånar inget ur
    // programmet ([fs.class.directory.iterator]).
    if (std::string n = rd->getQualifiedNameAsString();
        rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation()) &&
        (n == "std::error_code" || n == "std::error_condition" || n == "std::filesystem::directory_iterator" ||
         n == "std::filesystem::recursive_directory_iterator" || n == "std::filesystem::__cxx11::directory_iterator" ||
         n == "std::filesystem::__cxx11::recursive_directory_iterator" ||
         // STN-88: a weak owner borrows nothing: lock() gives a new owner
         // (or an empty one), never a reference into what it watches.
         n == "std::weak_ptr" || n == "std::__weak_ptr")) {
      active.erase(rd);
      return memo_[rd] = false;
    }
    // STN-190: a std::future refers to a shared state that holds the result
    // and the task's own copies ([futures.async]/3.1); it borrows only what
    // its result type does (LocalCheck allows only value types).
    bool future = rd->getQualifiedNameAsString() == "std::future" &&
                  rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation());
    if (future) {
      if (const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(rd))
        for (QualType a : typeArguments(*s)) result = result || (!a->isVoidType() && loanBearing(a, active));
    } else if (isGslPointer(rd)) {
      result = true;
    } else if (isGslOwner(rd) || storesAlternatives(rd)) {
      // En behållare äger sina element; den bär lån om elementen gör det.
      if (const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(rd))
        for (QualType a : typeArguments(*s)) result = result || loanBearing(a, active);
    } else {
      for (const CXXBaseSpecifier& b : rd->bases()) result = result || loanBearing(b.getType(), active);
      // STN-106: ett ägande fält bär lån bara om det ägda gör det.
      for (const FieldDecl* f : rd->fields())
        result = result ||
                 (owning(f) ? loanBearing(f->getType()->getPointeeType(), active) : loanBearing(f->getType(), active));
    }
    active.erase(rd);
    if (result || active.empty()) memo_[rd] = result;
    return result;
  }

  // STN-106: ett ägande pekarfält (RAII), som en std::unique_ptr.
  bool owning(const FieldDecl* f) { return owning_.owning(f); }
  OwningFields& owningFields() { return owning_; }

 private:
  std::map<const CXXRecordDecl*, bool, SrcLess> memo_;
  std::map<std::pair<const CXXRecordDecl*, const void*>, bool> reach_;
  OwningFields owning_;
};

// --- Sammanfattningar av std (data: summaries/std.txt) ---------------------
//
// Effekten av ett anrop slås upp i LoanSummaries (core/LoanSummaries.hpp):
// kategori efter clangs gsl-märkning, namn, parametrarnas form. Ingen regel
// ger LoanEffect::standard, den försiktiga standarden (se filhuvudet).
using Effect = LoanEffect;

bool comparison(OverloadedOperatorKind k) {
  switch (k) {
    case OO_EqualEqual: case OO_ExclaimEqual: case OO_Less: case OO_Greater:
    case OO_LessEqual: case OO_GreaterEqual: case OO_Spaceship:
      return true;
    default:
      return false;
  }
}

// En iterator: en std-typ märkt [[gsl::Pointer]], eller en pekare
// (std::array::iterator, int*). Väljer överlagring: move(first, last, d).
bool iteratorType(QualType t) {
  QualType n = t.getNonReferenceType();
  // C8 (granskning 2026-12-04): en funktionspekare (transform(..., fnptr))
  // är ingen iterator och får inte välja överlagringsrad.
  if (n->isFunctionPointerType()) return false;
  if (n->isPointerType()) return true;
  const CXXRecordDecl* rd = n->getAsCXXRecordDecl();
  return rd != nullptr && isGslPointer(rd);
}

// Ett intervall som argument till en niebloid: en array eller en klass med
// begin() ([range.range]: ranges::begin(r)), också en vy (span, string_view),
// fast clang märker den [[gsl::Pointer]]. std::ranges::copy(r, out) ska inte
// få raden för copy(first, last, out).
bool rangeType(QualType t) {
  QualType n = t.getNonReferenceType();
  if (n->isArrayType()) return true;
  const CXXRecordDecl* rd = n->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  bool found = !lookupName(*rd, "begin").empty();
  rd->forallBases([&](const CXXRecordDecl* b) {
    found = found || !lookupName(*b, "begin").empty();
    return true;
  });
  return found;
}

LoanRule libraryRuleImpl(const LoanSummaries& lib, const FunctionDecl* fd) {
  if (fd == nullptr || !inStd(*fd)) return {};
  LoanSummaries::Query q{LoanSummaries::Category::free, {}, {}, {}, false};
  const std::string algorithm = niebloid(*fd);
  using Param = LoanSummaries::Param;
  // C7 (granskning 2026-12-04): i en behållares metod är en parameter av
  // behållarens value_type ett element, inte en iterator, också när elementet
  // är en pekare eller vy (`std::set<const int*>::insert(hint, k)`).
  QualType valueType;
  if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && isGslOwner(md->getParent()))
    for (const NamedDecl* d : lookupName(*md->getParent(), "value_type"))
      if (const auto* td = dyn_cast<TypedefNameDecl>(d)) valueType = td->getUnderlyingType().getCanonicalType();
  auto element = [&](QualType t) {
    return !valueType.isNull() &&
           t.getNonReferenceType().getCanonicalType().getUnqualifiedType() == valueType.getUnqualifiedType();
  };
  for (const ParmVarDecl* p : fd->parameters())
    q.params.push_back(!algorithm.empty() && rangeType(p->getType()) ? Param::range
                       : element(p->getType())                         ? Param::other
                       : iteratorType(p->getType())                    ? Param::iterator
                                                                       : Param::other);
  if (!algorithm.empty()) {
    q.name = algorithm;
  } else if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && md->isInstance()) {
    const CXXRecordDecl* rd = md->getParent();
    if (isGslPointer(rd)) q.category = LoanSummaries::Category::pointer;
    else if (isGslOwner(rd)) q.category = LoanSummaries::Category::owner;
    // STN-135: konstruktorn till en annan std-klass (std::ranges::subrange)
    // har en fri rad med kvalificerat namn.
    else if (!isa<CXXConstructorDecl>(md)) {
      // STN-142: en metod i en annan std-klass (std::back_insert_iterator::
      // operator*): bara en pointer-rad med kvalificerat namn.
      q.category = LoanSummaries::Category::pointer;
      q.qualified = trustName(*md);
      return q.qualified.empty() ? LoanRule{} : lib.find(q).value_or(LoanRule{});
    }
    q.name = isa<CXXConversionDecl>(md) ? "conversion" : md->getNameAsString();
    q.qualified = trustName(*md);
    q.isConst = md->isConst();
    q.isConstructor = isa<CXXConstructorDecl>(md);
  } else {
    q.name = fd->getNameAsString();
    q.qualified = trustName(*fd);
  }
  return lib.find(q).value_or(LoanRule{});
}

// Hur en skrivning ändrar en behållare: elementen behåller sina värden
// (std::unique_ptr, STN-91), eller flyttas inte alls (STN-95).
constexpr unsigned char kKeepsPointees = 1;
constexpr unsigned char kKeepsAddresses = 2;

// --- Sammanfattningar av egna funktioner -------------------------------------
//
// Härledda ur kroppen. Plats 0 = objektet (*this), plats i+1 = parameter i;
// vägar är relativa platsen. För en pekarlik operand (pekare, iterator, vy,
// lambda) betyder ett inledande `[*]` det operanden pekar på. Absoluta
// platser: målet för en referensmedlem (gemensamt för alla instanser).
using Path = std::vector<const FieldDecl*>;

struct Summary {
  bool known = false;
  std::set<std::pair<unsigned, Path>, SrcLess> writes;
  // Vad som gäller för alla skrivningar till en plats i `writes` (bitar, se
  // kKeepsPointees/kKeepsAddresses): saknas platsen här är det en vanlig
  // skrivning. Anroparen ändrar platsen på samma sätt (STN-91, STN-95).
  std::map<std::pair<unsigned, Path>, unsigned char, SrcLess> keeps;
  std::set<Place> absoluteWrites;
  // Skrivningar genom det plats `slot` håller (ett pekarfält i en parameter
  // eller *this): vägen börjar med [*], som Ret::held. Anroparen ändrar det
  // operanden håller, och aliasregeln (G3) ser skrivningen.
  std::set<std::pair<unsigned, Path>, SrcLess> heldWrites;
  struct Ret {
    int slot;     // -1: `place` är absolut
    Place place;  // slot >= 0: bara vägen används
    bool exclusive;
    bool held = false;  // det plats `slot` håller (STN-93): vägen börjar med [*]
    auto operator<=>(const Ret&) const = default;
  };
  std::set<Ret> returns;
  // STN-93: lån som lagras i en parameter eller *this (plats `slot` + `path`):
  // `src` är lånet, som i `returns`.
  struct Store {
    unsigned slot;
    Path path;
    Ret src;
    std::strong_ordering operator<=>(const Store& o) const {  // a stable order (order() above)
      if (auto c = slot <=> o.slot; c != 0) return c;
      if (auto c = order(path, o.path); c != 0) return c;
      return src <=> o.src;
    }
    bool operator==(const Store&) const = default;
  };
  std::set<Store> stores;
  // Tomhet (STN-89), vägar relativt platserna som i `writes`: antas inte tomma
  // vid ingången (exakt platsen, eller allt under den), kan vara tomma eller är
  // säkert inte tomma efteråt; absoluta platser för det referensfält når.
  std::set<std::pair<unsigned, Path>, SrcLess> requiresFull, requiresAll, exitEmpty, exitFull;
  std::set<Place> requiresFullAbs, requiresAllAbs, exitEmptyAbs;
  bool exitOutsideEmpty = false;
  bool returnsMaybeEmpty = false;
  // STN-140: varje retur av en pekare är känd icke-null (`&x`, ...).
  bool returnsNonNull = true;
};

}  // namespace

// Över enheter: ett körläge där ett `std::unique_ptr<T>&`-argument till
// en egen funktion utan definition i TU:n antas behållet (inte tömt). Varje
// sådant antagande blir ett villkor som kärnan prövar mot den anropades
// sammanfattning (keptOwnerParams).
struct KeptMode {
  bool all = false;                                         // alla antaganden tillåtna
  std::set<std::pair<const Expr*, unsigned>, SrcLess> allowed;       // annars bara dessa
  std::map<std::pair<const Expr*, unsigned>, KeptOwnerCall, SrcLess> used;  // de som gjordes
};

struct LoanContext::Impl {
  const LoanSummaries& lib;
  std::map<const FunctionDecl*, std::optional<Summary>, SrcLess> summaries;  // nullopt: pågår
  std::map<const FunctionDecl*, Reason, SrcLess> verdicts;
  // openedIn: har klassen fält eller baser. field_empty() går igenom alla
  // klassens deklarationer fram till första fältet (nlohmann::basic_json har
  // hundratals medlemmar före fälten), och frågan ställs för varje anrop.
  std::map<const CXXRecordDecl*, bool, SrcLess> hasParts{};
  const Summary* summary(const FunctionDecl& fd);
  Reason run(const FunctionDecl& fd);
  Reason runBody(const FunctionDecl& fd, Summary& summary, KeptMode* kept, int* lenient = nullptr);
  Reason lambdasOf(const FunctionDecl& fd);
};

namespace {

// --- Liveness ----------------------------------------------------------------

// Clang räknar `r = 3` som en definition av r, inte en användning, också
// när r är en referens: då är tilldelningen en skrivning genom r, och lånet r
// bär måste leva till den (`int& r = v[0]; v.push_back(1); r = 3;`). För
// referensvariabler som tilldelas räknas här varje förekomst som en
// användning (bakåt över CFG:n, död vid deklarationen).
void referencesWrittenThrough(AnalysisDeclContext& ac, std::map<const Stmt*, std::set<const VarDecl*>>& out) {
  CFG* cfg = ac.getCFG();
  const Decl* body = ac.getDecl();
  if (cfg == nullptr || body == nullptr || body->getBody() == nullptr) return;
  // Variabeln som bär lånen för en förekomst: referensvariabeln själv, eller
  // för en bindning i `auto& [a, b] = e` den dolda referensvariabeln.
  auto carrier = [](const DeclRefExpr* dr) -> const VarDecl* {
    const VarDecl* vd = dyn_cast<VarDecl>(dr->getDecl());
    if (const auto* b = dyn_cast<BindingDecl>(dr->getDecl())) vd = dyn_cast_or_null<VarDecl>(b->getDecomposedDecl());
    return vd != nullptr && vd->getType()->isReferenceType() ? vd : nullptr;
  };
  struct Find : RecursiveASTVisitor<Find> {
    std::set<const VarDecl*, SrcLess> found;
    decltype(carrier)& of;
    explicit Find(decltype(carrier)& c) : of(c) {}
    bool VisitBinaryOperator(BinaryOperator* b) {
      if (!b->isAssignmentOp()) return true;
      if (const auto* dr = dyn_cast<DeclRefExpr>(b->getLHS()->IgnoreParenImpCasts()))
        if (const VarDecl* vd = of(dr)) found.insert(vd);
      return true;
    }
  } find(carrier);
  find.TraverseStmt(body->getBody());
  if (find.found.empty()) return;
  const std::set<const VarDecl*, SrcLess>& refs = find.found;
  std::map<const CFGBlock*, std::set<const VarDecl*, SrcLess>, SrcLess> liveIn;
  for (bool changed = true; changed;) {
    changed = false;
    for (const CFGBlock* b : *cfg) {
      std::set<const VarDecl*, SrcLess> live;
      for (const CFGBlock::AdjacentBlock& succ : b->succs())
        if (const CFGBlock* sb = succ.getReachableBlock())
          if (auto it = liveIn.find(sb); it != liveIn.end()) live.insert(it->second.begin(), it->second.end());
      for (auto e = b->rbegin(); e != b->rend(); ++e) {
        std::optional<CFGStmt> cs = e->getAs<CFGStmt>();
        if (!cs) continue;
        const Stmt* st = cs->getStmt();
        out[st].insert(live.begin(), live.end());
        if (const auto* ds = dyn_cast<DeclStmt>(st))
          for (const Decl* d : ds->decls())
            if (const auto* vd = dyn_cast<VarDecl>(d)) live.erase(vd);
        if (const auto* dr = dyn_cast<DeclRefExpr>(st))
          if (const VarDecl* vd = carrier(dr); vd && refs.contains(vd)) live.insert(vd);
      }
      std::set<const VarDecl*, SrcLess>& in = liveIn[b];
      if (in != live) {
        in = std::move(live);
        changed = true;
      }
    }
  }
}

// Levande variabler efter varje uttryck (värdet efter satsen). En
// tilldelning `p = ...` dödar p (killAtAssign): det gamla värdets lån
// används inte efter den (`v.push_back(1); p = &cv[0]; return *p;`).
// Clang dödar inte referenser (tilldelningen skriver genom dem), och i en
// sammansatt tilldelning läses vänsterledet. Lånebärande klasser tilldelas
// med operator=, ett anrop: där dödas inget.
std::map<const Stmt*, std::set<const VarDecl*>> liveAfter(AnalysisDeclContext& ac) {
  std::map<const Stmt*, std::set<const VarDecl*>> out;
  std::unique_ptr<LiveVariables> lv = LiveVariables::computeLiveness(ac, true);
  if (lv == nullptr) return out;
  struct Collect : LiveVariables::Observer {
    std::map<const Stmt*, std::set<const VarDecl*>>& out;
    explicit Collect(std::map<const Stmt*, std::set<const VarDecl*>>& o) : out(o) {}
    void observeStmt(const Stmt* s, const CFGBlock*, const LiveVariables::LivenessValues& v) override {
      std::set<const VarDecl*>& live = out[s];
      for (const VarDecl* d : v.liveDecls) live.insert(d);
      // STN-84: en levande bindning håller den dolda variabeln och sin
      // hållare levande; det är de som bär lånen (clang räknar bindningen).
      for (const BindingDecl* b : v.liveBindings) {
        if (const auto* dd = dyn_cast_or_null<VarDecl>(b->getDecomposedDecl())) live.insert(dd);
        if (const VarDecl* holding = b->getHoldingVar()) live.insert(holding);
      }
    }
  } collect(out);
  lv->runOnAllBlocks(collect);
  referencesWrittenThrough(ac, out);
  if (ac.getCFG() != nullptr) addHandlerLiveness(*ac.getCFG(), out, true);  // STN-175
  return out;
}

// --- Kontrollen --------------------------------------------------------------

// Lånen per lokal variabel, och tomhet (STN-89): platser (std::unique_ptr, en
// lokal pekare från get()) som kan vara tomma, där en plats också täcker allt
// under sig, och platser som säkert inte är tomma (kontrollerade eller
// tilldelade). `outsideEmpty`: det som nås genom referensfält kan vara tomt.
struct State : std::map<const VarDecl*, std::set<int>, SrcLess> {
  // Lån som lagrats utanför funktionen (i en parameter, *this): de lever
  // efter funktionen, så de räknas som använda till slutet. Lån -> målet.
  std::map<int, Place> heldOutside;
  std::set<Place> empty;
  std::set<Place> full;
  // Platser som funktionen själv kan ha tömt (en flytt, reset, en
  // tilldelning, ett anrop, konstruktorns okonstruerade fält), till skillnad
  // från en kontroll (`if (p)`) som bara säger att platsen redan var tom.
  // Växer bara. Sammanfattningens exitEmpty tar bara med dessa.
  std::set<Place> emptied;
  bool outsideEmpty = false;
  // STN-54: ett anrop som når en port kan tömma allt utanför funktionen
  // (parametrarnas mål, *this) tills det kontrolleras igen.
  bool externalEmpty = false;
  // STN-112: vektorer, spans och vyer som säkert inte är tomma (efter
  // en kontroll, eller en span ur ett icke-tomt objekt). Bara för data(): en
  // ändring av platsen glömmer det (LoanChecker::forgetChanged).
  std::set<Place> nonEmpty;
  // vector, deque and list whose last element is known non-empty (a
  // push_back or emplace_back of a non-empty owner, nothing changed since):
  // `c.back()` is that element. Forgotten like nonEmpty.
  std::set<Place> backFull;
  bool operator==(const State&) const = default;
};

class LoanChecker {
 public:
  LoanChecker(const FunctionDecl& fd, std::map<const Stmt*, std::set<const VarDecl*>> live,
              LoanContext::Impl& ctx, Summary& record, KeptMode* kept = nullptr, int* lenient = nullptr)
      : fd_(fd), sm_(fd.getASTContext().getSourceManager()), live_(std::move(live)), ctx_(ctx), record_(record),
        kept_(kept), lenient_(lenient) {}

  Reason run(const CFG& cfg, AnalysisDeclContext& ac) {
    fieldLiveness(cfg);
    std::function<bool(const Stmt*)> refLambda = [&](const Stmt* st) {
      if (st == nullptr) return false;
      if (const auto* le = dyn_cast<LambdaExpr>(st))
        for (const LambdaCapture& c : le->captures())
          if (c.capturesThis() || c.getCaptureKind() == LCK_ByRef) return true;
      return std::ranges::any_of(st->children(), refLambda);
    };
    trackViews_ = !refLambda(fd_.getBody());
    // STN-191: the conditions of the permitted loops over an array or data().
    loopConditions_ = arrayPositions(fd_.getBody(), fd_.getASTContext(),
                                     [](const FunctionDecl&, unsigned, unsigned) { return false; })
                          .loopConditions;
    std::function<void(const Stmt*)> memsets = [&](const Stmt* st) {
      if (st == nullptr) return;
      if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && wholeWrite(*c)) {
        std::function<void(const Stmt*)> part = [&](const Stmt* x) {
          if (x == nullptr) return;
          memsetParts_.insert(x);
          for (const Stmt* k : x->children()) part(k);
        };
        part(c->getArg(0));
        // memcpy: källan är en typ utan pekare (memcpyStmt), läsningen bär inga lån.
        if (memcpyWhole(*c)) part(c->getArg(1));
      }
      for (const Stmt* k : st->children()) memsets(k);
    };
    memsets(fd_.getBody());
    State entry = parameters();
    // STN-89: i en konstruktor är fälten inte konstruerade än, i en destruktor
    // kan objektet vara flyttat från: inget i *this antas inte tomt.
    // En konstruktor: bara delarna som kan vara tomma (emptyParts), så att en
    // sammanfattning inte säger att hela objektet kan vara tomt efteråt.
    if (isa<CXXDestructorDecl>(&fd_)) entry.empty.insert(selfPlace());
    if (isa<CXXDestructorDecl>(&fd_)) entry.emptied.insert(selfPlace());
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd_))
      for (const Place& p : emptyParts(selfPlace(), fd_.getASTContext().getCanonicalTagType(ctor->getParent())))
        entry.empty.insert(p), entry.emptied.insert(p);
    const auto* order = ac.getAnalysis<PostOrderCFGView>();
    tries_ = tryPaths(cfg);
    std::map<const CFGBlock*, State, SrcLess> out;
    auto in = [&](const CFGBlock* b) {
      if (b == &cfg.getEntry()) return entry;
      State s;
      bool first = true;
      std::optional<unsigned> kb = assertKey(*b);
      std::optional<AssertEntry> entering;
      for (const CFGBlock::AdjacentBlock& p : b->preds())
        if (const CFGBlock* pb = p.getReachableBlock())
          if (auto it = out.find(pb); it != out.end()) {
            if (selfMoveEdge(*pb, *b)) continue;
            State e = it->second;
            refine(e, *pb, *b);
            // STN-130: ut ur ett assert, eller in i ett.
            std::optional<unsigned> kp = assertKey(*pb);
            if (kp && kp != kb) leaveAssert(e, *kp);
            if (kb && !touchesAssert(*pb, *kb)) {
              if (!entering) entering = AssertEntry{e.full, e.empty, e.nonEmpty};
              else {
                std::erase_if(entering->full, [&](const Place& f) { return !e.full.contains(f); });
                std::erase_if(entering->nonEmpty, [&](const Place& f) { return !e.nonEmpty.contains(f); });
                entering->empty.insert(e.empty.begin(), e.empty.end());
              }
            }
            for (const auto& [v, ids] : e) s[v].insert(ids.begin(), ids.end());
            s.empty.insert(e.empty.begin(), e.empty.end());
            s.emptied.insert(e.emptied.begin(), e.emptied.end());
            s.outsideEmpty = s.outsideEmpty || e.outsideEmpty;
            s.externalEmpty = s.externalEmpty || e.externalEmpty;
            s.heldOutside.insert(e.heldOutside.begin(), e.heldOutside.end());
            if (first) s.full = e.full;
            else std::erase_if(s.full, [&](const Place& f) { return !e.full.contains(f); });
            if (first) s.nonEmpty = e.nonEmpty;
            else std::erase_if(s.nonEmpty, [&](const Place& f) { return !e.nonEmpty.contains(f); });
            if (first) s.backFull = e.backFull;
            else std::erase_if(s.backFull, [&](const Place& f) { return !e.backFull.contains(f); });
            first = false;
          }
      if (kb && entering) assertEntry_[*kb] = std::move(*entering);
      if (tries_.isDispatch(b)) {  // STN-175
        if (auto it = thrown_.find(b); it != thrown_.end()) {
          if (first) s = it->second;
          else join(s, it->second);
        }
        leaveTry(*b, s);
      }
      return s;
    };
    // Överföringen är inte monoton (en flytt tömmer en variabel som en
    // tilldelning fyller igen), så tillståndet kan svänga i en loop. Efter
    // kJoinAfter varv slås det nya ihop med det gamla: fler lån och fler
    // "kan vara tom", färre "säkert full". Det kan bara växa i en ändlig mängd
    // (lånens platser är vidgade), så loopen tar slut, och det ger bara fler fel.
    constexpr unsigned kJoinAfter = 8;
    unsigned round = 0;
    for (bool changed = true; changed; ++round) {
      changed = false;
      thrownChanged_ = false;
      for (const CFGBlock* b : *order) {
        State s = in(b);
        block(*b, s);
        if (round >= kJoinAfter)
          if (auto it = out.find(b); it != out.end()) {
#ifndef NDEBUG
            // Överföringen ska vara monoton, och då ändrar sammanslagningen
            // inget. Gör den det svänger fixpunkten: ett fel i en överföring
            // (som en kontroll som avbröt den, korpus 168). Release-bygget
            // slår ihop och blir klart; debug-bygget (och testsviten) stannar.
            State before = s;
            join(s, it->second);
            if (s != before) {
              llvm::errs() << "pork: internal error: the loan model's fixpoint oscillates in '"
                           << calleeName(&fd_) << "'\n";
              std::abort();
            }
#else
            join(s, it->second);
#endif
          }
        if (out[b] != s) {
          out[b] = std::move(s);
          changed = true;
        }
      }
      if (thrownChanged_) changed = true;  // STN-175: ett try-block fick ett nytt tillstånd
    }
    checking_ = true;
    record_.known = true;
    for (const CFGBlock* b : *order) {
      State s = in(b);
      block(*b, s);
      if (error_) break;
    }
    if (!error_) {
      // Värdeparametrar förstörs efter funktionen: självlån kontrolleras här.
      State exit = in(&cfg.getExit());
      for (const ParmVarDecl* p : fd_.parameters())
        if (!error_) selfLoanOrder(*p, fd_.getBody(), exit);
    }
    if (!error_) recordExit(in(&cfg.getExit()));
    if (error_) record_.known = false;  // efter första felet saknas effekter
    return error_;
  }

 private:
  // --- Tillstånd och lån -----------------------------------------------------

  // Varje lån i tillståndet passerar här: med vidgade platser är lånen
  // ändligt många, så fixpunkten nås också när en väg växer på ett ställe som
  // inte vidgar själv.
  // `s` blir minst lika försiktigt som `old`.
  static void join(State& s, const State& old) {
    for (const auto& [v, ids] : old) s[v].insert(ids.begin(), ids.end());
    s.heldOutside.insert(old.heldOutside.begin(), old.heldOutside.end());
    s.empty.insert(old.empty.begin(), old.empty.end());
    s.emptied.insert(old.emptied.begin(), old.emptied.end());
    std::erase_if(s.full, [&](const Place& f) { return !old.full.contains(f); });
    std::erase_if(s.nonEmpty, [&](const Place& f) { return !old.nonEmpty.contains(f); });
    std::erase_if(s.backFull, [&](const Place& f) { return !old.backFull.contains(f); });
    s.outsideEmpty = s.outsideEmpty || old.outsideEmpty;
    s.externalEmpty = s.externalEmpty || old.externalEmpty;
  }

  int issue(Place p, bool exclusive, const std::vector<const FieldDecl*>& slot = {}) {
    widen(p);
    auto key = std::make_tuple(p, exclusive, slot);
    if (auto it = loanIds_.find(key); it != loanIds_.end()) return it->second;
    loans_.push_back({p, exclusive, slot});
    return loanIds_[key] = static_cast<int>(loans_.size()) - 1;
  }

  std::set<int> bind(const std::vector<PlaceRef>& refs) {
    std::set<int> ids;
    for (const PlaceRef& r : refs)
      ids.insert(r.loan >= 0 && loans_[r.loan].place == r.place && loans_[r.loan].slot == r.slot
                     ? r.loan
                     : issue(r.place, r.exclusive, r.slot));
    return ids;
  }

  State parameters() {
    State s;
    for (const ParmVarDecl* p : fd_.parameters()) {
      QualType t = p->getType();
      if (t->isReferenceType()) {
        s[p] = {issue({rootOf(p, Root::referent), {}}, !t->getPointeeType().isConstQualified())};
      } else if (types_.loanBearing(t)) {
        // Det ett lånebärande värde pekar på finns utanför funktionen.
        bool exclusive = !t->isPointerType() || !t->getPointeeType().isConstQualified();
        // iterator parameters of one type point into one object.
        const ParmVarDecl* holder = iteratorGroup(fd_, p);
        s[p] = {issue({rootOf(holder != nullptr ? holder : p, Root::referent), {nullptr}}, exclusive)};
      }
    }
    return s;
  }

  void fail(const Stmt* at, std::string why) {
    if (!checking_ || error_) return;
    // Implicita noder (en arrayfyllare i `{}`) saknar plats: då ingen rad.
    PresumedLoc loc = at ? sm_.getPresumedLoc(at->getBeginLoc()) : PresumedLoc();
    unsigned line = loc.isValid() ? loc.getLine() : 0;
    error_ = why + (line ? " (line " + std::to_string(line) + ")" : "");
  }

  void unsupported(const Expr* e, const char* what) {
    fail(e, std::string("cannot follow the loans of ") + what + " (" + e->getStmtClassName() + ")");
  }

  // Den dolda variabeln i `auto [a, b] = e;` heter `[a, b]`.
  static std::string declName(const NamedDecl& d) {
    const auto* dd = dyn_cast<DecompositionDecl>(&d);
    if (dd == nullptr) return d.getNameAsString();
    std::string out = "[";
    for (const BindingDecl* b : dd->bindings()) out += (out.size() > 1 ? ", " : "") + b->getNameAsString();
    return out + "]";
  }

  std::string name(const VarDecl* v) const {
    if (isa<DecompositionDecl>(v)) return "'" + declName(*v) + "'";
    if (v->isImplicit() || v->getName().starts_with("__")) return "the range-for iterator";
    return "'" + v->getNameAsString() + "'";
  }

  // Ett fält i ett closure-objekt saknar namn: den fångade variabelns namn.
  static std::string fieldName(const FieldDecl& f) {
    const auto* rd = dyn_cast<CXXRecordDecl>(f.getParent());
    if (f.getDeclName().isEmpty() && rd != nullptr && rd->isLambda()) {
      llvm::DenseMap<const ValueDecl*, FieldDecl*> fields;
      FieldDecl* thisField = nullptr;
      rd->getCaptureFields(fields, thisField);
      if (&f == thisField) return "this";
      for (const auto& [v, fd] : fields)
        if (fd == &f) return v->getNameAsString();
    }
    return f.getNameAsString();
  }

  std::string text(const Place& p) const {
    std::string s;
    switch (p.root.kind) {
      case Root::object:
      case Root::referent:
      case Root::staticStorage:
        if (p.root == kOutside)
          s = "an object outside the function";
        else if (p.root.held)
          s = std::string("what ") + (p.root.decl == &fd_ ? "*this" : "'" + cast<NamedDecl>(p.root.decl)->getNameAsString() + "'") + " holds";
        else if (const auto* f = dyn_cast_or_null<FieldDecl>(p.root.decl))
          s = fieldName(*f);
        else if (const auto* nd = dyn_cast_or_null<NamedDecl>(p.root.decl))
          s = declName(*nd);
        else
          s = "a literal";
        break;
      case Root::self: s = "*this"; break;
      case Root::temporary:
      case Root::extended: s = "a temporary"; break;
    }
    for (const FieldDecl* f : p.path) s += f ? "." + fieldName(*f) : "[*]";
    // Mättat: okänt hur många nivåer till.
    if (p.extra >= kMaxExtra) s += "[*]...";
    else
      for (unsigned i = 0; i < p.extra; ++i) s += "[*]";
    return s;
  }

  // --- liveness per fält -----------------------------------------------

  // Lokaler (inte referenser) som bara nämns som `v.f` (fält direkt i v, inte
  // genom en bas eller `->`), aldrig fångas av en lambda och vars varje sådan
  // användning är ett element i CFG:n: för dem följs livenessen per (v, f).
  // Allt annat (en kopia av v, ett anrop med v, `&v`, en metod på v) gör v
  // olämplig: dess lån lever då som hela objektets.
  void fieldLiveness(const CFG& cfg) {
    struct Uses : RecursiveASTVisitor<Uses> {
      const FunctionDecl* fd;
      std::map<const DeclRefExpr*, std::pair<const VarDecl*, const FieldDecl*>, SrcLess> viaField;
      std::map<const MemberExpr*, std::pair<const VarDecl*, const FieldDecl*>, SrcLess> members;
      std::vector<const DeclRefExpr*> refs;
      std::set<const VarDecl*, SrcLess> captured;
      bool shouldVisitImplicitCode() const { return true; }
      bool VisitMemberExpr(MemberExpr* m) {
        const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
        const auto* d = dyn_cast<DeclRefExpr>(m->getBase()->IgnoreParens());
        if (f == nullptr || d == nullptr || m->isArrow()) return true;
        if (const auto* v = dyn_cast<VarDecl>(d->getDecl())) {
          viaField[d] = {v, f};
          members[m] = {v, f};
        }
        return true;
      }
      bool VisitDeclRefExpr(DeclRefExpr* d) {
        refs.push_back(d);
        return true;
      }
      bool VisitLambdaExpr(LambdaExpr* l) {
        for (const LambdaCapture& c : l->captures())
          if (c.capturesVariable())
            if (const auto* v = dyn_cast<VarDecl>(c.getCapturedVar())) captured.insert(v);
        return true;
      }
    } uses;
    uses.fd = &fd_;
    if (fd_.getBody() == nullptr) return;
    uses.TraverseStmt(fd_.getBody());
    std::set<const VarDecl*, SrcLess> bad = uses.captured;
    std::set<const VarDecl*, SrcLess> seen;
    for (const DeclRefExpr* d : uses.refs) {
      const auto* v = dyn_cast<VarDecl>(d->getDecl());
      if (v == nullptr) continue;
      seen.insert(v);
      if (!uses.viaField.contains(d) || d->refersToEnclosingVariableOrCapture()) bad.insert(v);
    }
    // Användningarna som CFG:n har som element.
    std::map<const Stmt*, std::pair<const VarDecl*, const FieldDecl*>, SrcLess> gen;
    for (const CFGBlock* b : cfg)
      for (const CFGElement& e : *b)
        if (auto cs = e.getAs<CFGStmt>())
          if (const auto* m = dyn_cast<MemberExpr>(cs->getStmt()))
            if (auto it = uses.members.find(m); it != uses.members.end()) gen[m] = it->second;
    for (const auto& [m, vf] : uses.members)
      if (!gen.contains(m)) bad.insert(vf.first);
    for (const VarDecl* v : seen)
      if (!bad.contains(v) && !v->isImplicit() && !isa<DecompositionDecl>(v) && !isa<ParmVarDecl>(v) &&
          !v->getType()->isReferenceType() && v->hasLocalStorage() && v->getParentFunctionOrMethod() == &fd_ &&
          !destroyedByUserCode(*v))
        fieldVars_.insert(v);
    if (fieldVars_.empty()) return;
    // Bakåt till fixpunkt: (v, f) lever efter ett element om v.f används på
    // någon väg efter det. Inget dödar (en tilldelning v.f = ... räknas som
    // användning): bara fler levande, aldrig färre.
    using Set = std::set<std::pair<const VarDecl*, const FieldDecl*>, SrcLess>;
    std::map<const CFGBlock*, Set, SrcLess> in;
    for (bool changed = true; changed;) {
      changed = false;
      for (const CFGBlock* b : cfg) {
        Set cur;
        for (const CFGBlock::AdjacentBlock& sb : b->succs())
          if (const CFGBlock* succ = sb.getReachableBlock())
            if (auto it = in.find(succ); it != in.end()) cur.insert(it->second.begin(), it->second.end());
        for (auto e = b->rbegin(); e != b->rend(); ++e) {
          auto cs = e->getAs<CFGStmt>();
          if (!cs) continue;
          Set& after = fieldLiveAfter_[cs->getStmt()];
          after.insert(cur.begin(), cur.end());
          if (auto g = gen.find(cs->getStmt()); g != gen.end() && fieldVars_.contains(g->second.first))
            cur.insert(g->second);
        }
        Set& old = in[b];
        if (!std::includes(old.begin(), old.end(), cur.begin(), cur.end())) {
          old.insert(cur.begin(), cur.end());
          changed = true;
        }
      }
    }
  }

  // lånet `id` som `v` håller ligger i ett fält som inte används efter
  // `at`, och inget annat levande håller v (en referens, en pekare in i v).
  bool deadSlot(const VarDecl* v, int id, const Stmt* at, const State& s,
                const std::set<const VarDecl*, SrcLess>& live) const {
    const std::vector<const FieldDecl*>& slot = loans_[id].slot;
    if (slot.empty() || at == nullptr || !fieldVars_.contains(v)) return false;
    auto it = fieldLiveAfter_.find(at);
    if (it == fieldLiveAfter_.end() || it->second.contains({v, slot.front()})) return false;
    // LC10 (granskning 2026-12-04): också v självt: ett annat fält i v kan
    // peka in i v (`s.sp = span(&s.sv, 1)`) och läsa det döda fältet.
    for (const VarDecl* w : live)
      if (auto st = s.find(w); st != s.end())
        for (int other : st->second)
          if (rootVar(loans_[other].place) == v) return false;
    if (auto st = s.find(v); st != s.end())
      for (int other : st->second)
        if (rootVar(loans_[other].place) == v) return false;
    return true;
  }

  // Variabler som lever efter `at`, inklusive variabler som lånas av en
  // levande variabel (en referens till en iterator håller iteratorn vid liv).
  std::set<const VarDecl*, SrcLess> liveAt(const Stmt* at, const State& s) const {
    std::set<const VarDecl*, SrcLess> live;
    auto it = at ? live_.find(at) : live_.end();
    if (it == live_.end()) {
      for (const auto& [v, ids] : s) live.insert(v);  // okänt: allt lever
      return live;
    }
    live.insert(it->second.begin(), it->second.end());
    // Ett objekt vars förstörelse kör egen kod använder sina lån när det
    // förstörs (en destruktor kan läsa dem): det lever tills det går ur
    // räckvidd (tas bort ur s vid CFGLifetimeEnds), en värdeparameter till
    // efter funktionens lokaler.
    for (const auto& [v, ids] : s)
      if (!ids.empty() && destroyedByUserCode(*v)) live.insert(v);
    for (bool grew = true; grew;) {
      grew = false;
      for (const VarDecl* v : std::set<const VarDecl*, SrcLess>(live))
        if (auto st = s.find(v); st != s.end())
          for (int id : st->second)
            if (const VarDecl* r = rootVar(loans_[id].place)) grew = live.insert(r).second || grew;
    }
    return live;
  }

  // STN-68: vd lånar ur sig självt. Vem i vd som håller lånet är okänt, så
  // längs lånets väg räknas varje del som förstörs efter den lånade som en
  // möjlig läsare: på varje nivå fälten före steget (fält förstörs i omvänd
  // deklarationsordning) och baserna (sist). Vid ett [*]-steg (element,
  // optional, unique_ptr) är ordningen okänd: elementtypen får inte köra egen
  // kod vid förstörelse. Klassens egen destruktor körs före fälten.
  void selfLoanOrder(const VarDecl& vd, const Stmt* at, const State& s) {
    auto st = s.find(&vd);
    if (st == s.end() || vd.getType()->isReferenceType()) return;
    for (int id : st->second) {
      const Place& p = loans_[id].place;
      if (rootVar(p) != &vd || p.root.kind != Root::object) continue;
      QualType t = vd.getType();
      std::string by;
      for (const FieldDecl* step : p.path) {
        std::set<const Type*> seen;
        if (step == nullptr) {
          QualType e = elementType(t);
          if (e.isNull() ? userDestruction(t, seen) : userDestruction(e, seen)) by = "other parts of the element";
          if (!by.empty() || e.isNull()) break;
          t = e;
          continue;
        }
        const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
        if (rd == nullptr || !rd->hasDefinition()) break;
        rd = rd->getDefinition();
        for (const CXXBaseSpecifier& b : rd->bases())
          if (by.empty() && userDestruction(b.getType(), seen)) by = "a base of " + rd->getNameAsString();
        for (const FieldDecl* f : rd->fields()) {
          if (f == step || !by.empty()) break;
          if (!f->getType()->isReferenceType() && userDestruction(f->getType(), seen))
            by = "'" + f->getNameAsString() + "'";
        }
        if (!by.empty()) break;
        t = step->getType();
      }
      if (!by.empty())
        return fail(at, name(&vd) + " borrows its own '" + text(p) + "', which may be destroyed before " + by +
                            ", whose destructor may use it");
    }
  }

  // STN-68/83: ett kast lämnar funktionen. CFG:n har inga livstidsslut på den
  // vägen; lokalerna i räckvidd förstörs i omvänd deklarationsordning och
  // värdeparametrarna efter dem. Ett objekt vars förstörelse kör egen kod får
  // inte låna något som förstörs före det.
  void unwinding(const Stmt* at, const State& s) {
    const SourceManager& sm = fd_.getASTContext().getSourceManager();
    for (const auto& [v, ids] : s) {
      if (ids.empty() || !destroyedByUserCode(*v)) continue;
      bool param = isa<ParmVarDecl>(v);
      for (int id : ids) {
        const VarDecl* x = rootVar(loans_[id].place);
        if (x == nullptr || x == v || !x->hasLocalStorage()) continue;
        bool before = param || (!isa<ParmVarDecl>(x) && sm.isBeforeInTranslationUnit(v->getLocation(), x->getLocation()));
        if (before)
          return fail(at, name(v) + " borrows '" + text(loans_[id].place) +
                              "', which is destroyed before it when the exception leaves the function");
      }
      selfLoanOrder(*v, at, s);
      if (error_) return;
    }
  }

  // Temporären som referensen v förlänger livstiden för, eller nullptr.
  // Alla temporärer i v:s initierare som v förlänger livstiden för (också
  // inuti, `std::string_view(make_string())` i en range-for i C++23).
  static std::vector<Place> extendedTemporaries(const VarDecl& v) {
    std::vector<Place> out;
    if (v.getInit() == nullptr) return out;
    struct Find : RecursiveASTVisitor<Find> {
      const VarDecl* v;
      std::vector<Place>* out;
      bool shouldVisitImplicitCode() const { return true; }
      bool VisitMaterializeTemporaryExpr(MaterializeTemporaryExpr* m) {
        if (m->getExtendingDecl() == v) out->push_back(Place{rootOf(m, Root::extended), {}});
        return true;
      }
      bool TraverseLambdaExpr(LambdaExpr*) { return true; }
    } find;
    find.v = &v;
    find.out = &out;
    find.TraverseStmt(const_cast<Expr*>(v.getInit()));
    return out;
  }

  static const MaterializeTemporaryExpr* extendedBy(const VarDecl& v) {
    const Expr* e = v.getInit();
    while (e != nullptr) {
      e = e->IgnoreParens();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return m->getExtendingDecl() == &v ? m : nullptr;
      if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
      else if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_NoOp) e = c->getSubExpr();
      else return nullptr;
    }
    return nullptr;
  }

  // STN-68: kör förstörelsen av v egen kod? v är ett objekt (också en
  // värdeparameter) eller en referens som förlänger en temporärs livstid.
  bool destroyedByUserCode(const VarDecl& v) const {
    QualType t = v.getType();
    if (t->isReferenceType()) {
      if (extendedBy(v) == nullptr) return false;
      t = t.getNonReferenceType();
    }
    std::set<const Type*> seen;
    return userDestruction(t, seen);
  }

  // Egen destruktor i typen, i ett fält eller en bas, eller i ett typargument
  // till en std-mall (optional<W>, vector<W>, unique_ptr<W>).
  bool userDestruction(QualType t, std::set<const Type*>& seen) const {
    t = t.getCanonicalType();
    if (const ArrayType* a = t->getAsArrayTypeUnsafe()) return userDestruction(a->getElementType(), seen);
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition() || !seen.insert(t.getTypePtr()).second) return false;
    rd = rd->getDefinition();
    if (rd->hasTrivialDestructor()) return false;
    if (inStd(*rd)) {
      if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
        for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
          if (a.getKind() == TemplateArgument::Type && userDestruction(a.getAsType(), seen)) return true;
          if (a.getKind() == TemplateArgument::Pack)
            for (const TemplateArgument& p : a.pack_elements())
              if (p.getKind() == TemplateArgument::Type && userDestruction(p.getAsType(), seen)) return true;
        }
      return false;
    }
    if (const CXXDestructorDecl* d = rd->getDestructor(); d != nullptr && d->isUserProvided()) return true;
    for (const CXXBaseSpecifier& b : rd->bases())
      if (userDestruction(b.getType(), seen)) return true;
    for (const FieldDecl* f : rd->fields())
      if (!f->getType()->isReferenceType() && userDestruction(f->getType(), seen)) return true;
    return false;
  }

  // --- Yttre objekt som kan vara samma ----------------------------------------
  //
  // Parametrarnas mål och *this antas vara skilda (anroparen har kontrollerat
  // G3). Målet för en referensmedlem (kontextreferens) har ingen kontrollerat:
  // det kan vara samma som, eller en del av, varje annat yttre objekt av en
  // typ som når det.

  QualType rootType(const Root& r) const {
    if (r.kind == Root::self) {
      if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_)) return md->getThisType()->getPointeeType();
      return {};
    }
    if (r.kind != Root::referent || r.held) return {};
    if (const auto* f = dyn_cast_or_null<FieldDecl>(r.decl)) {
      if (QualType target = portArrayTarget(f->getType()); !target.isNull()) return target;  // STN-51
      QualType t = f->getType().getNonReferenceType();
      return t->isPointerType() ? t->getPointeeType() : t;  // pekarfält: det det pekar på
    }
    if (const auto* p = dyn_cast_or_null<ParmVarDecl>(r.decl)) {
      QualType t = p->getType();
      if (t->isReferenceType()) return t.getNonReferenceType();
      if (t->isPointerType()) return t->getPointeeType();
    }
    return {};
  }

  static bool external(const Root& r) { return r.kind == Root::referent || r.kind == Root::self; }
  // Målet för en referensmedlem/ett pekarfält, eller något okänt yttre: kan
  // vara samma objekt som en parameter eller *this.
  static bool memberTarget(const Root& r) {
    return r.kind == Root::referent && (outsideUnknown(r) || isa_and_nonnull<FieldDecl>(r.decl));
  }

  // STN-155: variabeln som ett referensfält i den här lambdans closure
  // fångar med referens (fältets mål är den variabeln, eller det den är en
  // referens till, i den ram där lambdan skapades).
  const VarDecl* capturedVar(const Root& r) const {
    if (r.kind != Root::referent || r.held) return nullptr;
    const auto* f = dyn_cast_or_null<FieldDecl>(r.decl);
    const auto* md = dyn_cast<CXXMethodDecl>(&fd_);
    if (f == nullptr || md == nullptr || !md->getParent()->isLambda() || f->getParent() != md->getParent())
      return nullptr;
    llvm::DenseMap<const ValueDecl*, FieldDecl*> fields;
    FieldDecl* thisField = nullptr;
    md->getParent()->getCaptureFields(fields, thisField);
    for (const auto& [decl, field] : fields)
      if (field == f) return dyn_cast<VarDecl>(decl);
    return nullptr;
  }

  // Är två fångade variabler säkert olika objekt? Två variabler som inte är
  // referenser är olika om de är olika. En referensparameter kan inte vara en
  // variabel som skapas i dess funktion (eller i en lambda inuti den) efter
  // anropet: en lokal eller värdeparameter där.
  static bool distinctCaptures(const VarDecl& a, const VarDecl& b) {
    bool ra = a.getType()->isReferenceType(), rb = b.getType()->isReferenceType();
    if (!ra && !rb) return &a != &b;
    if (ra && rb) return false;
    const VarDecl& ref = ra ? a : b;
    const VarDecl& own = ra ? b : a;
    return isa<ParmVarDecl>(ref) && own.hasLocalStorage() && ref.getDeclContext()->Encloses(own.getDeclContext());
  }

  bool mayAlias(const Root& a, const Root& b) {
    if (a == b) return true;
    if (!external(a) || !external(b) || (!memberTarget(a) && !memberTarget(b))) return false;
    // Två referensfångster av variabler som säkert är olika objekt; en
    // fångad variabel (inte en referens) ligger inte i closure-objektet (*this).
    const VarDecl* ca = capturedVar(a);
    const VarDecl* cb = capturedVar(b);
    if (ca != nullptr && cb != nullptr && distinctCaptures(*ca, *cb)) return false;
    if ((ca != nullptr && !ca->getType()->isReferenceType() && b.kind == Root::self) ||
        (cb != nullptr && !cb->getType()->isReferenceType() && a.kind == Root::self))
      return false;
    // STN-161: en kontextreferens (STN-53) och en egen parameter eller *this.
    // Anroparen får inte ge ett argument som når T tillsammans med ett objekt
    // vars kontextreferens når T (utom när båda bara läser, hiddenAlias): de
    // är olika objekt, som två referensparametrar.
    // Bara när parameterns typ når T: ett argument inuti ett T (`Player&` när
    // Game innehåller Player) fångar anroparens regel inte.
    // what a closure parameter captures by reference, and a parameter
    // or *this (or the closure itself): the caller counts the captures as
    // arguments of the call (STN-79), and its aliasing rule keeps a written
    // one apart from every other argument.
    if ((closureParamCapture(a) && (ownParameterOrSelf(b) || closureParamCapture(b))) ||
        (closureParamCapture(b) && ownParameterOrSelf(a)))
      return a == b;
    QualType ta = rootType(a), tb = rootType(b);
    if (ta.isNull() || tb.isNull()) return true;
    if ((contextReferent(a) && ownParameterOrSelf(b) && types_.reaches(tb, ta)) ||
        (contextReferent(b) && ownParameterOrSelf(a) && types_.reaches(ta, tb)))
      return false;
    return types_.reaches(ta, tb) || types_.reaches(tb, ta);
  }

  // Målet för en kontextreferens: ett referensfält i en klass (inte ett
  // lånefält, STN-158, och inte en lambdas fångst).
  static bool contextReferent(const Root& r) {
    if (r.kind != Root::referent || r.held) return false;
    const auto* f = dyn_cast_or_null<FieldDecl>(r.decl);
    if (f == nullptr || !f->getType()->isLValueReferenceType() || loanField(f)) return false;
    const auto* rd = dyn_cast<CXXRecordDecl>(f->getParent());
    return rd != nullptr && !rd->isLambda();
  }

  // *this eller målet för en av den här funktionens parametrar.
  // the target of a reference capture of a lambda whose closure type
  // is the type of a parameter of this function (not the lambda's own call
  // operator).
  bool closureParamCapture(const Root& r) const {
    if (r.kind != Root::referent || r.held) return false;
    const auto* f = dyn_cast_or_null<FieldDecl>(r.decl);
    const auto* cls = f != nullptr ? dyn_cast<CXXRecordDecl>(f->getParent()) : nullptr;
    if (cls == nullptr || !cls->isLambda() || !f->getType()->isReferenceType()) return false;
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && md->getParent() == cls) return false;
    for (const ParmVarDecl* p : fd_.parameters())
      if (p->getType().getNonReferenceType()->getAsCXXRecordDecl() == cls) return true;
    return false;
  }

  bool ownParameterOrSelf(const Root& r) const {
    if (r.kind == Root::self) return true;
    if (r.kind != Root::referent || r.held) return false;
    const auto* p = dyn_cast_or_null<ParmVarDecl>(r.decl);
    return p != nullptr && p->getDeclContext() == &fd_;
  }

  bool mayOverlap(const Place& a, const Place& b) {
    if (a.root == b.root) return overlap(a, b);
    return mayAlias(a.root, b.root);
  }

  static bool owned(const Place& p) {
    for (const FieldDecl* f : p.path)
      if (f == nullptr) return true;
    return false;
  }

  bool mayInvalidate(const Place& changed, const Place& loan) {
    if (changed.root == loan.root) return invalidates(changed, loan);
    return mayAlias(changed.root, loan.root) && owned(loan);
  }

  // Ett anrop som når ett polymorft objekt (en port, ett gränssnitt): den
  // okända implementationen kan hålla referenser till allt utanför
  // funktionen och ändra det. Lån i ägd lagring i yttre objekt dör.
  void changeOutside(const Stmt* at, const State& s, const std::string& callee) {
    if (checking_) record_.known = false;  // okänt vad porten ändrar
    if (!checking_ || error_) return;
    for (const VarDecl* v : liveAt(at, s)) {
      auto st = s.find(v);
      if (st == s.end()) continue;
      for (int id : st->second)
        if (external(loans_[id].place.root) && owned(loans_[id].place))
          return fail(at, "calls '" + callee + "', which reaches a polymorphic object and may change '" +
                              text(loans_[id].place) + "' while " + name(v) + " borrows it and is used later");
    }
  }

  // --- Sammanfattningen av den här funktionen --------------------------------

  // Platsens plats i sammanfattningen: 0 = *this, i+1 = parameter i, -1 =
  // absolut, nullopt = lokal (ingen effekt utanför), -2 = okänd.
  std::optional<int> slotOf(const Root& r) const {
    switch (r.kind) {
      case Root::self: return 0;
      case Root::referent:
        if (outsideUnknown(r) || isa_and_nonnull<FieldDecl>(r.decl)) return -1;
        if (const auto* p = dyn_cast_or_null<ParmVarDecl>(r.decl))
          for (unsigned i = 0; i < fd_.getNumParams(); ++i)
            if (fd_.getParamDecl(i) == p) return static_cast<int>(i) + 1;
        return -2;
      case Root::staticStorage: return -1;
      case Root::temporary:
      case Root::extended: return std::nullopt;
      case Root::object:
        // En egen lokal variabel eller värdeparameter; en fångad variabel
        // från en omgivande funktion (lambdakropp) är okänd.
        if (const auto* vd = dyn_cast_or_null<VarDecl>(r.decl); vd && vd->getParentFunctionOrMethod() == &fd_)
          return std::nullopt;
        return -2;
    }
    return -2;
  }

  // En väg som fortsätter genom ett pekarlikt fält beskriver det fältet
  // pekar på, inte något objektet äger: kan inte uttryckas i sammanfattningen.
  bool throughPointerField(const Path& path) const {
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
      const FieldDecl* f = path[i];
      if (f == nullptr) continue;
      QualType t = f->getType();
      const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
      // STN-106: ett ägande fält pekar på lagring som objektet äger.
      if ((t->isPointerType() && !types_.owning(f)) || (rd != nullptr && (isGslPointer(rd) || rd->isLambda())))
        return true;
    }
    return false;
  }

  void recordWrite(const Place& p, unsigned char keeps) {
    if (p.root.held && p.root.decl != nullptr) {
      if (std::optional<int> held = holderSlot(p.root)) record_.heldWrites.insert({static_cast<unsigned>(*held), relPath(p)});
      else record_.known = false;
      return;
    }
    std::optional<int> slot = slotOf(p.root);
    if (!slot) return;
    if (throughPointerField(p.path)) {
      record_.known = false;
      return;
    }
    if (*slot == -2) record_.known = false;
    else if (*slot == -1) record_.absoluteWrites.insert(absolute(p));
    else {
      std::pair<unsigned, Path> key{static_cast<unsigned>(*slot), p.path};
      bool first = record_.writes.insert(key).second;
      auto it = record_.keeps.find(key);
      unsigned char now = first ? keeps : it == record_.keeps.end() ? 0 : (it->second & keeps);
      if (now != 0) record_.keeps[key] = now;
      else record_.keeps.erase(key);
    }
  }

  // Ett lån i sammanfattningens form (relativt en plats, eller absolut).
  std::optional<Summary::Ret> summaryRef(const PlaceRef& r) const {
    if (r.place.root.held) {
      // Det plats `slot` håller: vägen börjar med [*] (det lånefälten pekar på).
      std::optional<int> slot = holderSlot(r.place.root);
      if (!slot) return std::nullopt;
      return Summary::Ret{*slot, {{}, relPath(r.place)}, r.exclusive, true};
    }
    std::optional<int> slot = slotOf(r.place.root);
    if (!slot || *slot == -2 || throughPointerField(r.place.path)) return std::nullopt;
    // Hopslagna nivåer (extra) sparas som [*]-steg: hos anroparen är det
    // flera nivåer ägd lagring, och behållaren är okänd (STN-77).
    Place rel{{}, r.place.path};
    for (unsigned i = 0; i < r.place.extra; ++i) rel.path.push_back(nullptr);
    // LC12 (granskning 2026-12-04): en bindning genom den anropades lokala
    // referens (`auto& r = game_.rows[i_]`) betyder inget hos anroparen: två
    // anrop är inte samma bindning.
    Place whole = r.place;
    whole.via = nullptr;
    whole.viaDepth = 0;
    whole.viaExtra = 0;
    return Summary::Ret{*slot, *slot == -1 ? whole : rel, r.exclusive};
  }

  // Platsen för objektet som håller lånen i en held-rot.
  std::optional<int> holderSlot(const Root& r) const {
    if (r.decl == &fd_) return 0;
    for (unsigned i = 0; i < fd_.getNumParams(); ++i)
      if (fd_.getParamDecl(i) == r.decl) return static_cast<int>(i) + 1;
    return std::nullopt;
  }

  void recordReturns(const std::vector<PlaceRef>& refs) {
    for (const PlaceRef& r : refs) {
      if (std::optional<Summary::Ret> ret = summaryRef(r)) record_.returns.insert(*ret);
      else record_.known = false;
    }
  }

  // STN-93: ett lån lagras i en parameter eller i *this.
  void recordStores(const std::vector<PlaceRef>& target, const std::vector<PlaceRef>& refs) {
    for (const PlaceRef& t : target) {
      std::optional<int> slot = slotOf(t.place.root);
      if (!slot || *slot < 0 || throughPointerField(t.place.path) || t.place.extra != 0) {
        record_.known = false;
        return;
      }
      for (const PlaceRef& r : refs) {
        std::optional<Summary::Ret> src = summaryRef(r);
        if (!src) {
          record_.known = false;
          return;
        }
        record_.stores.insert({static_cast<unsigned>(*slot), t.place.path, *src});
      }
    }
  }

  // Ett lån i det ett element äger (två nivåer ägd lagring under `p`:
  // v[*][*], det en unique_ptr i v pekar på).
  // `p` är behållaren (v) eller dess element (v[*], genom en iterator). Här
  // ska lånet säkert ligga under elementet (osäkerheten ger ett lån som inte
  // överlever): lånet når elementet utan tidigare [*], och nästa steg är en
  // [*] till eller en hopslagen nivå.
  static bool belowElement(const Place& p, const Place& loan) {
    Place element = !p.path.empty() && p.path.back() == nullptr ? p : opened(p);
    std::size_t n = element.path.size();
    if (element.extra != 0 || !overlap(element, loan) || loan.path.size() < n || loan.path[n - 1] != nullptr)
      return false;
    for (std::size_t i = 0; i + 1 < n; ++i)
      if (loan.path[i] == nullptr) return false;
    if (loan.path.size() == n || loan.path[n] == nullptr) return loan.path.size() > n || loan.extra >= 1;
    // Fält efter elementet (`v[0]->value`: v[*].value extra 1). En hopslagen
    // nivå räknas bara upp när vägen slutar med [*] (opened), och steg läggs
    // alltid till efter den, så när bara fält följer sitter den vid elementets
    // [*]: lånet ligger i det elementet äger (v[*][*].value).
    for (std::size_t i = n; i < loan.path.size(); ++i)
      if (loan.path[i] == nullptr) return false;
    return loan.extra >= 1;
  }

  // STN-95: en referens eller pekare till något som inte bär lån (ett element,
  // inte en iterator) håller en adress, inte en position.
  bool holdsAddress(const VarDecl* v) {
    QualType t = v->getType();
    if (!t->isReferenceType() && !t->isPointerType()) return false;
    return !types_.loanBearing(t->getPointeeType());
  }

  // G2: platsen ändras. `keepsPointees`: elementen (unique_ptr) behåller sina
  // värden och kan bara flyttas till ny lagring (STN-91), så det de äger lever.
  // `keepsAddresses` (STN-95): elementen flyttas inte alls, så lån som en lokal
  // referens eller pekare håller lever; lån som hålls utanför funktionen, eller
  // av iteratorer och objekt, dör.
  void change(const Place& p, const Stmt* at, const State& s, bool keepsPointees = false,
              bool keepsAddresses = false) {
    changed_.push_back(p);  // en ändring glömmer att platsen inte är tom
    if (checking_) recordWrite(p, (keepsPointees ? kKeepsPointees : 0) | (keepsAddresses ? kKeepsAddresses : 0));
    if (!checking_ || error_) return;
    for (const auto& [id, holder] : s.heldOutside)
      if (mayInvalidate(p, loans_[id].place) &&
          !(keepsPointees && loans_[id].place.root == p.root && belowElement(p, loans_[id].place)) &&
          // scalars an object holds are not its own fields.
          !(heldScalars(loans_[id].place.root, p.root) && !p.root.held))
        return fail(at, "changes '" + text(p) + "' while '" + text(holder) + "' holds a loan of '" +
                            text(loans_[id].place) + "', which outlives the function");
    std::set<const VarDecl*, SrcLess> live = liveAt(at, s);
    for (const VarDecl* v : live) {
      if (v == consumed_) continue;  // skrivs över av anropets resultat
      if (keepsAddresses && holdsAddress(v)) continue;
      auto st = s.find(v);
      if (st == s.end()) continue;
      for (int id : st->second)
        if (mayInvalidate(p, loans_[id].place) && !deadSlot(v, id, at, s, live) &&
            !(keepsPointees && loans_[id].place.root == p.root && belowElement(p, loans_[id].place)))
          return fail(at, "changes '" + text(p) + "' while " + name(v) + " borrows '" +
                              text(loans_[id].place) + "' and is used later");
    }
  }

  void change(const std::vector<PlaceRef>& refs, const Stmt* at, const State& s) {
    for (const PlaceRef& r : refs) change(r.place, at, s);
  }

  // STN-129: elementen i en std::array<T, N> eller T[N] lever lika länge som
  // arrayen, så en ändring av arrayen är en ändring av elementen (som
  // `a[0] = x`). Ändringen av `p` (av typen t) delas upp i det som faktiskt
  // kan ändras: elementen i arrayer, fälten i en klass utan baser som inte är
  // en union, ner till allt annat (ägare, skalärer, okänt), som ändras helt.
  // Bara där en array finns; annars, och när extra redan slagit ihop nivåer,
  // är det p själv.
  static bool fixedArray(QualType t) {
    t = t.getNonReferenceType().getCanonicalType();
    if (isa<ConstantArrayType>(t.getTypePtr())) return true;
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    return rd != nullptr && fixedSize(*rd);
  }

  static bool splitsByFields(const CXXRecordDecl* rd) {
    return rd != nullptr && rd->hasDefinition() && !rd->isUnion() && !rd->isLambda() && rd->getNumBases() == 0 &&
           rd->getNumVBases() == 0 && !rd->isInStdNamespace();
  }

  static bool holdsFixedArray(QualType t, unsigned depth = 0) {
    t = t.getNonReferenceType().getCanonicalType();
    if (fixedArray(t)) return true;
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (depth > 8 || !splitsByFields(rd)) return false;
    for (const FieldDecl* f : rd->getDefinition()->fields())
      if (holdsFixedArray(f->getType(), depth + 1)) return true;
    return false;
  }

  QualType arrayElement(QualType t) const {
    t = t.getNonReferenceType().getCanonicalType();
    if (const auto* a = fd_.getASTContext().getAsConstantArrayType(t)) return a->getElementType();
    return elementType(t);
  }

  void changedParts(const Place& p, QualType t, std::vector<Place>& out, unsigned depth = 0) const {
    t = t.getNonReferenceType();
    if (t.isNull() || p.extra != 0 || depth > 8 || !holdsFixedArray(t)) {
      out.push_back(p);
      return;
    }
    if (fixedArray(t)) {
      QualType el = arrayElement(t);
      if (el.isNull()) {
        out.push_back(p);
        return;
      }
      changedParts(opened(p), el, out, depth + 1);
      return;
    }
    for (const FieldDecl* f : t.getCanonicalType()->getAsCXXRecordDecl()->getDefinition()->fields()) {
      Place q = p;
      q.path.push_back(f);
      changedParts(q, f->getType(), out, depth + 1);
    }
  }

  // Ändringen av ett uttryck av typen t (STN-129).
  void changeParts(const Place& p, QualType t, const Stmt* at, const State& s) {
    std::vector<Place> parts;
    changedParts(p, t, parts);
    for (const Place& q : parts) {
      change(q, at, s);
      if (error_) return;
    }
  }

  // --- Uttryck ---------------------------------------------------------------

  static const Expr* strip(const Expr* e) {
    for (;;) {
      e = e->IgnoreParens();
      if (const auto* c = dyn_cast<ImplicitCastExpr>(e)) {
        switch (c->getCastKind()) {
          case CK_NoOp: case CK_DerivedToBase: case CK_UncheckedDerivedToBase:
          case CK_ConstructorConversion: case CK_UserDefinedConversion:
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
  std::vector<PlaceRef> places(const Expr* e, const State& s) {
    // STN-51: an element of a port array refers out of the object, like a
    // port reference field: the referent of the array field.
    if (auto pe = portElement(e)) return {{{rootOf(pe->field, Root::referent), {}}, true}};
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

  std::vector<PlaceRef> held(const std::set<int>& ids, bool exclusive) const {
    std::vector<PlaceRef> out;
    for (int id : ids) out.push_back({loans_[id].place, loans_[id].exclusive && exclusive, id});
    return out;
  }

  // Lånen som objektet i ett glvalue av lånebärande typ håller.
  std::vector<PlaceRef> heldBy(const Expr* e, const State& s) {
    e = strip(e);
    if (!e->isGLValue()) return values(e, s);
    if (const auto* t = dyn_cast<MaterializeTemporaryExpr>(e)) return values(t->getSubExpr(), s);
    return heldIn(places(e, s), e->getType(), e, s);
  }

  // Ett fält eller element (ägd lagring, `cs[*]`) i en egen lokal variabel som
  // inte är en referens: variabeln, som håller lånen för hela objektet (ett
  // ursprung per objekt, STN-93; en behållare håller sina elements lån).
  // Annars nullptr.
  const VarDecl* localHolder(const Place& p) const {
    const VarDecl* vd = rootVar(p);
    if (vd == nullptr || vd->getType()->isReferenceType() || !vd->hasLocalStorage() ||
        vd->getParentFunctionOrMethod() != &fd_ || p.via != nullptr)
      return nullptr;
    return vd;
  }

  // kan ett lån i fältvägen `slot` ligga i (eller under) delobjektet
  // `path` (båda från samma lokal)? Tomt slot: okänt fält, alltid. Ett element
  // ([*]) i vägen: allt under det.
  static bool slotMayHold(const std::vector<const FieldDecl*>& slot, const std::vector<const FieldDecl*>& path) {
    for (std::size_t i = 0; i < std::min(slot.size(), path.size()); ++i) {
      if (path[i] == nullptr) return true;
      if (slot[i] != path[i]) return false;
    }
    return true;
  }

  // STN-158: ett referensfält i ett rent dataaggregat, ett lånefält som
  // lånemodellen följer (inte en kontextreferens, STN-53).
  static bool loanField(const FieldDecl* f) {
    if (f == nullptr || !f->getType()->isLValueReferenceType()) return false;
    const auto* rd = dyn_cast<CXXRecordDecl>(f->getParent());
    return rd != nullptr && plainAggregate(*rd);
  }

  // En plats i en egen lokal (localHolder) eller i en temporär.
  bool localPlace(const Place& p) const {
    return localHolder(p) != nullptr || p.root.kind == Root::temporary || p.root.kind == Root::extended;
  }

  // Det ett yttre objekt håller i sina lånefält: parametern eller *this,
  // annars okänt (kOutside).
  Root holderRoot(const Place& p) const {
    const Root& r = p.root;
    if (r.kind == Root::self) return {Root::referent, &fd_, nullptr, true};
    if (r.kind == Root::referent && !r.held && isa_and_nonnull<ParmVarDecl>(r.decl))
      return {Root::referent, r.decl, nullptr, true};
    return kOutside;
  }

  // Lånen som objekten på platserna håller (objektens typ: `t`).
  std::vector<PlaceRef> heldIn(const std::vector<PlaceRef>& objects, QualType t, const Expr* e, const State& s) {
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
      if (tmp != nullptr && (p.place.path.empty() || stdResult ||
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
      unsupported(e, "a stored loan-bearing value");
    }
    return out;
  }

  // Målen för referensmedlemmarna i en klass (även i baser och värdefält).
  // `other`: klassen bär lån på annat sätt (pekare, iterator).
  std::vector<PlaceRef> referenceMembers(QualType t, bool& other) {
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
  bool ownExceptionWithoutLoans(const Expr* op) {
    const auto* ce = dyn_cast<CXXConstructExpr>(op);
    if (ce == nullptr || !ownException(ce->getConstructor()->getParent())) return false;
    bool loans = false;
    forOwnClasses(ce->getConstructor()->getParent(), [&](const CXXRecordDecl& c) {
      for (const FieldDecl* f : c.fields()) loans = loans || f->getType()->isReferenceType() || types_.loanBearing(f->getType());
    });
    return !loans;
  }

  static bool stdExceptionFromMessage(const Expr* op) {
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
  std::vector<PlaceRef> values(const Expr* e, const State& s) {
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
      for (const Expr* i : l->capture_inits())
        if (i != nullptr) collectInit(i, out, s);
      return out;
    }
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
  std::vector<PlaceRef> slottedList(const InitListExpr* l, const State& s) {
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

  void collectInit(const Expr* i, std::vector<PlaceRef>& out, const State& s) {
    std::vector<PlaceRef> got;
    if (i->isGLValue() && !types_.loanBearing(i->getType()))
      got = places(i, s);  // referensfångst / referensfält
    else if (types_.loanBearing(i->getType()))
      got = values(i, s);
    out.insert(out.end(), got.begin(), got.end());
  }

  // --- Anrop -----------------------------------------------------------------

  struct Operand {
    const Expr* e;
    QualType param;  // null: objektet, eller variadiskt
    bool object = false;
  };

  // STN-86: två element i samma ägda array med olika konstanta index är skilda
  // objekt (`write_pair(values[0], values[1])`). Platserna har bara [*], så det
  // avgörs på uttrycken: samma form (samma fält, lika många index, samma
  // variabel eller *this) och på någon nivå två heltalskonstanta index som
  // skiljer sig. Ett index utanför arrayen är UB som Silver ska fånga, inte
  // lånemodellen. Allt annat (ett variabelt index, en referens, std::array) är
  // samma plats.
  // std::swap of two lvalues of a trivially copyable (non-class or
  // trivially copyable class) type: a swap with itself is defined.
  bool selfSwapDefined(const FunctionDecl* fd, const Stmt* call, const Expr* a, const Expr* b) const {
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
  static bool selfAssignDefined(const FunctionDecl* fd) {
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(fd);
    return md != nullptr && (md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator()) && md->isTrivial();
  }

  bool distinctElements(const Expr* a, const Expr* b) const {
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
  QualType paramType(const FunctionDecl* fd, unsigned i) {
    if (fd == nullptr || i >= fd->getNumParams()) return {};
    QualType t = fd->getParamDecl(i)->getType();
    const auto* ref = t->getAs<LValueReferenceType>();
    const auto* ctor = dyn_cast<CXXConstructorDecl>(fd);
    if (ref == nullptr || ctor == nullptr || !inStd(*fd)) return t;
    QualType built = fd->getASTContext().getCanonicalTagType(ctor->getParent());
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

  std::vector<Operand> operands(const CallExpr* c, const FunctionDecl* fd) {
    std::vector<Operand> out;
    unsigned first = 0;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) {
      if (!formatStateOutsideProgram(mc)) out.push_back({mc->getImplicitObjectArgument(), {}, true});
    } else if (isa_and_nonnull<CXXMethodDecl>(fd) && cast<CXXMethodDecl>(fd)->isExplicitObjectMemberFunction()) {
      // LC1 (granskning 2026-12-04): `this E& self` är parameter 0 och
      // objektet argument 0: argument och parametrar i samma ordning.
    } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c);
               oc != nullptr && isa_and_nonnull<CXXMethodDecl>(fd) && cast<CXXMethodDecl>(fd)->isInstance()) {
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
           (fd->getName() == "fprintf" && standardFile(c->getArg(0)))))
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

  static bool localStreamCall(const Expr* e) {
    const auto* c = dyn_cast<CallExpr>(e);
    const FunctionDecl* fd = c != nullptr ? c->getDirectCallee() : nullptr;
    if (fd == nullptr || c->getNumArgs() < 2 || !inSystem(*fd)) return false;
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(c);
    bool step = oc != nullptr && (oc->getOperator() == OO_LessLess || oc->getOperator() == OO_GreaterGreater);
    if (!step && fd->getQualifiedNameAsString() != "std::getline") return false;
    return !localAnyStream(streamChainRoot(c->getArg(0))).empty();
  }

  // STN-170, STN-171: i ett steg av `f << a << b` eller `in >> a >> b` över
  // en lokal ström är vänsterledet strömmen själv (varje steg returnerar
  // sin vänstra operand), inte ett lån ur det inre anropet.
  static const Expr* streamOperand(const CallExpr* c) {
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(c);
    if (oc == nullptr || oc->getNumArgs() != 2) return c->getArg(0);
    const Expr* root = streamChainRoot(oc->getArg(0));
    return localAnyStream(root).empty() ? c->getArg(0) : root;
  }

  // Platserna en referensoperand betecknar (objektet via pekare: this, p->).
  std::vector<PlaceRef> operandPlaces(const Operand& o, const State& s) {
    if (o.object && o.e->getType()->isPointerType()) return values(o.e, s);
    return places(o.e, s);
  }

  bool byReference(const Operand& o) const {
    return o.object || (!o.param.isNull() && o.param->isReferenceType()) ||
           (o.param.isNull() && o.e->isGLValue());
  }

  // Typen på det operanden betecknar: objektet bakom pekaren för `p->f()`.
  static QualType operandType(const Operand& o) {
    return o.object && o.e->getType()->isPointerType() ? o.e->getType()->getPointeeType() : o.e->getType();
  }

  bool operandLoanBearing(const Operand& o) { return types_.loanBearing(operandType(o)); }

  // En std-klass som varken är [[gsl::Owner]] eller [[gsl::Pointer]]
  // och bär lån bara genom sina egna fält, inte genom mallargumenten
  // (std::basic_ostringstream<char>, std::basic_stringbuf<char>) och har en
  // egen destruktor: fälten pekar in i lagring som objektet äger.
  bool internalStorage(QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->isInStdNamespace() || isGslPointer(rd) || isGslOwner(rd)) return false;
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
  static bool viewLike(QualType t) {
    t = t.getNonReferenceType().getCanonicalType();
    if (t->isPointerType()) return true;
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    return rd != nullptr && isGslPointer(rd);
  }

  // Har typen egen lagring som ett resultat kan peka in i: en ägare
  // (gsl::Owner) eller en egen klass. Vyer (pekare, gsl::Pointer,
  // initializer_list) och std-klasser som pair lånar bara det de håller.
  static bool ownsStorage(QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
    return rd != nullptr && (isGslOwner(rd) || !inStd(*rd));
  }

  // Platserna ett resultat utan sammanfattning lånar i p: opened(p). LC6
  // (granskning 2026-12-04): i en egen klass med fält också ett mättat lån,
  // vilket fält som helst på vilket djup som helst, så att en ändring av
  // `h.names` dödar det. Bara som tillägg: en skrivning genom en mättad plats
  // ogiltigförklarar mindre (invalidates), så den vanliga finns kvar.
  std::vector<Place> openedIn(const Place& p, QualType t, bool nested) {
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

  bool hasParts(const CXXRecordDecl* rd) {
    auto [it, fresh] = ctx_.hasParts.try_emplace(rd, false);
    if (fresh) it->second = !rd->field_empty() || rd->getNumBases() > 0;
    return it->second;
  }

  // Objektet i anropet är en behållare eller annan ägare (gsl::Owner).
  static bool ownerOperand(const Operand& o) {
    if (!o.object) return false;
    const CXXRecordDecl* rd = operandType(o).getNonReferenceType()->getAsCXXRecordDecl();
    return rd != nullptr && isGslOwner(rd);
  }

  // STN-154: skriver lambdans anropsoperator (varje instans) något utanför
  // closure-objektet, alltså det den fångar med referens? Utan sammanfattning: ja.
  bool lambdaWritesCaptures(const CXXRecordDecl& rd) {
    std::vector<const FunctionDecl*> ops;
    if (const FunctionTemplateDecl* t = rd.getDependentLambdaCallOperator()) {
      for (const FunctionDecl* spec : t->specializations()) ops.push_back(spec);
    } else if (const CXXMethodDecl* op = rd.getLambdaCallOperator()) {
      ops.push_back(op);
    }
    if (ops.empty()) return true;
    for (const FunctionDecl* op : ops) {
      const Summary* sum = ownSummary(op);
      if (sum == nullptr || !sum->absoluteWrites.empty() || !sum->heldWrites.empty()) return true;
      for (const auto& [slot, path] : sum->writes)
        if (slot == 0) return true;
    }
    return false;
  }

  // Sammanfattningen av en egen anropad funktion, eller nullptr (std, virtuell,
  // ingen kropp i TU:n, rekursion, eller modellen avvisar den).
  const Summary* ownSummary(const FunctionDecl* fd) {
    if (fd == nullptr || inStd(*fd)) return nullptr;
    // Bibliotekskod (även __gnu_cxx m.fl.) har kategorisammanfattningar.
    if (fd->getASTContext().getSourceManager().isInSystemHeader(fd->getLocation())) return nullptr;
    if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && md->isVirtual()) return nullptr;
    const FunctionDecl* def = fd->getDefinition();
    if (def == nullptr || !def->hasBody() || def->isTemplated()) return nullptr;
    return ctx_.summary(*def);
  }

  // Operanden för plats `slot` (0 = objektet, i+1 = argument i), eller nullptr.
  static const Operand* operandFor(const std::vector<Operand>& ops, unsigned slot) {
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

  bool pointerLike(const Operand& o) const {
    if (o.object && o.e->getType()->isPointerType()) return false;  // *this via pekare: objektet
    QualType t = o.e->getType();
    if (t->isPointerType()) return true;
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    return rd != nullptr && (isGslPointer(rd) || rd->isLambda());
  }

  std::vector<PlaceRef> heldByOperand(const Operand& o, const State& s) {
    bool objectPointer = o.object && o.e->getType()->isPointerType();
    if (objectPointer) return heldIn(values(o.e, s), o.e->getType()->getPointeeType(), o.e, s);
    return o.e->isGLValue() ? heldBy(o.e, s) : values(o.e, s);
  }

  // En väg relativt en plats i sammanfattningen, hos anroparen.
  // `viaHeld`: vägen går genom det operanden pekar på, inte operanden själv.
  std::vector<PlaceRef> mapSlot(const std::vector<Operand>& ops, unsigned slot, const Path& path, const State& s,
                                bool* viaHeld = nullptr) {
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
  std::vector<PlaceRef> mapRet(const std::vector<Operand>& ops, const Summary::Ret& r, const State& s) {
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
  std::vector<PlaceRef> callResult(const CallExpr* c, const State& s) {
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
  std::set<const Expr*> copiedIntoBuilt(const FunctionDecl* fd, QualType t, const std::vector<const Expr*>& args) {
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
  std::set<const Expr*> copiedIntoMadeObject(const CallExpr* c, const FunctionDecl* fd) {
    if (fd == nullptr || !inStd(*fd) || fd->getNameAsString() != "make_unique") return {};
    const TemplateArgumentList* targs = fd->getTemplateSpecializationArgs();
    if (targs == nullptr || targs->size() == 0 || targs->get(0).getKind() != TemplateArgument::Type) return {};
    QualType t = targs->get(0).getAsType();
    if (t->isArrayType()) return {};
    std::vector<const Expr*> args(c->arg_begin(), c->arg_end());
    return copiedIntoBuilt(fd, t, args);
  }

  std::vector<PlaceRef> callResultUncached(const CallExpr* c, const State& s) {
    const FunctionDecl* fd = c->getDirectCallee();
    const LoanRule rule = libraryRuleImpl(ctx_.lib, fd);
    Effect effect = rule.effect;
    std::vector<Operand> ops = operands(c, fd);
    if (const Summary* own = ownSummary(fd)) {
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
    // STN-141: exchange(obj, v) ger obj:s gamla värde, det obj höll. Efter
    // anropet håller obj också v:s lån (storeIn lägger till), så också när
    // resultatet räknas efter effekterna är det en övermängd.
    if (rule.exchanges && ownSummary(fd) == nullptr) {
      if (ops.empty() || !operandLoanBearing(ops.front())) return {};
      return ops.front().e->isGLValue() ? heldBy(ops.front().e, s) : values(ops.front().e, s);
    }
    // resultIn(i): en position i det parameter i pekar in i (std::remove ger
    // slutet på det nya intervallet), inget annat.
    if (rule.resultIn && ownSummary(fd) == nullptr) {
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

  std::vector<PlaceRef> constructResult(const CXXConstructExpr* c, const State& s) {
    const CXXConstructorDecl* ctor = c->getConstructor();
    // En kopia håller samma lån; inte en egen kopierings- eller
    // flyttkonstruktor, som kan låna källans egen lagring (LC8, granskning
    // 2026-12-04: `Snap(const Snap& o) : v(o.own)`).
    if ((ctor->isCopyConstructor() || ctor->isMoveConstructor()) && c->getNumArgs() >= 1 &&
        (!ctor->isUserProvided() || inStd(*ctor)))
      return heldBy(c->getArg(0), s);
    std::vector<PlaceRef> out;
    // STN-170: std::ostream_iterator<T>(std::cout, "sep") holds the stream
    // and the literal: neither is a place in the program's data.
    if (ostreamIteratorCtor(*ctor)) return out;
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
  const VarDecl* consumedVariable(const Expr* call, const std::vector<Operand>& ops) {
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

  // Den kända vägen till behållaren som en iterator pekar in i: utan den
  // sista nivån ägd lagring (elementen). nullopt om en nivå före den är okänd
  // (ett element i en annan behållare, en union): m[0] och m[1] är båda
  // m[*], och [*] säger inte vilket element. Nått genom en referens (via):
  // vägen fram till bindningen är känd, den gäller ett objekt.
  static std::optional<std::vector<const FieldDecl*>> knownContainer(const Place& p) {
    return known(p, true);
  }
  // Den kända vägen till ett objekt (en behållare som anropet görs på).
  static std::optional<std::vector<const FieldDecl*>> knownObject(const Place& p) { return known(p, false); }

  static std::optional<std::vector<const FieldDecl*>> known(const Place& p, bool elements) {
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

  static bool sameBinding(const Place& a, const Place& b) {
    return a.via == b.via && (a.via == nullptr || (a.viaDepth == b.viaDepth && a.viaExtra == b.viaExtra));
  }

  // Måste a och b peka in i samma objekt? (Två iteratorer i ett intervall
  // eller en jämförelse.) Samma rot och samma kända väg. overlap() svarar
  // på "kan"; här krävs "måste". Två rötter som kan alias:a (en
  // kontextreferens och en parameter) kan också vara olika.
  static bool mustBeSameObject(const Place& a, const Place& b) {
    if (a.root != b.root || !sameBinding(a, b)) return false;
    auto x = knownContainer(a), y = knownContainer(b);
    return x && y && *x == *y;
  }

  // Måste lånet `loan` peka in i objektet `object`? (STN-74.)
  static bool mustPointInto(const Place& loan, const Place& object) {
    if (loan.root != object.root || !sameBinding(loan, object)) return false;
    auto x = knownContainer(loan), y = knownObject(object);
    return x && y && *x == *y;
  }

  // Villkoret i en range-for (`__begin != __end`): kompilatorns egna
  // variabler, satta från samma __range och aldrig ändrade av användarkod,
  // pekar in i samma objekt också när __range kan vara ett av flera.
  static bool rangeForBounds(const Expr* a, const Expr* b) {
    auto implicitVar = [](const Expr* e, llvm::StringRef prefix) {
      const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
      const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      return v != nullptr && v->isImplicit() && v->getName().starts_with(prefix);
    };
    return (implicitVar(a, "__begin") && implicitVar(b, "__end")) ||
           (implicitVar(a, "__end") && implicitVar(b, "__begin"));
  }

  // x.data() + n (LocalCheck godtar bara x.data() + x.size()).
  static bool endPointer(const BinaryOperator* b) {
    if (b == nullptr || b->getOpcode() != BO_Add || !b->getType()->isPointerType()) return false;
    const auto* d = dyn_cast<CXXMemberCallExpr>(b->getLHS()->IgnoreParenImpCasts());
    return d != nullptr && d->getMethodDecl() != nullptr && d->getMethodDecl()->getNameAsString() == "data" &&
           b->getRHS()->getType()->isIntegerType();
  }
  static bool endPointerExpr(const Expr* e) {
    return endPointer(dyn_cast<BinaryOperator>(e->IgnoreParenImpCasts()));
  }

  // nullopt = alla samma; annars ett par som kan vara olika objekt.
  std::optional<std::pair<std::string, std::string>> differentObjects(const std::vector<PlaceRef>& a,
                                                                       const std::vector<PlaceRef>& b) {
    for (const PlaceRef& x : a)
      for (const PlaceRef& y : b)
        if (!mustBeSameObject(x.place, y.place)) return std::pair{text(x.place), text(y.place)};
    return std::nullopt;
  }

  // En fri funktion (eller statisk) i en systemheader, eller en niebloid i
  // std::ranges: std::sort, std::copy, std::ranges::sort.
  bool freeStdFunction(const FunctionDecl* fd) const {
    if (fd == nullptr || !sm_.isInSystemHeader(fd->getLocation()) || !inStd(*fd)) return false;
    if (!niebloid(*fd).empty()) return true;
    const auto* md = dyn_cast<CXXMethodDecl>(fd);
    // LC2 (granskning 2026-12-04): en statisk std `operator()` (std::ranges::
    // equal_to, less, compare_three_way) anropas som en fri funktion.
    if (md != nullptr && md->isStatic() && fd->getOverloadedOperator() == OO_Call) return true;
    return (md == nullptr || md->isStatic()) && fd->getOverloadedOperator() == OO_None;
  }

  // Operanderna a och b (argumentnummer + firstArg) är ett intervall enligt
  // sammanfattningen (interval(i,j)).
  static bool inInterval(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg) {
    if (a < firstArg || b < firstArg) return false;
    std::size_t i = std::min(a, b) - firstArg, j = std::max(a, b) - firstArg;
    for (const auto& [x, y] : rule.intervals)
      if (x == i && y == j) return true;
    return false;
  }

  // sameAs(i,j) och argumenten är samma uttryck: samma värde, eftersom inget
  // i dem har sidoeffekt (STN-20) och anropen i dem är std-anrop.
  bool samePosition(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg,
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
  bool stdPositionBundle(QualType t) const {
    const auto* sp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
    if (sp == nullptr || !sm_.isInSystemHeader(sp->getLocation())) return false;
    std::string n = sp->getSpecializedTemplate()->getQualifiedNameAsString();
    return n == "std::pair" || (n.starts_with("std::ranges::") && n.ends_with("_result"));
  }

  // positionIn(x,y) or beginOf(x,y) for the operands a and b. The
  // range argument is an lvalue naming the object (a variable or a field
  // path): the iterator then points into what the algorithm sees as the range.
  bool rangePosition(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg,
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
  static const Expr* beginOperand(const Expr* e) {
    e = e->IgnoreParenImpCasts();
    if (const auto* t = dyn_cast<MaterializeTemporaryExpr>(e)) e = t->getSubExpr()->IgnoreParenImpCasts();
    if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr()->IgnoreParenImpCasts();
    if (const auto* c = dyn_cast<CXXConstructExpr>(e); c != nullptr && c->getNumArgs() == 1)
      e = c->getArg(0)->IgnoreParenImpCasts();
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
      const CXXMethodDecl* md = mc->getMethodDecl();
      if (md != nullptr && md->getName() == "begin" && mc->getNumArgs() == 0) return mc->getImplicitObjectArgument();
      return nullptr;
    }
    if (const auto* call = dyn_cast<CallExpr>(e); call != nullptr && call->getNumArgs() >= 1) {
      const FunctionDecl* f = call->getDirectCallee();
      if (f != nullptr && f->getName() == "begin" && f->isInStdNamespace()) return call->getArg(call->getNumArgs() - 1);
      // std::ranges::begin is a customization point object: operator() of it.
      if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(call); oc != nullptr && oc->getOperator() == OO_Call &&
                                                               oc->getNumArgs() == 2) {
        const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
        if (md != nullptr && md->getParent()->isInStdNamespace() &&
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
  bool offsetPosition(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg,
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
  bool offsetOf(const Expr* e, const Expr* base, bool plus) const {
    e = iteratorValue(e);
    const Expr* lhs = nullptr;
    const Expr* rhs = nullptr;
    if (const auto* op = dyn_cast<CXXOperatorCallExpr>(e); op != nullptr && op->getNumArgs() == 2 &&
                                                          op->getOperator() == (plus ? OO_Plus : OO_Minus)) {
      const FunctionDecl* f = op->getDirectCallee();
      if (f == nullptr || !(inStd(*f) || sm_.isInSystemHeader(f->getLocation()))) return false;
      lhs = op->getArg(0), rhs = op->getArg(1);
    } else if (const auto* bo = dyn_cast<BinaryOperator>(e);
               bo != nullptr && bo->getOpcode() == (plus ? BO_Add : BO_Sub) && bo->getType()->isPointerType()) {
      lhs = bo->getLHS(), rhs = bo->getRHS();
    } else {
      return false;
    }
    if (!rhs->getType()->isIntegerType()) return false;
    std::optional<llvm::APSInt> k = rhs->getIntegerConstantExpr(fd_.getASTContext());
    return k && k->isStrictlyPositive() && sameExpression(lhs, base);
  }

  bool sameExpression(const Expr* a, const Expr* b) const {
    const Expr* x = iteratorValue(a);
    const Expr* y = iteratorValue(b);
    if (!onlyStdCalls(x) || !onlyStdCalls(y)) return false;
    llvm::FoldingSetNodeID fx, fy;
    x->Profile(fx, fd_.getASTContext(), true);
    y->Profile(fy, fd_.getASTContext(), true);
    return fx == fy;
  }

  // Genom kopior och konverteringar av iteratorn (std-konstruktorer).
  const Expr* iteratorValue(const Expr* e) const {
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

  bool onlyStdCalls(const Stmt* s) const {
    if (s == nullptr) return true;
    if (const auto* c = dyn_cast<CallExpr>(s)) {
      const FunctionDecl* f = c->getDirectCallee();
      if (f == nullptr || !(inStd(*f) || sm_.isInSystemHeader(f->getLocation()))) return false;
    } else if (isa<CXXConstructExpr>(s) || isa<LambdaExpr>(s)) {
      const auto* ce = dyn_cast<CXXConstructExpr>(s);
      if (ce == nullptr || !sm_.isInSystemHeader(ce->getConstructor()->getLocation())) return false;
    }
    for (const Stmt* c : s->children())
      if (!onlyStdCalls(c)) return false;
    return true;
  }

  // En metod i en std-behållare ([[gsl::Owner]]).
  bool isOwnerMethod(const CXXMethodDecl& md) const {
    return sm_.isInSystemHeader(md.getLocation()) && isGslOwner(md.getParent());
  }

  // Behållarens egen iteratortyp (iterator, const_iterator, local_iterator ...).
  static bool ownIterator(const CXXRecordDecl& owner, QualType param) {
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

  // Effekter av ett anrop: vad skrivs, och överlappar referensoperanderna (G3)?
  void callEffects(const Expr* call, const FunctionDecl* fd, const std::vector<Operand>& ops, State& s) {
    const LoanRule rule = libraryRuleImpl(ctx_.lib, fd);
    const Effect effect = rule.effect;
    if (effect == Effect::identity) return;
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
      bool opaque = inStd(*fd) || sm_.isInSystemHeader(fd->getLocation()) || ownSummary(fd) == nullptr;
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
    const Summary* own = isa<CallExpr>(call) ? ownSummary(fd) : nullptr;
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
          auto kp = own->keeps.find({slot, path});
          ownKeeps[k].insert(ownKeeps[k].end(), m.size(), kp == own->keeps.end() ? 0 : kp->second);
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
    auto mayPointIntoObject = [&](std::size_t k) {
      if (k < firstArg) return false;
      if (copiedIn(k)) return true;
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
      // och den håller inget ur programmet (ovan).
      if (const CXXRecordDecl* rd = type->getAsCXXRecordDecl();
          rd && rd->hasDefinition() && rd->isPolymorphic() && localAnyStream(o.e).empty() && !ownedPolymorphic(o.e))
        port = true;
      for (const PlaceRef& r : held)
        if (const auto* f = dyn_cast_or_null<FieldDecl>(r.place.root.decl); f && r.place.root.kind == Root::referent)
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
        refs.push_back({operandPlaces(o, s), written, false, k, !(o.object && effect == Effect::insert), true});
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
        if (writesThrough && own == nullptr) through.insert(through.end(), excl.begin(), excl.end());
        // Iteratorer, vyer och pekare får överlappa varandra (ett intervall);
        // dolda referenser (lambdafångst, referensmedlem) får inte.
        const CXXRecordDecl* rd = type->getAsCXXRecordDecl();
        bool positions = type->isPointerType() || (rd != nullptr && isGslPointer(rd));
        refs.push_back({held, writesThrough && !excl.empty(), positions, k});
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
    if (fd != nullptr && comparison(fd->getOverloadedOperator()) && compared.size() == 2 && ops.size() == 2 &&
        !rangeForBounds(ops[0].e, ops[1].e)) {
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
                  (external(a.place.root) && !(a.place.root == w.root) && mayAlias(w.root, a.place.root)))
                return fail(call, "operand '" + text(a.place) + "' of the call to '" +
                                      (calleeName(fd)) + "' may be changed by the call " +
                                      (w == aw ? "through a reference field" : "through what the lambda captures by reference") +
                                      " ('" + text(w) + "')");
            }
      }
    // G3: två operander som kan nå samma objekt, där en skrivs. Två
    // lånebärande värden får överlappa (ett iteratorpar är ett intervall).
    for (std::size_t i = 0; i < refs.size(); ++i)
      for (std::size_t j = i + 1; j < refs.size(); ++j) {
        // two iterator parameters of one type of the program's own
        // function point into one object (the callee takes them so); the
        // arguments must, and then they are a range, not an alias.
        if (fd != nullptr && !inStd(*fd) && !sm_.isInSystemHeader(fd->getLocation()) && refs[i].loanSet && refs[j].loanSet && refs[i].operand >= firstArg &&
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
        bool pointerPair = fd != nullptr && !inStd(*fd) && !sm_.isInSystemHeader(fd->getLocation());
        if (refs[i].loanSet && refs[j].loanSet && !pointerPair) {
          // STN-77: en std-funktion utan sammanfattning som kan skriva genom
          // iteratorerna: överlappande iteratorer måste vara ett intervall
          // (first, last). std::copy(b, e, d) med d i [b, e) är UB.
          if (own == nullptr && effect == Effect::standard && freeStdFunction(fd) &&
              !inInterval(rule, refs[i].operand, refs[j].operand, firstArg) &&
              !samePosition(rule, refs[i].operand, refs[j].operand, firstArg, ops) &&
              !offsetPosition(rule, refs[i].operand, refs[j].operand, firstArg, ops))
            for (const PlaceRef& a : refs[i].places)
              for (const PlaceRef& b : refs[j].places)
                if (mayOverlap(a.place, b.place))
                  return fail(call, "iterator arguments " + std::to_string(refs[i].operand + 1) + " and " +
                                        std::to_string(refs[j].operand + 1) + " of '" + calleeName(fd) +
                                        "' may point into the same object ('" + text(a.place) +
                                        "') and are not a range (first, last)");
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
        if (selfAssignDefined(fd)) continue;
        for (const PlaceRef& a : refs[i].places)
          for (const PlaceRef& b : refs[j].places)
            if (mayOverlap(a.place, b.place))
              return fail(call, "operands '" + text(a.place) + "' and '" + text(b.place) + "' of the call to '" +
                                    (calleeName(fd)) +
                                    "' may be the same object and one is changed");
      }
    }
    // STN-89: det ett anrop utan egen sammanfattning kan ändra kan vara tomt
    // efteråt; nya element i en behållare kommer ur argumenten.
    if (own == nullptr && effect != Effect::identity) {
      bool stdCallee = fd != nullptr && (inStd(*fd) || sm_.isInSystemHeader(fd->getLocation()));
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
          if (!newEmpty && isUniquePtr(el)) {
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
            parts = constructorEmptyParts(el);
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
          change(ownChanges[k][i].place, call, s, (ownKeeps[k][i] & kKeepsPointees) != 0,
                 (ownKeeps[k][i] & kKeepsAddresses) != 0);
      for (const Place& aw : own->absoluteWrites)
        for (const Place& p : atCaller(aw, fd, ops, call, s)) change(p, call, s);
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
          if (rule.invalidatesIterators && ops[w.operand].object)
            for (const PlaceRef& r : w.places) change(r.place, call, s, false, true);
          continue;
        }
        const Operand& o = ops[w.operand];
        QualType t = o.object && o.e->getType()->isPointerType() ? o.e->getType()->getPointeeType()
                                                                  : o.e->getType().getNonReferenceType();
        bool keeps = fd != nullptr && (inStd(*fd) || sm_.isInSystemHeader(fd->getLocation())) && o.object && rule.keepsValues && isUniquePtr(elementType(t));
        for (const PlaceRef& r : w.places) {
          if (keeps) change(r.place, call, s, keeps);
          else changeParts(r.place, t, call, s);  // STN-129
        }
      }
      // Också insättning (std::deque, std::list, std::map): de nya elementen
      // kan hålla lån ur argumenten.
      // STN-170, STN-171: std:s `<<`, `>>` och getline på en lokal ström
      // kopierar tecken och lagrar inget lån i strömmen
      // ([ostream.formatted.reqmts], [istream.formatted.reqmts], [string.io]).
      if ((effect == Effect::standard || effect == Effect::insert) && !localStreamCall(call)) {
        // emplace_back(args...) and the like construct the element
        // from args; an argument copied into it is not stored as a loan.
        std::vector<Operand> stored = ops;
        if (std::set<const Expr*> copied = copiedIntoElement(ops, md); !copied.empty())
          std::erase_if(stored, [&](const Operand& o) { return !o.object && copied.contains(o.e); });
        storedByCall(stored, md, rule.exchanges || rule.copiesIn, call, s, pairParts(stored, rule));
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
      s.externalEmpty = true;
    }
    // insert(p, x): skrivningen genom positionen flyttar också bara elementen.
    bool keepsThrough = own == nullptr && fd != nullptr && (inStd(*fd) || sm_.isInSystemHeader(fd->getLocation())) &&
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
  std::map<const Expr*, QualType, SrcLess> pairParts(const std::vector<Operand>& ops, const LoanRule& rule) const {
    if (!rule.pairArguments || ops.empty() || !ops.front().object) return {};
    std::vector<const Expr*> args;
    for (const Operand& o : ops)
      if (!o.object) args.push_back(o.e);
    if (rule.position && !args.empty()) args.erase(args.begin());
    if (args.size() != 2) return {};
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
    return {{args[0], pair->getTemplateArgs()[0].getAsType()}, {args[1], pair->getTemplateArgs()[1].getAsType()}};
  }

  // emplace_back/emplace_front(args...) of vector, deque, list and
  // forward_list, emplace(pos, args...) of the first three, and
  // optional::emplace(args...): the arguments copied into the new element.
  std::set<const Expr*> copiedIntoElement(const std::vector<Operand>& ops, const CXXMethodDecl* md) {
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

  void storedByCall(const std::vector<Operand>& ops, const CXXMethodDecl* md, bool exchanges, const Expr* call,
                    State& s, const std::map<const Expr*, QualType, SrcLess>& parts = {}) {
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
      for (std::size_t j = 0; j < ops.size(); ++j) {
        if (j == k) continue;
        const Operand& other = ops[j];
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
      if (incoming.empty()) continue;
      storeIn(where, incoming, call, s);
      if (error_) return;
    }
  }

  // Lånen `incoming` kan ha lagrats i `where`: en lokal variabel får dem, en
  // parameter eller *this får inga lån av något som inte överlever funktionen.
  void storeIn(const std::vector<PlaceRef>& where, const std::vector<PlaceRef>& incoming, const Expr* call,
               State& s) {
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
  std::vector<PlaceRef> atCaller(const Place& m, bool exclusive, const FunctionDecl* fd,
                                 const std::vector<Operand>& ops, const Expr* call, const State& s) {
    const auto* f = dyn_cast_or_null<FieldDecl>(m.root.decl);
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(fd);
    const auto* cls = f != nullptr ? dyn_cast<CXXRecordDecl>(f->getParent()) : nullptr;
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

  std::vector<Place> atCaller(const Place& m, const FunctionDecl* fd, const std::vector<Operand>& ops,
                              const Expr* call, const State& s) {
    std::vector<Place> out;
    for (const PlaceRef& r : atCaller(m, true, fd, ops, call, s)) out.push_back(norm(r.place));
    return out;
  }

  static const LambdaExpr* lambdaOf(const Expr* e) {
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
  void storedByLambda(const CXXMethodDecl& op, const std::vector<Operand>& ops, const Expr* call, State& s) {
    const Operand& closure = ops.front();
    const CXXRecordDecl* cls = op.getParent();
    bool refCapture = false;
    for (const LambdaCapture& c : cls->captures())
      refCapture = refCapture || c.getCaptureKind() == LCK_ByRef;
    if (!refCapture) return;
    const LambdaExpr* le = lambdaOf(closure.e);
    // called through a closure parameter. Nothing it captures by
    // reference can take a loan or be emptied, and no argument can take one
    // of what it captures: then it stores nothing.
    if (const auto* dr = dyn_cast<DeclRefExpr>(closure.e->IgnoreParenImpCasts());
        le == nullptr && dr != nullptr && isa<ParmVarDecl>(dr->getDecl())) {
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
      capturesWritten = selfWritten || !own->absoluteWrites.empty() || !own->heldWrites.empty();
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


  // --- Satser och element ----------------------------------------------------

  void assignOrigin(const VarDecl* vd, const Expr* init, const Stmt* at, State& s) {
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
  void rebinding(const VarDecl* vd, State& s) {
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
  void escape(const std::vector<PlaceRef>& refs, const Stmt* at, const char* how) {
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

  // Över enheter: får (och gör) körläget antagandet för argument `index`?
  bool keptAssumption(const Expr* call, const FunctionDecl* fd, const Operand& o, std::size_t index,
                      const std::vector<PlaceRef>& places) {
    if (kept_ == nullptr || fd == nullptr || o.object || !isa<CallExpr>(call) || places.empty()) return false;
    if (inStd(*fd) || sm_.isInSystemHeader(fd->getLocation()) || fd->getDefinition() != nullptr) return false;
    if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && md->isVirtual()) return false;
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
  bool nothingRequiredAssumption(const Expr* call, const FunctionDecl* fd, const Operand& o, std::size_t index,
                                 const Place& m) {
    return nothingRequiredOf(call, fd, o, index, "'" + text(m) + "', which may be empty,", false);
  }
  // the same for a pointer argument that may be null: the callee is
  // assumed not to dereference it unchecked (no "requires non-null").
  bool nothingRequiredOf(const Expr* call, const FunctionDecl* fd, const Operand& o, std::size_t index,
                         const std::string& what, bool pointer) {
    if (kept_ == nullptr || fd == nullptr || o.object || !isa<CallExpr>(call)) return false;
    if (inStd(*fd) || sm_.isInSystemHeader(fd->getLocation()) || fd->getDefinition() != nullptr) return false;
    if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && md->isVirtual()) return false;
    if (index >= fd->getNumParams()) return false;
    QualType t = fd->getParamDecl(static_cast<unsigned>(index))->getType();
    if (pointer ? !t->isPointerType() : !t->isLValueReferenceType()) return false;
    // Trusted code of the program's own (pork::trusted) is not analysed: it
    // keeps the cautious rule and its reason.
    if (hasAnnotation(*fd, "pork::trusted")) return false;
    std::pair<const Expr*, unsigned> key{call, static_cast<unsigned>(index)};
    if (!kept_->all && !kept_->allowed.contains(key)) return false;
    kept_->used.emplace(key, KeptOwnerCall{fd, static_cast<unsigned>(index),
                                           what + " is passed to '" + calleeName(fd) + "', defined in another unit, which",
                                           true});
    return true;
  }

  // std::unique_ptr, or std::shared_ptr (STN-88): an owning pointer whose
  // emptiness STN-89 follows.
  static bool isUniquePtr(QualType t) {
    const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
    if (rd == nullptr) return false;
    std::string n = rd->getSpecializedTemplate()->getQualifiedNameAsString();
    // libstdc++ declares reset() and swap() in the base
    // std::__shared_ptr; the call's object is the conversion to it.
    return n == "std::unique_ptr" || n == "std::shared_ptr" || n == "std::__shared_ptr";
  }

  // Typen kan innehålla en unique_ptr som den äger (fält, baser, element i en
  // std-behållare, det en unique_ptr äger).
  bool containsUnique(QualType t) {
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
  static bool stdOnly(QualType t) {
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
  static bool emptyStdClass(QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    return rd != nullptr && rd->hasDefinition() && rd->getDefinition()->isEmpty() && inStd(*rd);
  }

  // elementet som argument i bygger i en std::pair eller std::tuple med
  // lika många argument som element ([pairs.pair], [tuple.cnstr]); annars null.
  static QualType elementFor(const CXXConstructExpr* c, unsigned i) {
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
  static bool scalarCopiedInto(QualType arg, QualType built) {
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
  static bool memberwiseRunsNoUserCode(QualType t, std::set<const CXXRecordDecl*, SrcLess>& seen) {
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

  bool elementsRunNoUserCode(QualType t) const {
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
  static QualType iteratorReferent(QualType t) {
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
  QualType writableReferent(QualType t) {
    if (!iteratorType(t)) return {};
    QualType r = iteratorReferent(t);
    if (r.isNull() || r.isConstQualified() || !types_.loanBearing(r)) return {};
    return r;
  }

  // `value_type` i en behållare (std::map: pair<const K, V>).
  static QualType valueType(QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return {};
    for (const NamedDecl* d : lookupName(*rd->getDefinition(), "value_type"))
      if (const auto* td = dyn_cast<TypedefNameDecl>(d)) return td->getUnderlyingType();
    return {};
  }

  // Argumentet är ett element som kopieras eller flyttas in i behållaren.
  bool copiesElement(QualType container, QualType arg) const {
    QualType v = valueType(container);
    if (v.isNull()) return false;
    return fd_.getASTContext().hasSameUnqualifiedType(v.getCanonicalType(),
                                                      arg.getNonReferenceType().getCanonicalType());
  }

  static QualType elementType(QualType t) {
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
    if (spec == nullptr || spec->getTemplateArgs().size() == 0 ||
        spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
      return {};
    return spec->getTemplateArgs()[0].getAsType();
  }

  Place selfPlace() const { return {rootOf(&fd_, Root::self), {}}; }

  // Fältet i closure-objektet som fångar vd, när fd_ är en lambdas
  // anropsoperator och vd hör till en omslutande funktion.
  const FieldDecl* captureField(const VarDecl& vd) const {
    const auto* md = dyn_cast<CXXMethodDecl>(&fd_);
    if (md == nullptr || !md->getParent()->isLambda()) return nullptr;
    llvm::DenseMap<const ValueDecl*, FieldDecl*> fields;
    FieldDecl* thisField = nullptr;
    md->getParent()->getCaptureFields(fields, thisField);
    auto it = fields.find(&vd);
    return it != fields.end() ? it->second : nullptr;
  }

  // Det ett lånebärande värde (pekare, iterator, vy, lambda) når kan innehålla
  // en unique_ptr: pekarens mål, operator* i en iterator, elementtypen i en vy,
  // det en lambda fångar.
  std::set<const CXXRecordDecl*, SrcLess> reachSeen_;
  bool reachesUnique(QualType t) {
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
  static const Expr* creation(const Expr* e) {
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

  static Place tempPlace(const Expr* e) { return {rootOf(creation(e), Root::temporary), {}}; }

  // Samma temporär oavsett vilket omslag lånemodellen såg.
  static Place norm(Place p) {
    if ((p.root.kind == Root::temporary || p.root.kind == Root::extended) && p.root.stmt != nullptr)
      if (const auto* e = dyn_cast<Expr>(p.root.stmt)) p.root = rootOf(creation(e), Root::temporary);
    return p;
  }

  // Platserna ett glvalue betecknar, eller temporären ett prvalue skapar.
  std::vector<Place> trackedPlaces(const Expr* e, const State& s) {
    std::vector<Place> out;
    if (!e->isGLValue()) return {tempPlace(e)};
    for (const PlaceRef& r : places(e, s)) out.push_back(norm(r.place));
    return out;
  }

  // e täcker p: allt under e (och e själv).
  static bool covers(const Place& e, const Place& p) { return overlap(e, p) && e.path.size() <= p.path.size(); }

  // Ett bestämt objekt (inte ett av flera element m[*]).
  static bool strong(const Place& p) {
    if (p.via != nullptr) return true;
    if (p.extra != 0) return false;
    return std::ranges::find(p.path, nullptr) == p.path.end();
  }

  static bool outsideRoot(const Place& p) {
    return p.root.kind == Root::referent && (outsideUnknown(p.root) || isa<FieldDecl>(p.root.decl));
  }

  // Platsen själv kan vara tom.
  // STN-99, STN-22: en const variabel med statisk lagring och konstant
  // initiering. En ägare i den (unique_ptr, vector, string) kan inte ha fått
  // lagring vid konstant initiering och kan inte ändras: den är tom, alltid.
  static bool constantStatic(const Root& r) {
    const auto* vd = dyn_cast_or_null<VarDecl>(r.decl);
    return r.kind == Root::staticStorage && vd != nullptr && !vd->hasLocalStorage() &&
           vd->getType().isConstQualified() && vd->hasConstantInitialization();
  }

  bool maybeEmpty(const Place& p, const State& s) const {
    if (s.full.contains(p)) return false;
    if (constantStatic(p.root)) return true;
    for (const Place& e : s.empty)
      if (covers(e, p)) return true;
    return (s.outsideEmpty && outsideRoot(p)) || (s.externalEmpty && external(p.root));
  }

  // Något i platsen (eller platsen) kan vara tomt.
  bool anyEmpty(const Place& p, const State& s) const {
    if (s.full.contains(p)) return std::ranges::any_of(s.empty, [&](const Place& e) { return covers(p, e) && e != p; });
    if (constantStatic(p.root)) return true;
    for (const Place& e : s.empty)
      if (overlap(e, p)) return true;
    return (s.outsideEmpty && outsideRoot(p)) || (s.externalEmpty && external(p.root));
  }

  static void setEmpty(const Place& p, State& s) {
    std::erase_if(s.full, [&](const Place& f) { return covers(p, f); });
    s.empty.insert(p);
    s.emptied.insert(p);
  }

  // En kontroll säger att platsen är tom på grenen, men funktionen har
  // inte tömt den.
  static void testedEmpty(const Place& p, State& s) {
    std::erase_if(s.full, [&](const Place& f) { return covers(p, f); });
    s.empty.insert(p);
  }

  static void setFull(const Place& p, State& s) {
    if (!strong(p)) return;
    s.empty.erase(p);
    s.full.insert(p);
  }

  static void clearUnder(const Place& p, State& s) {
    if (!strong(p)) return;
    std::erase_if(s.empty, [&](const Place& e) { return covers(p, e); });
    std::erase_if(s.full, [&](const Place& f) { return covers(p, f); });
  }

  // Platsen för tomhet: som slotOf, men en värdeparameter är också sin plats.
  std::optional<int> emptySlot(const Root& r) const {
    if (r.kind == Root::object)
      if (const auto* p = dyn_cast_or_null<ParmVarDecl>(r.decl))
        for (unsigned i = 0; i < fd_.getNumParams(); ++i)
          if (fd_.getParamDecl(i) == p) return static_cast<int>(i) + 1;
    return slotOf(r);
  }

  static Path relPath(const Place& p) {
    Path rel = p.path;
    for (unsigned i = 0; i < p.extra; ++i) rel.push_back(nullptr);
    return rel;
  }

  // Funktionen förlitar sig på att platsen (exakt, eller allt i den) inte är tom
  // vid ingången.
  void recordRequire(const Place& p, bool all) {
    if (!checking_) return;
    std::optional<int> slot = emptySlot(p.root);
    if (!slot) return;
    if (*slot >= 0) (all ? record_.requiresAll : record_.requiresFull).insert({static_cast<unsigned>(*slot), relPath(p)});
    else if (*slot == -1) (all ? record_.requiresAllAbs : record_.requiresFullAbs).insert(absolute(p));
    else record_.known = false;
  }

  void recordExit(const State& x) {
    for (const Place& e : x.empty) {
      std::optional<int> slot = emptySlot(e.root);
      if (!slot || e.root.kind == Root::object) continue;
      // Bara kontrollerad, inte tömd: platsen är som vid ingången.
      if (std::ranges::none_of(x.emptied, [&](const Place& d) { return overlap(d, e); })) continue;
      if (*slot >= 0) record_.exitEmpty.insert({static_cast<unsigned>(*slot), relPath(e)});
      else if (*slot == -1) record_.exitEmptyAbs.insert(absolute(e));
      else record_.known = false;
    }
    for (const Place& f : x.full) {
      std::optional<int> slot = emptySlot(f.root);
      if (slot && *slot >= 0 && f.root.kind != Root::object)
        record_.exitFull.insert({static_cast<unsigned>(*slot), relPath(f)});
    }
    record_.exitOutsideEmpty = x.outsideEmpty;
  }

  // Avreferering: platsen får inte vara tom.
  void requireFull(const std::vector<Place>& ps, const Stmt* at, const State& s) {
    for (const Place& p : ps) {
      if (s.full.contains(p)) continue;
      if (maybeEmpty(p, s)) return fail(at, "dereferences '" + text(p) + "', which may be empty");
      recordRequire(p, false);
    }
  }

  // Vägarna till unique_ptr i en typ, utan element i behållare ({} för en
  // unique_ptr själv).
  std::vector<Path> trackedFields(QualType t, unsigned depth = 0) {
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
  std::optional<std::vector<Path>> constructorEmptyParts(QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition() || inStd(*rd)) return std::nullopt;
    std::set<Path, SrcLess> out;
    bool any = false;
    for (const CXXConstructorDecl* c : rd->getDefinition()->ctors()) {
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
  std::vector<Place> emptyParts(const Place& base, QualType t, unsigned depth = 0) {
    t = t.getNonReferenceType().getCanonicalType();
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    // STN-121: a default-constructed std container has no elements to
    // dereference, unless its size is fixed by its type (std::array).
    if (rd != nullptr && rd->hasDefinition() && inStd(*rd) && isGslOwner(rd) && !valueType(t).isNull() &&
        !fixedSize(*rd))
      return {};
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

  struct Subobject {
    const FieldDecl* field;
  };
  static std::vector<Subobject> subobjectsOf(const CXXRecordDecl& rd) {
    std::vector<Subobject> out;
    for (const CXXBaseSpecifier& b : rd.bases())
      if (const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl(); base != nullptr && base->hasDefinition())
        for (const Subobject& o : subobjectsOf(*base->getDefinition())) out.push_back(o);
    for (const FieldDecl* f : rd.fields()) out.push_back({f});
    return out;
  }

  // Tillståndet i `src` (av typen `t`) flyttas eller kopieras till `dst`. Ett
  // antaget värde (en parameter) blir ett krav: allt i det antas inte tomt.
  void copyStates(const Place& dst, const Place& src, QualType t, State& s) {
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
  void initFrom(const Place& dst, const Expr* e, State& s) {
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
  bool valueMaybeEmpty(const Expr* e, const State& s) {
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
  std::optional<Place> releaseKey(const Expr* e) {
    const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
    const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
    if (md == nullptr || md->isConst() || !libraryRuleImpl(ctx_.lib, md).resultNullIfEmpty) return std::nullopt;
    if (!isUniquePtr(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()->getType())) return std::nullopt;
    return Place{rootOf(mc, Root::temporary), {}};
  }

  // std::array<T, N> med N > 0.
  static bool nonEmptyStdArray(const CXXRecordDecl& rd) {
    if (!fixedSize(rd)) return false;
    const auto* spec = cast<ClassTemplateSpecializationDecl>(&rd);
    const TemplateArgumentList& args = spec->getTemplateArgs();
    return args.size() >= 2 && args[1].getKind() == TemplateArgument::Integral && args[1].getAsIntegral() > 0;
  }

  // std::array<T, N>: antalet element står i typen.
  static bool fixedSize(const CXXRecordDecl& rd) {
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd);
    return spec != nullptr && spec->getSpecializedTemplate()->getName() == "array" && rd.isInStdNamespace();
  }

  // STN-89: begin() and end() on a std::array<T, 0> are the same position,
  // which no step may leave ([array.zero]); the model treats them as a
  // pointer that may be null (libstdc++ gives nullptr).
  static bool emptyArrayPosition(const Expr* e) {
    const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
    const CXXMethodDecl* m = mc != nullptr ? mc->getMethodDecl() : nullptr;
    if (m == nullptr || !mc->getType()->isPointerType() || !fixedSize(*m->getParent()) ||
        nonEmptyStdArray(*m->getParent()))
      return false;
    std::string n = m->getNameAsString();
    return n == "begin" || n == "end" || n == "cbegin" || n == "cend";
  }

  void constructEmptiness(const CXXConstructExpr* c, State& s) {
    if (!containsUnique(c->getType())) return;
    Place t = tempPlace(c);
    clearUnder(t, s);
    const CXXConstructorDecl* ctor = c->getConstructor();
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
  void listEmptiness(const InitListExpr* il, State& s) {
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
  void resultEmptiness(const CallExpr* c, const LoanRule& rule, const Summary* own, State& s) {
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
  std::vector<Place> targetsFor(const Expr* call, const std::vector<Operand>& ops, unsigned slot, const Path& path,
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
  void ownRequirements(const Expr* call, const FunctionDecl* fd, const std::vector<Operand>& ops, const Summary& own,
                       const State& s) {
    std::string name = calleeName(fd);
    auto check = [&](const Place& m, bool all) {
      if (all ? anyEmpty(m, s) : maybeEmpty(m, s)) {
        fail(call, "passes '" + text(m) + "', which may be empty, to '" + name + "', which assumes it is not");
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
      for (const Place& m : targetsFor(call, ops, slot, path, s)) check(m, false);
    }
    for (const auto& [slot, path] : own.requiresAll)
      for (const Place& m : targetsFor(call, ops, slot, path, s)) check(m, true);
    for (const Place& a : own.requiresFullAbs)
      for (const Place& m : atCaller(a, fd, ops, call, s)) check(m, false);
    for (const Place& a : own.requiresAllAbs)
      for (const Place& m : atCaller(a, fd, ops, call, s)) check(m, true);
  }

  void ownExit(const Expr* call, const FunctionDecl* fd, const std::vector<Operand>& ops, const Summary& own, State& s) {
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
  bool userCodeIn(QualType t, unsigned depth = 0) {
    t = t.getNonReferenceType().getCanonicalType();
    while (t->isPointerType() || t->isArrayType())
      t = t->isPointerType() ? t->getPointeeType() : QualType(t->getArrayElementTypeNoTypeQual(), 0);
    if (isUniquePtr(t)) return false;
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr) return false;
    if (depth > 6 || !inStd(*rd)) return true;
    if (const auto* sp = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (QualType a : typeArguments(*sp))
        if (userCodeIn(a, depth + 1)) return true;
    return false;
  }

  // Anrop utan egen sammanfattning: allt som kan nås ska vara icke-tomt (den
  // anropade antar det), och det anropet kan ändra kan vara tomt efteråt.
  // std-kod avrefererar aldrig själv en unique_ptr den får; den kan anropa
  // användarkod (en lambda, en jämförelse) med det en behållare innehåller.
  void unknownRequirements(const Expr* call, const FunctionDecl* fd, const LoanRule& rule,
                           const std::vector<Operand>& ops, const State& s) {
    if (rule.effect == Effect::identity) return;
    // STN-112: egen kod utan sammanfattning (en annan TU, betrodd egen kod,
    // ett dispatchande anrop) antas avreferera varje pekarargument. std-kodens
    // regler för pekare står i summaries/std.txt (reset(nullptr) är giltigt).
    if (fd == nullptr || (!inStd(*fd) && !sm_.isInSystemHeader(fd->getLocation()))) {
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
    bool stdCallee = fd != nullptr && (inStd(*fd) || sm_.isInSystemHeader(fd->getLocation()));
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

  // Ett pekarvärde (STN-89, STN-112): inte null, en pekarparameter som
  // antas inte vara null vid ingången (ett krav om funktionen förlitar sig
  // på det), eller kanske null. Okända pekarvärden (std::get_if, ett anrop som
  // returnerar en pekare) kan vara null.
  enum class Null { no, assumed, maybe };
  // STN-141: p:s null-tillstånd före exchange(p, v), per anrop.
  struct OldNull {
    Null null = Null::maybe;
    std::vector<Place> assumed;
  };
  std::map<const CallExpr*, OldNull, SrcLess> exchangedOld_;
  Null pointerNull(const Expr* e, const State& s, std::vector<Place>* assumed = nullptr) {
    e = e->IgnoreParenImpCasts();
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
    // STN-39: `it + n` på en std-iterator som är en pekare: null som it.
    if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->isAdditiveOp() && b->getType()->isPointerType()) {
      const Expr* pointer = b->getLHS()->getType()->isPointerType() ? b->getLHS() : b->getRHS();
      const Expr* offset = pointer == b->getLHS() ? b->getRHS() : b->getLHS();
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
        if (s.full.contains(p)) continue;
        return Null::maybe;
      }
      return Null::no;
    }
    if (const auto* call = dyn_cast<CallExpr>(e)) {
      const FunctionDecl* callee = call->getDirectCallee();
      if (callee == nullptr) return Null::maybe;
      bool stdCallee = inStd(*callee) || sm_.isInSystemHeader(callee->getLocation());
      if (!stdCallee) {
        // STN-140: en egen funktion vars alla returer är kända icke-null
        // (sammanfattningen; okänd, virtuell, utan definition, rekursion pågår:
        // kanske null).
        const Summary* own = ownSummary(callee);
        return own != nullptr && own->returnsNonNull ? Null::no : Null::maybe;
      }
      // Också operatorer (unique_ptr::operator->: tomheten följs för sig,
      // STN-89). En statisk medlemsfunktion är en fri funktion
      // (char_traits::find ger null när tecknet saknas).
      if (emptyArrayPosition(call)) return Null::maybe;
      if (const auto* m = dyn_cast<CXXMethodDecl>(callee); m != nullptr && m->isInstance()) {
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

  bool pointerMaybeNull(const Expr* e, const State& s) { return pointerNull(e, s) == Null::maybe; }

  // the object a std::unique_ptr<B> owns (`p->f()`, `(*p).f()`). Stone
  // allows unique_ptr<B> only for a polymorphic base whose fields are value
  // types, and the conversion from unique_ptr<D> only for a D with value
  // fields only (LocalCheck): it holds no port, so a call on it reaches none.
  static bool ownedPolymorphic(const Expr* e) {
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
  std::string pointerText(const Expr* arg) {
    const Expr* x = arg->IgnoreParenImpCasts();
    if (x->isNullPointerConstant(fd_.getASTContext(), Expr::NPC_ValueDependentIsNotNull)) return "nullptr";
    if (const VarDecl* v = localPointer(x)) return name(v);
    return "the argument";
  }
  void requireNonNull(const Expr* arg, const Expr* call, const std::string& callee, const State& s) {
    std::vector<Place> assumed;
    if (pointerNull(arg, s, &assumed) == Null::maybe)
      return fail(call, "passes " + pointerText(arg) + ", which may be null, to '" + callee + "', which dereferences it");
    for (const Place& p : assumed) recordRequire(p, false);
  }

  // STN-172: ett observerande pekarfält `const T*` i en egen klass
  // (inte ägande, STN-106). Typreglerna har prövat resten. Det kan vara null
  // vid ingången och efter varje anrop som kan skriva det; bara ett test eller
  // en tilldelning av något som inte är null gör det känt icke-null.
  const FieldDecl* observingField(const FieldDecl* f) {
    if (f == nullptr || !f->getType()->isPointerType()) return nullptr;
    const auto* rd = dyn_cast<CXXRecordDecl>(f->getParent());
    if (rd == nullptr || rd->isUnion() || rd->isLambda() || sm_.isInSystemHeader(rd->getLocation())) return nullptr;
    if (types_.owning(f)) return nullptr;
    return f;
  }
  const FieldDecl* observingMember(const Expr* e) {
    const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
    return m != nullptr ? observingField(dyn_cast<FieldDecl>(m->getMemberDecl())) : nullptr;
  }
  // `const T* const f` som varje konstruktor initierar med något som aldrig är
  // null (`&x`, `this`): aldrig null, som ett referensfält (STN-53).
  bool neverNullField(const FieldDecl& f) {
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
  void observingPaths(QualType t, std::vector<const FieldDecl*>& path, std::vector<std::vector<const FieldDecl*>>& out,
                      int depth = 0) {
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

  const VarDecl* localPointer(const Expr* e) const {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (v == nullptr || !v->hasLocalStorage() || !v->getType()->isPointerType()) return nullptr;
    return v;
  }

  // Lokala pekarvariabler som ett lvalue kan beteckna: `p`, `(c ? p : q)`,
  // `(x, p)`, `(p = q)`.
  std::vector<const VarDecl*> assignedPointers(const Expr* e) const {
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

  void assignObserving(const Expr* field, const Expr* value, State& s) {
    bool nonNull = pointerNull(value, s) == Null::no;
    for (const Place& p : trackedPlaces(field, s)) {
      if (nonNull) setFull(p, s);
      else setEmpty(p, s);
    }
  }

  void assignPointer(const VarDecl* v, const Expr* value, State& s) {
    Place p{rootOf(v, Root::object), {}};
    std::vector<Place> assumed;
    Null null = pointerNull(value, s, &assumed);
    s.empty.erase(p);
    s.full.erase(p);
    if (null == Null::maybe) s.empty.insert(p), s.emptied.insert(p);
    if (null == Null::no) s.full.insert(p);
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
  const Expr* steppedIterator(const Stmt* st) const {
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

  void stepPointer(const Expr* e, const Stmt* at, const State& s) {
    const Expr* x = e->IgnoreParenImpCasts();
    std::vector<Place> assumed;
    if (pointerNull(x, s, &assumed) == Null::maybe) {
      const VarDecl* v = localPointer(x);
      return fail(at, "steps " + (v != nullptr ? name(v) : std::string("a pointer")) + ", which may be null");
    }
    for (const Place& p : assumed) recordRequire(p, false);  // STN-112: krav vid ingången
  }

  // *b, b->x: en lokal pekare som kan vara null; p.get()->x: p kan vara tom.
  void derefPointer(const Expr* e, const Stmt* at, const State& s) {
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
      return fail(at, "dereferences " + (v != nullptr ? name(v) : std::string("a pointer")) + ", which may be null");
    }
    for (const Place& p : assumed) recordRequire(p, false);  // STN-112: krav vid ingången
  }

  // --- data() på en vektor, span eller vy (STN-112) -------------------
  // resultNullIfEmpty på något annat än unique_ptr: data() är null bara om
  // objektet är tomt. Till skillnad från unique_ptr (STN-89) antas en parameter
  // kunna vara tom vid ingången: bara en kontroll eller ett känt icke-tomt
  // ursprung gör den icke-tom, och varje ändring glömmer det.
  bool viewData(const CXXMemberCallExpr* mc) const {
    return mc != nullptr && libraryRuleImpl(ctx_.lib, mc->getMethodDecl()).resultNullIfEmpty &&
           !isUniquePtr(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()->getType().getNonReferenceType());
  }

  // Typen har ett data() som ovan.
  bool viewType(QualType t) const {
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition() || isUniquePtr(t.getNonReferenceType())) return false;
    for (const CXXMethodDecl* m : rd->getDefinition()->methods())
      if (m->getNameAsString() == "data" && libraryRuleImpl(ctx_.lib, m).resultNullIfEmpty) return true;
    return false;
  }

  // Storleken står i typen och är > 0: T[N], std::array<T, N>, std::span<T, N>.
  static bool fixedNonEmpty(QualType t) {
    t = t.getNonReferenceType().getCanonicalType();
    if (const auto* a = dyn_cast<ConstantArrayType>(t.getTypePtr())) return a->getSize().getZExtValue() > 0;
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr) return false;
    if (nonEmptyStdArray(*rd)) return true;
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    if (spec == nullptr || !rd->isInStdNamespace() || spec->getSpecializedTemplate()->getName() != "span" ||
        spec->getTemplateArgs().size() < 2 || spec->getTemplateArgs()[1].getKind() != TemplateArgument::Integral)
      return false;
    llvm::APSInt n = spec->getTemplateArgs()[1].getAsIntegral();
    return n != 0 && !n.isMaxValue();  // dynamic_extent är size_t(-1)
  }

  bool knownNonEmpty(const Expr* obj, const State& s) {
    if (fixedNonEmpty(obj->getType())) return true;
    if (!trackViews_ || !obj->isGLValue()) return false;
    std::vector<Place> ps = trackedPlaces(obj, s);
    return !ps.empty() && std::ranges::all_of(ps, [&](const Place& p) { return s.nonEmpty.contains(p); });
  }

  // `c.empty()`, `c.size() == 0`, `c.size() != 0`, `c.size() > 0` (och
  // omvänt, `0 < c.size()`) för ett c av en typ med data() ovan.
  struct EmptinessTest {
    const Expr* e;
    bool positive;  // sant villkor = inte tom
  };
  std::optional<EmptinessTest> emptinessTest(const Expr* c) const {
    for (;;) {
      c = c->IgnoreParens();
      if (const auto* w = dyn_cast<ExprWithCleanups>(c)) { c = w->getSubExpr(); continue; }
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(c)) { c = ic->getSubExpr(); continue; }
      break;
    }
    auto member = [&](const Expr* x, const char* name) -> const Expr* {
      const auto* mc = dyn_cast<CXXMemberCallExpr>(x->IgnoreParenImpCasts());
      // getMethodDecl() är null för ett anrop genom en medlemspekare, `(s.*pm)()`.
      if (mc == nullptr || mc->getNumArgs() != 0 || mc->getMethodDecl() == nullptr ||
          mc->getMethodDecl()->getNameAsString() != name)
        return nullptr;
      const Expr* o = mc->getImplicitObjectArgument();
      return viewType(o->getType()) ? o : nullptr;
    };
    if (const Expr* o = member(c, "empty")) return EmptinessTest{o, false};
    const auto* b = dyn_cast<BinaryOperator>(c);
    if (b == nullptr) return std::nullopt;
    auto zero = [&](const Expr* x) {
      auto v = x->IgnoreParenImpCasts()->getIntegerConstantExpr(fd_.getASTContext());
      return v && *v == 0;
    };
    BinaryOperatorKind op = b->getOpcode();
    const Expr* l = b->getLHS();
    const Expr* r = b->getRHS();
    if (zero(l) && !zero(r)) {  // 0 == n, 0 != n, 0 < n
      std::swap(l, r);
      if (op == BO_LT) op = BO_GT;
      else if (op != BO_EQ && op != BO_NE) return std::nullopt;
    }
    const Expr* o = member(l, "size");
    if (o == nullptr || !zero(r)) return std::nullopt;
    if (op == BO_EQ) return EmptinessTest{o, false};
    if (op == BO_NE || op == BO_GT) return EmptinessTest{o, true};
    return std::nullopt;
  }

  // Efter en sats: det som ändrades kan vara tomt (change() ser varje
  // skrivning som lånemodellen ser). Försiktigt därtill: ett anrop som får
  // ändra ett objekt (ett icke-const argument eller objekt, utom där std.txt
  // säger att det bara läser) glömmer det också. En span eller vy som byggs
  // ur ett icke-tomt objekt är icke-tom (lånet håller objektet oförändrat
  // medan den används, G2).
  std::vector<Place> changed_;
  std::vector<Place> pushedBack_;  // set by callEffects, applied by afterStmt

  // `c.push_back(x)` or `c.emplace_back(...)` on a std::vector, deque
  // or list: the new element is c.back().
  static bool backContainer(const CXXRecordDecl* rd) {
    if (rd == nullptr) return false;
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    if (spec == nullptr || !inStd(*rd)) return false;
    std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    return n == "std::vector" || n == "std::deque" || n == "std::list" || n == "std::__cxx11::list";
  }
  static bool appendsAtBack(const Expr* call, const FunctionDecl* fd) {
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(fd);
    if (md == nullptr || !isa<CXXMemberCallExpr>(call) || !md->getIdentifier()) return false;
    return (md->getName() == "push_back" || md->getName() == "emplace_back") && backContainer(md->getParent());
  }
  // `c.back()` where c's last element is known non-empty.
  bool backKnownFull(const Expr* e, const State& s) {
    const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
    if (mc == nullptr || mc->getMethodDecl() == nullptr || !mc->getMethodDecl()->getIdentifier() ||
        mc->getMethodDecl()->getName() != "back" || !backContainer(mc->getMethodDecl()->getParent()))
      return false;
    std::vector<Place> ps = trackedPlaces(mc->getImplicitObjectArgument(), s);
    return !ps.empty() && std::ranges::all_of(ps, [&](const Place& p) { return s.backFull.contains(norm(p)); });
  }

  void afterStmt(const Stmt* st, State& s) {
    std::vector<Place> pushed = std::move(pushedBack_);
    pushedBack_.clear();
    if (s.nonEmpty.empty() && s.backFull.empty() && pushed.empty() && !isa<DeclStmt>(st)) return;
    auto forget = [&](const Place& c) {
      std::erase_if(s.nonEmpty, [&](const Place& p) { return overlap(c, p); });
      std::erase_if(s.backFull, [&](const Place& p) { return overlap(c, p); });
    };
    for (const Place& c : changed_) forget(norm(c));
    // after everything the statement changed is forgotten.
    struct Pushed {
      std::vector<Place>& to;
      State& s;
      ~Pushed() {
        for (const Place& p : to) s.backFull.insert(p);
      }
    } apply{pushed, s};
    auto operands = [&](const FunctionDecl* fd, const Expr* object, llvm::ArrayRef<const Expr*> args) {
      const LoanRule rule = fd != nullptr ? libraryRuleImpl(ctx_.lib, fd) : LoanRule{};
      bool std = fd != nullptr && (inStd(*fd) || sm_.isInSystemHeader(fd->getLocation()));
      if (std && !rule.origin.empty() && (rule.effect == Effect::reads || rule.effect == Effect::access)) return;
      const auto* md = dyn_cast_or_null<CXXMethodDecl>(fd);
      if (object != nullptr && !(md != nullptr && md->isConst()) && object->isGLValue())
        for (const Place& p : trackedPlaces(object, s)) forget(p);
      for (const Expr* a : args) {
        QualType t = a->getType();
        if (a->isGLValue() && !t.isConstQualified())
          for (const Place& p : trackedPlaces(a, s)) forget(p);
      }
    };
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(st)) {
      operands(mc->getMethodDecl(), mc->getImplicitObjectArgument(), {mc->getArgs(), mc->getNumArgs()});
    } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(st); oc != nullptr && oc->getNumArgs() > 0 &&
                                                                   isa_and_nonnull<CXXMethodDecl>(oc->getDirectCallee())) {
      operands(oc->getDirectCallee(), oc->getArg(0), {oc->getArgs() + 1, oc->getNumArgs() - 1});
    } else if (const auto* c = dyn_cast<CallExpr>(st)) {
      operands(c->getDirectCallee(), nullptr, {c->getArgs(), c->getNumArgs()});
    } else if (const auto* ce = dyn_cast<CXXConstructExpr>(st)) {
      operands(ce->getConstructor(), nullptr, {ce->getArgs(), ce->getNumArgs()});
    }
    if (const auto* ds = dyn_cast<DeclStmt>(st))
      for (const Decl* d : ds->decls()) {
        const auto* v = dyn_cast<VarDecl>(d);
        if (v == nullptr || v->getType()->isReferenceType() || !viewType(v->getType())) continue;
        Place p{rootOf(v, Root::object), {}};
        s.nonEmpty.erase(p);
        const Expr* init = v->getInit();
        for (bool more = init != nullptr; more;) {
          init = init->IgnoreParenImpCasts();
          more = false;
          if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr(), more = true;
          else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(init)) init = b->getSubExpr(), more = true;
          else if (const auto* f = dyn_cast<CXXFunctionalCastExpr>(init)) init = f->getSubExpr(), more = true;
          else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(init)) init = m->getSubExpr(), more = true;
        }
        const auto* ce = dyn_cast_or_null<CXXConstructExpr>(init);
        if (ce == nullptr || ce->getNumArgs() != 1 || !trackViews_) continue;
        const Expr* src = ce->getArg(0)->IgnoreParenImpCasts();
        if (fixedNonEmpty(src->getType()) || (src->isGLValue() && knownNonEmpty(src, s))) s.nonEmpty.insert(p);
      }
  }

  // Villkor: `p`, `!p`, `p != nullptr`, `p.get() == nullptr`, `b` (pekare).
  struct NullTest {
    const Expr* e;
    bool positive;  // sant villkor = inte tom
  };
  std::optional<NullTest> nullTest(const Expr* c) const {
    ASTContext& ast = fd_.getASTContext();
    for (;;) {
      c = c->IgnoreParens();
      if (const auto* w = dyn_cast<ExprWithCleanups>(c)) { c = w->getSubExpr(); continue; }
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(c)) {
        if (ic->getCastKind() == CK_PointerToBoolean) return NullTest{ic->getSubExpr(), true};
        c = ic->getSubExpr();
        continue;
      }
      break;
    }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c);
        mc != nullptr && isa_and_nonnull<CXXConversionDecl>(mc->getMethodDecl()) &&
        isUniquePtr(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()->getType()))
      return NullTest{mc->getImplicitObjectArgument(), true};
    // STN-191: `p != e` of a permitted loop, p from the start of the same
    // elements: p is e only when the elements are empty, so p is no null
    // pointer while the condition holds.
    if (const auto* b = dyn_cast<BinaryOperator>(c); b != nullptr && loopConditions_.contains(b)) {
      const VarDecl* l = array_positions::localRef(b->getLHS());
      return NullTest{l != nullptr && l->getType()->isPointerType() ? b->getLHS() : b->getRHS(), true};
    }
    const Expr* l = nullptr;
    const Expr* r = nullptr;
    bool ne = false;
    if (const auto* b = dyn_cast<BinaryOperator>(c); b != nullptr && b->isEqualityOp()) {
      l = b->getLHS(), r = b->getRHS(), ne = b->getOpcode() == BO_NE;
    } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c);
               oc != nullptr && oc->getNumArgs() == 2 &&
               (oc->getOperator() == OO_EqualEqual || oc->getOperator() == OO_ExclaimEqual)) {
      l = oc->getArg(0), r = oc->getArg(1), ne = oc->getOperator() == OO_ExclaimEqual;
    }
    if (l == nullptr) return std::nullopt;
    if (r->isNullPointerConstant(ast, Expr::NPC_ValueDependentIsNotNull)) return NullTest{l, ne};
    if (l->isNullPointerConstant(ast, Expr::NPC_ValueDependentIsNotNull)) return NullTest{r, ne};
    // `it != a.end()` on a std::array<T, 0>: the end is the null of the model.
    if (emptyArrayPosition(r)) return NullTest{l, ne};
    if (emptyArrayPosition(l)) return NullTest{r, ne};
    return std::nullopt;
  }

  std::vector<Place> testedPlaces(const Expr* e, const State& s) {
    const Expr* x = e->IgnoreParenImpCasts();
    if (isUniquePtr(x->getType()) && x->isGLValue()) return trackedPlaces(x, s);
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(x))
      if (libraryRuleImpl(ctx_.lib, mc->getMethodDecl()).resultNullIfEmpty && !viewData(mc))
        return trackedPlaces(mc->getImplicitObjectArgument(), s);
    if (const VarDecl* v = localPointer(x)) return {{rootOf(v, Root::object), {}}};
    if (types_.owningFields().owningMember(x) != nullptr && x->isGLValue()) return trackedPlaces(x, s);  // STN-106
    if (observingMember(x) != nullptr && x->isGLValue()) return trackedPlaces(x, s);
    return {};
  }

  void refineWith(State& e, const Expr* c, bool truth) {
    c = c->IgnoreParens();
    if (const auto* rw = dyn_cast<CXXRewrittenBinaryOperator>(c)) return refineWith(e, rw->getSemanticForm(), truth);
    if (const auto* w = dyn_cast<ExprWithCleanups>(c)) return refineWith(e, w->getSubExpr(), truth);
    if (const auto* u = dyn_cast<UnaryOperator>(c); u != nullptr && u->getOpcode() == UO_LNot)
      return refineWith(e, u->getSubExpr(), !truth);
    if (const auto* ic = dyn_cast<ImplicitCastExpr>(c); ic != nullptr && ic->getCastKind() != CK_PointerToBoolean)
      if (const auto* inner = dyn_cast<UnaryOperator>(ic->getSubExpr()->IgnoreParens());
          inner != nullptr && inner->getOpcode() == UO_LNot)
        return refineWith(e, inner, truth);
    if (const auto* b = dyn_cast<BinaryOperator>(c)) {
      if (b->getOpcode() == BO_LAnd && truth) {
        refineWith(e, b->getLHS(), true);
        return refineWith(e, b->getRHS(), true);
      }
      if (b->getOpcode() == BO_LOr && !truth) {
        refineWith(e, b->getLHS(), false);
        return refineWith(e, b->getRHS(), false);
      }
    }
    if (auto t = emptinessTest(c)) {
      bool nonEmpty = truth == t->positive;
      for (const Place& p : trackedPlaces(t->e, e)) {
        if (nonEmpty && trackViews_) e.nonEmpty.insert(p);
        else e.nonEmpty.erase(p);
      }
      return;
    }
    auto test = nullTest(c);
    if (!test) return;
    bool nonEmpty = truth == test->positive;
    for (const Place& p : testedPlaces(test->e, e)) {
      if (nonEmpty) setFull(p, e);
      else testedEmpty(p, e);
    }
  }

  // STN-108: falska kanten ur vakten `this != &o` i en godkänd flyttilldelning.
  // Ingen analyserad anropare flyttar ett objekt till sig självt (STN-57: x får
  // inte förekomma två gånger i uttrycket; G3: två referenser till samma
  // objekt i samma anrop avvisas), så sammanfattningen gäller this != &o.
  // std-kod som gör det (std::swap(x, x)) använder inte sammanfattningen.
  bool selfMoveEdge(const CFGBlock& pred, const CFGBlock& b) {
    if (pred.succ_size() != 2) return false;
    const auto* cond = dyn_cast_or_null<Expr>(pred.getTerminatorCondition(false));
    if (cond == nullptr || !types_.owningFields().sanctioned(cond->IgnoreParens())) return false;
    return (pred.succ_begin() + 1)->getReachableBlock() == &b && pred.succ_begin()->getReachableBlock() != &b;
  }

  // STN-130: ett assert(c) ger ingen kunskap efter sig. assert kontrolleras
  // bara utan NDEBUG, och bara på de vägar som körs, så det är ett påstående,
  // inte `if (c)`. Inuti villkoret gäller grenarna som vanligt (`assert(p &&
  // p->n > 0)`), men vid utgången ur assert:en återställs tomhet och fullhet
  // till vad de var vid ingången. Villkoret är rent (LocalCheck), så inget
  // annat ändras inuti. Nyckeln är makroanropets plats.
  std::optional<unsigned> assertKey(SourceLocation loc) const {
    if (!loc.isValid() || !loc.isMacroID()) return std::nullopt;
    const LangOptions& lang = fd_.getASTContext().getLangOpts();
    for (SourceLocation l = loc; l.isMacroID(); l = sm_.getImmediateMacroCallerLoc(l))
      if (Lexer::getImmediateMacroName(l, sm_, lang) == "assert")
        return sm_.getExpansionLoc(l).getRawEncoding();
    return std::nullopt;
  }

  std::optional<unsigned> assertKey(const CFGBlock& b) const {
    for (const CFGElement& el : b)
      if (auto cs = el.getAs<CFGStmt>()) return assertKey(cs->getStmt()->getBeginLoc());
    if (const Stmt* t = b.getTerminatorStmt()) return assertKey(t->getBeginLoc());
    return std::nullopt;
  }

  // Blocket kör något ur assert:en med nyckeln key (ett element eller villkoret).
  bool touchesAssert(const CFGBlock& b, unsigned key) const {
    for (const CFGElement& el : b)
      if (auto cs = el.getAs<CFGStmt>(); cs && assertKey(cs->getStmt()->getBeginLoc()) == key) return true;
    const Stmt* t = b.getTerminatorStmt();
    return t != nullptr && assertKey(t->getBeginLoc()) == key;
  }

  struct AssertEntry {
    std::set<Place> full;
    std::set<Place> empty;
    std::set<Place> nonEmpty;
  };
  std::map<unsigned, AssertEntry> assertEntry_;

  void leaveAssert(State& e, unsigned key) const {
    auto it = assertEntry_.find(key);
    if (it == assertEntry_.end()) {
      e.full.clear();  // ingången inte sedd än (första varvet): inget säkert
      e.nonEmpty.clear();
      e.backFull.clear();
      return;
    }
    e.backFull.clear();  // not followed through an assert
    std::erase_if(e.full, [&](const Place& f) { return !it->second.full.contains(f); });
    std::erase_if(e.nonEmpty, [&](const Place& f) { return !it->second.nonEmpty.contains(f); });
    e.empty.insert(it->second.empty.begin(), it->second.empty.end());
  }

  // Kanten pred -> b: villkoret i pred är sant eller falskt.
  void refine(State& e, const CFGBlock& pred, const CFGBlock& b) {
    if (pred.succ_size() != 2) return;
    const auto* cond = dyn_cast_or_null<Expr>(pred.getTerminatorCondition(false));
    if (cond == nullptr) return;
    const CFGBlock* t = pred.succ_begin()->getReachableBlock();
    const CFGBlock* f = (pred.succ_begin() + 1)->getReachableBlock();
    bool onTrue = t == &b, onFalse = f == &b;
    if (onTrue == onFalse) return;
    refineWith(e, cond, onTrue);
  }

  void stmt(const Stmt* st, State& s) {
    if (inArgvCopy(st)) return;  // STN-187: argv and argc in the copy are no loans
    // STN-175: catch-satsen binder undantagsobjektet, som inte är något i
    // programmets data och inte lånar något.
    if (isa<CXXCatchStmt>(st)) return;
    // STN-17 (memset över hela objektet): en skrivning av hela x. Argumentet
    // `&x` och dess omvandling till void* läses inte.
    if (memsetParts_.contains(st)) return;
    if (const auto* c = dyn_cast<CallExpr>(st))
      if (auto m = wholeWrite(*c)) {
        for (const PlaceRef& r : places(m->second, s)) changeParts(r.place, m->second->getType(), st, s);
        return;
      }
    // STN-39: slutpekaren jämförs bara med en pekare in i
    // samma objekt (r.ptr == text.data() + text.size()).
    if (const auto* b = dyn_cast<BinaryOperator>(st);
        checking_ && b != nullptr && b->isEqualityOp() && b->getLHS()->getType()->isPointerType() &&
        b->getRHS()->getType()->isPointerType() &&
        (endPointerExpr(b->getLHS()) || endPointerExpr(b->getRHS()))) {
      std::vector<PlaceRef> l = values(b->getLHS(), s), r = values(b->getRHS(), s);
      if (l.empty() || r.empty())
        fail(st, "compares an end pointer with a pointer that is not known to point into the same object");
      else if (auto d = differentObjects(l, r))
        fail(st, "compares '" + d->first + "' with '" + d->second + "', which are not known to be the same object");
    }
    // STN-136: p - q för två pekare kräver element i samma array ([expr.add]/5).
    if (const auto* b = dyn_cast<BinaryOperator>(st);
        checking_ && b != nullptr && b->getOpcode() == BO_Sub && b->getLHS()->getType()->isPointerType() &&
        b->getRHS()->getType()->isPointerType()) {
      std::vector<PlaceRef> l = values(b->getLHS(), s), r = values(b->getRHS(), s);
      if (!l.empty() && !r.empty())
        if (auto d = differentObjects(l, r))
          fail(st, "subtracts '" + d->second + "' from '" + d->first + "', which are not known to be the same object");
    }
    // STN-89: avreferering av en lokal pekare som kan vara null, och
    // aggregatinitiering av en typ med en unique_ptr.
    if (const auto* u = dyn_cast<UnaryOperator>(st); u != nullptr && u->getOpcode() == UO_Deref)
      derefPointer(u->getSubExpr(), st, s);
    if (const auto* m = dyn_cast<MemberExpr>(st); m != nullptr && m->isArrow()) derefPointer(m->getBase(), st, s);
    if (const Expr* stepped = steppedIterator(st)) stepPointer(stepped, st, s);
    if (const auto* il = dyn_cast<InitListExpr>(st)) listEmptiness(il, s);
    if (const auto* ds = dyn_cast<DeclStmt>(st)) {
      for (const Decl* d : ds->decls()) {
        const auto* vd = dyn_cast<VarDecl>(d);
        const Expr* init = vd ? vd->getInit() : nullptr;
        if (init == nullptr) continue;
        // STN-170 del 1, STN-171, [ofstream.cons], [ostringstream.cons],
        // [ifstream.cons], [istringstream.cons]: en lokal ström öppnas med
        // sökvägen och läget, eller kopierar texten, och håller inget av dem.
        if (vd->hasLocalStorage() && !localStreamType(vd->getType()).empty()) continue;
        // STN-187: `std::vector<std::string> args(argv, argv + argc);` in main
        // copies the command line and borrows nothing.
        if (isArgvCopy(vd)) continue;
        // STN-188: a composition root's borrows are kept by the rules
        // (LocalCheck: the borrowed locals are not used while it lives, and
        // the root is only used in ways that keep no borrow); the loan model
        // does not follow them.
        if (std::optional<RootForm> form = rootCandidate(*vd, fd_.getASTContext()); form && rootLoans(*form)) continue;
        if (vd->hasLocalStorage()) {
          assignOrigin(vd, init, st, s);
          if (vd->getType()->isPointerType()) assignPointer(vd, init, s);
          else if (!vd->getType()->isReferenceType() && containsUnique(vd->getType()))
            initFrom({rootOf(vd, Root::object), {}}, init, s);
        } else if (vd->getType()->isReferenceType() || types_.loanBearing(vd->getType())) {
          // En statisk lokal variabel överlever funktionen: som en lagring.
          escape(vd->getType()->isReferenceType() ? places(init, s) : values(init, s), st, "stores");
        }
      }
      return;
    }
    // STN-106: f = std::exchange(o.f, nullptr) i en flyttilldelning: fältet tar
    // över o.f (owningInit); efter `delete f` dinglar det inte längre.
    if (const auto* b = dyn_cast<BinaryOperator>(st);
        b != nullptr && b->getOpcode() == BO_Assign && types_.owningFields().sanctioned(b)) {
      std::vector<PlaceRef> target = places(b->getLHS(), s);
      change(target, st, s);
      if (const FieldDecl* f = types_.owningFields().owningMember(b->getLHS())) owningInit(*f, b->getRHS(), s);
      return;
    }
    if (const auto* b = dyn_cast<BinaryOperator>(st); b != nullptr && b->isAssignmentOp()) {
      std::vector<PlaceRef> target = places(b->getLHS(), s);
      for (const PlaceRef& r : target) changeParts(r.place, b->getLHS()->getType(), st, s);  // STN-129
      const Expr* lhs = strip(b->getLHS());
      const auto* dr = dyn_cast<DeclRefExpr>(lhs);
      const auto* vd = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      bool origin = vd != nullptr && vd->hasLocalStorage() && !vd->getType()->isReferenceType();
      if (origin && b->getOpcode() == BO_Assign && vd->getType()->isPointerType()) assignPointer(vd, b->getRHS(), s);
      // Ett observerande pekarfält får värdets null-tillstånd.
      if (b->getOpcode() == BO_Assign && observingMember(b->getLHS()) != nullptr) assignObserving(b->getLHS(), b->getRHS(), s);
      // `(c ? p : q) = v`: vilken som ändras är okänt, så en pekare som kan
      // bli null kan vara null efteråt (svag uppdatering).
      if (vd == nullptr && b->getOpcode() == BO_Assign && b->getLHS()->getType()->isPointerType())
        for (const VarDecl* w : assignedPointers(b->getLHS())) {
          std::vector<Place> assumed;
          Null null = pointerNull(b->getRHS(), s, &assumed);
          Place p{rootOf(w, Root::object), {}};
          if (null == Null::maybe) {
            s.full.erase(p);
            s.empty.insert(p);
            s.emptied.insert(p);
          }
          for (const Place& a : assumed) recordRequire(a, false);
        }
      if (origin && b->getOpcode() == BO_Assign && types_.loanBearing(vd->getType())) {
        growLocal(vd, values(b->getRHS(), s), st, s, true);
      } else if (b->getOpcode() == BO_Assign && types_.loanBearing(b->getLHS()->getType())) {
        std::vector<PlaceRef> rhs = values(b->getRHS(), s);
        if (!origin && !storeInLocal(target, rhs, st, s, b->getOpcode() == BO_Assign, b->getLHS()->getType())) {
          escape(rhs, st, "stores");
          if (!error_) storeOutside(target, rhs, st, s);
        }
      }
      return;
    }
    if (const auto* u = dyn_cast<UnaryOperator>(st); u != nullptr && u->isIncrementDecrementOp()) {
      change(places(u->getSubExpr(), s), st, s);
      return;
    }
    if (const auto* c = dyn_cast<CallExpr>(st)) {
      const FunctionDecl* fd = c->getDirectCallee();
      std::vector<Operand> ops = operands(c, fd);
      // STN-106: std::exchange(o.f, nullptr) i en flyttkonstruktor. Ägandet går
      // över (owningInit); nullptr är inget lån. Anropet skriver bara o.f.
      if (const auto* m = c->getNumArgs() == 2 ? dyn_cast<MemberExpr>(strip(c->getArg(0))) : nullptr;
          m != nullptr && types_.owningFields().sanctioned(m) && ops.size() == 2) {
        ops.pop_back();
        if (fd != nullptr && libraryRuleImpl(ctx_.lib, fd).exchanges && ownSummary(fd) == nullptr) exchangeResult(c, s);
        callEffects(c, fd, ops, s);
        return;
      }
      // STN-89: förvillkor (inte tom), krav i sammanfattningen, flytt mellan
      // unique_ptr, resultatets tillstånd.
      const LoanRule lrule = libraryRuleImpl(ctx_.lib, fd);
      const Summary* own = ownSummary(fd);
      if (lrule.nonEmpty && !ops.empty() && ops.front().object && !backKnownFull(ops.front().e, s))
        requireFull(trackedPlaces(ops.front().e, s), st, s);
      const auto* assign = dyn_cast<CXXOperatorCallExpr>(c);
      // En implicit kopierings- eller flyttilldelning av en klass med en
      // unique_ptr: som för konstruktorn förs tillståndet över fält för fält,
      // och sammanfattningen (räknad under kravet att källan är full) gäller inte.
      const auto* amd = dyn_cast_or_null<CXXMethodDecl>(fd);
      bool transfer = assign != nullptr && amd != nullptr &&
                      (amd->isCopyAssignmentOperator() || amd->isMoveAssignmentOperator()) &&
                      !amd->isUserProvided() && !inStd(*amd) && assign->getNumArgs() == 2 &&
                      containsUnique(assign->getArg(0)->getType());
      if (assign != nullptr && (assign->getOperator() != OO_Equal || assign->getNumArgs() != 2 ||
                                !(isUniquePtr(assign->getArg(0)->getType()) || transfer)))
        assign = nullptr;
      // Källan sparas före anropet (som tömmer det den flyttas från).
      std::optional<Place> source;
      if (assign != nullptr &&
          !assign->getArg(1)->isNullPointerConstant(fd_.getASTContext(), Expr::NPC_ValueDependentIsNotNull)) {
        source = Place{rootOf(assign, Root::temporary), {}};
        initFrom(*source, assign->getArg(1), s);
      }
      // release(): pekaren är null precis när källan var tom; tillståndet sparas
      // före anropet (som tömmer källan) för den nya ägaren (STN-90).
      if (std::optional<Place> key = releaseKey(c); key && ops.front().object) {
        std::vector<Place> from = trackedPlaces(ops.front().e, s);
        if (from.size() == 1) copyStates(*key, from.front(), ops.front().e->getType(), s);
        else setEmpty(*key, s);
      }
      // reset(o.release()): den nya ägaren ärver källans tillstånd.
      std::optional<Place> handed;
      if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c);
          mc != nullptr && mc->getNumArgs() == 1 && isUniquePtr(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()->getType()))
        handed = releaseKey(mc->getArg(0));
      // swap: tillstånden byter plats ([unique.ptr.single.modifiers], [utility.swap]).
      std::vector<Place> swapped;
      std::vector<std::vector<Place>> swapTargets;
      if (lrule.swaps && ops.size() == 2) {
        for (unsigned k = 0; k < 2; ++k) {
          swapTargets.push_back(trackedPlaces(ops[k].e, s));
          Place key{rootOf(k == 0 ? static_cast<const Stmt*>(c) : c->getCallee(), Root::temporary), {}};
          if (swapTargets.back().size() == 1) copyStates(key, swapTargets.back().front(), ops[k].e->getType(), s);
          else setEmpty(key, s);
          swapped.push_back(key);
        }
      }
      // STN-141: exchange(p, v) med en pekare: p är null som v efter anropet.
      std::optional<Null> exchangedNull;
      std::vector<Place> exchangedAssumed;
      if (lrule.exchanges && own == nullptr && c->getNumArgs() == 2 && c->getArg(0)->getType()->isPointerType()) {
        exchangedNull = pointerNull(c->getArg(1)->IgnoreParenImpCasts(), s, &exchangedAssumed);
        // Resultatet (p:s gamla värde) räknas efter effekterna: spara det nu.
        OldNull& old = exchangedOld_[c];
        old.assumed.clear();
        old.null = pointerNull(c->getArg(0)->IgnoreParenImpCasts(), s, &old.assumed);
      }
      if (lrule.exchanges && own == nullptr) exchangeResult(c, s);
      if (own != nullptr && !transfer) ownRequirements(c, fd, ops, *own, s);
      else if (own == nullptr && !transfer) unknownRequirements(c, fd, lrule, ops, s);
      callEffects(c, fd, ops, s);
      if (own != nullptr && !transfer) ownExit(c, fd, ops, *own, s);
      if (transfer && amd->isMoveAssignmentOperator())
        for (const Place& p : trackedPlaces(assign->getArg(1), s)) setEmpty(p, s);
      if (assign != nullptr) {
        std::vector<Place> target = trackedPlaces(assign->getArg(0), s);
        for (const Place& t : target) {
          if (!source) setEmpty(t, s);
          else if (target.size() == 1) copyStates(t, *source, assign->getArg(0)->getType(), s);
          else if (anyEmpty(*source, s)) setEmpty(t, s);
        }
        if (source) clearUnder(*source, s);
      }
      for (std::size_t k = 0; k < swapped.size(); ++k) {
        const std::vector<Place>& to = swapTargets[1 - k];
        for (const Place& t : to) {
          if (to.size() == 1) copyStates(t, swapped[k], ops[1 - k].e->getType(), s);
          else if (anyEmpty(swapped[k], s)) setEmpty(t, s);
        }
        clearUnder(swapped[k], s);
      }
      if (handed) {
        for (const Place& t : trackedPlaces(ops.front().e, s)) {
          if (trackedPlaces(ops.front().e, s).size() == 1) copyStates(t, *handed, ops.front().e->getType(), s);
          else if (anyEmpty(*handed, s)) setEmpty(t, s);
        }
        clearUnder(*handed, s);
      }
      if (exchangedNull && *exchangedNull != Null::maybe) {
        std::vector<Place> to = trackedPlaces(c->getArg(0), s);
        if (to.size() == 1) setFull(to.front(), s);
        if (*exchangedNull == Null::assumed)
          for (const Place& a : exchangedAssumed) recordRequire(a, false);
      }
      resultEmptiness(c, lrule, own, s);
      // Tilldelning till en lånebärande lokal variabel: it = m.find(k). Till
      // något annat (ett fält, `out.text = t`): som en inbyggd tilldelning, en
      // lagring som modellen kontrollerar men inte följer (storeOutside).
      if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c);
          oc != nullptr && oc->getOperator() == OO_Equal && oc->getNumArgs() == 2 &&
          types_.loanBearing(oc->getArg(0)->getType())) {
        const auto* dr = dyn_cast<DeclRefExpr>(strip(oc->getArg(0)));
        const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
        // Samma typ: en kopia eller flytt, målet håller precis det högerledet
        // håller. En konverterande tilldelning (`o = s` för en
        // std::optional<std::string_view>) bygger målet ur högerledet: målet kan
        // låna det högerledet betecknar, och det gamla ursprunget finns kvar.
        const Expr* rhsExpr = oc->getArg(1);
        bool sameType = fd_.getASTContext().hasSameUnqualifiedType(
            oc->getArg(0)->getType().getNonReferenceType().getCanonicalType(),
            rhsExpr->getType().getNonReferenceType().getCanonicalType());
        // LC9 (granskning 2026-12-04): en egen operator= (också i ett fält
        // eller element) kan lämna lånebärande delar orörda: målet behåller
        // då sina gamla lån, och högerledets läggs till.
        std::set<const CXXRecordDecl*, SrcLess> seenAssign;
        bool replaces = sameType && memberwiseRunsNoUserCode(oc->getArg(0)->getType().getNonReferenceType(), seenAssign);
        std::vector<PlaceRef> rhs;
        if (types_.loanBearing(rhsExpr->getType()))
          rhs = rhsExpr->isGLValue() ? heldBy(rhsExpr, s) : values(rhsExpr, s);
        // STN-142: copiesIn (*bi = x) kopierar in högerledet, lånar det inte.
        bool copiesIn = libraryRuleImpl(ctx_.lib, oc->getDirectCallee()).copiesIn;
        if (!sameType && !copiesIn && !types_.loanBearing(rhsExpr->getType()) && rhsExpr->isGLValue())
          for (PlaceRef r : places(rhsExpr, s)) {
            r.place = opened(r.place);
            r.loan = -1;
            rhs.push_back(r);
          }
        if (vd != nullptr && vd->hasLocalStorage() && !vd->getType()->isReferenceType()) {
          growLocal(vd, rhs, st, s, replaces);
        } else if (std::vector<PlaceRef> target = places(oc->getArg(0), s);
                   !storeInLocal(target, rhs, st, s, replaces && !copiesIn, oc->getArg(0)->getType())) {
          escape(rhs, st, "stores");
          if (!error_) storeOutside(target, rhs, st, s);
        }
      }
      return;
    }
    if (const auto* c = dyn_cast<CXXConstructExpr>(st)) {
      std::vector<Operand> ops;
      const CXXConstructorDecl* ctor = c->getConstructor();
      for (unsigned i = 0; i < c->getNumArgs(); ++i) {
        // STN-170: std::ostream_iterator<T>(std::cout, "sep"): the stream and
        // the literal are no place in the program's data (LocalCheck has
        // checked both).
        if (ostreamIteratorCtor(*ctor) &&
            (!standardStream(c->getArg(i)).empty() ||
             isa<StringLiteral>(c->getArg(i)->IgnoreParenImpCasts())))
          continue;
        ops.push_back({c->getArg(i), paramType(ctor, i), false});
      }
      constructEmptiness(c, s);
      const Summary* own = ownSummary(ctor);
      // En implicit kopierings- eller flyttkonstruktor: constructEmptiness har
      // fört över tillståndet fält för fält. Sammanfattningen är räknad under
      // kravet att källans fält inte är tomma, så varken kravet eller
      // utgångstillståndet gäller (en tom unique_ptr får flyttas); källan till
      // en flytt kan vara tom efteråt.
      bool transfer = ctor->isCopyOrMoveConstructor() && !ctor->isUserProvided() && !inStd(*ctor);
      if (own != nullptr && !transfer) ownRequirements(c, ctor, ops, *own, s);
      // En flytt- eller implicit kopieringskonstruktor flyttar bara tillståndet
      // (constructEmptiness): den avrefererar inget.
      else if (!(ctor->isCopyOrMoveConstructor() && (inStd(*ctor) || !ctor->isUserProvided())))
        unknownRequirements(c, ctor, libraryRuleImpl(ctx_.lib, ctor), ops, s);
      callEffects(c, ctor, ops, s);
      if (own != nullptr && !transfer) ownExit(c, ctor, ops, *own, s);
      if (transfer && ctor->isMoveConstructor() && c->getNumArgs() >= 1)
        for (const Place& p : trackedPlaces(c->getArg(0), s)) setEmpty(p, s);
      return;
    }
    if (const auto* r = dyn_cast<ReturnStmt>(st)) {
      const Expr* v = r->getRetValue();
      if (v == nullptr) return;
      QualType rt = fd_.getReturnType();
      std::vector<PlaceRef> refs;
      if (rt->isReferenceType())
        refs = places(v, s);
      else if (types_.loanBearing(rt))
        refs = values(v, s);
      escape(refs, st, "returns");
      if (checking_) recordReturns(refs);
      if (!rt->isReferenceType() && containsUnique(rt) && valueMaybeEmpty(v, s)) record_.returnsMaybeEmpty = true;
      if (rt->isPointerType() && pointerNull(v, s) != Null::no) record_.returnsNonNull = false;
      return;
    }
    // STN-83: ett kast avslutar funktionen (ingen användning efteråt). Det
    // kastade objektet får inte bära lån ut ur funktionen.
    if (const auto* te = dyn_cast<CXXThrowExpr>(st)) {
      const Expr* op = te->getSubExpr();
      if (op == nullptr) {
        fail(st, "rethrow");
        return;
      }
      for (;;) {  // T("...") är en konstruktion: följ den
        op = op->IgnoreParens();
        if (const auto* x = dyn_cast<CXXFunctionalCastExpr>(op)) op = x->getSubExpr();
        else if (const auto* x = dyn_cast<CXXBindTemporaryExpr>(op)) op = x->getSubExpr();
        else if (const auto* x = dyn_cast<MaterializeTemporaryExpr>(op)) op = x->getSubExpr();
        else break;
      }
      // [std.exceptions]: a <stdexcept> object built from a string literal or
      // a std::string holds a copy of the message, no loan (LocalCheck allows
      // no other argument, STN-83).
      if (types_.loanBearing(op->getType()) && !stdExceptionFromMessage(op) && !ownExceptionWithoutLoans(op))
        for (const PlaceRef& r : values(op, s))
          if (r.place.root.kind != Root::staticStorage || r.place.root.decl != nullptr) {
            fail(st, "throws an object that borrows '" + text(r.place) + "'");
            return;
          }
      if (checking_ && !error_) unwinding(st, s);
      return;
    }
    // STN-106: new i ett ägande fälts initierare (owningInit tar resten),
    // delete av ett ägande fält i destruktorn (fältet dinglar: som tomt).
    if (const auto* n = dyn_cast<CXXNewExpr>(st); n != nullptr && types_.owningFields().sanctioned(n)) return;
    if (const auto* d = dyn_cast<CXXDeleteExpr>(st)) {
      if (types_.owningFields().owningMember(d->getArgument()) != nullptr && types_.owningFields().sanctioned(d)) {
        for (const Place& p : trackedPlaces(d->getArgument()->IgnoreParenImpCasts(), s)) setEmpty(p, s);
        return;
      }
    }
    // Tillåtelselista (designbeslut): ett element som ingen gren
    // ovan hanterar måste vara känt för att sakna låneeffekt, annars nej.
    if (!withoutLoanEffect(st))
      fail(st, std::string("cannot follow the loans of ") + st->getStmtClassName());
  }

  // Noder som bara läser eller räknar: de skapar, flyttar eller ändrar inga
  // lån. Det de betecknar följs när en hanterad nod använder dem.
  static bool withoutLoanEffect(const Stmt* st) {
    if (const auto* u = dyn_cast<UnaryOperator>(st)) {
      switch (u->getOpcode()) {
        case UO_Deref: case UO_AddrOf: case UO_Plus: case UO_Minus: case UO_Not: case UO_LNot:
        case UO_Real: case UO_Imag: case UO_Extension:
          return true;
        default:
          return false;  // ++/-- hanteras ovan, co_await m.fl. är okända
      }
    }
    if (const auto* c = dyn_cast<ExplicitCastExpr>(st))
      return isa<CStyleCastExpr, CXXStaticCastExpr, CXXFunctionalCastExpr, CXXDynamicCastExpr>(c) &&
             c->getCastKind() != CK_BitCast && c->getCastKind() != CK_IntegralToPointer &&
             c->getCastKind() != CK_LValueBitCast;
    return isa<IntegerLiteral, FloatingLiteral, CharacterLiteral, StringLiteral, CXXBoolLiteralExpr,
               CXXNullPtrLiteralExpr, GNUNullExpr, SourceLocExpr, PredefinedExpr, DeclRefExpr, MemberExpr,
               CXXThisExpr, ParenExpr, ImplicitCastExpr, BinaryOperator, AbstractConditionalOperator,
               OpaqueValueExpr, ArraySubscriptExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr,
               ExprWithCleanups, CXXDefaultArgExpr, CXXDefaultInitExpr, InitListExpr, ImplicitValueInitExpr,
               CXXScalarValueInitExpr, LambdaExpr, CXXStdInitializerListExpr, UnaryExprOrTypeTraitExpr,
               CXXNoexceptExpr, TypeTraitExpr, ConstantExpr, SubstNonTypeTemplateParmExpr, ArrayInitLoopExpr,
               CXXTypeidExpr,  // an object with static storage (places); LocalCheck allows only queries
               ArrayInitIndexExpr, CXXRewrittenBinaryOperator, CXXParenListInitExpr, NullStmt>(st) ||
           (isa<AttributedStmt>(st) && isHintOnly(*llvm::cast<AttributedStmt>(st)));
  }

  // Källtexten för en temporär i ett meddelande (`: '1'`), när den är kort och
  // på en rad; annars inget.
  std::string temporaryText(const Place& p) const {
    const auto* e = dyn_cast_or_null<Expr>(p.root.stmt);
    if (e == nullptr) return "";
    CharSourceRange range = CharSourceRange::getTokenRange(sm_.getExpansionRange(e->getSourceRange()).getAsRange());
    StringRef text = Lexer::getSourceText(range, sm_, fd_.getASTContext().getLangOpts());
    if (text.empty() || text.size() > 40 || text.contains('\n')) return "";
    return ": '" + text.str() + "'";
  }

  // Ett lån lagras i något annat än en lokal variabel (ett fält, ett element):
  // modellen kan inte följa det. Lån av parametrar och *this är tillåtna
  // (de lever längre än funktionen), lokala inte.
  // Lokala variabeln `vd` lånar dessutom `refs` (efter en lagring i den). En
  // temporär dör vid slutet av det fullständiga uttrycket: lagras ett lån av
  // den i en variabel som används senare dinglar det (STN-93).
  void growLocal(const VarDecl* vd, const std::vector<PlaceRef>& refs, const Stmt* at, State& s, bool replace) {
    std::set<int> more = bind(refs);
    if (replace) s[vd] = more;
    else s[vd].insert(more.begin(), more.end());
    if (!checking_ || error_ || !liveAt(at, s).contains(vd)) return;
    for (int id : more)
      if (loans_[id].place.root.kind == Root::temporary)
        return fail(at, name(vd) + " borrows a temporary that is destroyed at the end of the full-expression" +
                            temporaryText(loans_[id].place));
  }

  // STN-93: en lagring i ett fält i en egen lokal variabel (`c.text = t`):
  // variabeln lånar dessutom det lagrade (ursprunget växer). STN-159: ersätter
  // lagringen hela fältet (`whole`: inbyggd `=`, eller kopia/flytt av samma typ)
  // och är fältet objektets enda lånebärande del, så är fältets lån alla lån
  // objektet håller: de ersätts (stark uppdatering).
  bool storeInLocal(const std::vector<PlaceRef>& target, const std::vector<PlaceRef>& refs, const Stmt* at,
                    State& s, bool whole = false, QualType assigned = {}) {
    if (target.size() != 1) return false;
    const VarDecl* vd = localHolder(target.front().place);
    if (vd == nullptr || target.front().place.path.empty()) return false;
    // lånen ligger i fältet som lagringen går till (fälten fram till
    // första elementet).
    std::vector<const FieldDecl*> slot;
    for (const FieldDecl* f : target.front().place.path) {
      if (f == nullptr) break;
      slot.push_back(f);
    }
    std::vector<PlaceRef> tagged = refs;
    for (PlaceRef& r : tagged) r.slot = slot;
    growLocal(vd, tagged, at, s, whole && soleLoanPath(vd->getType(), target.front().place, assigned));
    return true;
  }

  // STN-159: vägen från t är fält för fält (inga element, ingen förkortning),
  // slutar i typen `assigned`, och på varje nivå är inget annat fält eller
  // någon bas lånebärande.
  bool soleLoanPath(QualType t, const Place& p, QualType assigned) {
    if (assigned.isNull() || p.extra != 0) return false;
    for (const FieldDecl* f : p.path) {
      if (f == nullptr || f->getType()->isReferenceType()) return false;
      const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
      if (rd == nullptr || !rd->hasDefinition() || rd->getDefinition() != f->getParent()) return false;
      rd = rd->getDefinition();
      if (rd->isUnion()) return false;
      for (const CXXBaseSpecifier& b : rd->bases())
        if (types_.loanBearing(b.getType())) return false;
      for (const FieldDecl* g : rd->fields())
        if (g != f && (types_.owning(g) ? types_.loanBearing(g->getType()->getPointeeType())
                                         : types_.loanBearing(g->getType())))
          return false;
      t = f->getType();
    }
    return fd_.getASTContext().hasSameUnqualifiedType(t.getCanonicalType(),
                                                      assigned.getNonReferenceType().getCanonicalType());
  }

  // The class of the object a root denotes: a parameter's, or *this's.
  const CXXRecordDecl* rootClass(const Root& r) const {
    QualType t;
    if (const auto* pv = dyn_cast_or_null<ParmVarDecl>(r.decl)) t = pv->getType().getNonReferenceType();
    else if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && (r.kind == Root::self || r.decl == &fd_))
      t = fd_.getASTContext().getCanonicalTagType(md->getParent());
    const CXXRecordDecl* rd = t.isNull() ? nullptr : t->getAsCXXRecordDecl();
    return rd != nullptr && rd->hasDefinition() ? rd->getDefinition() : nullptr;
  }

  // A scalar of type t anywhere inside an object of class rd (fields, bases,
  // arrays, nested classes), or something pork cannot see through.
  static bool mayContainScalar(const CXXRecordDecl& rd, QualType t, int depth = 0) {
    if (depth > 8 || rd.isUnion()) return true;
    for (const CXXBaseSpecifier& b : rd.bases()) {
      const CXXRecordDecl* bd = b.getType()->getAsCXXRecordDecl();
      if (bd == nullptr || !bd->hasDefinition() || mayContainScalar(*bd->getDefinition(), t, depth + 1)) return true;
    }
    for (const FieldDecl* f : rd.fields()) {
      QualType ft = f->getType().getCanonicalType();
      while (const ArrayType* at = ft->getAsArrayTypeUnsafe()) ft = at->getElementType().getCanonicalType();
      if (ft.getUnqualifiedType() == t) return true;
      if (const CXXRecordDecl* fr = ft->getAsCXXRecordDecl()) {
        if (!fr->hasDefinition() || mayContainScalar(*fr->getDefinition(), t, depth + 1)) return true;
      } else if (ft->isRecordType()) {
        return true;
      }
    }
    return false;
  }

  // what an object holds (`held`), when every loan field of its class
  // points to scalars of types that no object of `target`'s class contains
  // (a view's `const char* data_`, stored in a view, which has no char): the
  // held objects are not the target object nor part of it, so storing them
  // in it (a copy assignment `data_ = o.data_` with o possibly *this), or
  // writing its fields, is no self-reference (STN-92). A std::span
  // field points at its elements as a pointer does (`std::span<const int>`
  // in a struct that holds no int).
  bool heldScalars(const Root& r, const Root& target) const {
    if (!r.held) return false;
    // What a std::vector holds are its elements (`v[i] = v[j]`).
    auto elements = [](const CXXRecordDecl* c) -> const CXXRecordDecl* {
      const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(c);
      if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::vector" ||
          spec->getTemplateArgs().size() < 1 || spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
        return c;
      const CXXRecordDecl* e = spec->getTemplateArgs()[0].getAsType()->getAsCXXRecordDecl();
      return e != nullptr && e->hasDefinition() ? e->getDefinition() : nullptr;
    };
    const CXXRecordDecl* rd = elements(rootClass(r));
    const CXXRecordDecl* into = elements(rootClass(target));
    if (rd == nullptr || into == nullptr || rd->isUnion() || rd->getNumBases() != 0) return false;
    for (const FieldDecl* f : rd->fields()) {
      QualType ft = f->getType();
      if (ft->isReferenceType()) return false;
      if (const auto* span = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
              ft.getCanonicalType()->getAsCXXRecordDecl());
          span != nullptr && span->getSpecializedTemplate()->getQualifiedNameAsString() == "std::span") {
        const TemplateArgumentList& args = span->getTemplateArgs();
        if (args.size() < 1 || args[0].getKind() != TemplateArgument::Type) return false;
        QualType et = args[0].getAsType();
        if (!et->isScalarType() || et->isPointerType() || et->isMemberPointerType()) return false;
        if (mayContainScalar(*into, et.getCanonicalType().getUnqualifiedType())) return false;
        continue;
      }
      if (ft->isPointerType()) {
        QualType pt = ft->getPointeeType();
        if (!pt->isScalarType() || pt->isPointerType() || pt->isMemberPointerType()) return false;
        if (mayContainScalar(*into, pt.getCanonicalType().getUnqualifiedType())) return false;
        continue;
      }
      if (!ft->isScalarType() || ft->isMemberPointerType()) return false;
    }
    return true;
  }

  // `initializing`: en medlemsinitierare. Objektet finns inte före
  // konstruktorn, så bara lån rotade i *this kan vara självreferens.
  void storeOutside(const std::vector<PlaceRef>& target, const std::vector<PlaceRef>& refs, const Stmt* at,
                    State& s, bool initializing = false) {
    // Det sparade lånet är en del av sammanfattningen (STN-93).
    if (checking_ && !refs.empty()) recordStores(target, refs);
    std::string to = target.empty() ? std::string("?") : text(target.front().place);
    for (const PlaceRef& r : refs) {
      if (r.place.root.kind != Root::referent && r.place.root.kind != Root::self &&
          r.place.root.kind != Root::staticStorage)
        return fail(at, "stores a loan of '" + text(r.place) + "' in '" + to + "'");
      // STN-92: självreferens. En kopia av objektet skulle låna originalet,
      // och en flytt eller ändring av objektet gör lånet ogiltigt.
      for (const PlaceRef& t : target)
        if ((t.place.root == r.place.root || (!initializing && mayAlias(t.place.root, r.place.root))) &&
            !heldScalars(r.place.root, t.place.root))
          return fail(at, "stores a loan of '" + text(r.place) + "' in '" + text(t.place) +
                              "', which may be the same object (a copy would borrow the original)");
    }
    // STN-92: lånet lever efter funktionen; en senare ändring av det lånade avvisas.
    for (int id : bind(refs)) s.heldOutside[id] = target.empty() ? Place{} : target.front().place;
  }

  void initializer(const CXXCtorInitializer& init, State& s) {
    const FieldDecl* f = init.getMember();
    if (f == nullptr || init.getInit() == nullptr) return;
    if (types_.owning(f)) return owningInit(*f, init.getInit(), s);
    std::vector<PlaceRef> refs;
    if (f->getType()->isReferenceType())
      refs = places(init.getInit(), s);
    else if (types_.loanBearing(f->getType()))
      refs = values(init.getInit(), s);
    escape(refs, init.getInit(), "stores");
    // LC7 (granskning 2026-12-04): lånet lever i *this.f efter konstruktorn,
    // som vid tilldelning i kroppen (STN-92: självreferens, senare ändring).
    if (!error_ && !refs.empty()) {
      PlaceRef target;
      target.place = Place{rootOf(&fd_, Root::self), {f}};
      storeOutside({target}, refs, init.getInit(), s, true);
    }
    // STN-89: fältet får sitt tillstånd av initieraren. Konstruktionen eller
    // listan i den har redan besökts som en sats i CFG:n (före initieraren),
    // med anropets effekter: att bygga den igen här skulle se källan till en
    // flytt som redan tömd.
    if (!f->getType()->isReferenceType() && containsUnique(f->getType()))
      initFrom({rootOf(&fd_, Root::self), {f}}, init.getInit(), s);
    if (observingField(f) != nullptr) {
      Place p{rootOf(&fd_, Root::self), {f}};
      if (pointerNull(init.getInit(), s) == Null::no) setFull(p, s);
      else setEmpty(p, s);
    }
  }

  // STN-106: ett ägande fält tar sitt objekt (new: inte null), blir null, eller
  // tar över o.f i en flyttkonstruktor (std::exchange(o.f, nullptr): o.f blir
  // null). Inga lån lagras: det ägda flyttar med.
  // STN-141: resultatet av exchange(obj, v) bär obj:s tillstånd från före
  // anropet (tom/full), som swap: obj ändras av anropet, temporären inte. Inte
  // känd full (en parameter): ett krav vid ingången.
  void exchangeResult(const CallExpr* c, State& s) {
    if (c->getNumArgs() != 2 || c->isGLValue()) return;
    std::vector<Place> from = trackedPlaces(c->getArg(0), s);
    Place t = tempPlace(c);
    clearUnder(t, s);
    if (from.size() != 1 || maybeEmpty(from.front(), s)) return setEmpty(t, s);
    if (!s.full.contains(from.front())) recordRequire(from.front(), false);
    setFull(t, s);
  }

  void owningInit(const FieldDecl& f, const Expr* init, State& s) {
    Place dst{rootOf(&fd_, Root::self), {&f}};
    const Expr* c = init->IgnoreParenImpCasts();
    if (const auto* w = dyn_cast<ExprWithCleanups>(c)) c = w->getSubExpr()->IgnoreParenImpCasts();
    clearUnder(dst, s);
    if (isa<CXXNewExpr>(c)) return setFull(dst, s);
    if (const auto* call = dyn_cast<CallExpr>(c); call != nullptr && call->getNumArgs() == 2) {
      // STN-141: std::exchange har redan tömt källan; resultatets temporär
      // bär källans tillstånd från före anropet.
      if (const FunctionDecl* callee = call->getDirectCallee();
          callee != nullptr && libraryRuleImpl(ctx_.lib, callee).exchanges && ownSummary(callee) == nullptr) {
        Place t = tempPlace(call);
        bool full = !maybeEmpty(t, s);
        copyStates(dst, t, f.getType(), s);
        if (full) setFull(dst, s);
        return clearUnder(t, s);
      }
      std::vector<Place> from = trackedPlaces(call->getArg(0), s);
      if (from.size() == 1) {
        // Fältet självt är platsen (inga spårade fält under en pekare): fullt
        // om källan inte kan vara tom.
        bool full = !maybeEmpty(from.front(), s);
        copyStates(dst, from.front(), f.getType(), s);
        if (full) setFull(dst, s);
        clearUnder(from.front(), s);
        return setEmpty(from.front(), s);
      }
    }
    // `f(o.f)` med `o.f = nullptr;` först i kroppen (STN-106): fältet
    // tar över o.f:s tillstånd, och o.f är tom (inget når o.f mellan stegen).
    if (types_.owningFields().sanctioned(c)) {
      std::vector<Place> from = trackedPlaces(c, s);
      if (from.size() == 1) {
        bool full = !maybeEmpty(from.front(), s);
        copyStates(dst, from.front(), f.getType(), s);
        if (full) setFull(dst, s);
        clearUnder(from.front(), s);
        return setEmpty(from.front(), s);
      }
    }
    setEmpty(dst, s);
  }

  void block(const CFGBlock& b, State& s) {
    const Stmt* last = nullptr;
    for (const CFGElement& e : b) {
      if (auto cs = e.getAs<CFGStmt>()) {
        // STN-130: in i ett assert mitt i blocket, och ut ur det vid det
        // yttersta uttrycket (det som innehåller __assert_fail).
        std::optional<unsigned> k = assertKey(cs->getStmt()->getBeginLoc());
        if (k && last != nullptr && assertKey(last->getBeginLoc()) != k) assertEntry_[*k] = AssertEntry{s.full, s.empty, s.nonEmpty};
        changed_.clear();
        const auto* tries = tries_.dispatches(cs->getStmt());  // STN-175: före och efter satsen
        if (tries != nullptr)
          for (const CFGBlock* d : *tries) toHandler(*d, s);
        stmt(cs->getStmt(), s);
        afterStmt(cs->getStmt(), s);
        if (tries != nullptr)
          for (const CFGBlock* d : *tries) toHandler(*d, s);
        if (k && detail::findAssertFail(cs->getStmt()) != nullptr) leaveAssert(s, *k);
        last = cs->getStmt();
      } else if (auto ci = e.getAs<CFGInitializer>()) {
        initializer(*ci->getInitializer(), s);
      } else if (auto le = e.getAs<CFGLifetimeEnds>()) {
        const VarDecl* vd = le->getVarDecl();
        if (vd == nullptr) continue;
        if (checking_ && !error_) {
          std::set<const VarDecl*, SrcLess> live = last ? liveAt(last, s) : std::set<const VarDecl*, SrcLess>{};
          if (last == nullptr)
            for (const auto& [v, ids] : s) live.insert(v);
          lifetimeEnds(*vd, le->getTriggerStmt(), live, last, s);
        }
        s.erase(vd);
      }
    }
  }

  // vd går ur räckvidd vid `trigger`: inget som lever (`live`) får låna det.
  // `last`: satsen före (för fält som inte används efter den), eller nullptr.
  void lifetimeEnds(const VarDecl& vd, const Stmt* trigger, const std::set<const VarDecl*, SrcLess>& live, const Stmt* last,
                    const State& s) {
    Place dead{rootOf(&vd, Root::object), {}};
    // Temporärer som vd förlänger livstiden för dör med vd (en referens
    // bunden till en temporär, range-for:s __range).
    std::vector<Place> deadTemporaries = extendedTemporaries(vd);
    for (const VarDecl* v : live) {
      if (v == &vd) continue;
      if (auto st = s.find(v); st != s.end())
        for (int id : st->second) {
          if (ends(dead, loans_[id].place) && !deadSlot(v, id, last, s, live))
            fail(trigger, name(v) + " borrows '" + text(loans_[id].place) +
                              "', which goes out of scope while it is used later");
          // Range-for:s egna __begin/__end dör med __range.
          for (const Place& t : deadTemporaries)
            if (!(v->isImplicit() && vd.isImplicit()) && ends(t, loans_[id].place))
              fail(trigger, name(v) + " borrows " + text(loans_[id].place) + temporaryText(t) + ", which " +
                                name(&vd) + " keeps alive only until it goes out of scope, while it is used later");
        }
    }
    selfLoanOrder(vd, trigger, s);
  }

  // STN-175: in i hanterarna. Try-blockets lokala variabler förstörs före
  // hanteraren: det som lever i hanterarna får inte låna dem.
  void leaveTry(const CFGBlock& d, State& s) {
    const std::set<const VarDecl*>& found = tries_.localsOf.at(&d);
    const std::set<const VarDecl*, SrcLess> locals(found.begin(), found.end());
    if (checking_ && !error_) {
      std::set<const VarDecl*, SrcLess> live;
      for (const CFGBlock::AdjacentBlock& h : d.succs())
        if (const CFGBlock* hb = h.getReachableBlock())
          if (const Stmt* label = hb->getLabel(); label != nullptr && isa<CXXCatchStmt>(label)) {
            std::set<const VarDecl*, SrcLess> l = liveAt(label, s);
            live.insert(l.begin(), l.end());
          }
      std::erase_if(live, [&](const VarDecl* v) { return locals.contains(v); });
      for (const VarDecl* vd : locals)
        if (!error_) lifetimeEnds(*vd, tryOf(d), live, nullptr, s);
    }
    for (const VarDecl* vd : locals) s.erase(vd);
  }

  // STN-175: tillståndet vid en punkt i try-blocket d slås ihop in i d.
  void toHandler(const CFGBlock& d, const State& s) {
    auto [it, fresh] = thrown_.try_emplace(&d, s);
    if (fresh) {
      thrownChanged_ = true;
      return;
    }
    State before = it->second;
    join(it->second, s);
    if (it->second != before) thrownChanged_ = true;
  }

  // The parts of the copy's initializer, `argv`, `argv + argc` and their casts.
  bool inArgvCopy(const Stmt* st) {
    if (!argvParts_) {
      argvParts_.emplace();
      if (isMainWithArgv(fd_))
        if (auto copy = argvCopyOf(fd_)) {
          std::vector<const Stmt*> todo{(*copy)->getInit()};
          while (!todo.empty()) {
            const Stmt* x = todo.back();
            todo.pop_back();
            if (x == nullptr) continue;
            argvParts_->insert(x);
            for (const Stmt* c : x->children()) todo.push_back(c);
          }
        }
    }
    return argvParts_->contains(st);
  }
  std::optional<std::set<const Stmt*>> argvParts_;
  bool isArgvCopy(const VarDecl* vd) const {
    if (!isMainWithArgv(fd_)) return false;
    auto copy = argvCopyOf(fd_);
    return copy && *copy == vd;
  }
  std::set<const Stmt*, SrcLess> memsetParts_;  // STN-17: &x i memset över hela x (memsetWhole)
  const FunctionDecl& fd_;
  const SourceManager& sm_;
  TryPaths tries_;                              // STN-175
  std::map<const CFGBlock*, State, SrcLess> thrown_;     // STN-175: tillståndet in i try-blocket d
  bool thrownChanged_ = false;
  std::map<const Stmt*, std::set<const VarDecl*>> live_;
  // fieldLiveness.
  std::set<const VarDecl*, SrcLess> fieldVars_;
  std::map<const Stmt*, std::set<std::pair<const VarDecl*, const FieldDecl*>, SrcLess>, SrcLess> fieldLiveAfter_;
  LoanContext::Impl& ctx_;
  Summary& record_;
  KeptMode* kept_ = nullptr;  // över enheter, bara i en omkörning
  // a move from a place of unknown state into a local makes the local
  // "may be empty" instead of requiring the place non-empty at entry;
  // counts how often that was done (nullptr: off, the requirement is made).
  int* lenient_ = nullptr;
  const VarDecl* consumed_ = nullptr;  // under ett `consumes`-anrop
  mutable Types types_;  // minne (mutable: används i const-metoder)
  std::vector<Loan> loans_;
  unsigned callDepth_ = 0;  // callResult
  std::map<std::pair<const CallExpr*, const State*>, std::vector<PlaceRef>> callMemo_;  // lookups only
  std::set<std::pair<const CallExpr*, const State*>> callsInProgress_;  // lookups only
  std::set<const MaterializeTemporaryExpr*, SrcLess> tmpsInProgress_;  // heldIn
  std::map<std::tuple<Place, bool, std::vector<const FieldDecl*>>, int> loanIds_;
  bool checking_ = false;
  // En lambda som fångar med referens eller fångar this kan ändra ett
  // objekt när den anropas, utan att anropet nämner objektet. Då följs inte
  // tomheten för data() i funktionen alls.
  bool trackViews_ = true;
  std::set<const Expr*> loopConditions_;  // STN-191
  Reason error_;
  std::map<const CXXRecordDecl*, bool, SrcLess> uniqueMemo_;
};

}  // namespace

LoanRule libraryRule(const LoanSummaries& lib, const FunctionDecl* fd) { return libraryRuleImpl(lib, fd); }

// libstdc++:s iteratoromslag (vector, string, span) får gsl::Pointer av
// clang först när en behållarheader är inkluderad; samma typ ska inte bero på
// vilka headers som finns.
// the iterators and sentinels of the views in std::ranges
// (`filter_view<V, P>::_Iterator`), classes nested in the view, which point
// into the range the view goes over.
bool isStdIteratorWrapper(const CXXRecordDecl& rd) {
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd);
  if (spec != nullptr && spec->getSpecializedTemplate()->getQualifiedNameAsString() == "__gnu_cxx::__normal_iterator")
    return true;
  llvm::StringRef n = rd.getName();
  const auto* outer = dyn_cast<CXXRecordDecl>(rd.getDeclContext());
  if ((n != "_Iterator" && n != "_Sentinel") || outer == nullptr) return false;
  const auto* ns = dyn_cast<NamespaceDecl>(outer->getDeclContext()->getRedeclContext());
  return ns != nullptr && ns->getQualifiedNameAsString() == "std::ranges" && outer->getName().ends_with("_view") &&
         rd.getASTContext().getSourceManager().isInSystemHeader(rd.getLocation());
}

std::string niebloid(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr || md->getOverloadedOperator() != OO_Call || !inStd(*md)) return {};
  llvm::StringRef name = md->getParent()->getName();
  // libstdc++:s anpassningspunkter (CPO) i std::ranges, som
  // `std::ranges::__access::_Size` för std::ranges::size.
  if (const auto* ns = dyn_cast<NamespaceDecl>(md->getParent()->getDeclContext()->getRedeclContext());
      ns != nullptr && (ns->getName() == "__access" || ns->getName() == "__cust_access") && name.consume_front("_") &&
      !name.empty() && !name.starts_with("_"))
    return name.lower();
  if (!name.consume_front("__") || !name.consume_back("_fn")) return {};
  return name.str();
}

namespace {

// STN-125: lambdorna som skrivs i en funktionskropp (inte i nästlade lambdor,
// de prövas med sin egen omslutande lambda). Varje instans av en generisk
// lambdas anropsoperator.
struct LambdaOperators : RecursiveASTVisitor<LambdaOperators> {
  std::vector<std::pair<const LambdaExpr*, const CXXMethodDecl*>> found;
  bool shouldVisitTemplateInstantiations() const { return true; }
  // En initieringslistas semantiska form (där CXXDefaultInitExpr står).
  bool shouldVisitImplicitCode() const { return true; }
  bool TraverseLambdaExpr(LambdaExpr* le) {
    const CXXMethodDecl* op = le->getCallOperator();
    if (const FunctionTemplateDecl* t = op->getDescribedFunctionTemplate()) {
      for (const FunctionDecl* spec : t->specializations())
        if (const auto* m = dyn_cast<CXXMethodDecl>(spec)) found.emplace_back(le, m);
    } else {
      found.emplace_back(le, op);
    }
    // Fångsternas initierare hör till den omslutande funktionen.
    for (Expr* init : le->capture_inits())
      if (init != nullptr && !TraverseStmt(init)) return false;
    return true;
  }
  // En standardmedlemsinitierare eller ett standardargument körs där
  // det används; uttrycket är inget barn i AST:n. En gång per deklaration
  // (ett standardargument kan anropa sin egen funktion).
  std::set<const Decl*, SrcLess> defaults;
  bool TraverseCXXDefaultInitExpr(CXXDefaultInitExpr* e) {
    if (defaults.insert(e->getField()).second && e->getExpr() != nullptr) return TraverseStmt(e->getExpr());
    return true;
  }
  bool TraverseCXXDefaultArgExpr(CXXDefaultArgExpr* e) {
    if (defaults.insert(e->getParam()).second && e->getExpr() != nullptr) return TraverseStmt(e->getExpr());
    return true;
  }
  // En standardkonstruktor som inte är skriven av användaren, i egen
  // kod, granskas i anroparen (LocalCheck defaultInit): dess initierare
  // (fältens standardinitierare) körs där objektet byggs.
  bool VisitCXXConstructExpr(CXXConstructExpr* ce) {
    const CXXConstructorDecl* ctor = ce->getConstructor();
    if (ctor == nullptr || !ctor->isDefaultConstructor() || ctor->isUserProvided() ||
        ctor->getASTContext().getSourceManager().isInSystemHeader(ctor->getLocation()))
      return true;
    if (const FunctionDecl* def = nullptr; ctor->isDefined(def)) ctor = cast<CXXConstructorDecl>(def);
    if (!defaults.insert(ctor).second) return true;
    for (const CXXCtorInitializer* init : ctor->inits())
      if (init->getInit() != nullptr && !TraverseStmt(init->getInit())) return false;
    return true;
  }
  // Lokala klasser är egna funktioner (VisitFunctionDecl).
  bool TraverseCXXRecordDecl(CXXRecordDecl*) { return true; }
};

}  // namespace

Reason LoanContext::Impl::runBody(const FunctionDecl& fd, Summary& summary, KeptMode* kept, int* lenient) {
  if (fd.isTemplated() || !fd.hasBody()) return std::nullopt;
  AnalysisDeclContextManager mgr(fd.getASTContext());
  CFG::BuildOptions& opts = mgr.getCFGBuildOptions();
  opts.setAllAlwaysAdd();
  opts.AddLifetime = true;
  opts.AddInitializers = true;
  AnalysisDeclContext* ac = mgr.getContext(&fd);
  CFG* cfg = ac != nullptr ? ac->getCFG() : nullptr;
  if (cfg == nullptr) return std::string("cannot build the control-flow graph");
  prepareCfg(*cfg);
  LoanChecker checker(fd, liveAfter(*ac), *this, summary, kept, lenient);
  return checker.run(*cfg, *ac);
}

// STN-125: funktionens kod omfattar kropparna i lambdorna den skriver.
Reason LoanContext::Impl::lambdasOf(const FunctionDecl& fd) {
  if (!fd.hasBody() || fd.isTemplated()) return std::nullopt;
  LambdaOperators lambdas;
  // Konstruktorns initieringslista hör till dess kod.
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd))
    for (const CXXCtorInitializer* init : ctor->inits())
      if (init->getInit() != nullptr) lambdas.TraverseStmt(init->getInit());
  lambdas.TraverseStmt(fd.getBody());
  const SourceManager& sm = fd.getASTContext().getSourceManager();
  for (const auto& [le, op] : lambdas.found) {
    Reason r;
    if (auto it = verdicts.find(op); it != verdicts.end()) r = it->second;
    else r = run(*op);
    if (r) return "lambda at line " + std::to_string(sm.getExpansionLineNumber(le->getBeginLoc())) + ": " + *r;
  }
  return std::nullopt;
}

Reason LoanContext::Impl::run(const FunctionDecl& fd) {
  // first without requirements for moves out of places of unknown
  // state; only if that rejects the function is it run again with them.
  Summary summary;
  int lenient = 0;
  Reason verdict = runBody(fd, summary, nullptr, &lenient);
  if (verdict && lenient > 0) {
    summary = Summary();
    verdict = runBody(fd, summary, nullptr);
  }
  summaries[&fd] = summary;
  verdicts[&fd] = verdict;
  if (!verdict) {
    verdict = lambdasOf(fd);
    verdicts[&fd] = verdict;
  }
  return verdict;
}

const Summary* LoanContext::Impl::summary(const FunctionDecl& fd) {
  if (auto it = summaries.find(&fd); it != summaries.end())
    return it->second && it->second->known ? &*it->second : nullptr;
  summaries[&fd] = std::nullopt;  // pågår: rekursion får standarden
  run(fd);
  const std::optional<Summary>& s = summaries.at(&fd);
  return s && s->known ? &*s : nullptr;
}

LoanContext::LoanContext(const LoanSummaries& lib) : impl_(std::make_unique<Impl>(Impl{lib, {}, {}})) {}
LoanContext::~LoanContext() = default;

Reason LoanContext::check(const FunctionDecl& fd) {
  if (auto it = impl_->verdicts.find(&fd); it != impl_->verdicts.end()) return it->second;
  return impl_->run(fd);
}

bool LoanContext::lendsSelf(const FunctionDecl& fd) {
  if (check(fd)) return true;
  auto it = impl_->summaries.find(&fd);
  if (it == impl_->summaries.end() || !it->second || !it->second->known) return true;
  const Summary& s = *it->second;
  // Slot 0 is *this (as `selfWritten` for lambdas above).
  for (const Summary::Store& st : s.stores)
    if (st.src.slot == 0 && st.src.exclusive) return true;
  for (const Summary::Ret& r : s.returns)
    if (r.slot == 0 && r.exclusive) return true;
  return false;
}

bool LoanContext::writesSelf(const FunctionDecl& fd) {
  if (lendsSelf(fd)) return true;
  const Summary& s = *impl_->summaries.at(&fd);
  for (const auto& [slot, path] : s.writes)
    if (slot == 0) return true;
  for (const auto& [slot, path] : s.heldWrites)
    if (slot == 0) return true;
  for (const Summary::Store& st : s.stores)
    if (st.slot == 0) return true;
  return false;
}

std::set<unsigned> LoanContext::nonNullParams(const FunctionDecl& fd) const {
  std::set<unsigned> out;
  auto it = impl_->summaries.find(&fd);
  if (it == impl_->summaries.end() || !it->second) return out;
  for (const auto& [slot, path] : it->second->requiresFull)
    if (slot >= 1 && slot <= fd.getNumParams() && path.empty() && fd.getParamDecl(slot - 1)->getType()->isPointerType())
      out.insert(slot - 1);
  return out;
}

std::optional<std::vector<KeptOwnerCall>> LoanContext::checkAssumingKept(const FunctionDecl& fd) {
  Impl& im = *impl_;
  auto v = im.verdicts.find(&fd);
  if (v == im.verdicts.end() || !v->second || fd.isTemplated() || !fd.hasBody()) return std::nullopt;
  if (llvm::StringRef(*v->second).starts_with("lambda at line")) return std::nullopt;  // kroppen godkändes
  KeptMode mode;
  mode.all = true;
  Summary summary;
  if (im.runBody(fd, summary, &mode) || mode.used.empty()) return std::nullopt;
  // Bara de antaganden som behövs: ett i taget prövas bort (en funktion som
  // klarar sig utan ett antagande får inget villkor för det).
  std::set<std::pair<const Expr*, unsigned>, SrcLess> allowed;
  for (const auto& [key, call] : mode.used) allowed.insert(key);
  for (const auto& key : std::set(allowed)) {
    KeptMode fewer;
    fewer.allowed = allowed;
    fewer.allowed.erase(key);
    Summary s2;
    if (!im.runBody(fd, s2, &fewer)) {
      allowed = std::move(fewer.allowed);
      mode = std::move(fewer);
      summary = std::move(s2);
    }
  }
  if (im.lambdasOf(fd)) return std::nullopt;
  im.summaries[&fd] = summary;
  im.verdicts[&fd] = std::nullopt;
  std::vector<KeptOwnerCall> out;
  for (const auto& [key, call] : mode.used)
    if (allowed.contains(key)) out.push_back(call);
  return out;
}

std::set<unsigned> LoanContext::unrequiredParams(const FunctionDecl& fd) const {
  std::set<unsigned> out;
  auto v = impl_->verdicts.find(&fd);
  auto it = impl_->summaries.find(&fd);
  if (v == impl_->verdicts.end() || v->second || it == impl_->summaries.end() || !it->second || !it->second->known)
    return out;
  const Summary& s = *it->second;
  for (unsigned i = 0; i < fd.getNumParams(); ++i) {
    QualType t = fd.getParamDecl(i)->getType();
    if (!t->isLValueReferenceType() && !t->isPointerType()) continue;  // pointers too
    auto mentions = [&](const auto& reqs) {
      return std::ranges::any_of(reqs, [&](const auto& r) { return r.first == i + 1; });
    };
    if (!mentions(s.requiresFull) && !mentions(s.requiresAll)) out.insert(i);
  }
  return out;
}

std::set<unsigned> LoanContext::keptOwnerParams(const FunctionDecl& fd) const {
  std::set<unsigned> out;
  auto v = impl_->verdicts.find(&fd);
  auto it = impl_->summaries.find(&fd);
  if (v == impl_->verdicts.end() || v->second || it == impl_->summaries.end() || !it->second || !it->second->known)
    return out;
  for (unsigned i = 0; i < fd.getNumParams(); ++i) {
    QualType t = fd.getParamDecl(i)->getType();
    if (!t->isLValueReferenceType() || t->getPointeeType().isConstQualified()) continue;
    const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
    if (rd == nullptr || rd->getSpecializedTemplate()->getQualifiedNameAsString() != "std::unique_ptr") continue;
    // Slot i + 1 (0 = objektet); en väg under den räknas också.
    if (std::ranges::none_of(it->second->exitEmpty, [&](const auto& e) { return e.first == i + 1; })) out.insert(i);
  }
  return out;
}

std::vector<std::string> LoanContext::requirements(const FunctionDecl& fd) const {
  auto it = impl_->summaries.find(&fd);
  if (it == impl_->summaries.end() || !it->second) return {};
  const Summary& sum = *it->second;
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  auto render = [&](unsigned slot, const Path& path, bool all) -> std::pair<bool, std::string> {
    std::string text;
    QualType t;
    if (slot == 0) {
      if (md == nullptr) return {false, ""};
      text = "this";
      t = fd.getASTContext().getCanonicalTagType(md->getParent());
    } else {
      if (slot > fd.getNumParams()) return {false, ""};
      const ParmVarDecl* p = fd.getParamDecl(slot - 1);
      text = p->getName().empty() ? "parameter " + std::to_string(slot) : p->getNameAsString();
      t = p->getType().getNonReferenceType();
    }
    bool first = true;
    for (const FieldDecl* f : path) {
      if (f == nullptr) {
        text += "[*]";
        t = QualType();
      } else {
        text += (slot == 0 && first ? "->" : ".") + f->getNameAsString();
        t = f->getType();
      }
      first = false;
    }
    // En observerande pekarparameter (STN-112) är null eller inte; ett
    // pekarfält i en väg är ett ägande fält (STN-106), tomt eller inte.
    bool pointer = !t.isNull() && t.getCanonicalType()->isPointerType() && slot != 0 && path.empty() && !all;
    return {pointer, "'" + text + "'" + (all ? " (and all it holds)" : "")};
  };
  // Per slag: "non-null 'a', 'b'", "non-empty 'p'".
  std::vector<std::string> nonNull, nonEmpty;
  auto add = [&](std::pair<bool, std::string> r) {
    std::vector<std::string>& to = r.first ? nonNull : nonEmpty;
    if (!r.second.empty() && std::ranges::find(to, r.second) == to.end()) to.push_back(std::move(r.second));
  };
  for (const auto& [slot, path] : sum.requiresFull) add(render(slot, path, false));
  for (const auto& [slot, path] : sum.requiresAll) add(render(slot, path, true));
  if (!sum.requiresFullAbs.empty() || !sum.requiresAllAbs.empty())
    add({false, "places reached through reference fields"});
  std::vector<std::string> out;
  auto join = [&](const char* kind, const std::vector<std::string>& v) {
    if (v.empty()) return;
    std::string t = kind;
    for (std::size_t i = 0; i < v.size(); ++i) t += (i == 0 ? " " : ", ") + v[i];
    out.push_back(t);
  };
  join("non-null", nonNull);
  join("non-empty", nonEmpty);
  return out;
}

Reason checkLoans(const FunctionDecl& fd) {
  static const LoanSummaries lib = [] {
    auto loaded = loadLoanSummaries();
    if (!loaded) llvm::report_fatal_error(llvm::StringRef("pork: " + loaded.error()));
    return std::move(*loaded);
  }();
  LoanContext ctx(lib);
  return ctx.check(fd);
}

}  // namespace pork
