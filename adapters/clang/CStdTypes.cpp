// Silver: recognising std types and paths in the C translation.
#include "LibraryOrigin.hpp"
#include "CStdTypes.hpp"
#include "Lookup.hpp"

#include <clang/AST/ExprCXX.h>

using namespace clang;
using llvm::dyn_cast;
using llvm::isa;

namespace pork::ctranslate {

const Expr* strip(const Expr* e) {
  while (true) {
    e = e->IgnoreParens();
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) {
      e = w->getSubExpr();
    } else if (const auto* c = dyn_cast<ImplicitCastExpr>(e);
               c != nullptr && c->getCastKind() == CK_NoOp) {
      e = c->getSubExpr();
    } else {
      return e;
    }
  }
}

// std::optional<T>: specialiseringen och T, annars nullptr.
const ClassTemplateSpecializationDecl* optionalSpec(const CXXRecordDecl* rd) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::optional")
    return nullptr;
  return spec;
}
const ClassTemplateSpecializationDecl* optionalSpec(QualType t) {
  return optionalSpec(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
}
// std::expected<T, E> and std::unexpected<E>.
const ClassTemplateSpecializationDecl* namedSpec(const CXXRecordDecl* rd, llvm::StringRef name) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != name) return nullptr;
  return spec;
}
const ClassTemplateSpecializationDecl* expectedSpec(QualType t) {
  return namedSpec(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl(), "std::expected");
}
const ClassTemplateSpecializationDecl* unexpectedSpec(QualType t) {
  return namedSpec(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl(), "std::unexpected");
}
// std::unique_ptr<T> med std::default_delete<T> (SLV-57), inte T[].
const ClassTemplateSpecializationDecl* uniqueSpec(QualType t) {
  if (t.isNull()) return nullptr;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::unique_ptr") return nullptr;
  return spec;
}
// SLV-148: std::indirect<T> (any allocator; the C model has none).
const ClassTemplateSpecializationDecl* indirectSpec(QualType t) {
  if (t.isNull()) return nullptr;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::indirect") return nullptr;
  return spec;
}
// std::pair<A, B> och std::tuple<T...> (SLV-56): en C-struct med ett fält
// per element.
const ClassTemplateSpecializationDecl* tupleSpec(const CXXRecordDecl* rd) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr) return nullptr;
  std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  return n == "std::pair" || n == "std::tuple" ? spec : nullptr;
}
const ClassTemplateSpecializationDecl* tupleSpec(QualType t) {
  if (t.isNull()) return nullptr;
  return tupleSpec(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
}
std::vector<QualType> tupleElements(const ClassTemplateSpecializationDecl& spec) {
  std::vector<QualType> out;
  for (const TemplateArgument& a : spec.getTemplateArgs().asArray()) {
    if (a.getKind() == TemplateArgument::Type) out.push_back(a.getAsType());
    if (a.getKind() == TemplateArgument::Pack)
      for (const TemplateArgument& b : a.pack_elements())  // ett pack kan hålla värden (integer_sequence)
        if (b.getKind() == TemplateArgument::Type) out.push_back(b.getAsType());
  }
  return out;
}
std::string tupleField(const ClassTemplateSpecializationDecl& spec, std::size_t i) {
  if (spec.getName() == "pair") return i == 0 ? "first" : "second";
  return "e" + std::to_string(i);
}
const ClassTemplateSpecializationDecl* vectorSpec(const CXXRecordDecl* rd) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::vector")
    return nullptr;
  return spec;
}
const ClassTemplateSpecializationDecl* vectorSpec(QualType t) {
  return vectorSpec(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
}
const ClassTemplateSpecializationDecl* stdArraySpec(QualType t) {
  const auto* spec =
      dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::array") return nullptr;
  return spec;
}
// SLV-184: std::bitset<N> with 0 < N <= 4096, modelled as its N bits.
// SLV-187: std::initializer_list<T> of an arithmetic T.
const ClassTemplateSpecializationDecl* initListSpec(QualType t) {
  if (t.isNull()) return nullptr;
  const auto* spec =
      dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::initializer_list" ||
      spec->getTemplateArgs().size() != 1 || spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type ||
      !spec->getTemplateArgs()[0].getAsType()->isArithmeticType())
    return nullptr;
  return spec;
}
const ClassTemplateSpecializationDecl* bitsetSpec(QualType t) {
  const auto* spec =
      dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::bitset" ||
      spec->getTemplateArgs().size() != 1 || spec->getTemplateArgs()[0].getKind() != TemplateArgument::Integral)
    return nullptr;
  std::uint64_t n = spec->getTemplateArgs()[0].getAsIntegral().getZExtValue();
  if (n == 0 || n > 4096) return nullptr;
  return spec;
}

