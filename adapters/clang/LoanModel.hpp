// The loan model's data (LoanCheck): places and their roots, loans, the
// library's types, a function's summary, and the order they are kept in.
#pragma once

#include "LoanCheck.hpp"
#include "ArrayData.hpp"
#include "LibraryOrigin.hpp"
#include "TemplateArgs.hpp"
#include "LocalCheck.hpp"
#include "Lookup.hpp"
#include "OwningField.hpp"
#include <clang/Analysis/CFG.h>
#include <clang/Basic/SourceManager.h>

#include <compare>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace pork::loancheck {

using namespace clang;

// --- A stable order -----------------------------------------------------------

// Places and the containers of the loan model are ordered by position in the
// source, not by address: the order of iteration decides which loan a reason
// names, and addresses differ between runs. The address only breaks a tie
// (two implicit declarations at the same place).
inline std::strong_ordering order(SourceLocation a, SourceLocation b) { return a.getRawEncoding() <=> b.getRawEncoding(); }
inline std::strong_ordering order(unsigned a, unsigned b) { return a <=> b; }

inline std::strong_ordering order(const Decl* a, const Decl* b) {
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

inline std::strong_ordering order(const Stmt* a, const Stmt* b) {
  if (a == b) return std::strong_ordering::equal;
  if (a == nullptr || b == nullptr) return a == nullptr ? std::strong_ordering::less : std::strong_ordering::greater;
  if (auto c = order(a->getBeginLoc(), b->getBeginLoc()); c != 0) return c;
  if (auto c = order(a->getEndLoc(), b->getEndLoc()); c != 0) return c;
  if (auto c = a->getStmtClass() <=> b->getStmtClass(); c != 0) return c;
  return std::compare_three_way{}(a, b);
}

// Types by name (canonical), the address only for a tie.
inline std::strong_ordering order(const Type* a, const Type* b) {
  if (a == b) return std::strong_ordering::equal;
  if (a == nullptr || b == nullptr) return a == nullptr ? std::strong_ordering::less : std::strong_ordering::greater;
  if (auto c = QualType(a, 0).getAsString() <=> QualType(b, 0).getAsString(); c != 0) return c;
  return std::compare_three_way{}(a, b);
}

inline std::strong_ordering order(const CFGBlock* a, const CFGBlock* b) {
  if (a == b) return std::strong_ordering::equal;
  if (auto c = a->getBlockID() <=> b->getBlockID(); c != 0) return c;
  return std::compare_three_way{}(a, b);
}

inline std::strong_ordering order(const std::vector<const FieldDecl*>& a, const std::vector<const FieldDecl*>& b) {
  for (std::size_t i = 0; i < a.size() && i < b.size(); ++i)
    if (auto c = order(a[i], b[i]); c != 0) return c;
  return a.size() <=> b.size();
}

template <class A, class B>
inline std::strong_ordering order(const std::pair<A, B>& a, const std::pair<A, B>& b) {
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
// shared: the object behind every std::shared_ptr<T> of one T (`type`, the
// canonical unqualified T; nullptr: any T), as one place (STN-236).
  enum Kind : unsigned char { object, referent, self, temporary, extended, staticStorage, shared };
  Kind kind = object;
  const Decl* decl = nullptr;
  const Stmt* stmt = nullptr;
  // referent, held: det objektet utanför funktionen (parametern `decl`, eller
  // *this när `decl` är funktionen) håller i sina lånefält. Hos anroparen:
  // lånen som operanden håller (STN-93). Utanför sammanfattningar som kOutside.
  bool held = false;
  const Type* type = nullptr;  // shared: T
  std::strong_ordering operator<=>(const Root& o) const {  // a stable order (order() above)
    if (auto c = kind <=> o.kind; c != 0) return c;
    if (auto c = order(decl, o.decl); c != 0) return c;
    if (auto c = order(stmt, o.stmt); c != 0) return c;
    if (auto c = order(type, o.type); c != 0) return c;
    return held <=> o.held;
  }
  bool operator==(const Root&) const = default;
};

inline Root rootOf(const Decl* d, Root::Kind k) { return {k, d, nullptr}; }
inline Root rootOf(const Stmt* st, Root::Kind k) { return {k, nullptr, st}; }
const Root kOutside{Root::referent, nullptr, nullptr};

// Något okänt utanför funktionen: kOutside, eller det ett yttre objekt håller.
inline bool outsideUnknown(const Root& r) { return r.kind == Root::referent && (r.decl == nullptr || r.held); }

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
inline Place absolute(Place p) {
  if (p.root.held) p.root = kOutside;
  return p;
}

// Den lokala variabeln som är roten, om någon.
inline const VarDecl* rootVar(const Place& p) {
  return p.root.kind == Root::object ? dyn_cast_or_null<VarDecl>(p.root.decl) : nullptr;
}

inline bool overlap(const Place& a, const Place& b) {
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
inline bool invalidates(const Place& changed, const Place& loan) {
  if (!overlap(changed, loan)) return false;
  auto last = std::find(loan.path.rbegin(), loan.path.rend(), nullptr);
  if (last == loan.path.rend()) return false;
  std::size_t lastNull = static_cast<std::size_t>(loan.path.rend() - last) - 1;
  if (loan.extra >= kMaxExtra) return true;
  return lastNull + loan.extra >= changed.path.size() + changed.extra;
}

// Platsen dör: alla lån av den eller av något i den.
inline bool ends(const Place& dead, const Place& loan) {
  return overlap(dead, loan) && loan.path.size() >= dead.path.size();
}

// `nested`: p är ett objekt (en behållare) och resultatet dess element. Är p
// redan ägd lagring (m[0] i en vector<vector<int>>) är det en ny nivå som
// slås ihop (merged). Annars pekar p redan in i lagringen (en iterator, en
// span, en pekare) och resultatet är samma nivå (*it, it + 1, s.begin()).
inline Place opened(Place p, bool nested = true) {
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

inline void widen(Place& p) {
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

inline const CXXRecordDecl* patternOf(const CXXRecordDecl* rd) {
  if (const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(rd))
    return s->getSpecializedTemplate()->getTemplatedDecl();
  return rd;
}

inline bool inStd(const Decl& d) { return library::loanNamespace(d); }

// [template.valarray]: std::valarray owns its elements as std::vector does,
// but clang does not mark it [[gsl::Owner]].
inline bool stdValarray(const CXXRecordDecl* rd) {
  const CXXRecordDecl* p = patternOf(rd);
  return p->getName() == "valarray" && inStd(*p) &&
         p->getASTContext().getSourceManager().isInSystemHeader(p->getLocation());
}
// STN-88: std::shared_ptr owns its object as std::unique_ptr does (for the
// loan model the copies are separate owners; only reads reach the object).
// libstdc++ gives operator* and get() in its bases __shared_ptr_access and
// __shared_ptr.
inline bool stdSharedPtr(const CXXRecordDecl* rd) {
  const CXXRecordDecl* p = patternOf(rd);
  llvm::StringRef n = p->getName();
  return (n == "shared_ptr" || n == "__shared_ptr" || n == "__shared_ptr_access") && inStd(*p) &&
         p->getASTContext().getSourceManager().isInSystemHeader(p->getLocation());
}
// [flat.set], [flat.map]: the flat containers own their elements in
// containers (std::vector) of their own, but clang does not mark them
// [[gsl::Owner]]. libstdc++ declares the members in the bases _Flat_set_impl
// and _Flat_map_impl.
inline bool stdFlatContainer(const CXXRecordDecl* rd) {
  const CXXRecordDecl* p = patternOf(rd);
  llvm::StringRef n = p->getName();
  return (n == "flat_set" || n == "flat_multiset" || n == "flat_map" || n == "flat_multimap" ||
          n == "_Flat_set_impl" || n == "_Flat_map_impl") &&
         inStd(*p) && p->getASTContext().getSourceManager().isInSystemHeader(p->getLocation());
}
// STN-196, STN-197, [indirect], [polymorphic]: std::indirect and
// std::polymorphic own one object on the heap, but clang does not mark them
// [[gsl::Owner]].
inline bool stdValuelessOwner(const CXXRecordDecl* rd) {
  const CXXRecordDecl* p = patternOf(rd);
  return (p->getName() == "indirect" || p->getName() == "polymorphic") && inStd(*p) &&
         p->getASTContext().getSourceManager().isInSystemHeader(p->getLocation());
}
// [inplace.vector]: std::inplace_vector owns its elements, kept inside the
// object itself, but clang does not mark it [[gsl::Owner]].
inline bool stdInplaceVector(const CXXRecordDecl* rd) {
  const CXXRecordDecl* p = patternOf(rd);
  return p->getName() == "inplace_vector" && inStd(*p) &&
         p->getASTContext().getSourceManager().isInSystemHeader(p->getLocation());
}
// STN-241, [container.node]: a node handle owns the node of one element
// extracted from an associative or unordered container (or nothing), but
// clang does not mark it [[gsl::Owner]] (libstdc++: _Node_handle and its
// base _Node_handle_common).
inline bool stdNodeHandle(const CXXRecordDecl* rd) {
  const CXXRecordDecl* p = patternOf(rd);
  return (p->getName() == "_Node_handle" || p->getName() == "_Node_handle_common") && inStd(*p) &&
         p->getASTContext().getSourceManager().isInSystemHeader(p->getLocation());
}
inline bool isGslOwner(const CXXRecordDecl* rd) {
  return rd->hasAttr<OwnerAttr>() || patternOf(rd)->hasAttr<OwnerAttr>() || stdValarray(rd) || stdSharedPtr(rd) ||
         stdFlatContainer(rd) || stdInplaceVector(rd) || stdValuelessOwner(rd) || stdNodeHandle(rd);
}
// [flat.map.overview]: flat_map's iterator (libstdc++:
// _Flat_map_impl::_Iterator) is a position in the map, as a std::map
// iterator; clang does not mark it [[gsl::Pointer]].
inline bool stdFlatMapIterator(const CXXRecordDecl* rd) {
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
inline const Expr* flatMapElementIterator(const MemberExpr& m) {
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

inline bool isGslPointer(const CXXRecordDecl* rd) {
  return rd->hasAttr<PointerAttr>() || patternOf(rd)->hasAttr<PointerAttr>() || isStdIteratorWrapper(*rd) ||
         stdFlatMapIterator(rd);
}

inline bool stdIteratorParam(QualType t) {
  if (t->isReferenceType()) return false;
  const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || !isGslPointer(rd)) return false;
  if (!rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation())) return false;
  std::string n = rd->getQualifiedNameAsString();
  if (!n.starts_with("std::") && !n.starts_with("__gnu_cxx::")) return false;
  return !rd->lookup(&rd->getASTContext().Idents.get("iterator_category")).empty();
}

inline const ParmVarDecl* iteratorGroup(const FunctionDecl& fd, const ParmVarDecl* p) {
  if (p == nullptr || !stdIteratorParam(p->getType())) return nullptr;
  if (library::usesLibraryLoanRules(fd)) return nullptr;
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
inline const ParmVarDecl* iteratorGroup(const FunctionDecl& fd, const ParmVarDecl* p);

// Namnet på en anropad funktion i ett meddelande: en niebloid i std::ranges
// med algoritmens namn (`std::ranges::copy`, inte
// `std::ranges::__copy_fn::operator()`), som i trust-listan (STN-24).
inline std::string calleeName(const FunctionDecl* fd) {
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
         // STN-211: a stop token shares the library's stop state, no data
         // of the program ([thread.stoptoken.intro]).
         n == "std::stop_token" ||
         // STN-206, STN-210: a std::jthread points to its library-owned
         // stop state; what its thread borrows the jthread (or its vector)
         // holds as the task's loans (futureInit).
         n == "std::jthread" ||
         // STN-215: a source_location points to a constant record with
         // static storage that the compiler makes.
         n == "std::source_location" ||
         n == "std::filesystem::recursive_directory_iterator" || n == "std::filesystem::__cxx11::directory_iterator" ||
         n == "std::filesystem::__cxx11::recursive_directory_iterator" ||
         // STN-88: a weak owner borrows nothing: lock() gives a new owner
         // (or an empty one), never a reference into what it watches.
         n == "std::weak_ptr" || n == "std::__weak_ptr" ||
         // STN-238: a mutex's own list of waiters is the library's, no data
         // of the program.
         n == "std::mutex")) {
      active.erase(rd);
      return memo_[rd] = false;
    }
    // STN-190: a std::future refers to a shared state that holds the result
    // and the task's own copies ([futures.async]/3.1); it borrows only what
    // its result type does (LocalCheck allows only value types).
    // (std::__basic_future: libstdc++'s base, where wait() and valid() are.)
    bool future = (rd->getQualifiedNameAsString() == "std::future" ||
                   rd->getQualifiedNameAsString() == "std::__basic_future") &&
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

  // How many objects a value of type t may borrow from: 0, 1 or 2 (two or
  // more). A pointer, a reference, a std view or iterator borrows from one;
  // a class adds up its bases and fields; a container or an array of loan
  // values, and a type that reaches itself, may borrow from many. The loans
  // a parameter holds are one place in the model ('what p holds'), and two
  // positions there are in one object only when the type borrows from one.
  unsigned loanObjects(QualType t) {
    std::set<const CXXRecordDecl*, SrcLess> active;
    return loanObjects(t, active);
  }
  unsigned loanObjects(QualType t, std::set<const CXXRecordDecl*, SrcLess>& active) {
    t = t.getCanonicalType().getUnqualifiedType();
    if (!loanBearing(t)) return 0;
    if (t->isReferenceType() || t->isPointerType() || t->isBlockPointerType()) return 1;
    if (t->getAsArrayTypeUnsafe() != nullptr) return 2;
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return 2;
    rd = rd->getDefinition();
    if (isGslPointer(rd)) return 1;
    if (isGslOwner(rd) || storesAlternatives(rd)) return 2;
    if (!active.insert(rd).second) return 2;
    unsigned n = 0;
    for (const CXXBaseSpecifier& b : rd->bases()) n += loanObjects(b.getType(), active);
    for (const FieldDecl* f : rd->fields())
      n += owning(f) ? loanObjects(f->getType()->getPointeeType(), active) : loanObjects(f->getType(), active);
    active.erase(rd);
    return std::min(n, 2u);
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

inline bool comparison(OverloadedOperatorKind k) {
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
inline bool iteratorType(QualType t) {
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
inline bool rangeType(QualType t) {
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

inline LoanRule libraryRuleImpl(const LoanSummaries& lib, const FunctionDecl* fd) {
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
  // an execution policy (std::execution::par): a class std::execution::*_policy.
  auto policy = [](QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    return rd != nullptr && rd->getQualifiedNameAsString().find("execution::") != std::string::npos &&
           rd->getName().ends_with("_policy");
  };
  for (const ParmVarDecl* p : fd->parameters())
    q.params.push_back(policy(p->getType())                            ? Param::policy
                       : !algorithm.empty() && rangeType(p->getType()) ? Param::range
                       : element(p->getType())                         ? Param::other
                       : iteratorType(p->getType())                    ? Param::iterator
                                                                       : Param::other);
  if (!algorithm.empty()) {
    q.name = algorithm;
  } else if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && objectMember(md)) {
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
    if (q.name == "data" && !library::arrayData(*fd)) return {};
    q.qualified = trustName(*fd);
  }
  return lib.find(q).value_or(LoanRule{});
}

// Hur en skrivning ändrar en behållare: elementen behåller sina värden
// (std::unique_ptr, STN-91), eller flyttas inte alls (STN-95).
// kKeepsPositions: an insertion that ends no loan at all, not even an
// iterator's ([associative.reqmts.general]: std::set::insert). It is still a
// write: what runs beside it (a task, STN-206) or reads the size sees it.
constexpr unsigned char kKeepsPointees = 1;
constexpr unsigned char kKeepsAddresses = 2;
constexpr unsigned char kKeepsPositions = 4;

// --- Sammanfattningar av egna funktioner -------------------------------------
//
// Härledda ur kroppen. Plats 0 = objektet (*this), plats i+1 = parameter i;
// vägar är relativa platsen. För en pekarlik operand (pekare, iterator, vy,
// lambda) betyder ett inledande `[*]` det operanden pekar på. Absoluta
// platser: målet för en referensmedlem (gemensamt för alla instanser).
using Path = std::vector<const FieldDecl*>;

// A write to `key` in a summary's set of writes and its map of what they keep
// (Summary::addWrite): the first write sets the bits, each later one keeps
// only the bits both share, so a plain write before or after one that keeps
// makes the place a plain write, in either order. No bits left: no entry.
template <class Set, class Map, class Key>
void addKeptWrite(Set& writes, Map& keeps, const Key& key, unsigned char bits) {
  const bool first = writes.insert(key).second;
  auto it = keeps.find(key);
  const unsigned char now = first ? bits : it == keeps.end() ? 0 : (it->second & bits);
  if (now != 0) keeps[key] = now;
  else if (it != keeps.end()) keeps.erase(it);
}

template <class Map, class Key>
unsigned char keptBits(const Map& keeps, const Key& key) {
  auto it = keeps.find(key);
  return it == keeps.end() ? 0 : it->second;
}

struct Summary {
  bool known = false;
  std::set<std::pair<unsigned, Path>, SrcLess> writes;
  // Vad som gäller för alla skrivningar till en plats i `writes` (bitar, se
  // kKeepsPointees/kKeepsAddresses): saknas platsen här är det en vanlig
  // skrivning. Anroparen ändrar platsen på samma sätt (STN-91, STN-95).
  std::map<std::pair<unsigned, Path>, unsigned char, SrcLess> keeps;
  std::set<Place> absoluteWrites;
  // As `keeps`, for the places in `absoluteWrites` (a lambda's write to a
  // variable it captures by reference). Not exported: a summary with
  // absolute writes stays in its unit.
  std::map<Place, unsigned char> absoluteKeeps;
  // Skrivningar genom det plats `slot` håller (ett pekarfält i en parameter
  // eller *this): vägen börjar med [*], som Ret::held. Anroparen ändrar det
  // operanden håller, och aliasregeln (G3) ser skrivningen.
  std::set<std::pair<unsigned, Path>, SrcLess> heldWrites;
  // STN-236: writes in the object behind a std::shared_ptr<T> (Root::shared,
  // the path from that object), through whichever owner: the caller changes
  // the place, and the aliasing rule (G3) sees the write.
  std::set<Place> sharedWrites;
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
  // Possible losses of fullness on exceptional exits, relative to entry.
  decltype(exitEmpty) throwEmpty;
  decltype(exitEmptyAbs) throwEmptyAbs;
  bool throwOutsideEmpty = false;
  bool returnsMaybeEmpty = false;
  // STN-140: varje retur av en pekare är känd icke-null (`&x`, ...).
  bool returnsNonNull = true;
  bool operator==(const Summary&) const = default;

  // Writes go in through these, so `writes` and `keeps` (and their absolute
  // forms) change together.
  void addWrite(unsigned slot, const Path& path, unsigned char bits) {
    addKeptWrite(writes, keeps, std::pair<unsigned, Path>{slot, path}, bits);
  }
  void addAbsoluteWrite(const Place& p, unsigned char bits) { addKeptWrite(absoluteWrites, absoluteKeeps, p, bits); }
  unsigned char keepsOf(unsigned slot, const Path& path) const {
    return keptBits(keeps, std::pair<unsigned, Path>{slot, path});
  }
  unsigned char absoluteKeepsOf(const Place& p) const { return keptBits(absoluteKeeps, p); }
};

}  // namespace pork::loancheck
