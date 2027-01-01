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

// --- Places and loans --------------------------------------------------------

struct Root {
  // object: local variable/by-value parameter (decl); referent: what a parameter
  // refers/points to (decl); self: *this; temporary: dies at the end of the full
  // expression (stmt); extended: lifetime-extended temporary (stmt);
  // staticStorage: global/static/literal (decl or stmt).
// referent without decl: something outside the function, unknown what (what a pointer,
// iterator or lambda in an outer object points to).
// shared: the object behind every std::shared_ptr<T> of one T (`type`, the
// canonical unqualified T; nullptr: any T), as one place (STN-236).
  enum Kind : unsigned char { object, referent, self, temporary, extended, staticStorage, shared };
  Kind kind = object;
  const Decl* decl = nullptr;
  const Stmt* stmt = nullptr;
  // referent, held: that object outside the function (the parameter `decl`, or
  // *this when `decl` is the function) keeps in its loan fields. At the caller:
  // the loans that the operand holds (STN-93). Outside summaries as kOutside.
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

// Something unknown outside the function: kOutside, or what an outer object holds.
inline bool outsideUnknown(const Root& r) { return r.kind == Root::referent && (r.decl == nullptr || r.held); }

struct Place {
  Root root;
  std::vector<const FieldDecl*> path;  // nullptr = owned storage / unknown subobject
  // Levels of owned storage merged with the last step (the elements of m[0]
  // in a vector<vector<int>> are m[*] with extra 1; paths do not grow in
  // loops). The container is then unknown: m[0].begin() and m[1].end() are both
  // m[*]. Saturated at kMaxExtra (unknown how many).
  unsigned char extra = 0;
  // Reached through the reference variable `via`, bound to the place with path length
  // viaDepth and extra viaExtra. A reference is not rebound: everything reached
  // through the same binding starts from the same object (row.begin(), row.end() in
  // `for (auto& row : m)`). Removed when the variable is bound anew.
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

// The absolute form (for summaries): what an object holds is unknown.
inline Place absolute(Place p) {
  if (p.root.held) p.root = kOutside;
  return p;
}

// The local variable that is the root, if any.
inline const VarDecl* rootVar(const Place& p) {
  return p.root.kind == Root::object ? dyn_cast_or_null<VarDecl>(p.root.decl) : nullptr;
}

// STN-268: a member of a union of the program (a step of its own in a
// path); the members of one union share its storage.
inline bool unionMember(const FieldDecl* f) { return f != nullptr && f->getParent()->isUnion(); }
inline bool sameStorage(const FieldDecl* a, const FieldDecl* b) {
  return a == nullptr || b == nullptr || a == b ||
         (unionMember(a) && unionMember(b) && a->getParent() == b->getParent());
}

inline bool overlap(const Place& a, const Place& b) {
  if (a.root != b.root) return false;
  std::size_t n = std::min(a.path.size(), b.path.size());
  for (std::size_t i = 0; i < n; ++i)
    if (!sameStorage(a.path[i], b.path[i])) return false;
  return true;
}

constexpr unsigned char kMaxExtra = 3;

// G2: a change of `changed` invalidates the loan `loan` if the loan lies in
// owned storage under the changed place: a [*] in the loan at a depth greater than
// that of the changed place. `extra` (merged levels) stands for more [*] after
// some [*] in the path, usually the last (*v[0] is v[*] extra 1, v[0]->value is
// v[*].value extra 1, i.e. v[*][*].value). Here they are counted as deep as
// possible, so that uncertainty gives an invalidation; a saturated extra
// (kMaxExtra) can be any number.
// STN-268: a store to another member of a union, or to the union or what
// holds it, ends the lifetime of the borrowed member ([class.union]),
// whatever else the change keeps.
inline bool endsUnionMember(const Place& changed, const Place& loan) {
  if (!overlap(changed, loan)) return false;
  for (std::size_t i = 0; i < loan.path.size(); ++i) {
    if (!unionMember(loan.path[i])) continue;
    if (i >= changed.path.size()) return true;
    if (changed.path[i] != nullptr && changed.path[i] != loan.path[i]) return true;
  }
  return false;
}

inline bool invalidates(const Place& changed, const Place& loan) {
  if (!overlap(changed, loan)) return false;
  if (endsUnionMember(changed, loan)) return true;
  auto last = std::find(loan.path.rbegin(), loan.path.rend(), nullptr);
  if (last == loan.path.rend()) return false;
  std::size_t lastNull = static_cast<std::size_t>(loan.path.rend() - last) - 1;
  if (loan.extra >= kMaxExtra) return true;
  return lastNull + loan.extra >= changed.path.size() + changed.extra;
}

// The place dies: all loans of it or of anything in it.
inline bool ends(const Place& dead, const Place& loan) {
  return overlap(dead, loan) && loan.path.size() >= dead.path.size();
}

// `nested`: p is an object (a container) and the result its element. If p is
// already owned storage (m[0] in a vector<vector<int>>) it is a new level that
// is merged. Otherwise p already points into the storage (an iterator, a
// span, a pointer) and the result is the same level (*it, it + 1, s.begin()).
inline Place opened(Place p, bool nested = true) {
  if (p.path.empty() || p.path.back() != nullptr) p.path.push_back(nullptr);
  else if (nested && p.extra < kMaxExtra) ++p.extra;
  return p;
}

// Widening: a path longer than kMaxPath is cut to a prefix that ends
// with [*] and saturated extra, "somewhere in the owned storage under the prefix".
// Otherwise the path grows in a loop that descends in a recursive structure
// (`p = &p->front()` gives j.kids[*].kids[*]...) and the fixpoint is never reached. The
// shorter place overlaps everything it replaces ([*] matches all fields) and is
// invalidated by every change that overlaps (saturated extra): only more
// errors, never fewer. Only for loans: emptiness (empty/full) is not cut.
constexpr std::size_t kMaxPath = 10;

inline void widen(Place& p) {
  if (p.path.size() <= kMaxPath) return;
  p.path.resize(kMaxPath);
  p.path.back() = nullptr;
  p.extra = kMaxExtra;
}

// `slot` is the field path in the holder (the local variable) where the loan
// lies, set only where it is known (a brace list for the variable's own type,
// a store in a field). Empty = the whole object, as for everything else.
struct Loan {
  Place place;
  bool exclusive = false;
  std::vector<const FieldDecl*> slot;
};

// A place that an expression denotes or points to. `loan` >= 0 when it
// comes from a loan that a variable already holds (a copy keeps the loan).
struct PlaceRef {
  Place place;
  bool exclusive = false;
  int loan = -1;
  std::vector<const FieldDecl*> slot{};  // see Loan
};

// --- Types -------------------------------------------------------------------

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
         pork::library::systemDeclaration(*p);
}
// STN-88: std::shared_ptr owns its object as std::unique_ptr does (for the
// loan model the copies are separate owners; only reads reach the object).
// libstdc++ gives operator* and get() in its bases __shared_ptr_access and
// __shared_ptr.
inline bool stdSharedPtr(const CXXRecordDecl* rd) {
  const CXXRecordDecl* p = patternOf(rd);
  llvm::StringRef n = p->getName();
  return (n == "shared_ptr" || n == "__shared_ptr" || n == "__shared_ptr_access") && inStd(*p) &&
         pork::library::systemDeclaration(*p);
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
         inStd(*p) && pork::library::systemDeclaration(*p);
}
// STN-196, STN-197, [indirect], [polymorphic]: std::indirect and
// std::polymorphic own one object on the heap, but clang does not mark them
// [[gsl::Owner]].
inline bool stdValuelessOwner(const CXXRecordDecl* rd) {
  const CXXRecordDecl* p = patternOf(rd);
  return (p->getName() == "indirect" || p->getName() == "polymorphic") && inStd(*p) &&
         pork::library::systemDeclaration(*p);
}
// [inplace.vector]: std::inplace_vector owns its elements, kept inside the
// object itself, but clang does not mark it [[gsl::Owner]].
inline bool stdInplaceVector(const CXXRecordDecl* rd) {
  const CXXRecordDecl* p = patternOf(rd);
  return p->getName() == "inplace_vector" && inStd(*p) &&
         pork::library::systemDeclaration(*p);
}
// STN-241, [container.node]: a node handle owns the node of one element
// extracted from an associative or unordered container (or nothing), but
// clang does not mark it [[gsl::Owner]] (libstdc++: _Node_handle and its
// base _Node_handle_common).
inline bool stdNodeHandle(const CXXRecordDecl* rd) {
  const CXXRecordDecl* p = patternOf(rd);
  return (p->getName() == "_Node_handle" || p->getName() == "_Node_handle_common") && inStd(*p) &&
         pork::library::systemDeclaration(*p);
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
         inStd(*patternOf(outer)) && pork::library::systemDeclaration(*p);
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
  if (pork::library::projectDeclaration(*rd)) return false;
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

// The name of a called function in a message: a niebloid in std::ranges
// with the algorithm's name (`std::ranges::copy`, not
// `std::ranges::__copy_fn::operator()`), as in the trust list (STN-24).
inline std::string calleeName(const FunctionDecl* fd) {
  if (fd == nullptr) return "?";
  if (std::string n = niebloid(*fd); !n.empty()) return "std::ranges::" + n;
  return fd->getQualifiedNameAsString();
}

class Types {
 public:
  // Does a value of the type carry loans? References are handled separately (binding).
  // Can an object of type `outer` contain an object of type `inner`
  // (same type, fields, bases, elements in an owning container)?
  bool reaches(QualType outer, QualType inner) {
    std::set<const CXXRecordDecl*, SrcLess> active;
    return reaches(outer, inner.getCanonicalType().getUnqualifiedType(), active);
  }

  // `active`: as in loanBearing. A type that reaches itself (`struct A { B b;
  // X x; }` with `struct B { std::vector<A> as; }`) counts as false on the way
  // back to itself, and a false further down (B) can depend on a type
  // above (A) that is not decided yet. Saved, that gave a wrong answer to a later
  // question about B (or a type that reaches B) in the same function: a false Stone in
  // mayAlias. Therefore false is saved only at the top; true is always final.
  bool reaches(QualType outer, QualType inner, std::set<const CXXRecordDecl*, SrcLess>& active) {
    outer = outer.getCanonicalType().getUnqualifiedType();
    if (outer == inner) return true;
    const CXXRecordDecl* rd = outer->getAsCXXRecordDecl();
    if (const auto* a = outer->getAsArrayTypeUnsafe()) return reaches(a->getElementType(), inner, active);
    if (rd == nullptr || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    auto key = std::make_pair(rd, inner.getAsOpaquePtr());
    if (auto it = reach_.find(key); it != reach_.end()) return it->second;
    if (!active.insert(rd).second) return false;  // decided by the type above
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

  // std::variant stores its alternatives in a raw buffer (libstdc++:
  // __aligned_membuf), which the fields do not show: it carries loans if an alternative does.
  static bool storesAlternatives(const CXXRecordDecl* rd) {
    const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    return s != nullptr && s->getSpecializedTemplate()->getQualifiedNameAsString() == "std::variant";
  }

  // STN-260: the definition of a struct of C (no C++ class, no union).
  static const RecordDecl* cStruct(QualType t) {
    const RecordDecl* rd = t->getAsRecordDecl();
    if (rd == nullptr || isa<CXXRecordDecl>(rd) || rd->isUnion()) return nullptr;
    return rd->getDefinition();
  }

  bool loanBearing(QualType t) {
    std::set<const CXXRecordDecl*, SrcLess> active;
    return loanBearing(t, active);
  }

  // `active`: the types being decided in this lookup. A type
  // that reaches itself (`struct Node { std::map<std::string, Node> kids;
  // std::string_view tag; }`) counts as false on the way back to
  // itself. That is right only for the type at the top: a false further down can depend on
  // a type above that is not decided yet (map<string, Node> is decided before tag),
  // and saved, it made that answer depend on the order the types were asked in.
  // Therefore false is saved only where no type above was met on the way
  // down (cut_ stays false), at the top at the latest; true is always final.
  // Without that a type made of many copies of one class was looked at once
  // per copy, exponential in its depth.
  bool loanBearing(QualType t, std::set<const CXXRecordDecl*, SrcLess>& active) {
    t = t.getCanonicalType().getUnqualifiedType();
    if (t->isReferenceType()) return true;
    if (t->isPointerType() || t->isBlockPointerType()) return true;
    if (const auto* a = t->getAsArrayTypeUnsafe()) return loanBearing(a->getElementType(), active);
    // STN-260: a struct of C bears loans when a field does (an observing
    // pointer field). The type rules reject a graph, so the walk ends.
    if (const RecordDecl* c = cStruct(t)) {
      for (const FieldDecl* f : c->fields())
        if (loanBearing(f->getType(), active)) return true;
      return false;
    }
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (auto it = memo_.find(rd); it != memo_.end()) return it->second;
    if (!active.insert(rd).second) {  // decided by the type above
      cut_ = true;
      return false;
    }
    const bool outerCut = std::exchange(cut_, false);
    bool result = false;
    // STN-174: std::error_code and std::error_condition point to their category,
    // a static object (generic_category(), system_category()) or a custom
    // category, which LocalCheck blocks for message() and category(). The pointer
    // is no loan that the model needs to follow. The directory iterators share their
    // position (shared_ptr) and own a copy of the path; they borrow nothing from the
    // program ([fs.class.directory.iterator]).
    if (std::string n = rd->getQualifiedNameAsString();
        pork::library::systemDeclaration(*rd) &&
        (n == "std::error_code" || n == "std::error_condition" || n == "std::filesystem::directory_iterator" ||
         // STN-211: a stop token shares the library's stop state, no data
         // of the program ([thread.stoptoken.intro]).
         n == "std::stop_token" ||
         // STN-206, STN-210: a std::jthread points to its library-owned
         // stop state; what its thread borrows the jthread (or its vector)
         // holds as the task's loans (futureInit).
         n == "std::jthread" ||
         // STN-215: the compiler supplies the static record or the TS
         // name strings. Explicit TS implementation arguments are rejected.
         n == "std::source_location" || n == "std::experimental::source_location" ||
         n == "std::filesystem::recursive_directory_iterator" || n == "std::filesystem::__cxx11::directory_iterator" ||
         n == "std::filesystem::__cxx11::recursive_directory_iterator" ||
         // STN-88: a weak owner borrows nothing: lock() gives a new owner
         // (or an empty one), never a reference into what it watches.
         n == "std::weak_ptr" || n == "std::__weak_ptr" ||
         // STN-238: a mutex's own list of waiters is the library's, no data
         // of the program.
         n == "std::mutex")) {
      active.erase(rd);
      cut_ = outerCut;
      return memo_[rd] = false;
    }
    // STN-190: a std::future refers to a shared state that holds the result
    // and the task's own copies ([futures.async]/3.1); it borrows only what
    // its result type does (LocalCheck allows only value types).
    // (std::__basic_future: libstdc++'s base, where wait() and valid() are.)
    bool future = (rd->getQualifiedNameAsString() == "std::future" ||
                   rd->getQualifiedNameAsString() == "std::__basic_future") &&
                  pork::library::systemDeclaration(*rd);
    if (future) {
      if (const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(rd))
        for (QualType a : typeArguments(*s)) result = result || (!a->isVoidType() && loanBearing(a, active));
    } else if (isGslPointer(rd)) {
      result = true;
    } else if (isGslOwner(rd) || storesAlternatives(rd)) {
      // A container owns its elements; it carries loans if the elements do.
      if (const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(rd))
        for (QualType a : typeArguments(*s)) result = result || loanBearing(a, active);
    } else {
      for (const CXXBaseSpecifier& b : rd->bases()) result = result || loanBearing(b.getType(), active);
      // STN-106: an owning field carries loans only if what it owns does.
      for (const FieldDecl* f : rd->fields())
        result = result ||
                 (owning(f) ? loanBearing(f->getType()->getPointeeType(), active) : loanBearing(f->getType(), active));
    }
    active.erase(rd);
    if (result || active.empty() || !cut_) memo_[rd] = result;
    cut_ = cut_ || outerCut;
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
    if (const RecordDecl* c = cStruct(t)) {  // STN-260
      unsigned n = 0;
      for (const FieldDecl* f : c->fields()) n += loanObjects(f->getType(), active);
      return std::min(n, 2u);
    }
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

  // STN-106: an owning pointer field (RAII), like a std::unique_ptr.
  bool owning(const FieldDecl* f) { return owning_.owning(f); }
  OwningFields& owningFields() { return owning_; }

 private:
  std::map<const CXXRecordDecl*, bool, SrcLess> memo_;
  bool cut_ = false;  // loanBearing: an answer under way met a type in `active`
  std::map<std::pair<const CXXRecordDecl*, const void*>, bool> reach_;
  OwningFields owning_;
};

// --- Summaries of std (data: summaries/std.txt) ---------------------------
//
// The effect of a call is looked up in LoanSummaries (core/LoanSummaries.hpp):
// category by clang's gsl marking, name, shape of the parameters. No rule
// gives LoanEffect::standard, the cautious default (see the file header).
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

// An iterator: a std type marked [[gsl::Pointer]], or a pointer
// (std::array::iterator, int*). Selects the overload: move(first, last, d).
inline bool iteratorType(QualType t) {
  QualType n = t.getNonReferenceType();
  // C8 (review 2026-12-04): a function pointer (transform(..., fnptr))
  // is no iterator and must not select an overload row.
  if (n->isFunctionPointerType()) return false;
  if (n->isPointerType()) return true;
  const CXXRecordDecl* rd = n->getAsCXXRecordDecl();
  return rd != nullptr && isGslPointer(rd);
}

// A range as argument to a niebloid: an array or a class with
// begin() ([range.range]: ranges::begin(r)), also a view (span, string_view),
// although clang marks it [[gsl::Pointer]]. std::ranges::copy(r, out) must not
// get the row for copy(first, last, out).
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
  // C7 (review 2026-12-04): in a container's method a parameter of the
  // container's value_type is an element, not an iterator, also when the element
  // is a pointer or view (`std::set<const int*>::insert(hint, k)`).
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
  // STN-89: std::data(c), and the std::ranges access objects begin, end,
  // cbegin, cend, data and cdata, on an object of a std class run its
  // member of that name ([iterator.range], [range.access]): they change no
  // more than the member does. Only for a std class, whose member is std's
  // own code; on a class of the program's own they run its member, which
  // the default covers.
  if (std::string name = !algorithm.empty() ? algorithm : fd->getNameAsString();
      (name == "data" || (!algorithm.empty() && (name == "begin" || name == "end" || name == "cbegin" ||
                                                  name == "cend" || name == "cdata"))) &&
      fd->getNumParams() == 1) {
    QualType arg = fd->getParamDecl(0)->getType().getNonReferenceType();
    const CXXRecordDecl* rd = arg->getAsCXXRecordDecl();
    if (rd != nullptr && (rd = rd->getDefinition()) != nullptr && inStd(*rd)) {
      std::string member = name == "cbegin" || name == "cend" || name == "cdata" ? name.substr(1) : name;
      std::optional<LoanRule> found;
      for (const NamedDecl* d : lookupName(*rd, member)) {
        const auto* m = dyn_cast<CXXMethodDecl>(d);
        if (m == nullptr || m->isStatic() || m->getNumParams() != 0 || (arg.isConstQualified() && !m->isConst()))
          continue;
        LoanRule r = libraryRuleImpl(lib, m);
        if (r.origin.empty() || (r.effect != LoanEffect::reads && r.effect != LoanEffect::access)) return {};
        if (!found) found = LoanRule{.effect = r.effect, .origin = r.origin};
      }
      if (found) return *found;
    }
  }
  if (!algorithm.empty()) {
    q.name = algorithm;
  } else if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && objectMember(md)) {
    const CXXRecordDecl* rd = md->getParent();
    if (isGslPointer(rd)) q.category = LoanSummaries::Category::pointer;
    else if (isGslOwner(rd)) q.category = LoanSummaries::Category::owner;
    // STN-135: the constructor of another std class (std::ranges::subrange)
    // has a free row with a qualified name.
    else if (!isa<CXXConstructorDecl>(md)) {
      // STN-142: a method in another std class (std::back_insert_iterator::
      // operator*): only a pointer row with a qualified name.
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
    if (q.name == "data" && !library::arrayData(*fd) && !library::ownerData(*fd)) return {};
    q.qualified = trustName(*fd);
  }
  return lib.find(q).value_or(LoanRule{});
}

// How a write changes a container: the elements keep their values
// (std::unique_ptr, STN-91), or are not moved at all (STN-95).
// kKeepsPositions: an insertion that ends no loan at all, not even an
// iterator's ([associative.reqmts.general]: std::set::insert). It is still a
// write: what runs beside it (a task, STN-206) or reads the size sees it.
constexpr unsigned char kKeepsPointees = 1;
constexpr unsigned char kKeepsAddresses = 2;
constexpr unsigned char kKeepsPositions = 4;

// --- Summaries of own functions -----------------------------------------------
//
// Derived from the body. Place 0 = the object (*this), place i+1 = parameter i;
// paths are relative to the place. For a pointer-like operand (pointer, iterator, view,
// lambda) a leading `[*]` means what the operand points to. Absolute
// places: the target of a reference member (shared by all instances).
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
  // What holds for all writes to a place in `writes` (bits, see
  // kKeepsPointees/kKeepsAddresses): if the place is missing here it is a plain
  // write. The caller changes the place in the same way (STN-91, STN-95).
  std::map<std::pair<unsigned, Path>, unsigned char, SrcLess> keeps;
  std::set<Place> absoluteWrites;
  // As `keeps`, for the places in `absoluteWrites` (a lambda's write to a
  // variable it captures by reference). Not exported: a summary with
  // absolute writes stays in its unit.
  std::map<Place, unsigned char> absoluteKeeps;
  // Writes through the place `slot` holds (a pointer field in a parameter
  // or *this): the path starts with [*], like Ret::held. The caller changes what the
  // operand holds, and the aliasing rule (G3) sees the write.
  std::set<std::pair<unsigned, Path>, SrcLess> heldWrites;
  // STN-236: writes in the object behind a std::shared_ptr<T> (Root::shared,
  // the path from that object), through whichever owner: the caller changes
  // the place, and the aliasing rule (G3) sees the write.
  std::set<Place> sharedWrites;
  struct Ret {
    int slot;     // -1: `place` is absolute
    Place place;  // slot >= 0: only the path is used
    bool exclusive;
    bool held = false;  // what place `slot` holds (STN-93): the path starts with [*]
    auto operator<=>(const Ret&) const = default;
  };
  std::set<Ret> returns;
  // STN-93: loans stored in a parameter or *this (place `slot` + `path`):
  // `src` is the loan, as in `returns`.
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
  // Emptiness (STN-89), paths relative to the places as in `writes`: assumed not empty
  // at entry (exactly the place, or everything under it), may be empty, or are
  // certainly not empty afterwards; absolute places for what a reference field reaches.
  std::set<std::pair<unsigned, Path>, SrcLess> requiresFull, requiresAll, exitEmpty, exitFull;
  std::set<Place> requiresFullAbs, requiresAllAbs, exitEmptyAbs;
  bool exitOutsideEmpty = false;
  // Possible losses of fullness on exceptional exits, relative to entry.
  decltype(exitEmpty) throwEmpty;
  decltype(exitEmptyAbs) throwEmptyAbs;
  bool throwOutsideEmpty = false;
  bool returnsMaybeEmpty = false;
  // STN-140: every return of a pointer is known non-null (`&x`, ...).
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