// SLV-185: std::valarray<T> of an arithmetic T (not bool), with the
// struct of the sequence model ({size, data}).
const ClassTemplateSpecializationDecl* valarraySpec(QualType t) {
  const auto* spec =
      dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::valarray" ||
      spec->getTemplateArgs().size() != 1 || spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return nullptr;
  QualType e = spec->getTemplateArgs()[0].getAsType();
  if (!e->isArithmeticType() || e->isBooleanType()) return nullptr;
  return spec;
}
// std::basic_string<char> (std::string): modelleras som en vektor av char.
const ClassTemplateSpecializationDecl* stringSpec(const CXXRecordDecl* rd) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr || spec->getName() != "basic_string" || !library::inStdNamespace(*spec)) return nullptr;
  const TemplateArgumentList& args = spec->getTemplateArgs();
  if (args.size() == 0 || args[0].getKind() != TemplateArgument::Type) return nullptr;
  QualType ch = args[0].getAsType();
  if (!ch->isSpecificBuiltinType(BuiltinType::Char_S) && !ch->isSpecificBuiltinType(BuiltinType::Char_U)) return nullptr;
  return spec;
}
const ClassTemplateSpecializationDecl* stringSpec(QualType t) {
  return stringSpec(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
}
// std::basic_string_view<char> (std::string_view), SLV-45.
const ClassTemplateSpecializationDecl* viewSpec(QualType t) {
  if (t.isNull()) return nullptr;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getName() != "basic_string_view" || !library::inStdNamespace(*spec)) return nullptr;
  const TemplateArgumentList& args = spec->getTemplateArgs();
  if (args.size() == 0 || args[0].getKind() != TemplateArgument::Type) return nullptr;
  QualType ch = args[0].getAsType();
  if (!ch->isSpecificBuiltinType(BuiltinType::Char_S) && !ch->isSpecificBuiltinType(BuiltinType::Char_U)) return nullptr;
  return spec;
}
// SLV-235: std::any.
bool anyType(QualType t) {
  if (t.isNull()) return false;
  const auto* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  return rd != nullptr && rd->getIdentifier() != nullptr && rd->getName() == "any" &&
         rd->getQualifiedNameAsString() == "std::any";
}
// SLV-236: std::complex<T> with T float, double or long double.
const ClassTemplateSpecializationDecl* complexSpec(QualType t) {
  if (t.isNull()) return nullptr;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getName() != "complex" || !library::inStdNamespace(*spec)) return nullptr;
  const TemplateArgumentList& args = spec->getTemplateArgs();
  if (args.size() != 1 || args[0].getKind() != TemplateArgument::Type || !args[0].getAsType()->isRealFloatingType())
    return nullptr;
  return spec;
}
// SLV-237: std::error_code.
bool errorCodeType(QualType t) {
  if (t.isNull()) return false;
  const auto* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  return rd != nullptr && rd->getIdentifier() != nullptr && rd->getName() == "error_code" &&
         rd->getQualifiedNameAsString() == "std::error_code";
}
// SLV-116: std::filesystem::path (libstdc++: std::filesystem::__cxx11::path).
const CXXRecordDecl* pathDecl(QualType t) {
  if (t.isNull()) return nullptr;
  const auto* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr || rd->getName() != "path") return nullptr;
  const std::string n = rd->getQualifiedNameAsString();
  return n == "std::filesystem::path" || n == "std::filesystem::__cxx11::path" ? rd : nullptr;
}
// Sekvens: std::vector<T> eller std::string, samma modell { size, data[N] }.
// std::deque<T> with the default allocator. Its operations that
// Silver translates (index, front, back, push and pop at either end,
// insert, erase, assign, resize, clear) have a vector's meaning on the
// sequence of elements, so it shares the model { size, data[N + G] }.
// Push and pop at the front move the elements one place.
const ClassTemplateSpecializationDecl* dequeSpec(const CXXRecordDecl* rd) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::deque") return nullptr;
  return spec;
}
const ClassTemplateSpecializationDecl* dequeSpec(QualType t) {
  return dequeSpec(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
}
// std::list<T>, the same model as a deque. Its iterators and
// references stay valid across insert and erase of other elements
// ([list.modifiers]/1), which the model does not keep: listMoves declines
// the operations that move elements while the function holds one.
const ClassTemplateSpecializationDecl* listSpec(const CXXRecordDecl* rd) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr) return nullptr;
  const std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  // std::forward_list too: its iterators keep the same validity, and its
  // own operations are a list's ([forward.list.ops]).
  return n == "std::list" || n == "std::__cxx11::list" || n == "std::forward_list" ? spec : nullptr;
}
// std::forward_list. before_begin() is the index -1 (~0ul), so that
// insert_after(p) and erase_after(p) work at p + 1 with unsigned arithmetic.
bool forwardList(QualType t) {
  const auto* spec =
      dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  return spec != nullptr && spec->getSpecializedTemplate()->getQualifiedNameAsString() == "std::forward_list";
}
const ClassTemplateSpecializationDecl* listSpec(QualType t) {
  return listSpec(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
}
// SLV-147: std::inplace_vector<T, N> with N > 0 ([inplace.vector]). It shares
// the model of a sequence, with data[min(N, PORK_CAP)]: growing past N
// writes past the array, which the prover reports wherever the model grows.
const ClassTemplateSpecializationDecl* inplaceVectorSpec(const CXXRecordDecl* rd) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::inplace_vector")
    return nullptr;
  return spec;
}
const ClassTemplateSpecializationDecl* inplaceVectorSpec(QualType t) {
  return inplaceVectorSpec(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
}
std::optional<std::uint64_t> inplaceCapacity(const ClassTemplateSpecializationDecl& spec) {
  if (inplaceVectorSpec(&spec) == nullptr) return std::nullopt;
  const TemplateArgumentList& args = spec.getTemplateArgs();
  if (args.size() != 2 || args[1].getKind() != TemplateArgument::Integral) return std::nullopt;
  const llvm::APSInt& n = args[1].getAsIntegral();
  if (n.getActiveBits() > 63) return std::nullopt;
  return n.getZExtValue();
}
const ClassTemplateSpecializationDecl* sequenceSpec(const CXXRecordDecl* rd) {
  if (const auto* v = vectorSpec(rd)) return v;
  if (const auto* iv = inplaceVectorSpec(rd)) return iv;
  if (const auto* d = dequeSpec(rd)) return d;
  if (const auto* l = listSpec(rd)) return l;
  return stringSpec(rd);
}
const ClassTemplateSpecializationDecl* sequenceSpec(QualType t) {
  return sequenceSpec(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
}
// SLV-48: __gnu_cxx::__normal_iterator<T*, C> med C en sekvens: C, annars nullptr.
// std::map, std::set, std::unordered_map, std::unordered_set (SLV-58), med
// standardjämförelse, -hash och -allokator.
const ClassTemplateSpecializationDecl* assocSpec(QualType t) {
  if (t.isNull()) return nullptr;
  const auto* spec =
      dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr) return nullptr;
  std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  if (n != "std::map" && n != "std::set" && n != "std::unordered_map" && n != "std::unordered_set" &&
      n != "std::multimap" && n != "std::multiset" && n != "std::unordered_multimap" && n != "std::unordered_multiset" &&
      !assocFlat(*spec))
    return nullptr;
  return spec;
}
// SLV-186: std::flat_map, std::flat_set and their multi forms are ordered
// associative containers ([flat.map], [flat.set]) over std::vector.
bool assocFlat(const ClassTemplateSpecializationDecl& spec) {
  const std::string n = spec.getSpecializedTemplate()->getQualifiedNameAsString();
  if (n != "std::flat_map" && n != "std::flat_set" && n != "std::flat_multimap" && n != "std::flat_multiset") return false;
  const bool isMap = n == "std::flat_map" || n == "std::flat_multimap";
  const TemplateArgumentList& a = spec.getTemplateArgs();
  for (unsigned i = isMap ? 3 : 2; i < a.size(); ++i) {
    if (a[i].getKind() != TemplateArgument::Type) return false;
    const auto* c = dyn_cast_or_null<ClassTemplateSpecializationDecl>(a[i].getAsType()->getAsCXXRecordDecl());
    if (c == nullptr || c->getSpecializedTemplate()->getQualifiedNameAsString() != "std::vector") return false;
  }
  return true;
}
bool flatImplMember(const CXXMethodDecl& md) {
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(md.getParent());
  if (spec == nullptr) return false;
  const std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  return n == "std::_Flat_map_impl" || n == "std::_Flat_set_impl";
}
bool assocOrdered(const ClassTemplateSpecializationDecl& spec) {
  if (spec.getName().starts_with("flat_")) return true;
  return spec.getName() == "map" || spec.getName() == "set" || spec.getName() == "multimap" ||
         spec.getName() == "multiset";
}
bool assocIsMap(const ClassTemplateSpecializationDecl& spec) {
  if (spec.getName() == "flat_map" || spec.getName() == "flat_multimap") return true;
  return spec.getName() == "map" || spec.getName() == "unordered_map" || spec.getName() == "multimap" ||
         spec.getName() == "unordered_multimap";
}
// multiset, multimap and their unordered forms: equal keys may repeat.
bool assocMulti(const ClassTemplateSpecializationDecl& spec) { return spec.getName().contains("multi"); }
// Iteratorer i map/set (rött-svart träd) och unordered_map/set (noder).
bool assocIterType(QualType t) {
  const auto* spec =
      dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr) return false;
  std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  return n == "std::_Rb_tree_iterator" || n == "std::_Rb_tree_const_iterator" ||
         n == "std::__detail::_Node_iterator" || n == "std::__detail::_Node_const_iterator";
}
bool reverseIterType(QualType t) {
  const auto* spec =
      dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::reverse_iterator" ||
      spec->getTemplateArgs().size() != 1 || spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return false;
  // SLV-181: also over a pointer, the iterator of a std::array, a
  // std::string_view or a C array (std::rbegin(a)).
  QualType base = spec->getTemplateArgs()[0].getAsType();
  return iterSpec(base) != nullptr || base->isPointerType();
}
const ClassTemplateSpecializationDecl* iterSpec(QualType t) {
  if (assocIterType(t))
    return dyn_cast<ClassTemplateSpecializationDecl>(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  const auto* spec =
      dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  // std::_Deque_iterator<T, Ref, Ptr>: its own specialization, whose
  // first argument is the element type (every caller only tests for null).
  if (spec != nullptr) {
    const std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    if (n == "std::_Deque_iterator" || n == "std::_List_iterator" || n == "std::_List_const_iterator" ||
        n == "std::_Fwd_list_iterator" || n == "std::_Fwd_list_const_iterator")
      return spec;
  }
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "__gnu_cxx::__normal_iterator" ||
      spec->getTemplateArgs().size() != 2 || spec->getTemplateArgs()[1].getKind() != TemplateArgument::Type)
    return nullptr;
  return sequenceSpec(spec->getTemplateArgs()[1].getAsType());
}
// Basen av ett fält genom en omvandling till en basklass (`d.bv` med bv
// i Base). C-structen är platt (allFields), så fältet är d:s eget (member()).
const Expr* withoutBaseCasts(const Expr* e) {
  for (;;) {
    const auto* c = dyn_cast<ImplicitCastExpr>(strip(e));
    if (c == nullptr || (c->getCastKind() != CK_UncheckedDerivedToBase && c->getCastKind() != CK_DerivedToBase)) return e;
    e = c->getSubExpr();
  }
}
// En väg utan index: variabel, fält, *this. Den betyder samma objekt vid varje
// utvärdering, så en iterator kan peka in i den genom ett index.
bool stablePath(const Expr* e) {
  e = strip(e);
  if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_LValueToRValue)
    e = strip(c->getSubExpr());
  if (isa<DeclRefExpr, CXXThisExpr>(e)) return true;
  if (const auto* u = dyn_cast<UnaryOperator>(e))
    return u->getOpcode() == UO_Deref && isa<CXXThisExpr>(strip(u->getSubExpr()));
  if (const auto* m = dyn_cast<MemberExpr>(e)) {
    if (!isa<FieldDecl>(m->getMemberDecl())) return false;
    if (m->isArrow()) return isa<CXXThisExpr>(strip(m->getBase()));
    return stablePath(withoutBaseCasts(m->getBase()));
  }
  return false;
}
// SLV-103: std::priority_queue<T, C, Compare>.
const ClassTemplateSpecializationDecl* priorityQueueSpec(const CXXRecordDecl* rd) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::priority_queue")
    return nullptr;
  return spec;
}
// SLV-168: std::stack<T, C> and std::queue<T, C> with C a sequence of
// T (deque by default, also vector for a stack and list for a queue).
const ClassTemplateSpecializationDecl* adaptorSpec(QualType t) {
  if (t.isNull()) return nullptr;
  const auto* spec =
      dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr) return nullptr;
  const std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  if (n != "std::stack" && n != "std::queue") return nullptr;
  const TemplateArgumentList& args = spec->getTemplateArgs();
  if (args.size() != 2 || args[1].getKind() != TemplateArgument::Type) return nullptr;
  const auto* c = sequenceSpec(args[1].getAsType());
  if (c == nullptr || stringSpec(c) != nullptr || inplaceVectorSpec(c) != nullptr) return nullptr;
  const std::string cn = c->getSpecializedTemplate()->getQualifiedNameAsString();
  if (cn == "std::forward_list" || (n == "std::queue" && cn == "std::vector")) return nullptr;
  return spec;
}
// The container a std::stack or std::queue holds its elements in; null
// for another type.
QualType adaptedContainer(QualType t) {
  const auto* spec = adaptorSpec(t);
  return spec != nullptr ? spec->getTemplateArgs()[1].getAsType().getCanonicalType() : QualType();
}
// Namnet i meddelanden: "std::vector" eller "std::string".
std::string sequenceName(const ClassTemplateSpecializationDecl& spec) {
  if (stringSpec(&spec) != nullptr) return "std::string";
  const std::string n = spec.getSpecializedTemplate()->getQualifiedNameAsString();
  if (n == "std::list" || n == "std::__cxx11::list" || n == "std::_List_iterator" || n == "std::_List_const_iterator")
    return "std::list";
  if (n == "std::forward_list" || n == "std::_Fwd_list_iterator" || n == "std::_Fwd_list_const_iterator")
    return "std::forward_list";
  if (n == "std::inplace_vector") return "std::inplace_vector";
  if (n == "std::valarray") return "std::valarray";  // SLV-185
  return n == "std::deque" || n == "std::_Deque_iterator" ? "std::deque" : "std::vector";
}

const ClassTemplateSpecializationDecl* variantSpec(const CXXRecordDecl* rd) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::variant")
    return nullptr;
  return spec;
}
const ClassTemplateSpecializationDecl* variantSpec(QualType t) {
  return variantSpec(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
}

// Medlemsnamn för meddelanden: "operator*", "operator[]", "operator bool", "size".
std::string memberName(const CXXMethodDecl& md) {
  if (const auto* cd = dyn_cast<CXXConversionDecl>(&md))
    return cd->getConversionType()->isBooleanType() ? "operator bool" : "operator " + cd->getConversionType().getAsString();
  if (md.isOverloadedOperator())
    return std::string("operator") + getOperatorSpelling(md.getOverloadedOperator());
  return md.getNameAsString();
}

QualType optionalValue(const ClassTemplateSpecializationDecl& spec) {
  return spec.getTemplateArgs()[0].getAsType();
}
// std::strong_ordering och std::weak_ordering (SLV-60): signed char i C, med
// libstdc++:s värden -1, 0, 1. Inte std::partial_ordering (unordered).
bool isOrdering(QualType t) {
  const CXXRecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr) return false;
  std::string n = rd->getQualifiedNameAsString();
  return n == "std::strong_ordering" || n == "std::weak_ordering";
}

bool isLiteralZero(QualType t) {
  const CXXRecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  return rd != nullptr && rd->getQualifiedNameAsString() == "std::__cmp_cat::__literal_zero";
}

bool isNullopt(QualType t) {
  const CXXRecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  return rd != nullptr && rd->getQualifiedNameAsString() == "std::nullopt_t";
}

// Ett uttryck som är en väg (variabel, fält, *this, eller ett element via
// this->f med f ett pekarfält (i Stone ett ägande fält, STN-106).
bool thisPointerField(const Expr* e) {
  e = strip(e);
  if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_LValueToRValue)
    e = strip(c->getSubExpr());
  const auto* m = dyn_cast<MemberExpr>(e);
  return m != nullptr && m->isArrow() && isa<CXXThisExpr>(strip(m->getBase())) && isa<FieldDecl>(m->getMemberDecl()) &&
         m->getType()->isPointerType();
}
// v[i] / *o / o-> på en väg): ett lvalue utan sidoeffekter, som kan
// utvärderas två gånger. (Stone har redan underkänt sidoeffekter i index.)
bool isPath(const Expr* e, bool arrayElements) {
  e = strip(e);
  if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_LValueToRValue)
    e = strip(c->getSubExpr());
  if (isa<DeclRefExpr, CXXThisExpr>(e)) return true;
  if (const auto* u = dyn_cast<UnaryOperator>(e))
    return u->getOpcode() == UO_Deref && (isa<CXXThisExpr>(strip(u->getSubExpr())) || thisPointerField(u->getSubExpr()));
  if (const auto* m = dyn_cast<MemberExpr>(e)) {
    if (!m->isArrow()) return isPath(withoutBaseCasts(m->getBase()), arrayElements);
    const Expr* base = strip(m->getBase());
    if (isa<CXXThisExpr>(base)) return true;
    if (thisPointerField(base)) return true;  // this->f->m, f ägande (SLV-75)
    if (const auto* c = dyn_cast<ImplicitCastExpr>(base); c != nullptr && c->getCastKind() == CK_LValueToRValue &&
                                                          isa<DeclRefExpr>(strip(c->getSubExpr())))
      return true;  // x->f, get_if-pekare
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(base);
    return oc != nullptr && oc->getOperator() == OO_Arrow && isPath(oc->getArg(0), arrayElements);
  }
  if (const auto* c = dyn_cast<CallExpr>(e)) {  // element via accessor
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(c->getDirectCallee());
    const auto* ps = md != nullptr ? dyn_cast<ClassTemplateSpecializationDecl>(md->getParent()) : nullptr;
    bool unique = ps != nullptr && ps->getSpecializedTemplate()->getQualifiedNameAsString() == "std::unique_ptr";
    // an element of a std::array, as of a std::vector: only where the
    // caller evaluates the path once (arrayElements)
    bool array = arrayElements && ps != nullptr &&
                 ps->getSpecializedTemplate()->getQualifiedNameAsString() == "std::array";
    if (md == nullptr || !objectMember(md) ||
        !(optionalSpec(md->getParent()) || sequenceSpec(md->getParent()) || unique || array))
      return false;
    std::string member = memberName(*md);
    if (unique) {  // *p, p-> (SLV-57)
      if (member != "operator*" && member != "operator->") return false;
    } else if (member != "operator*" && member != "value" && member != "operator[]" && member != "at" &&
               member != "front" && member != "back" &&
               !(member == "operator->" && optionalSpec(md->getParent()) != nullptr)) {
      return false;
    }
    const Expr* object = isa<CXXMemberCallExpr>(c) ? llvm::cast<CXXMemberCallExpr>(c)->getImplicitObjectArgument()
                                                     : c->getArg(0);
    return isPath(object, arrayElements);
  }
  return false;
}

}  // namespace pork::ctranslate
