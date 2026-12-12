#include "CTranslate.hpp"
#include "Memset.hpp"
#include "ArrayPositions.hpp"
#include "PorkStringText.inc"
#include "FieldId.hpp"
#include "Ports.hpp"

#include "Assert.hpp"
#include "Dispatch.hpp"
#include "HintAttributes.hpp"
#include "Move.hpp"
#include "OwningField.hpp"
#include "PlainAggregate.hpp"
#include "TemplateArgs.hpp"
#include "LocalCheck.hpp"
#include "Span.hpp"
#include "StdOutput.hpp"
#include "StringLiteralArg.hpp"
#include "VectorBool.hpp"

#include <cctype>
#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMap.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/StmtCXX.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <regex>
#include <set>

using namespace clang;
using llvm::dyn_cast;
using llvm::isa;

namespace pork {

namespace {

// __int128 is a GCC and Clang extension: __extension__ keeps -Wpedantic quiet.
__extension__ typedef __int128 Int128;

using Text = std::expected<std::string, std::string>;

// Sprid fel uppåt: TRY(x, uttryck) ger std::string x eller returnerar felet.
#define PORK_CAT2(a, b) a##b
#define PORK_CAT(a, b) PORK_CAT2(a, b)
#define TRY(var, ...)                                                  \
  auto PORK_CAT(var, _r) = (__VA_ARGS__);                              \
  if (!PORK_CAT(var, _r)) return std::unexpected(PORK_CAT(var, _r).error()); \
  std::string var = std::move(*PORK_CAT(var, _r))

std::unexpected<std::string> fail(std::string why) { return std::unexpected(std::move(why)); }

std::string hash8(const std::string& s) {
  std::uint32_t h = 2166136261u;  // FNV-1a: samma namn i alla översättningsenheter
  for (unsigned char c : s) {
    h ^= c;
    h *= 16777619u;
  }
  char buf[9];
  std::snprintf(buf, sizeof buf, "%08x", h);
  return buf;
}

// "rugby::operator+" -> "rugby__operator_"
std::string ident(const std::string& s) {
  std::string out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (c == ':' && i + 1 < s.size() && s[i + 1] == ':') {
      out += "__";
      ++i;
    } else {
      out += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    }
  }
  return out;
}

std::string quoted(const std::string& s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out + "\"";
}

// PORK_INVARIANT för en typ (värde eller referens), om den har en.
const CXXMethodDecl* invariantOf(QualType t) {
  const auto* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr || rd->getDefinition() == nullptr) return nullptr;
  for (const CXXMethodDecl* m : rd->getDefinition()->methods())
    if (hasAnnotation(*m, "pork::invariant")) return m;
  return nullptr;
}

// Invarianten och allt den anropar, transitivt (kanoniska deklarationer).
// De får inte själva invarianten som villkor: det blir rekursion.
bool invariantHelper(const CXXMethodDecl& inv, const FunctionDecl& fd) {
  struct Calls : RecursiveASTVisitor<Calls> {
    std::vector<const FunctionDecl*> found;
    bool VisitCallExpr(CallExpr* c) {
      if (const FunctionDecl* f = c->getDirectCallee()) found.push_back(f);
      return true;
    }
  };
  std::set<const FunctionDecl*> seen;
  std::vector<const FunctionDecl*> todo{&inv};
  while (!todo.empty()) {
    const FunctionDecl* f = todo.back();
    todo.pop_back();
    if (!seen.insert(f->getCanonicalDecl()).second) continue;
    const FunctionDecl* def = nullptr;
    if (!f->hasBody(def)) continue;
    Calls calls;
    calls.TraverseStmt(const_cast<Stmt*>(def->getBody()));
    todo.insert(todo.end(), calls.found.begin(), calls.found.end());
  }
  return seen.contains(fd.getCanonicalDecl());
}

// SLV-98, SLV-85: fälten som programmet kan läsa. Testramen antar giltighet
// (storleksgränser, bool 0/1, enums, flyttal) bara för dem: ett antagande som
// tas bort gör mängden indata större, aldrig mindre, så ett bevis gäller
// fortfarande; det som inget läser kan inte ge ett fynd.
//
// Läst är ett fält som funktionen, något den anropar (transitivt, kroppar i
// den här TU:n), en invariant eller ett förvillkor/eftervillkor nämner
// (MemberExpr). Ett värde som når kod pork inte ser in i (en std-funktion som
// inte bara läser storlek eller väljer ut ett element, en funktion utan kropp
// här, en virtuell metod, en funktionspekare) räknas som läst helt: alla fält
// i typen och i allt den innehåller (mallargument, element, pekarmål).
// Nycklarna är fälten, inte vägarna: läses Commodity::low någonstans antas
// det överallt.
class InputReads : public RecursiveASTVisitor<InputReads> {
 public:
  explicit InputReads(const SourceManager& sm) : sm_(sm) {}
  bool shouldVisitImplicitCode() const { return true; }
  bool shouldVisitTemplateInstantiations() const { return true; }

  void function(const FunctionDecl* fd) {
    if (fd != nullptr) todo_.push_back(fd);
  }
  void type(QualType t) { invariantsOf(t); }

  std::set<const FieldDecl*> run() {
    while (!todo_.empty()) {
      const FunctionDecl* fd = todo_.back();
      todo_.pop_back();
      const FunctionDecl* def = nullptr;
      if (!fd->hasBody(def)) def = fd->getDefinition();
      if (def == nullptr || !done_.insert(def->getCanonicalDecl()).second) continue;
      if (const auto* md = dyn_cast<CXXMethodDecl>(def); md != nullptr && md->isInstance())
        invariantsOf(def->getASTContext().getCanonicalTagType(md->getParent()));
      for (const ParmVarDecl* p : def->parameters()) invariantsOf(p->getType());
      invariantsOf(def->getReturnType());
      TraverseDecl(const_cast<FunctionDecl*>(def));
    }
    return std::move(fields_);
  }

  bool VisitMemberExpr(MemberExpr* m) {
    if (const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl())) fields_.insert(f);
    return true;
  }
  bool VisitCXXDefaultArgExpr(CXXDefaultArgExpr* e) { return TraverseStmt(e->getExpr()); }
  bool VisitCXXDefaultInitExpr(CXXDefaultInitExpr* e) { return TraverseStmt(e->getExpr()); }
  bool VisitVarDecl(VarDecl* v) {
    // SLV-74: en egen destruktor körs i slutet av blocket och kan läsa fälten.
    QualType t = v->getType().getCanonicalType();
    while (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) t = a->getElementType().getCanonicalType();
    if (const auto* rd = t->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition())
      if (const CXXDestructorDecl* d = rd->getDefinition()->getDestructor(); d != nullptr && d->isUserProvided())
        function(d);
    return true;
  }

  bool VisitCallExpr(CallExpr* c) {
    const FunctionDecl* fd = c->getDirectCallee();
    std::vector<const Expr*> operands(c->arguments().begin(), c->arguments().end());
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) operands.push_back(mc->getImplicitObjectArgument());
    if (fd == nullptr) return wholeAll(operands);  // funktionspekare, beroende anrop
    if (system(*fd)) return transparent(*fd, c) ? true : wholeAll(operands);
    // En virtuell metod: vilken kropp som körs är okänt.
    if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && md->isVirtual()) return wholeAll(operands);
    const FunctionDecl* def = nullptr;
    if (!fd->hasBody(def)) return wholeAll(operands);  // en annan TU, betrodd, utan definition
    function(def);
    return true;
  }

  bool VisitCXXConstructExpr(CXXConstructExpr* c) {
    const CXXConstructorDecl* ctor = c->getConstructor();
    std::vector<const Expr*> operands(c->arguments().begin(), c->arguments().end());
    if (ctor == nullptr) return wholeAll(operands);
    if (system(*ctor)) return ctor->isCopyOrMoveConstructor() || c->getNumArgs() == 0 ? true : wholeAll(operands);
    if (ctor->isTrivial()) return true;  // en ren kopia eller ingenting
    const FunctionDecl* def = nullptr;
    if (ctor->hasBody(def) || (def = ctor->getDefinition()) != nullptr) {
      function(def);
      return true;
    }
    // En implicit kopiering som inte definierats än: varje fält kopieras med
    // sin egen konstruktor, som kan läsa.
    if (ctor->isDefaulted() && ctor->isCopyOrMoveConstructor()) return true;
    return wholeAll(operands);
  }

 private:
  bool system(const FunctionDecl& fd) const {
    return fd.isInStdNamespace() || sm_.isInSystemHeader(fd.getLocation());
  }

  // std-anrop som bara läser storleken, väljer ut ett element eller flyttar
  // en iterator: det de ger tillbaka analyseras där det används.
  bool transparent(const FunctionDecl& fd, const CallExpr* c) const {
    static const std::set<std::string> casts{"move", "forward", "as_const", "addressof", "move_if_noexcept"};
    std::string name = fd.getNameAsString();
    if (!isa<CXXMethodDecl>(&fd) && casts.contains(name)) return true;
    // Iteratorernas fria operatorer (==, !=, -, <) i __gnu_cxx och std.
    if (fd.isOverloadedOperator() && !isa<CXXMethodDecl>(&fd))
      return std::ranges::all_of(c->arguments(), [&](const Expr* a) {
        return iteratorType(a->getType()) || a->getType()->isIntegralOrEnumerationType();
      });
    const auto* md = dyn_cast<CXXMethodDecl>(&fd);
    if (md == nullptr) return false;
    const CXXRecordDecl* rd = md->getParent();
    if (rd->getNameAsString().find("iterator") != std::string::npos) return true;
    static const std::set<std::string> sequences{"vector", "basic_string", "basic_string_view", "span", "array",
                                                 "optional", "unique_ptr"};
    if (!sequences.contains(rd->getNameAsString())) return false;
    if (isa<CXXConversionDecl>(md)) return md->getReturnType()->isBooleanType();
    static const std::set<std::string> observers{
        "size",  "empty", "length", "capacity", "max_size", "operator[]", "at",   "front",     "back",
        "begin", "end",   "cbegin", "cend",     "rbegin",   "rend",       "data", "has_value", "value",
        "operator*", "operator->", "get"};
    return observers.contains(name);
  }

  static bool iteratorType(QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    return rd != nullptr && rd->getNameAsString().find("iterator") != std::string::npos;
  }

  bool wholeAll(const std::vector<const Expr*>& operands) {
    for (const Expr* e : operands) whole(e->getType());
    return true;
  }

  void whole(QualType t, unsigned depth = 0) {
    if (t.isNull() || depth > 32) return;
    t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
    if (const auto* p = t->getAs<PointerType>()) return whole(p->getPointeeType(), depth + 1);
    if (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) return whole(a->getElementType(), depth + 1);
    if (!wholeTypes_.insert(t.getTypePtr()).second) return;
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return;
    rd = rd->getDefinition();
    invariantsOf(t);
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (QualType a : typeArguments(*spec)) whole(a, depth + 1);  // a pack too: std::tuple<A, B>
    // libstdc++:s egna fält är inte porks modell; mallargumenten räcker.
    if (sm_.isInSystemHeader(rd->getLocation())) return;
    if (rd->isLambda()) {  // fångsterna läses i kroppen, som analyseras
      if (const CXXMethodDecl* op = rd->getLambdaCallOperator()) function(op);
      return;
    }
    for (const CXXBaseSpecifier& b : rd->bases()) whole(b.getType(), depth + 1);
    for (const FieldDecl* f : rd->fields()) {
      fields_.insert(f);
      whole(f->getType(), depth + 1);
    }
  }

  void invariantsOf(QualType t) {
    if (const CXXMethodDecl* inv = invariantOf(t)) function(inv);
  }

  const SourceManager& sm_;
  std::vector<const FunctionDecl*> todo_;
  std::set<const FunctionDecl*> done_;
  std::set<const Type*> wholeTypes_;
  std::set<const FieldDecl*> fields_;
};

// Gränssnittskontraktet för en virtuell metod: samma C-namn i alla TU:er
// (anroparen, kontraktsfilen, implementationernas Liskov-bevis).
std::string interfaceContractName(const CXXMethodDecl& md) {
  return "pork_ic_" + ident(displayName(md)) + "_" + hash8(usrOf(md));
}

std::string cFunctionName(const FunctionDecl& fd) {
  return "f_" + ident(displayName(fd)) + "_" + hash8(usrOf(fd));
}

const FieldDecl* asField(const ValueDecl* d) { return dyn_cast<FieldDecl>(d); }

bool isMemberwiseAssign(const CXXOperatorCallExpr& oc) {
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc.getDirectCallee());
  return md != nullptr && (md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator()) &&
         (md->isTrivial() || !md->isUserProvided());
}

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
// std::basic_string<char> (std::string): modelleras som en vektor av char.
const ClassTemplateSpecializationDecl* stringSpec(const CXXRecordDecl* rd) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr || spec->getName() != "basic_string" || !spec->isInStdNamespace()) return nullptr;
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
  if (spec == nullptr || spec->getName() != "basic_string_view" || !spec->isInStdNamespace()) return nullptr;
  const TemplateArgumentList& args = spec->getTemplateArgs();
  if (args.size() == 0 || args[0].getKind() != TemplateArgument::Type) return nullptr;
  QualType ch = args[0].getAsType();
  if (!ch->isSpecificBuiltinType(BuiltinType::Char_S) && !ch->isSpecificBuiltinType(BuiltinType::Char_U)) return nullptr;
  return spec;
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
const ClassTemplateSpecializationDecl* sequenceSpec(const CXXRecordDecl* rd) {
  if (const auto* v = vectorSpec(rd)) return v;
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
  if (n != "std::map" && n != "std::set" && n != "std::unordered_map" && n != "std::unordered_set") return nullptr;
  return spec;
}
bool assocOrdered(const ClassTemplateSpecializationDecl& spec) {
  return spec.getName() == "map" || spec.getName() == "set";
}
bool assocIsMap(const ClassTemplateSpecializationDecl& spec) {
  return spec.getName() == "map" || spec.getName() == "unordered_map";
}
// Iteratorer i map/set (rött-svart träd) och unordered_map/set (noder).
bool assocIterType(QualType t) {
  const auto* spec =
      dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr) return false;
  std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  return n == "std::_Rb_tree_iterator" || n == "std::_Rb_tree_const_iterator" ||
         n == "std::__detail::_Node_iterator" || n == "std::__detail::_Node_const_iterator";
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
// Namnet i meddelanden: "std::vector" eller "std::string".
std::string sequenceName(const ClassTemplateSpecializationDecl& spec) {
  if (stringSpec(&spec) != nullptr) return "std::string";
  const std::string n = spec.getSpecializedTemplate()->getQualifiedNameAsString();
  if (n == "std::list" || n == "std::__cxx11::list" || n == "std::_List_iterator" || n == "std::_List_const_iterator")
    return "std::list";
  if (n == "std::forward_list" || n == "std::_Fwd_list_iterator" || n == "std::_Fwd_list_const_iterator")
    return "std::forward_list";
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
bool isPath(const Expr* e) {
  e = strip(e);
  if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_LValueToRValue)
    e = strip(c->getSubExpr());
  if (isa<DeclRefExpr, CXXThisExpr>(e)) return true;
  if (const auto* u = dyn_cast<UnaryOperator>(e))
    return u->getOpcode() == UO_Deref && (isa<CXXThisExpr>(strip(u->getSubExpr())) || thisPointerField(u->getSubExpr()));
  if (const auto* m = dyn_cast<MemberExpr>(e)) {
    if (!m->isArrow()) return isPath(withoutBaseCasts(m->getBase()));
    const Expr* base = strip(m->getBase());
    if (isa<CXXThisExpr>(base)) return true;
    if (thisPointerField(base)) return true;  // this->f->m, f ägande (SLV-75)
    if (const auto* c = dyn_cast<ImplicitCastExpr>(base); c != nullptr && c->getCastKind() == CK_LValueToRValue &&
                                                          isa<DeclRefExpr>(strip(c->getSubExpr())))
      return true;  // x->f, get_if-pekare
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(base);
    return oc != nullptr && oc->getOperator() == OO_Arrow && isPath(oc->getArg(0));
  }
  if (const auto* c = dyn_cast<CallExpr>(e)) {  // element via accessor
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(c->getDirectCallee());
    const auto* ps = md != nullptr ? dyn_cast<ClassTemplateSpecializationDecl>(md->getParent()) : nullptr;
    bool unique = ps != nullptr && ps->getSpecializedTemplate()->getQualifiedNameAsString() == "std::unique_ptr";
    if (md == nullptr || !md->isInstance() ||
        !(optionalSpec(md->getParent()) || sequenceSpec(md->getParent()) || unique))
      return false;
    std::string member = memberName(*md);
    if (unique) {  // *p, p-> (SLV-57)
      if (member != "operator*" && member != "operator->") return false;
    } else if (member != "operator*" && member != "value" && member != "operator[]" && member != "at" &&
               member != "front" && member != "back") {
      return false;
    }
    const Expr* object = isa<CXXMemberCallExpr>(c) ? llvm::cast<CXXMemberCallExpr>(c)->getImplicitObjectArgument()
                                                     : c->getArg(0);
    return isPath(object);
  }
  return false;
}

class Translator {
 public:
  Translator(const FunctionDecl& fd, const TranslateOptions& options, const std::set<unsigned>& nonNullParams)
      : fd_(fd), ctx_(fd.getASTContext()), sm_(ctx_.getSourceManager()), options_(options),
        nonNullParams_(nonNullParams) {}

  // the strict weak order of a comparator bool(T, T) ([alg.sorting]):
  // the harness's two arguments a and b, a third c made as the first, and
  // the four properties for those values.
  std::string orderHarness(const std::string& harness, const std::vector<std::size_t>& starts,
                           const std::vector<std::string>& harnessArgs) {
    const auto* md = dyn_cast<CXXMethodDecl>(&fd_);
    if ((md != nullptr && md->isInstance()) || contractOf_ != nullptr || fd_.getNumParams() != 2 ||
        starts.size() != 2 || harnessArgs.size() != 2 || !fd_.getReturnType()->isBooleanType())
      return "";
    QualType a = fd_.getParamDecl(0)->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
    QualType b = fd_.getParamDecl(1)->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
    if (a != b) return "";
    auto rename = [](std::string text, const std::string& to) {
      for (std::size_t at = 0; (at = text.find("pork_a0", at)) != std::string::npos; at += to.size())
        text.replace(at, 7, to);
      return text;
    };
    std::string third = rename(harness.substr(starts[0], starts[1] - starts[0]), "pork_a2");
    auto arg = [&](int k) { return rename(harnessArgs[0], "pork_a" + std::to_string(k)); };
    auto call = [&](int x, int y) {
      std::string second = y == 1 ? harnessArgs[1] : arg(y);
      std::string first = x == 1 ? harnessArgs[1] : arg(x);
      return out_.name + "(" + first + ", " + second + ")";
    };
    std::string what = "strict weak order of '" + displayName(fd_) + "' ([alg.sorting]): ";
    std::string line = lineOf(fd_.getLocation());
    return "void pork_harness(void)\n{\n" + harness + third +  //
           "  _Bool pork_aa = " + call(0, 0) + ";\n" +
           "  _Bool pork_ab = " + call(0, 1) + ";\n  _Bool pork_ba = " + call(1, 0) + ";\n" +
           "  _Bool pork_bc = " + call(1, 2) + ";\n  _Bool pork_cb = " + call(2, 1) + ";\n" +
           "  _Bool pork_ac = " + call(0, 2) + ";\n  _Bool pork_ca = " + call(2, 0) + ";\n" + line +
           "  __CPROVER_assert(!pork_aa, " + quoted(what + "comp(a, a) is false") + ");\n" + line +
           "  __CPROVER_assert(!(pork_ab && pork_ba), " + quoted(what + "comp(a, b) and comp(b, a) are not both true") +
           ");\n" + line + "  __CPROVER_assert(!(pork_ab && pork_bc) || pork_ac, " +
           quoted(what + "comp(a, b) and comp(b, c) give comp(a, c)") + ");\n" + line +
           "  __CPROVER_assert(!(!pork_ab && !pork_ba && !pork_bc && !pork_cb) || (!pork_ac && !pork_ca), " +
           quoted(what + "incomparability is transitive") + ");\n}\n";
  }

  std::expected<CFunction, std::string> run() {
    out_.name = cFunctionName(fd_);
    if (isInterfaceContract(fd_)) {
      contractOf_ = contractedMethod(fd_);
      if (contractOf_ == nullptr) return fail("interface contract without a method");
      out_.name = interfaceContractName(*contractOf_);
      out_.contracts.emplace(out_.name, displayName(*contractOf_));  // metodens namn i meddelanden
    }

    // SLV-74: en egen destruktor översätts som en metod, om inga fält eller
    // baser kör egna destruktorer efter kroppen (det översätts inte än).
    if (const auto* d = dyn_cast<CXXDestructorDecl>(&fd_); d != nullptr && d->isUserProvided())
      if (directDestructor(ctx_.getCanonicalTagType(d->getParent())) == nullptr)
        return fail("destructor of a class whose members or bases run user-provided destructors (not translated yet)");
    // SLV-74: allt som förstör ett objekt med egen destruktor (STN-68) ska
    // anropa den i C. Lokaler i ett block gör det (stmt); temporärer och
    // uttryckliga destruktoranrop översätts inte.
    if (fd_.hasBody())
      if (std::optional<std::string> why = unsupportedDestruction(fd_.getBody())) return fail(*why);
    if (fd_.hasBody()) throwOnlyCallees(fd_.getBody());
    if (std::optional<std::string> why = sharedLifetime()) return fail(*why);

    // SLV-39: en konstruktor är en metod på ett objekt som inte är giltigt än.
    const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd_);

    // Testramen antar giltighet bara för fält som programmet kan läsa.
    InputReads collect(sm_);
    collect.function(&fd_);
    std::set<const FieldDecl*> reads = collect.run();
    reads_ = &reads;

    // Signatur.
    std::string params;
    auto add = [&](const std::string& p) { params += (params.empty() ? "" : ", ") + p; };
    std::vector<std::string> harnessArgs;
    std::string harness;
    std::string traceInputs;
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && md->isInstance()) {
      TRY(t, cType(ctx_.getCanonicalTagType(md->getParent())));
      self_ = !md->isConst() ? Self::pointer : constSelfPointer(*md) ? Self::constPointer : Self::value;
      add(t + (selfIsPointer() ? " *self" : " self"));
      harness += "  " + t + " self = " + nondet(t) + ";\n" +
                 (ctor ? "" : assumeValid(ctx_.getCanonicalTagType(md->getParent()), "self"));
      harnessArgs.push_back(selfIsPointer() ? "&self" : "self");
    }
    std::vector<std::size_t> paramHarness;  // where each parameter's part of the harness starts
    for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
      paramHarness.push_back(harness.size());
      const ParmVarDecl* p = fd_.getParamDecl(i);
      std::string name = varName(*p, i);
      QualType t = p->getType();
      if (!t->isReferenceType() && destroys(t))
        return fail("parameter '" + name + "' of type " + t.getAsString() +
                    " by value, whose destruction runs a user-provided destructor (not translated yet)");
      // SLV-50: en observerande pekare pekar på ett eget objekt med godtyckligt
      // giltigt innehåll, eller är null om funktionen inte kräver annat.
      if (t->isPointerType()) {
        TRY(pt, pointerCType(t));
        QualType pointee = t->getPointeeType();
        TRY(ot, cType(pointee.getUnqualifiedType()));
        add(pt + name);
        observing_.insert(p);
        std::string h = "pork_a" + std::to_string(i);
        harness += "  " + ot + " " + h + "__obj = " + nondet(ot) + ";\n" + assumeValid(pointee, h + "__obj") + "  " +
                   pt + h + " = &" + h + "__obj;\n";
        if (!nonNullParams_.contains(i)) harness += "  if (" + nondet("_Bool") + ") " + h + " = 0;\n";
        harnessArgs.push_back(h);
        continue;
      }
      // a closure parameter (a lambda passed to a function template)
      // has no C form here.
      if (const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl(); rd != nullptr && rd->isLambda())
        return fail("lambda closure parameter");
      bool pointer = false;
      if (const auto* ref = t->getAs<ReferenceType>()) {
        // SLV-76: källan i en egen flyttkonstruktor är en pekare, som T&.
        const auto* mc = dyn_cast<CXXConstructorDecl>(&fd_);
        if (!isa<LValueReferenceType>(ref) && !(mc != nullptr && mc->isMoveConstructor() && i == 0))
          return fail("rvalue reference parameter");
        pointer = viaPointer(t, &fd_);  // const T& blir ett värde, utom const std::string& (SLV-59)
        t = ref->getPointeeType();
      }
      TRY(ct, cType(t));
      if (pointer) pointers_.insert(p);
      add(ct + (pointer ? " *" : " ") + name);
      std::string h = "pork_a" + std::to_string(i);
      const auto* spanSpec = silverSpanSpec(t);
      const auto* view = viewSpec(t);
      if (spanSpec != nullptr || view != nullptr) {
        // En egen array med N element; size <= N eftersom spanen alltid kommer
        // från en vektor (Stone), och en vy från en sträng, en kontrollerad
        // literal eller en annan vy (SLV-45).
        QualType et = spanSpec != nullptr ? spanElement(*spanSpec) : ctx_.CharTy;
        TRY(ect, cType(et));
        // Arrayen i en omslagsstruct, så att den kan komma från en
        // nondet-funktion (en funktion kan inte returnera en array).
        std::string wrap = "struct pork_arr_" + mangled(ect) + "_" + bound();
        out_.decls.emplace_back(wrap, wrap + " {\n  " + ect + " v[" + arrayCap() + "];\n};\n");
        std::string d = h + "__data";
        std::string k = "pork_k" + std::to_string(++loops_);
        std::string inner = assumeValid(et, d + ".v[" + k + "]");
        harness += "  " + wrap + " " + d + " = " + nondet(wrap) + ";\n";
        if (!inner.empty())
          harness += "  for (unsigned long " + k + " = 0; " + k + " < " + bound() + "; ++" + k + ") {\n" + inner + "  }\n";
        std::optional<uint64_t> extent = spanSpec != nullptr ? spanExtent(*spanSpec) : std::nullopt;
        // SLV-125: a span whose elements the body never reads has any size.
        bool anySize = spanSpec != nullptr && !extent && sizeOnly(*p);
        harness += "  " + ct + " " + h + " = " + nondet(ct) + ";\n  " + h + ".data = " + d + ".v;\n";
        if (!anySize) {
          harness += "  __CPROVER_assume(" + h + ".size " +
                     (extent ? "== " + std::to_string(*extent) + "ul" : "<= " + inputBound()) + ");\n";
        } else {
          // An object has at most PTRDIFF_MAX bytes. The data is an
          // object of that size, which the provers keep symbolic (an array
          // in a struct would be flattened), so a step may also write in a
          // part far from the start. The fuzzer runs the program: it keeps
          // the array of the model and looks for findings among sizes up to it.
          harness += "  __CPROVER_assume(" + h + ".size <= 9223372036854775807ul / sizeof(" + ect + "));\n";
          out_.decls.emplace_back("proto:malloc", "void *malloc(unsigned long);\n");
          harness += "#ifdef PORK_FUZZ_H\n  __CPROVER_assume(" + h + ".size <= " + bound() + ");\n#else\n  " + h +
                     ".data = (" + ect + " *)malloc(" + h + ".size * sizeof(" + ect + "));\n  __CPROVER_assume(" + h +
                     ".data != 0);\n#endif\n";
          out_.assumptions.insert("std::span size <= PTRDIFF_MAX / element size");
        }
        // SLV-67: en span med fast storlek har exakt N element (inget antagande);
        // en dynamisk span redovisas som span, inte vektor.
        if (!extent && !anySize) {
          out_.assumptions.insert(std::string(view != nullptr ? "std::string_view" : "std::span") + " size <= " +
                                  std::to_string(options_.vectorBound));
          out_.bounded = true;
          otherBound_ = true;
        }
        harnessArgs.push_back(h);
        continue;
      }
      harness += "  " + ct + " " + h + " = " + nondet(ct) + ";\n" + assumeValid(t, h);
      if (options_.counterexample && (t->isIntegralOrEnumerationType() || t->isRealFloatingType())) {
        std::string label = p->getNameAsString();
        if (label.empty()) label = "argument " + std::to_string(i + 1);
        traceInputs += "  __CPROVER_input(" + quoted(label) + ", " + h + ");\n";
      }
      harnessArgs.push_back((pointer ? "&" : "") + h);
    }
    reads_ = nullptr;
    if (params.empty()) params = "void";

    // `const T&` (Stone: pekar in i *this eller en const&-parameter) returneras
    // som värde: inget kan ändra objektet medan anroparen använder resultatet.
    std::string ret = "void";
    if (!fd_.getReturnType()->isVoidType()) {
      TRY(r, returnCType());
      ret = r;
    }

    // Kropp: inledande PORK_PRE/PORK_POST och assert (förvillkor, som GNAT:s
    // pragma Precondition först i en kropp), sedan resten.
    struct Cond {
      std::string line, text, what;
    };
    std::vector<Cond> pre;
    const std::string shownName = contractOf_ ? displayName(*contractOf_) : displayName(fd_);
    const std::string precondition = "precondition of '" + shownName + "'";
    std::vector<const LambdaExpr*> posts;
    std::vector<const Expr*> unchanged;  // PORK_UNCHANGED (SLV-49)
    std::string rest;
    // Testramen är klar; gränser efter det gäller kropp och kontrakt.
    out_.harnessBounded = inputBounds_ > 0;
    const unsigned harnessBounds = inputBounds_;
    const auto* body = dyn_cast_or_null<CompoundStmt>(fd_.getBody());
    if (body == nullptr) return fail("function body is not a block");
    auto it = body->body_begin();
    for (; it != body->body_end(); ++it) {
      if (const Expr* cond = preCondition(*it)) {
        inContract_ = true;
        auto c = expr(cond);
        inContract_ = false;
        if (!c) return std::unexpected(c.error());
        pre.push_back({lineOf(cond->getBeginLoc()), *c, precondition});
      } else if (auto a = assertMacro(*it, sm_, ctx_.getLangOpts())) {
        inContract_ = true;
        auto c = expr(a->condition);
        inContract_ = false;
        if (!c) return std::unexpected(c.error());
        pre.push_back({lineOf((*it)->getBeginLoc()), *c, precondition + ": assert(" + a->text + ")"});
      } else if (disabledAssert(*it, sm_, ctx_.getLangOpts())) {
        // assert med NDEBUG: inget förvillkor, men inledningen fortsätter.
      } else if (const LambdaExpr* post = postCondition(*it)) {
        posts.push_back(post);
      } else if (const Expr* value = unchangedValue(*it)) {
        unchanged.push_back(value);
      } else if (flowRequirement(*it) != nullptr) {
        // Bronze-krav (BRZ-1): inget att översätta.
      } else {
        break;
      }
    }

    // Typinvarianter: förvillkor för parametrar och *this, eftervillkor för
    // T&-parametrar, *this i en icke-const-metod och resultatet. De antas och
    // kontrolleras före PORK_PRE/PORK_POST: ett kontrakt som anropar en metod på
    // objektet förutsätter invarianten, och metoden kontrollerar den vid inträdet.
    std::vector<Cond> invPost;
    std::size_t invariantsAt = 0;  // invarianterna först i `pre`, i parameterordning
    auto invariant = [&](QualType t, const std::string& value, bool before, bool after) {
      const CXXMethodDecl* inv = invariantOf(t);
      if (inv == nullptr || invariantHelper(*inv, fd_)) return;
      out_.contractCallees.insert(usrOf(*inv));
      std::string call = cFunctionName(*inv) + "(" + (constSelfPointer(*inv) ? "&(" + value + ")" : value) + ")";
      std::string type = inv->getParent()->getQualifiedNameAsString();
      if (before)
        pre.insert(pre.begin() + static_cast<std::ptrdiff_t>(invariantsAt++),
                   {lineOf(fd_.getLocation()), call, "invariant of '" + type + "' on entry to '" + displayName(fd_) + "'"});
      if (after) invPost.push_back({"", call, "invariant of '" + type + "' on exit from '" + displayName(fd_) + "'"});
    };
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && md->isInstance())
      // SLV-93: en destruktor avslutar objektets livstid: invarianten gäller
      // vid ingången men behöver inte återställas.
      invariant(ctx_.getCanonicalTagType(md->getParent()), selfIsPointer() ? "*self" : "self", ctor == nullptr,
                self_ == Self::pointer && !isa<CXXDestructorDecl>(fd_));
    for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
      const ParmVarDecl* p = fd_.getParamDecl(i);
      bool pointer = pointers_.contains(p);
      invariant(p->getType(), (pointer ? "*" : "") + varName(*p, i), true,
                pointer && !p->getType()->getPointeeType().isConstant(ctx_));
    }
    if (!fd_.getReturnType()->isVoidType() && !fd_.getReturnType()->isReferenceType() &&
        !fd_.getReturnType()->isPointerType())
      invariant(fd_.getReturnType(), "pork_result", false, true);

    // En override (eller en definierad virtuell metod) ärver gränssnittets
    // förvillkor: antas i beviset, kontrolleras vid direkta anrop.
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && md->isVirtual() && contractOf_ == nullptr) {
      std::vector<const CXXMethodDecl*> todo{md};
      std::set<const CXXMethodDecl*> seen;
      while (!todo.empty()) {
        const CXXMethodDecl* u = todo.back();
        todo.pop_back();
        if (!seen.insert(u).second) continue;
        todo.insert(todo.end(), u->begin_overridden_methods(), u->end_overridden_methods());
        TRY(it, cType(ctx_.getCanonicalTagType(u->getParent())));
        std::string macro = interfaceContractName(*u) + "__inh";
        out_.inherits[macro] = usrOf(*u);
        std::string call = macro + "(" + (u->isConst() ? "((" + it + "){0})" : "&(" + it + "){0}");
        for (unsigned i = 0; i < fd_.getNumParams(); ++i) call += ", " + varName(*fd_.getParamDecl(i), i);
        pre.push_back({lineOf(fd_.getLocation()), call + ")", "precondition of the contract of '" + displayName(*u) + "'"});
      }
    }

    // PORK_OLD(e) i eftervillkoren (SLV-51): e sparas när förvillkoren
    // antagits, som PORK_UNCHANGED; i eftervillkoret står kopian. I
    // kontraktsversionen sparas e före de nya värdena.
    std::string old;
    std::string savedOlds;
    {
      std::vector<const CallExpr*> found;
      std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
        if (s == nullptr) return;
        if (const auto* c = dyn_cast<CallExpr>(s); c != nullptr && oldValue(c) != nullptr) {
          found.push_back(c);
          return;
        }
        for (const Stmt* k : s->children()) walk(k);
      };
      for (const LambdaExpr* le : posts) walk(postConditionExpr(*le));
      if (!found.empty() && contractOf_ != nullptr) return fail("PORK_OLD in an interface contract (not translated yet)");
      for (const CallExpr* c : found) {
        const Expr* e = oldValue(c);
        TRY(ct, cType(e->getType()));
        inContract_ = true;
        auto v = expr(e);
        inContract_ = false;
        if (!v) return std::unexpected(v.error());
        std::string name = "pork_oldv" + std::to_string(olds_.size());
        olds_[c] = name;
        savedOlds += ct + " " + name + " = " + *v + ";\n";
      }
      old += savedOlds;
    }
    // Eftervillkoret i funktionen: värdeparametrar är ingångsvärdena (kopior
    // tas först), T& och *this slutvärdena; kontrolleras vid varje return.
    if (!posts.empty()) {
      for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
        const ParmVarDecl* p = fd_.getParamDecl(i);
        if (pointers_.contains(p) || p->getName().empty()) continue;
        std::string copy = "pork_old_" + varName(*p, i);
        if (p->getType()->isPointerType()) {  // SLV-50: pekarvärdet vid ingången
          TRY(pt, pointerCType(p->getType()));
          old += pt + copy + " = " + varName(*p, i) + ";\n";
          overrides_[p] = copy;
          continue;
        }
        TRY(ct, cType(p->getType().getNonReferenceType()));
        old += ct + " " + copy + " = " + varName(*p, i) + ";\n";
        overrides_[p] = copy;
      }
      TRY(check, postText(posts, "pork_result"));
      postCheck_ = "__CPROVER_assert(" + check + ", " + quoted("postcondition of '" + displayName(fd_) + "'") + ");";
      overrides_.clear();
    }
    // PORK_UNCHANGED (SLV-49): värdet sparas när förvillkoren antagits och
    // jämförs vid varje return. Kontraktsversionen sparar det före de nya
    // värdena och antar likheten efter.
    struct Kept {
      std::string type, name, text, what;
    };
    std::vector<Kept> kept;
    for (const Expr* e : unchanged) {
      TRY(ct, cType(e->getType()));
      inContract_ = true;
      auto v = expr(e);
      inContract_ = false;
      if (!v) return std::unexpected(v.error());
      std::string name = "pork_unchanged" + std::to_string(kept.size());
      kept.push_back({ct, name, *v, "unchanged value of '" + displayName(fd_) + "': " + sourceText(*e)});
      old += ct + " " + name + " = " + *v + ";\n";
    }
    std::string keptChecks;
    for (const Kept& k : kept)
      keptChecks += (keptChecks.empty() ? "" : "\n") + std::string("__CPROVER_assert((") + k.text + ") == " + k.name +
                    ", " + quoted(k.what) + ");";
    if (!keptChecks.empty()) postCheck_ = keptChecks + (postCheck_.empty() ? "" : "\n" + postCheck_);
    std::string invChecks;
    for (const Cond& c : invPost)
      invChecks += (invChecks.empty() ? "" : "\n") + std::string("__CPROVER_assert(") + c.text + ", " + quoted(c.what) + ");";
    if (!invChecks.empty()) postCheck_ = invChecks + (postCheck_.empty() ? "" : "\n" + postCheck_);
    if (ctor != nullptr) {
      TRY(inits, ctorInits(*ctor));
      rest += inits;
    }
    scopes_.emplace_back();  // SLV-74: funktionskroppens lokaler
    for (; it != body->body_end(); ++it) {
      directChild_ = withoutHints(*it);
      TRY(s, stmt(*it));
      rest += reached(*it) + s;
    }
    rest += destroyFrom(0);  // slutet av en void-funktion (efter return: död C)
    scopes_.pop_back();
    if (!postCheck_.empty() && fd_.getReturnType()->isVoidType())
      rest += lineOf(body->getRBracLoc()) + postCheck_ + "\n";  // slutet av en void-funktion
    rest = old + rest;
    postCheck_.clear();
    for (const std::string& m : issuedMarks_) {
      std::size_t n = 0;
      for (const std::string* text : {&lambdaDefs_, &rest})
        for (std::size_t at = text->find(m); at != std::string::npos; at = text->find(m, at + 1)) ++n;
      if (n != 1)
        return fail("a side effect inside an expression would be evaluated " + std::to_string(n) +
                    " times in the translation (not translated yet)");
    }

    std::string where = lineOf(fd_.getLocation());
    auto define = [&](const std::string& name, bool assume) {
      std::string text = where + ret + " " + name + "(" + params + ")\n{\n";
      for (const Cond& c : pre)
        text += c.line + (assume ? "__CPROVER_assume(" + c.text + ");\n"
                                 : "__CPROVER_assert(" + c.text + ", " + quoted(c.what) + ");\n");
      // SLV-133: a precondition that Silver tries for a tip.
      if (assume) text += "#ifdef PORK_TRY_PRE\n__CPROVER_assume(PORK_TRY_PRE);\n#endif\n";
      for (const auto& [name, decl] : shadows_) text += decl;
      return text + rest + "}\n";
    };
    out_.prototype = ret + " " + out_.name + "(" + params + ");\n";
    // SLV-125: the precondition as a predicate, for loops that have it as
    // their invariant. Both the definition and the contract carry it.
    std::string holds;
    if (!posts.empty() && contractOf_ == nullptr && !isa<CXXMethodDecl>(fd_)) {
      std::string all;
      for (const Cond& c : pre) all += (all.empty() ? "" : " && ") + std::string("(") + c.text + ")";
      std::string guard = "PORK_HOLDS_" + out_.name;
      holds = "#ifndef " + guard + "\n#define " + guard + "\n_Bool " + out_.name + "__holds(" + params + ")\n{\n  return " +
              (all.empty() ? "1" : all) + ";\n}\n#endif\n";
      // Declared with the prototype: a loop calls it before the definition
      // or contract (ESBMC refuses an implicit declaration).
      out_.prototype += "_Bool " + out_.name + "__holds(" + params + ");\n";
    }
    out_.definition = lambdaDefs_ + holds + define(out_.name, false);

    // Kontraktsversionen (modulärt bevis): förvillkoret kontrolleras, sedan
    // godtyckliga nya värden för T&-parametrar och *this, och ett godtyckligt
    // resultat; allt antas giltigt (Silver-funktioner ger giltiga värden) och
    // uppfylla eftervillkoret.
    if (!posts.empty() || !kept.empty() || contractOf_ != nullptr) {
      std::string c = where + ret + " " + out_.name + "(" + params + ")\n{\n";
      for (const Cond& p : pre) c += p.line + "__CPROVER_assert(" + p.text + ", " + quoted(p.what) + ");\n";
      for (unsigned i : nonNullParams_)
        c += "  __CPROVER_assert(" + varName(*fd_.getParamDecl(i), i) + " != 0, " +
             quoted("non-null '" + fd_.getParamDecl(i)->getNameAsString() + "' of '" + displayName(fd_) + "'") + ");\n";
      for (const Kept& k : kept) c += "  " + k.type + " " + k.name + " = " + k.text + ";\n";
      c += savedOlds;
      // *this och T&: nya värden; const& till en objekttyp: det dess
      // kontextreferenser pekar på (även en const-metod kan skriva genom dem).
      if (self_ != Self::none) {
        TRY(h, havocInto(ctx_.getCanonicalTagType(llvm::cast<CXXMethodDecl>(fd_).getParent()),
                         selfIsPointer() ? "(*self)" : "self", self_ == Self::pointer));
        c += h;
      }
      for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
        const ParmVarDecl* p = fd_.getParamDecl(i);
        // the elements of a std::span<T> parameter get new values, as
        // the object behind a T&: the function may have written them.
        if (const auto* ss = silverSpanSpec(p->getType().getNonReferenceType()); ss != nullptr && writableSpan(*ss)) {
          TRY(h, havocSpan(*ss, pointers_.contains(p) ? "(*" + varName(*p, i) + ")" : varName(*p, i)));
          c += h;
          continue;
        }
        // SLV-50: objektet bakom en T* som inte är null får nya värden.
        if (p->getType()->isPointerType()) {
          QualType pointee = p->getType()->getPointeeType();
          if (pointee.isConstQualified()) continue;
          std::string n = varName(*p, i);
          TRY(h, havocInto(pointee, "(*" + n + ")", true));
          if (!h.empty()) c += "  if (" + n + " != 0) {\n" + h + "  }\n";
          continue;
        }
        if (!p->getType()->isReferenceType()) continue;
        bool pointer = pointers_.contains(p);
        bool writable = !p->getType()->getPointeeType().isConstant(ctx_);  // const std::string& är en pekare (SLV-59)
        TRY(h, havocInto(p->getType().getNonReferenceType(), pointer ? "(*" + varName(*p, i) + ")" : varName(*p, i),
                         writable));
        c += h;
      }
      if (!fd_.getReturnType()->isVoidType()) {
        c += "  " + ret + " pork_result = " + nondet(ret) + ";\n";  // aldrig oinitierat (nondet)
        if (!fd_.getReturnType()->isPointerType())
          c += assumeValid(fd_.getReturnType().getNonReferenceType(), "pork_result");
      }
      for (const Cond& p : invPost) c += "  __CPROVER_assume(" + p.text + ");\n";
      for (const Kept& k : kept) c += "  __CPROVER_assume((" + k.text + ") == " + k.name + ");\n";
      if (!posts.empty()) {
        TRY(post, postText(posts, "pork_result"));
        c += "  __CPROVER_assume(" + post + ");\n";
      }
      c += fd_.getReturnType()->isVoidType() ? "}\n" : "  return pork_result;\n}\n";
      out_.contract = holds + c;
    }

    // Gränssnittskontrakt: villkoren som egna funktioner, för Liskov-bevisen.
    // Parametrarna är som i kontraktet; i eftervillkoret är värde- och
    // const&-parametrar ingångsvärdena, T& slutvärdena (anroparen skickar så).
    if (contractOf_ != nullptr) {
      std::string all;
      for (const Cond& c : pre) all += (all.empty() ? "" : " && ") + std::string("(") + c.text + ")";
      std::string preFn = "_Bool " + out_.name + "__pre(" + params + ")";
      std::string postParams = fd_.getReturnType()->isVoidType() ? params : ret + " pork_result, " + params;
      std::string postFn = "_Bool " + out_.name + "__post(" + postParams + ")";
      std::string postCond = "1";
      if (!posts.empty()) {
        TRY(pc, postText(posts, "pork_result"));
        postCond = pc;
      }
      out_.predicates = preFn + "\n{\n  return " + (all.empty() ? "1" : all) + ";\n}\n" + postFn + "\n{\n  return " +
                        postCond + ";\n}\n";
    }

    std::string args;
    for (const auto& a : harnessArgs) args += (args.empty() ? "" : ", ") + a;
    // Liskov: metoden (och det den överskuggar) mot gränssnittskontraktet.
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && md->isVirtual() && contractOf_ == nullptr) {
      std::vector<const CXXMethodDecl*> todo{md};
      std::set<const CXXMethodDecl*> seen;
      while (!todo.empty()) {
        const CXXMethodDecl* u = todo.back();
        todo.pop_back();
        if (!seen.insert(u).second) continue;
        todo.insert(todo.end(), u->begin_overridden_methods(), u->end_overridden_methods());
        TRY(it, cType(ctx_.getCanonicalTagType(u->getParent())));
        std::string ic = interfaceContractName(*u);
        std::string selfArg = u->isConst() ? "pork_if" : "&pork_if";
        std::string rest;
        for (std::size_t k = 1; k < harnessArgs.size(); ++k) rest += ", " + harnessArgs[k];
        std::string text = "void pork_harness(void)\n{\n" + harness + "  " + it + " pork_if = {0};\n  __CPROVER_assume(" +
                           ic + "__pre(" + selfArg + rest + "));\n";
        std::string post;
        if (fd_.getReturnType()->isVoidType()) {
          text += "  " + out_.name + "(" + args + ");\n";
          post = ic + "__post(" + selfArg + rest + ")";
        } else {
          text += "  " + ret + " pork_lr = " + out_.name + "(" + args + ");\n";
          post = ic + "__post(pork_lr, " + selfArg + rest + ")";
        }
        text += lineOf(fd_.getLocation()) + "  __CPROVER_assert(" + post + ", " +
                quoted("postcondition of the contract of '" + displayName(*u) + "'") + ");\n}\n";
        out_.lsp[usrOf(*u)] = text;
      }
    }
    out_.order = orderHarness(harness, paramHarness, harnessArgs);
    out_.bodyBounded = inputBounds_ > harnessBounds;
    out_.entry = define(out_.name + "__entry", true) + "void pork_harness(void)\n{\n" + harness +
                 traceInputs + "  " + out_.name + "__entry(" + args + ");\n}\n";
    buildOracle(harness, harnessArgs, ret);
    // the bounds first, and the larger ones for the second proof.
    {
      const unsigned wide = 2 * options_.vectorBound, wideCap = wide + options_.vectorGrowth;
      out_.decls.insert(out_.decls.begin(),
                        {"pork_bounds", "#ifndef PORK_BOUND\n#define PORK_BOUND " + std::to_string(options_.vectorBound) +
                                            "ul\n#endif\n#ifndef PORK_CAP\n#define PORK_CAP " +
                                            std::to_string(capacity()) + "ul\n#endif\n#ifndef PORK_LIM\n#ifdef PORK_VECTOR_B\n"
                                            "#define PORK_LIM 9223372036854775807ul\n#else\n#define PORK_LIM PORK_CAP\n"
                                            "#endif\n#endif\n"});
      out_.vectorB = modelBFits();
      out_.divisors = divisorParams();
      out_.boundedB = otherBound_;
      if (out_.bounded || out_.harnessBounded || out_.bodyBounded) {
        out_.wideBound = wide;
        out_.sizeBound = options_.vectorBound;
        out_.widePrefix = "#define PORK_BOUND " + std::to_string(wide) + "ul\n#define PORK_CAP " +
                          std::to_string(wideCap) + "ul\n" + std::string(kRoundsMarker) +
                          std::to_string(std::max(options_.unwind, wideCap) + 1) + " */\n";
      }
    }
    // Självtestet behövs inte när de enda förvillkoren är ärvda (kärnan avgör
    // om kontraktet finns: CFunction::inheritsOnly).
    out_.inheritsOnly = std::ranges::all_of(pre, [](const Cond& c) { return c.text.find("__inh(") != std::string::npos; });
    if (!pre.empty()) {
      std::string sat = where + "void " + out_.name + "__sat(" + params + ")\n{\n";
      for (const Cond& c : pre) sat += c.line + "__CPROVER_assume(" + c.text + ");\n";
      sat += where + "__CPROVER_assert(0, " + quoted(kSatisfiableMarker) + ");\n}\n";
      out_.satisfiable = sat + "void pork_harness(void)\n{\n" + harness + "  " + out_.name + "__sat(" + args + ");\n}\n";
    }
    return out_;
  }

 private:
  // constPointer: *this i en const-metod på en klass som innehåller en
  // std::string (SLV-59), en pekare som inte skriver.
  enum class Self { none, value, pointer, constPointer };
  bool selfIsPointer() const { return self_ == Self::pointer || self_ == Self::constPointer; }

  // --- Beroendeoraklet (--flow-oracle) -----------------------------------------
  // Två körningar av samma funktion i ett program: körning b:s indata heter
  // pork_b<i> (och pork_bself) i stället för pork_a<i> (self). Löven namnges
  // som platserna i --flow (FlowBuild.cpp): parameternamn, "this",
  // "f@Klass" för fält, "[*]" för element.

  static std::string forAll(const std::string& k, const std::string& limit, const std::string& cond) {
    return "({ _Bool pork_ok = 1; for (unsigned long " + k + " = 0; " + k + " < " + limit + "; ++" + k + ") if (!(" +
           cond + ")) pork_ok = 0; pork_ok; })";
  }

  // Lika värde i hela värdet. compare: bara det som finns (k < size).
  std::optional<std::string> sameValue(QualType t, const std::string& a, const std::string& b, bool compare) {
    t = t.getCanonicalType().getUnqualifiedType();
    if (const auto* at = ownedArray(t)) {
      std::string k = "pork_q" + std::to_string(++loops_);
      auto v = sameValue(at->getElementType(), a + ".v[" + k + "]", b + ".v[" + k + "]", compare);
      if (!v) return std::nullopt;
      return forAll(k, llvm::toString(at->getSize(), 10, false) + "ul", *v);
    }
    if (const auto* bt = t->getAs<BuiltinType>()) {
      // Indata (compare == false) hålls lika bit för bit: kod som läser bitarna
      // (memcpy, std::bit_cast, STN-39) skiljer +0.0 från -0.0 och NaN med
      // olika bitar, som `==` räknar som samma värde. Utdata jämförs som värden.
      if (bt->isFloatingPoint() && !compare) {
        out_.decls.emplace_back("proto:pork_memcmp", "int memcmp(const void *, const void *, unsigned long);\n");
        return "(memcmp(&(" + a + "), &(" + b + "), sizeof(" + a + ")) == 0)";
      }
      if (bt->isFloatingPoint()) return "(" + a + " == " + b + " || (" + a + " != " + a + " && " + b + " != " + b + "))";
      return "(" + a + " == " + b + ")";
    }
    if (t->isEnumeralType()) return "(" + a + " == " + b + ")";
    const auto* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return std::nullopt;
    if (const auto* spec = optionalSpec(rd)) {
      auto v = sameValue(optionalValue(*spec), a + ".v", b + ".v", compare);
      if (!v) return std::nullopt;
      return "(" + a + ".has == " + b + ".has && (!" + a + ".has || " + *v + "))";
    }
    if (const auto* spec = variantSpec(t)) {
      std::vector<QualType> alts = variantAlternatives(*spec);
      std::string out = "(" + a + ".index == " + b + ".index";
      for (std::size_t k = 0; k < alts.size(); ++k) {
        std::string u = ".u.a" + std::to_string(k);
        auto v = sameValue(alts[k], a + u, b + u, compare);
        if (!v) return std::nullopt;
        out += " && (" + a + ".index != " + std::to_string(k) + "ul || " + *v + ")";
      }
      return out + ")";
    }
    if (const auto* spec = sequenceSpec(rd)) {
      std::string k = "pork_q" + std::to_string(++loops_);
      auto v = sameValue(optionalValue(*spec), a + ".data[" + k + "]", b + ".data[" + k + "]", compare);
      if (!v) return std::nullopt;
      return "(" + a + ".size == " + b + ".size && " + forAll(k, compare ? a + ".size" : bound(), *v) + ")";
    }
    if (sm_.isInSystemHeader(rd->getLocation())) return std::nullopt;
    std::string out = "1";
    for (const FieldDecl* f : allFields(*rd->getDefinition())) {
      if (f->getType()->isReferenceType()) return std::nullopt;
      auto v = sameValue(f->getType(), a + "." + f->getNameAsString(), b + "." + f->getNameAsString(), compare);
      if (!v) return std::nullopt;
      out += " && " + *v;
    }
    return "(" + out + ")";
  }

  // Löven i ett värde: fält och element för sig, så att oraklet kan låta
  // just den delen variera.
  bool oracleLeaves(QualType t, const std::string& path, const std::string& a, const std::string& b, bool output,
                    std::vector<OracleLeaf>& out) {
    t = t.getCanonicalType().getUnqualifiedType();
    // SLV-44: elementen i en ägd array heter `a[*]`, som i en sekvens (flödets namn).
    if (const ConstantArrayType* at = ownedArray(t)) {
      std::vector<OracleLeaf> inner;
      std::string k = "pork_q" + std::to_string(++loops_);
      if (!oracleLeaves(at->getElementType(), path + "[*]", a + ".v[" + k + "]", b + ".v[" + k + "]", output, inner))
        return false;
      std::string n = llvm::toString(at->getSize(), 10, false) + "ul";
      for (OracleLeaf& l : inner) out.push_back({l.path, forAll(k, n, l.assume), forAll(k, n, l.compare), output});
      return true;
    }
    const auto* rd = t->getAsCXXRecordDecl();
    if (rd != nullptr && rd->hasDefinition() && optionalSpec(rd) == nullptr && variantSpec(t) == nullptr) {
      if (const auto* spec = sequenceSpec(rd)) {
        out.push_back({path, "(" + a + ".size == " + b + ".size)", "(" + a + ".size == " + b + ".size)", output});
        std::vector<OracleLeaf> inner;
        std::string k = "pork_q" + std::to_string(++loops_);
        if (!oracleLeaves(optionalValue(*spec), path + "[*]", a + ".data[" + k + "]", b + ".data[" + k + "]", output,
                          inner))
          return false;
        for (OracleLeaf& l : inner)
          out.push_back({l.path, forAll(k, bound(), l.assume), forAll(k, a + ".size", l.compare), output});
        return true;
      }
      if (sm_.isInSystemHeader(rd->getLocation())) return false;
      for (const FieldDecl* f : allFields(*rd->getDefinition())) {
        if (f->getType()->isReferenceType()) return false;
        std::string name = f->getNameAsString();
        if (!oracleLeaves(f->getType(), path + "." + flowFieldId(*f),
                          a + "." + name, b + "." + name, output, out))
          return false;
      }
      return true;
    }
    auto assume = sameValue(t, a, b, false);
    auto compare = sameValue(t, a, b, true);
    if (!assume || !compare) return false;
    out.push_back({path, *assume, *compare, output});
    return true;
  }

  static std::string renamedForB(const std::string& text) {
    static const std::regex selfName(R"(\bself\b)");
    static const std::regex inputName(R"(\bpork_a(\d))");
    return std::regex_replace(std::regex_replace(text, selfName, "pork_bself"), inputName, "pork_b$1");
  }

  void buildOracle(const std::string& harness, const std::vector<std::string>& harnessArgs, const std::string& ret) {
    if (harness.find("pork_r") != std::string::npos) {  // kontextobjekt (egna lokaler i harnessen)
      out_.oracleWhy = "context reference";
      return;
    }
    FlowOracleHarness h;
    std::size_t arg = 0;
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && md->isInstance()) {
      if (isa<CXXConstructorDecl>(md)) {
        out_.oracleWhy = "constructor";
        return;
      }
      if (!oracleLeaves(ctx_.getCanonicalTagType(md->getParent()), "this", "self", "pork_bself", !md->isConst(),
                        h.leaves)) {
        out_.oracleWhy = "type of *this";
        return;
      }
      ++arg;
    }
    for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
      const ParmVarDecl* p = fd_.getParamDecl(i);
      std::string path = p->getName().empty() ? "#param" + std::to_string(i) : p->getNameAsString();
      QualType t = p->getType();
      bool output = t->isReferenceType() && !t->getPointeeType().isConstant(ctx_);
      std::string a = "pork_a" + std::to_string(i), b = "pork_b" + std::to_string(i);
      const auto* oracleSpan = silverSpanSpec(t.getNonReferenceType());
      if (oracleSpan != nullptr && writableSpan(*oracleSpan)) {  // an output the oracle does not compare yet
        out_.oracleWhy = "writable std::span '" + path + "'";
        return;
      }
      if (oracleSpan != nullptr || viewSpec(t) != nullptr) {
        std::string k = "pork_q" + std::to_string(++loops_);
        auto v = sameValue(oracleSpan != nullptr ? spanElement(*oracleSpan) : ctx_.CharTy, a + ".data[" + k + "]",
                           b + ".data[" + k + "]", false);
        if (!v) {
          out_.oracleWhy = "type of '" + path + "'";
          return;
        }
        std::string same = "(" + a + ".size == " + b + ".size && " + forAll(k, bound(), *v) + ")";
        h.leaves.push_back({path, same, same, false});
        continue;
      }
      if (!oracleLeaves(t.getNonReferenceType(), path, a, b, output, h.leaves)) {
        out_.oracleWhy = "type of '" + path + "'";
        return;
      }
    }
    (void)arg;
    if (!fd_.getReturnType()->isVoidType()) {
      std::vector<OracleLeaf> r;
      if (!oracleLeaves(fd_.getReturnType().getNonReferenceType(), "return", "pork_ra", "pork_rb", true, r)) {
        out_.oracleWhy = "return type";
        return;
      }
      h.leaves.insert(h.leaves.end(), r.begin(), r.end());
    }
    std::string args, argsB;
    for (const auto& x : harnessArgs) {
      args += (args.empty() ? "" : ", ") + x;
      argsB += (argsB.empty() ? "" : ", ") + renamedForB(x);
    }
    h.setup = harness + renamedForB(harness);
    std::string call = out_.name + "__entry(";
    if (ret == "void")
      h.run = "  " + call + args + ");\n  " + call + argsB + ");\n";
    else
      h.run = "  " + ret + " pork_ra = " + call + args + ");\n  " + ret + " pork_rb = " + call + argsB + ");\n";
    out_.oracle = std::move(h);
  }

  // --- Typer ---------------------------------------------------------------

  Text cType(QualType t) {
    t = t.getCanonicalType().getUnqualifiedType();
    if (const auto* bt = t->getAs<BuiltinType>()) {
      switch (bt->getKind()) {
        case BuiltinType::Bool: return "_Bool";
        case BuiltinType::Char_S:
        case BuiltinType::Char_U: return "char";
        case BuiltinType::SChar: return "signed char";
        case BuiltinType::UChar: return "unsigned char";
        case BuiltinType::Short: return "short";
        case BuiltinType::UShort: return "unsigned short";
        case BuiltinType::Int: return "int";
        case BuiltinType::UInt: return "unsigned int";
        case BuiltinType::Long: return "long";
        case BuiltinType::ULong: return "unsigned long";
        case BuiltinType::LongLong: return "long long";
        case BuiltinType::ULongLong: return "unsigned long long";
        case BuiltinType::Float: return "float";
        case BuiltinType::Double: return "double";
        case BuiltinType::LongDouble: return "long double";
        // SLV-65: teckentyperna är heltalstyper med målets bredd och tecken
        // ([basic.fundamental]); i C den heltalstyp som har samma. Befordran
        // ([conv.prom]) blir då densamma som i C.
        case BuiltinType::Char8:
        case BuiltinType::Char16:
        case BuiltinType::Char32:
        case BuiltinType::WChar_S:
        case BuiltinType::WChar_U: {
          uint64_t bits = ctx_.getTypeSize(t);
          bool isSigned = t->isSignedIntegerType();
          for (const auto& [name, width, sign] :
               {std::tuple{"unsigned char", ctx_.getTypeSize(ctx_.UnsignedCharTy), false},
                std::tuple{"signed char", ctx_.getTypeSize(ctx_.SignedCharTy), true},
                std::tuple{"unsigned short", ctx_.getTypeSize(ctx_.UnsignedShortTy), false},
                std::tuple{"short", ctx_.getTypeSize(ctx_.ShortTy), true},
                std::tuple{"unsigned int", ctx_.getTypeSize(ctx_.UnsignedIntTy), false},
                std::tuple{"int", ctx_.getTypeSize(ctx_.IntTy), true}})
            if (width == bits && sign == isSigned) return std::string(name);
          break;
        }
        default: break;
      }
      return fail("type " + t.getAsString() + " is not supported");
    }
    if (const auto* at = ownedArray(t)) return arrayStruct(*at);
    if (stdArraySpec(t) != nullptr) return fail("type " + t.getAsString() + " is not supported");  // N == 0
    const TagDecl* tag = t->getAsTagDecl();
    if (const auto* ed = dyn_cast_or_null<EnumDecl>(tag)) return cType(ed->getIntegerType());
    if (isOrdering(t)) return std::string("signed char");  // SLV-60
    if (const auto* rd = dyn_cast_or_null<CXXRecordDecl>(tag)) return record(*rd);
    return fail("type " + t.getAsString() + " is not supported");
  }

  // En ägd array T[N], eller std::array<T, N> med N > 0 (samma C-struct).
  const ConstantArrayType* ownedArray(QualType t) const {
    t = t.getNonReferenceType().getCanonicalType();
    if (const auto* at = ctx_.getAsConstantArrayType(t)) return at;
    const auto* spec = stdArraySpec(t);
    if (spec == nullptr || spec->getTemplateArgs().size() != 2) return nullptr;
    const TemplateArgument& n = spec->getTemplateArgs()[1];
    if (n.getKind() != TemplateArgument::Integral) return nullptr;  // N == 0: SLV-79
    QualType arr = ctx_.getConstantArrayType(spec->getTemplateArgs()[0].getAsType(),
                                             llvm::APInt(64, n.getAsIntegral().getZExtValue()), nullptr,
                                             ArraySizeModifier::Normal, 0);
    return ctx_.getAsConstantArrayType(arr);
  }

  // Index i i en ägd array med N element: `({ T pork_ix = i; assert(0 <= pork_ix < N); pork_ix; })`.
  // Är i en variabel eller en konstant skrivs kontrollen på i själv,
  // `(assert((unsigned long long)(i) < N), (i))`: en analysator som snävar in
  // värdet efter kontrollen (Frama-C Eva) snävar då in variabeln, inte en
  // temporär. Samma villkor: ett negativt i blir stort.
  Text checkedIndex(const Expr* idx, const llvm::APInt& size, const std::string& message, const std::string& thrown = "") {
    TRY(i, expr(idx));
    TRY(it, cType(idx->getType()));
    std::string n = llvm::toString(size, 10, false);
    const Expr* bare = idx->IgnoreParenImpCasts();
    const auto* dr = dyn_cast<DeclRefExpr>(bare);
    const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    bool pure = (vd != nullptr && !vd->getType().isVolatileQualified()) || bare->isIntegerConstantExpr(ctx_);
    if (pure)
      return "(" + check("(unsigned long long)(" + i + ") < " + n + "ULL", message, thrown) + ", (" + i + "))";
    std::string cond = idx->getType()->isSignedIntegerOrEnumerationType()
                           ? "(long long)pork_ix >= 0LL && (long long)pork_ix < " + n + "LL"
                           : "(unsigned long long)pork_ix < " + n + "ULL";
    return "({ " + it + " pork_ix = " + i + "; " + check(cond, message, thrown) + "; pork_ix; })";
  }

  // std::array<T, N>: operator[] och at med kontroll, front/back (N > 0),
  // size/max_size/empty och fill. Objektet är structen med v[N].
  Text arrayCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
    std::string member = memberName(md);
    QualType objectType = object->getType();
    if (objectType->isPointerType()) objectType = objectType->getPointeeType();  // a->size()
    const ConstantArrayType* at = ownedArray(objectType);
    if (at == nullptr) return fail("std::array::" + member + " on an empty array");
    std::string n = llvm::toString(at->getSize(), 10, false);
    unsigned nargs = c.getNumArgs() - first;
    TRY(o, objectExpr(object));
    if ((member == "size" || member == "max_size") && nargs == 0) return n + "ul";
    if (member == "empty" && nargs == 0) return std::string(at->getSize() == 0 ? "1" : "0");
    if ((member == "front" || member == "back") && nargs == 0 && at->getSize() == 0)  // SLV-79
      return "(*(__CPROVER_assert(0, " + quoted("precondition of 'std::array::" + member + "': !empty()") + "), &" + o +
             ".v[0]))";
    if (member == "front" && nargs == 0) return o + ".v[0]";
    if (member == "back" && nargs == 0) return o + ".v[" + n + "ul - 1]";
    if ((member == "operator[]" || member == "at") && nargs == 1) {
      TRY(k, checkedIndex(c.getArg(first), at->getSize(),
                          "precondition of 'std::array::" + member + "': index < size()",
                          member == "at" ? "std::out_of_range" : ""));
      return o + ".v[" + k + "]";
    }
    if (member == "fill" && nargs == 1) {
      if (!isPath(object)) return fail("std::array::fill on a temporary");
      TRY(x, expr(c.getArg(first)));
      TRY(et, cType(at->getElementType()));
      return "({ " + et + " pork_fx = " + x + "; for (unsigned long pork_fk = 0; pork_fk < " + n +
             "ul; ++pork_fk) " + o + ".v[pork_fk] = pork_fx; })";
    }
    if (member == "swap" && nargs == 1) return swapPaths(object, c.getArg(first), "std::array::swap");
    return fail("std::array::" + member + " (not translated yet)");
  }

  // swap av två vägar av samma typ: C-värdena byter plats (modellen av
  // std::array, std::string, std::vector ... är ett värde).
  Text swapPaths(const Expr* a, const Expr* b, const std::string& what) {
    if (!isPath(a) || !isPath(b)) return fail(what + " on a temporary");
    QualType t = a->getType().getNonReferenceType().getUnqualifiedType();
    if (!ctx_.hasSameType(t, b->getType().getNonReferenceType().getUnqualifiedType()))
      return fail(what + " of two different types");
    TRY(ct, cType(t));
    TRY(x, expr(a));
    TRY(y, expr(b));
    std::string k = "pork_sw" + std::to_string(++loops_);
    return "({ " + ct + " " + k + " = " + x + "; " + x + " = " + y + "; " + y + " = " + k + "; })";
  }

  // Fria funktioner på std::array<T, N> (N > 0): ==, != (elementvis, T ett
  // tal, en enum eller bool), std::get<I> (elementet, I < N enligt
  // kompilatorn) och std::swap (även för andra typer, två vägar).
  std::optional<Text> arrayFunction(const CallExpr& c, const FunctionDecl& callee) {
    std::string name = callee.getNameAsString();
    if (name == "get" && c.getNumArgs() == 1 && ownedArray(c.getArg(0)->getType()) != nullptr &&
        stdArraySpec(c.getArg(0)->getType()) != nullptr) {
      const TemplateArgumentList* targs = callee.getTemplateSpecializationArgs();
      if (targs == nullptr || targs->size() == 0 || targs->get(0).getKind() != TemplateArgument::Integral)
        return std::nullopt;
      auto o = expr(c.getArg(0));
      if (!o) return o;
      return Text(*o + ".v[" + std::to_string(targs->get(0).getAsIntegral().getZExtValue()) + "ul]");
    }
    if (name == "swap" && c.getNumArgs() == 2) return swapPaths(c.getArg(0), c.getArg(1), "std::swap");
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
    if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
    OverloadedOperatorKind op = oc->getOperator();
    if (op != OO_EqualEqual && op != OO_ExclaimEqual) return std::nullopt;
    const ConstantArrayType* at = ownedArray(c.getArg(0)->getType());
    if (at == nullptr || stdArraySpec(c.getArg(0)->getType()) == nullptr ||
        stdArraySpec(c.getArg(1)->getType()) == nullptr)
      return std::nullopt;
    if (!at->getElementType()->isArithmeticType() && !at->getElementType()->isEnumeralType())
      return Text(fail("== on std::array of " + at->getElementType().getAsString()));
    auto r = arrayCompare(c.getArg(0), c.getArg(1), *at, false);
    if (!r) return r;
    return Text("(" + *r + (op == OO_EqualEqual ? " == 0)" : " != 0)"));
  }

  // Jämförelse av två std::array<T, N>: 0 om lika; med `order` -1/1 efter
  // första olika element (lexikografiskt), och 2 om det är oordnat (flyttal
  // med NaN, SLV-78); annars 1.
  Text arrayCompare(const Expr* a, const Expr* b, const ConstantArrayType& at, bool order) {
    TRY(ct, cType(a->getType().getNonReferenceType().getUnqualifiedType()));
    TRY(x, expr(a));
    TRY(y, expr(b));
    std::string k = std::to_string(++loops_);
    std::string l = "pork_al" + k, r = "pork_ar" + k, i = "pork_ai" + k, res = "pork_ac" + k;
    std::string n = llvm::toString(at.getSize(), 10, false) + "ul";
    std::string li = l + ".v[" + i + "]", ri = r + ".v[" + i + "]";
    std::string diff = !order                                   ? "1"
                       : at.getElementType()->isRealFloatingType() ? li + " < " + ri + " ? -1 : " + li + " > " + ri + " ? 1 : 2"
                                                                   : li + " < " + ri + " ? -1 : 1";
    return "({ " + ct + " " + l + " = " + x + "; " + ct + " " + r + " = " + y + "; int " + res +
           " = 0; for (unsigned long " + i + " = 0; " + i + " < " + n + " && " + res + " == 0; ++" + i + ") if (" +
           l + ".v[" + i + "] != " + r + ".v[" + i + "]) " + res + " = " + diff + "; " + res + "; })";
  }

  // a < b ... med C++20-omskrivning (<=>) på std::array<T, N> med T ett
  // heltal, en enum, bool eller ett flyttal (SLV-78: <=> är en
  // partial_ordering; oordnat gör alla fyra falska).
  std::optional<Text> arrayRelational(const CXXRewrittenBinaryOperator& rw) {
    CXXRewrittenBinaryOperator::DecomposedForm d = rw.getDecomposedForm();
    if (!BinaryOperator::isRelationalOp(d.Opcode)) return std::nullopt;
    if (stdArraySpec(d.LHS->getType()) == nullptr || stdArraySpec(d.RHS->getType()) == nullptr) return std::nullopt;
    const ConstantArrayType* at = ownedArray(d.LHS->getType());
    if (at == nullptr) return std::nullopt;
    if (!at->getElementType()->isIntegralOrEnumerationType() && !at->getElementType()->isRealFloatingType())
      return Text(fail("ordering of std::array of " + at->getElementType().getAsString()));
    auto r = arrayCompare(d.LHS, d.RHS, *at, true);
    if (!r) return r;
    std::string op = BinaryOperator::getOpcodeStr(d.Opcode).str();
    if (!at->getElementType()->isRealFloatingType()) return Text("(" + *r + " " + op + " 0)");
    std::string t = "pork_ao" + std::to_string(++loops_);
    return Text("({ int " + t + " = " + *r + "; " + t + " != 2 && " + t + " " + op + " 0; })");
  }

  // SLV-44: en ägd array T[N] (STN-75) blir `struct pork_arr_<T>_<N> { T v[N]; }`,
  // ett värde i C som i C++ (kopieras, fält, indata från en nondet-funktion).
  // Samma struct som span-datan i testramen.
  Text arrayStruct(const ConstantArrayType& at) {
    TRY(et, cType(at.getElementType()));
    std::string n = llvm::toString(at.getSize(), 10, false) + "ul";
    std::string name = "struct pork_arr_" + mangled(et) + "_" + n;
    // SLV-79: C har inga arrayer med 0 element; v[0] används aldrig (index och
    // front/back på en tom array är fynd, looparna går N varv).
    std::string dim = at.getSize() == 0 ? "1ul" : n;
    out_.decls.emplace_back(name, name + " {\n  " + et + " v[" + dim + "];\n};\n");
    return name;
  }

  // a[i] för en ägd array: elementet i structen, med kontrollen 0 <= i < N.
  // STN-191: element `index` of the array of a position: `.v[i]` of an owned
  // array or a std::array, `.data[i]` of the elements of a std::vector,
  // std::basic_string or std::span (data()).
  Text positionElement(const array_positions::Position& p, const std::string& index) {
    TRY(a, expr(p.array));
    return a + (p.sized ? ".data[" : ".v[") + index + "]";
  }

  // `*(a + k)`, `(a + k)->m` as Stone permits them (STN-191): k < N.
  std::optional<array_positions::Position> readPosition(const Expr* e) {
    auto p = array_positions::position(e, ctx_);
    if (!p || p->sized || p->at >= p->n) return std::nullopt;
    return p;
  }

  Text subscript(const ArraySubscriptExpr& s) {
    const Expr* base = s.getBase()->IgnoreParens();
    const auto* decay = dyn_cast<ImplicitCastExpr>(base);
    if (decay == nullptr || decay->getCastKind() != CK_ArrayToPointerDecay)
      return fail("subscript of a pointer");
    const ConstantArrayType* at = ctx_.getAsConstantArrayType(decay->getSubExpr()->getType());
    if (at == nullptr) return fail("subscript of an array without a known size");
    TRY(a, expr(decay->getSubExpr()));
    TRY(k, checkedIndex(s.getIdx(), at->getSize(), "array index out of bounds"));
    return a + ".v[" + k + "]";
  }

  // --- std::map, std::set, std::unordered_map, std::unordered_set (SLV-58) ---
  //
  // {size, used[N], data[N]}: element i finns om used[i]. Elementen flyttas
  // aldrig (insättning tar en ledig plats, borttagning släpper platsen), så
  // referenser och iteratorer förblir giltiga som i C++ ([associative.reqmts],
  // [unord.req]). En iterator är platsens index, end() är N. Ordningen i
  // map/set är nyckelordningen: begin() är minsta nyckeln, ++ nästa större.

  QualType assocValue(const ClassTemplateSpecializationDecl& spec) {
    for (const NamedDecl* d : spec.lookup(&ctx_.Idents.get("value_type")))
      if (const auto* td = dyn_cast<TypedefNameDecl>(d)) return td->getUnderlyingType().getCanonicalType();
    return QualType();
  }
  QualType assocKey(const ClassTemplateSpecializationDecl& spec) { return spec.getTemplateArgs()[0].getAsType(); }
  std::string assocName(const ClassTemplateSpecializationDecl& spec) { return "std::" + spec.getName().str(); }

  // Nyckeln i plats i av o (C-text).
  std::string assocKeyAt(const ClassTemplateSpecializationDecl& spec, const std::string& slot) {
    return slot + (assocIsMap(spec) ? ".first" : "");
  }

  // Jämförelse av nycklar: heltal, enum och std::string.
  Text keyLess(QualType k, const std::string& a, const std::string& b) {
    k = k.getCanonicalType().getUnqualifiedType();
    if (k->isIntegralOrEnumerationType()) return "(" + a + " < " + b + ")";
    if (stringSpec(k) != nullptr) {
      needStringHelpers();
      return "(pork_s_compare(" + a + ".data, " + a + ".size, " + b + ".data, " + b + ".size) < 0)";
    }
    return fail("key type " + k.getAsString() + " (not translated yet)");
  }
  Text keyEq(QualType k, const std::string& a, const std::string& b) {
    k = k.getCanonicalType().getUnqualifiedType();
    if (k->isIntegralOrEnumerationType()) return "(" + a + " == " + b + ")";
    if (stringSpec(k) != nullptr) return elementEq(k, a, b);
    return fail("key type " + k.getAsString() + " (not translated yet)");
  }

  Text assocStruct(const ClassTemplateSpecializationDecl& spec) {
    const TemplateArgumentList& args = spec.getTemplateArgs();
    std::string n = assocName(spec);
    QualType k = assocKey(spec);
    auto isStd = [&](unsigned i, const char* name) {
      if (i >= args.size() || args[i].getKind() != TemplateArgument::Type) return false;
      const auto* s = dyn_cast_or_null<ClassTemplateSpecializationDecl>(args[i].getAsType()->getAsCXXRecordDecl());
      return s != nullptr && s->getSpecializedTemplate()->getQualifiedNameAsString() == name;
    };
    unsigned extra = assocIsMap(spec) ? 2 : 1;
    if (assocOrdered(spec) ? !isStd(extra, "std::less") : (!isStd(extra, "std::hash") || !isStd(extra + 1, "std::equal_to")))
      return fail(n + " with a custom comparison or hash (not translated yet)");
    std::string name = "struct a_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
    if (types_.contains(name)) return name;
    QualType vt = assocValue(spec);
    if (vt.isNull()) return fail("value type of " + n);
    TRY(et, cType(vt));
    TRY(lt, keyLess(k, "a", "b"));
    TRY(eq, keyEq(k, "a", "b"));
    TRY(kt, cType(k));
    types_.insert(name);
    std::string N = bound();
    out_.assumptions.insert(n + " size <= " + std::to_string(options_.vectorBound));
    out_.bounded = true;
    otherBound_ = true;
    out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n  _Bool used[" + arrayCap() + "];\n  " + et +
                                      " data[" + arrayCap() + "];\n};\n");
    std::string h = optionalHelper(name);
    std::string key = assocKeyAt(spec, "o.data[i]");
    // find: platsen med nyckeln k, annars N.
    out_.decls.emplace_back(h + "__find", "static unsigned long " + h + "__find(" + name + " o, " + kt + " b)\n{\n" +
                                              "  for (unsigned long i = 0; i < " + bound() + "; ++i) {\n    " + kt +
                                              " a = " + key + ";\n    if (o.used[i] && " + eq +
                                              ") return i;\n  }\n  return " + bound() + ";\n}\n");
    // free: första lediga platsen, annars N.
    out_.decls.emplace_back(h + "__free", "static unsigned long " + h + "__free(" + name + " o)\n{\n" +
                                              "  for (unsigned long i = 0; i < " + bound() +
                                              "; ++i)\n    if (!o.used[i]) return i;\n  return " + bound() + ";\n}\n");
    if (assocOrdered(spec)) {
      // after(o, i): platsen med minsta nyckel större än nyckeln i plats i
      // (i == N: minsta nyckeln över huvud taget); before: största mindre
      // (i == N: största). N om ingen finns.
      for (bool up : {true, false}) {
        std::string fn = h + (up ? "__after" : "__before");
        // x på rätt sida om pivoten p, och bättre än nuvarande y.
        TRY(side, up ? keyLess(k, "p", "x") : keyLess(k, "x", "p"));
        TRY(better, up ? keyLess(k, "x", "y") : keyLess(k, "y", "x"));
        out_.decls.emplace_back(
            fn, "static unsigned long " + fn + "(" + name + " o, unsigned long c)\n{\n  unsigned long r = " + bound() +
                    ";\n  for (unsigned long i = 0; i < " + bound() + "; ++i) {\n    if (!o.used[i]) continue;\n    " +
                    kt + " x = " + key + ";\n    if (c < " + bound() + ") {\n      " + kt + " p = " +
                    assocKeyAt(spec, "o.data[c]") + ";\n      if (!" + side + ") continue;\n    }\n    if (r < " +
                    bound() + ") {\n      " + kt + " y = " + assocKeyAt(spec, "o.data[r]") + ";\n      if (!" +
                    better + ") continue;\n    }\n    r = i;\n  }\n  return r;\n}\n");
      }
    }
    return name;
  }

  // Indata: size <= N, size är antalet använda platser, nycklarna olika och
  // elementen giltiga.
  std::string assocValid(const ClassTemplateSpecializationDecl& spec, const std::string& path) {
    auto name = cType(ctx_.getCanonicalTagType(&spec));
    if (!name) return "";
    QualType k = assocKey(spec);
    std::string i = "pork_ai" + std::to_string(++loops_), j = "pork_aj" + std::to_string(loops_),
                n = "pork_an" + std::to_string(loops_);
    auto eq = keyEq(k, assocKeyAt(spec, path + ".data[" + i + "]"), assocKeyAt(spec, path + ".data[" + j + "]"));
    if (!eq) return "";
    std::string inner = assumeValid(assocValue(spec), path + ".data[" + i + "]");
    return "  __CPROVER_assume(" + path + ".size <= " + inputBound() + ");\n  { unsigned long " + n + " = 0;\n" +
           "  for (unsigned long " + i + " = 0; " + i + " < " + bound() + "; ++" + i + ") if (" + path + ".used[" + i +
           "]) { ++" + n + ";\n" + inner + "  for (unsigned long " + j + " = " + i + " + 1; " + j + " < " + bound() +
           "; ++" + j + ") if (" + path + ".used[" + j + "]) __CPROVER_assume(!" + *eq + "); }\n" +
           "  __CPROVER_assume(" + n + " == " + path + ".size); }\n";
  }

  std::string assocGrowMessage(const ClassTemplateSpecializationDecl& spec) const {
    return "std::" + spec.getName().str() + " may grow beyond " + std::to_string(capacity()) +
           " elements (raise --vector-growth)";
  }

  // Sätt in ett nytt element med nyckeln k (C-text) om nyckeln saknas.
  // `init(slot)` ger satserna som fyller elementet; platsen är fri. Värdet är
  // platsen (befintlig eller ny). Fullt: ett fynd.
  Text assocPlace(const ClassTemplateSpecializationDecl& spec, const std::string& o, const std::string& key,
                  const std::function<Text(const std::string&)>& init, const std::string& insertedVar) {
    TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
    TRY(kt, cType(assocKey(spec)));
    std::string h = optionalHelper(name);
    std::string k = std::to_string(++loops_);
    std::string kv = "pork_ak" + k, sv = "pork_as" + k;
    TRY(fill, init(o + ".data[" + sv + "]"));
    return "({ " + kt + " " + kv + " = " + key + "; unsigned long " + sv + " = " + h + "__find(" + o + ", " + kv +
           "); " + (insertedVar.empty() ? "" : insertedVar + " = " + sv + " == " + bound() + "; ") + "if (" + sv +
           " == " + bound() + ") { __CPROVER_assert(" + o + ".size < " + bound() + ", " +
           quoted(assocGrowMessage(spec)) + "); " + sv + " = " + h + "__free(" + o + "); if (" + sv + " < " + bound() +
           ") { " + fill + o + ".used[" + sv + "] = 1; " + o + ".size = " + o + ".size + 1; } } " + sv + "; })";
  }

  // Elementet för (nyckel, värde) i plats `slot`: satser.
  Text assocFill(const ClassTemplateSpecializationDecl& spec, const std::string& slot, const std::string& key,
                 const std::string& mapped) {
    if (!assocIsMap(spec)) return slot + " = " + key + "; ";
    return slot + ".first = " + key + "; " + slot + ".second = " + mapped + "; ";
  }

  // Värdet ur ett argument till insert/emplace (nyckel eller mappat värde).
  Text assocArg(const Expr* e, QualType t) {
    if (const auto* lit = dyn_cast<StringLiteral>(e->IgnoreParenImpCasts()); lit != nullptr && stringSpec(t))
      return stringLiteral(*stringSpec(t), *lit);
    QualType at = e->getType().getNonReferenceType().getUnqualifiedType();
    if (t->getAsCXXRecordDecl() != nullptr && !ctx_.hasSameType(at.getCanonicalType(), t.getCanonicalType().getUnqualifiedType()))
      return fail("element of a std::map or std::set built from " + e->getType().getAsString());
    return optionalPayload(e, t.getUnqualifiedType());
  }

  Text assocCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                 const ClassTemplateSpecializationDecl& spec) {
    std::string member = memberName(md);
    std::string n = assocName(spec);
    std::vector<const Expr*> args;
    for (unsigned i = first; i < c.getNumArgs(); ++i)
      if (!isa<CXXDefaultArgExpr>(c.getArg(i))) args.push_back(c.getArg(i));
    TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
    std::string h = optionalHelper(name);
    QualType k = assocKey(spec);
    TRY(o, objectExpr(object));
    std::string N = bound();
    if (member == "size" && args.empty()) return "(" + o + ").size";
    if (member == "empty" && args.empty()) return "((" + o + ").size == 0)";
    if ((member == "contains" || member == "count") && args.size() == 1) {
      TRY(x, assocArg(args[0], k));
      std::string r = "(" + h + "__find(" + o + ", " + x + ") < " + N + ")";
      return member == "count" ? "((unsigned long)" + r + ")" : r;
    }
    if (member == "at" && args.size() == 1 && assocIsMap(spec)) {
      if (!isPath(object)) return fail(n + "::at on a temporary");
      TRY(x, assocArg(args[0], k));
      std::string sv = "pork_at" + std::to_string(++loops_);
      return "(*({ unsigned long " + sv + " = " + h + "__find(" + o + ", " + x + "); " +
             check(sv + " < " + N, n + "::at throws std::out_of_range: no such key", "std::out_of_range") + "; &" + o +
             ".data[" + sv + " < " + N + " ? " + sv + " : 0].second; }))";
    }
    if (!isPath(object)) return fail(n + "::" + member + " on a temporary");
    if (member == "clear" && args.empty()) {
      std::string i = "pork_ac" + std::to_string(++loops_);
      return "({ for (unsigned long " + i + " = 0; " + i + " < " + N + "; ++" + i + ") " + o + ".used[" + i +
             "] = 0; " + o + ".size = 0; })";
    }
    if (member == "operator[]" && args.size() == 1 && assocIsMap(spec)) {
      TRY(x, assocArg(args[0], k));
      TRY(v, valueInit(spec.getTemplateArgs()[1].getAsType()));
      TRY(place, assocPlace(spec, o, x, [&](const std::string& slot) -> Text {
        return assocFill(spec, slot, "pork_ak" + std::to_string(loops_), v);
      }, ""));
      std::string sv = "pork_ap" + std::to_string(++loops_);
      return "(*({ unsigned long " + sv + " = " + place + "; &" + o + ".data[" + sv + " < " + N + " ? " + sv +
             " : 0].second; }))";
    }
    bool emplace = member == "emplace" || member == "try_emplace";
    if ((member == "insert" || emplace || member == "insert_or_assign") && !args.empty() &&
        !assocIterType(args[0]->getType())) {
      std::string key, mapped;
      std::vector<QualType> els;
      if (assocIsMap(spec)) els = tupleElements(*tupleSpec(assocValue(spec)));
      if (assocIsMap(spec) && args.size() == 2) {
        TRY(x, assocArg(args[0], k));
        TRY(y, assocArg(args[1], els[1]));
        key = x;
        mapped = y;
      } else if (assocIsMap(spec) && args.size() == 1 && member == "insert") {
        const Expr* a = args[0];
        if (tupleSpec(a->getType()) == nullptr) return fail(n + "::insert of a " + a->getType().getAsString());
        TRY(pv, expr(a));
        TRY(pt, cType(a->getType().getNonReferenceType().getUnqualifiedType()));
        std::string t = "pork_ai" + std::to_string(++loops_);
        key = "({ " + pt + " " + t + " = " + pv + "; " + t + ".first; })";
        mapped = "({ " + pt + " " + t + "b = " + pv + "; " + t + "b.second; })";
      } else if (!assocIsMap(spec) && args.size() == 1 && member != "insert_or_assign") {
        TRY(x, assocArg(args[0], k));
        key = x;
      } else {
        return fail(n + "::" + member + " with these arguments (not translated yet)");
      }
      if (!assocIsMap(spec) || member != "insert_or_assign") {
        std::string ins = "pork_ain" + std::to_string(++loops_);
        TRY(place, assocPlace(spec, o, key, [&](const std::string& slot) -> Text {
          return assocFill(spec, slot, "pork_ak" + std::to_string(loops_), mapped);
        }, ins));
        // Värdet är `inserted` (pair<iterator, bool>::second); .first översätts inte.
        return "({ _Bool " + ins + "; (void)" + place + "; " + ins + "; })";
      }
      std::string ins = "pork_ain" + std::to_string(++loops_), sv = "pork_aio" + std::to_string(loops_);
      TRY(mt, cType(els[1]));
      std::string mv = "pork_aim" + std::to_string(loops_);
      TRY(place, assocPlace(spec, o, key, [&](const std::string& slot) -> Text {
        return assocFill(spec, slot, "pork_ak" + std::to_string(loops_), mv);
      }, ins));
      return "({ " + mt + " " + mv + " = " + mapped + "; _Bool " + ins + "; unsigned long " + sv + " = " + place +
             "; if (!" + ins + " && " + sv + " < " + N + ") " + o + ".data[" + sv + "].second = " + mv + "; " + ins +
             "; })";
    }
    if (member == "erase" && args.size() == 1 && !assocIterType(args[0]->getType())) {
      TRY(x, assocArg(args[0], k));
      std::string sv = "pork_ae" + std::to_string(++loops_);
      return "({ unsigned long " + sv + " = " + h + "__find(" + o + ", " + x + "); if (" + sv + " < " + N + ") { " +
             o + ".used[" + sv + "] = 0; " + o + ".size = " + o + ".size - 1; } (unsigned long)(" + sv + " < " + N +
             "); })";
    }
    return fail(n + "::" + member + " (not translated yet)");
  }

  // --- std::unique_ptr (SLV-57) ---------------------------------------------

  // Kör en egen destruktor någonstans när ett T förstörs? (fält, baser,
  // arrayelement och typargument till std-typer, rekursivt.)
  bool runsUserDestructor(QualType t, std::set<const CXXRecordDecl*>& seen) {
    t = t.getCanonicalType().getNonReferenceType();
    while (const auto* at = ctx_.getAsArrayType(t)) t = at->getElementType().getCanonicalType();
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr) return false;
    rd = rd->getDefinition();
    if (rd == nullptr || !seen.insert(rd).second) return false;
    if (sm_.isInSystemHeader(rd->getLocation())) {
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

  bool destroys(QualType t) {
    std::set<const CXXRecordDecl*> seen;
    return runsUserDestructor(t, seen);
  }

  // SLV-76: kör en flytt av T en egen flyttkonstruktor (i T, en bas, ett fält,
  // ett arrayelement)?
  bool userMove(QualType t, int depth = 0) {
    t = t.getCanonicalType().getNonReferenceType();
    while (const auto* at = ctx_.getAsArrayType(t)) t = at->getElementType().getCanonicalType();
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr || depth > 16) return false;
    if (sm_.isInSystemHeader(rd->getLocation())) {
      // SLV-76: också elementen i ett pack (std::tuple<M>, std::variant<M, int>).
      if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
        for (QualType a : tupleElements(*spec))
          if (userMove(a, depth + 1)) return true;
      return false;
    }
    for (const CXXConstructorDecl* c : rd->ctors())
      if (c->isMoveConstructor() && c->isUserProvided()) return true;
    for (const CXXBaseSpecifier& b : rd->bases())
      if (userMove(b.getType(), depth + 1)) return true;
    for (const FieldDecl* f : rd->fields())
      if (!f->getType()->isReferenceType() && userMove(f->getType(), depth + 1)) return true;
    return false;
  }

  // SLV-74: en egen klass med egen destruktor vars baser och fält inte kör
  // egna destruktorer: destruktionen är ett anrop av den. Annars nullptr.
  const CXXDestructorDecl* directDestructor(QualType t) {
    const CXXRecordDecl* rd = t.getCanonicalType().getNonReferenceType()->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr || sm_.isInSystemHeader(rd->getLocation()))
      return nullptr;
    const CXXDestructorDecl* d = rd->getDestructor();
    if (d == nullptr || !d->isUserProvided() || d->isVirtual()) return nullptr;
    for (const CXXBaseSpecifier& b : rd->bases())
      if (destroys(b.getType())) return nullptr;
    for (const FieldDecl* f : rd->fields())
      if (destroys(f->getType())) return nullptr;
    return d;
  }

  // Temporärer och uttryckliga destruktoranrop som skulle köra en egen
  // destruktor: förhandsgenomgång av kroppen (översättningen skalar på många
  // ställen bort CXXBindTemporaryExpr, så kontrollen kan inte ligga i expr()).
  // En prvalue som direkt initierar en variabel (eller är returvärdet) är
  // variabeln (returobjektet) själv ([class.temporary]/2, C++17); clang
  // binder den ändå som temporär i AST:n.
  const Expr* elidedTemporary(const Expr* init, QualType target) {
    if (init == nullptr || target->isReferenceType()) return nullptr;
    const Expr* e = init;
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    const auto* b = dyn_cast<CXXBindTemporaryExpr>(e);
    if (b == nullptr || !ctx_.hasSameUnqualifiedType(b->getType(), target)) return nullptr;
    return b->getSubExpr();
  }

  // STN-83: the functions this one calls only in the operand of a
  // throw. The operand is never translated (a check that the throw is not
  // reached, or a jump to a handler after quietConstruction), so Silver
  // does not need them in the proof.
  void throwOnlyCallees(const Stmt* body) {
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
      for (const Stmt* c : x->children()) walk(c, inThrow);
    };
    walk(body, false);
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd_))
      for (const CXXCtorInitializer* init : ctor->inits()) walk(init->getInit(), false);
    for (const std::string& u : inside)
      if (!outside.contains(u)) out_.throwOnly.insert(u);
  }

  std::optional<std::string> unsupportedDestruction(const Stmt* s) {
    if (s == nullptr) return std::nullopt;
    if (const auto* ds = dyn_cast<DeclStmt>(s)) {
      for (const Decl* d : ds->decls())
        if (const auto* vd = dyn_cast<VarDecl>(d)) {
          const Expr* init = vd->getInit();
          if (const Expr* inner = elidedTemporary(init, vd->getType())) init = inner;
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

  std::string destructorCall(const CXXDestructorDecl& d, const std::string& self) {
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
  Text ownedDestruction(QualType t, const std::string& o) {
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
  std::string check(const std::string& cond, const std::string& msg, const std::string& thrown = "",
                    const CXXRecordDecl* thrownClass = nullptr) {
    if (!thrown.empty() || thrownClass != nullptr)
      if (std::optional<std::string> jump = catchJump(thrown, thrownClass))
        return "({ if (!(" + cond + ")) { " + *jump + " } })";
    return "__CPROVER_assert(" + cond + ", " + quoted(msg) + ")";
  }

  // The std exception classes a check throws, with their bases
  // ([std.exceptions]).
  static std::vector<std::string> stdExceptionChain(const std::string& e) {
    if (e == "std::out_of_range" || e == "std::domain_error" || e == "std::invalid_argument" ||
        e == "std::length_error")
      return {e, "std::logic_error", "std::exception"};
    if (e == "std::bad_optional_access") return {e, "std::exception"};
    if (e == "std::bad_expected_access") return {e, "std::exception"};
    return {e};
  }

  // The innermost handler of an enclosing try block (in this function) that
  // catches the exception: a `catch (...)`, or a handler whose class is the
  // exception's or a base of it. The code that leaves for it, or nothing.
  std::optional<std::string> catchJump(const std::string& thrown, const CXXRecordDecl* thrownClass) {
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

  std::string destroyFrom(std::size_t depth) const {
    std::string out;
    for (std::size_t i = scopes_.size(); i-- > depth;)
      for (auto it = scopes_[i].rbegin(); it != scopes_[i].rend(); ++it) out += *it;
    return out;
  }

  // Std-kod som kan förstöra ett objekt med egen destruktor (optional::operator=,
  // reset, vector::clear/pop_back/push_back, swap ...): ett icke-const anrop på
  // ett sådant std-objekt, eller ett sådant argument som inte binds till const&.
  std::optional<std::string> destroysInStd(const CallExpr& c, const FunctionDecl& callee) {
    const Expr* object = nullptr;
    unsigned first = 0;
    const auto* md = dyn_cast<CXXMethodDecl>(&callee);
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c)) object = mc->getImplicitObjectArgument();
    else if (md != nullptr && md->isInstance() && isa<CXXOperatorCallExpr>(&c)) {
      object = c.getArg(0);
      first = 1;
    }
    else if (md != nullptr && md->isStatic() && isa<CXXOperatorCallExpr>(&c))
      first = 1;  // STN-164: static operator(): argument 0 är objektet, ingen parameter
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
  bool destroysOnAssign(QualType t) {
    const CXXRecordDecl* rd = t.getCanonicalType().getNonReferenceType()->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
    if (sm_.isInSystemHeader(rd->getLocation())) return destroys(t);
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

  const FieldDecl* owningField(const Expr* e) {
    if (e == nullptr) return nullptr;
    e = strip(e);
    if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_LValueToRValue)
      e = strip(c->getSubExpr());
    const auto* m = dyn_cast<MemberExpr>(e);
    const FieldDecl* f = m != nullptr ? dyn_cast<FieldDecl>(m->getMemberDecl()) : nullptr;
    return owning_.owning(f) ? f : nullptr;
  }

  Text ownedStruct(const FieldDecl& f) {
    QualType t = f.getType()->getPointeeType().getUnqualifiedType();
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

  std::string ownedDeref(const std::string& o, const FieldDecl& f) {
    return "(*(__CPROVER_assert(" + o + ".has, " + quoted("owning field '" + f.getNameAsString() + "' is not null") +
           "), &" + o + ".v))";
  }

  // Värdet som ett ägande fält får: new T(...), en nollpekare.
  Text ownedValue(const FieldDecl& f, const Expr* e) {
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
      return "({ " + ct + " " + tmp + " = " + q + "; " + q + ".has = 0; " + tmp + "; })";
    }
    // f(o.f) med `o.f = nullptr;` först i kroppen (STN-106): som
    // std::exchange ovan. Inget mellan stegen når o.f, så o.f töms redan här.
    if (const Expr* src = e->IgnoreParenImpCasts(); owning_.sanctioned(src) && owningField(src) != nullptr && isPath(src)) {
      TRY(q, expr(src));
      std::string tmp = "pork_ox" + std::to_string(++loops_);
      return "({ " + ct + " " + tmp + " = " + q + "; " + q + ".has = 0; " + tmp + "; })";
    }
    const auto* n = dyn_cast<CXXNewExpr>(e->IgnoreImplicit());
    if (n == nullptr) return fail("this value of the owning field '" + f.getNameAsString() + "' (not translated yet)");
    if (n->isArray() || n->getNumPlacementArgs() != 0) return fail("this new-expression");
    const Expr* init = n->getInitializer();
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
    return "((" + ct + "){1, " + v + "})";
  }

  // Initieraren för ett fält (standardinitierare, initieringslistan).
  // SLV-117: a pointer field that is not owning is a placeholder in the C
  // struct, so that a function that does not use it can be proved. Any use of
  // the field (read, write, initialization, comparison) is not translated.
  bool unusedPointer(const FieldDecl* f) {
    if (f == nullptr) return false;
    if (sharedSpec(f->getType())) return true;  // SLV-118
    // std::from_chars_result::ptr has its own model.
    if (fromCharsResult(ctx_.getCanonicalTagType(f->getParent()))) return false;
    return f->getType()->isPointerType() && !owning_.owning(f);
  }

  // SLV-118: std::shared_ptr<T>.
  static bool sharedSpec(QualType t) {
    if (t.isNull()) return false;
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
    return spec != nullptr && spec->getName() == "shared_ptr" && spec->isInStdNamespace();
  }
  // A type whose objects hold a std::shared_ptr: in a field, a base, or a
  // template argument (std::vector<T>, std::optional<T>, ...).
  bool holdsShared(QualType t) {
    t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
    if (sharedSpec(t)) return true;
    if (const auto* at = ctx_.getAsArrayType(t)) return holdsShared(at->getElementType());
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
    if (auto it = holdsShared_.find(rd); it != holdsShared_.end()) return it->second;
    holdsShared_[rd] = false;  // a recursive type is found through its other parts
    bool r = false;
    // A std template may hold its arguments' objects through pointers the
    // fields do not show (std::vector<T>): its type arguments count, except
    // for templates that only refer to objects. The fields of any other
    // template show what it holds.
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd); spec != nullptr && rd->isInStdNamespace()) {
      static const std::set<std::string> refers{"span", "basic_string_view", "reference_wrapper", "less",
                                                "greater", "equal_to", "hash", "allocator", "default_delete"};
      const std::string n = spec->getName().str();
      if (!refers.contains(n) && n.find("iterator") == std::string::npos)
        for (QualType a : typeArguments(*spec))  // a pack too: std::tuple<std::shared_ptr<T>>
          if (holdsShared(a)) r = true;
    }
    for (const CXXBaseSpecifier& b : rd->bases())
      if (holdsShared(b.getType())) r = true;
    for (const FieldDecl* f : rd->fields())
      if (holdsShared(f->getType())) r = true;
    holdsShared_[rd] = r;
    return r;
  }
  // SLV-118: a std::shared_ptr member is a placeholder, and nothing may drop
  // a reference: the last one runs the target's destructor or a deleter the
  // type does not show. So no object that holds a shared_ptr is created,
  // copied, assigned or destroyed by the function.
  std::optional<std::string> sharedLifetime() {
    const std::string why = " of type holding a std::shared_ptr (not translated yet)";
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_);
        md != nullptr && (isa<CXXConstructorDecl>(md) || isa<CXXDestructorDecl>(md)) &&
        holdsShared(ctx_.getCanonicalTagType(md->getParent())))
      return std::string(isa<CXXConstructorDecl>(md) ? "constructor" : "destructor") + why;
    for (const ParmVarDecl* p : fd_.parameters())
      if (!p->getType()->isReferenceType() && holdsShared(p->getType())) return "parameter by value" + why;
    if (holdsShared(fd_.getReturnType())) return "return value" + why;
    if (!fd_.hasBody()) return std::nullopt;
    std::optional<std::string> out;
    std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
      if (st == nullptr || out) return;
      if (const auto* ds = dyn_cast<DeclStmt>(st))
        for (const Decl* d : ds->decls())
          if (const auto* vd = dyn_cast<VarDecl>(d); vd != nullptr && !vd->getType()->isReferenceType() &&
                                                       holdsShared(vd->getType()))
            out = "local variable '" + vd->getNameAsString() + "'" + why;
      if (const auto* e = dyn_cast<Expr>(st)) {
        if ((isa<CXXConstructExpr>(e) || isa<MaterializeTemporaryExpr>(e) || isa<CXXBindTemporaryExpr>(e) ||
             isa<InitListExpr>(e) || isa<CXXNewExpr>(e) || isa<CXXDeleteExpr>(e)) &&
            holdsShared(e->getType()))
          out = "object" + why;
        if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
            oc != nullptr && oc->isAssignmentOp() && holdsShared(oc->getArg(0)->getType()))
          out = "assignment to an object" + why;
        if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->isAssignmentOp() &&
                                                         holdsShared(b->getLHS()->getType()))
          out = "assignment to an object" + why;
        if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e))
          if (const CXXMethodDecl* m = mc->getMethodDecl();
              m != nullptr && isa<CXXDestructorDecl>(m) && holdsShared(mc->getImplicitObjectArgument()->getType()))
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
          if (callee != nullptr && sm_.isInSystemHeader(callee->getLocation()) &&
              !(isa<CXXMethodDecl>(callee) && accessors.contains(memberName(*cast<CXXMethodDecl>(callee))))) {
            const auto* m = dyn_cast<CXXMethodDecl>(callee);
            unsigned first = 0;
            if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) {
              if (m != nullptr && !m->isConst() && holdsShared(mc->getImplicitObjectArgument()->getType()))
                out = "call to '" + callee->getQualifiedNameAsString() + "' on an object" + why;
            } else if (isa<CXXOperatorCallExpr>(c) && m != nullptr && m->isInstance()) {
              first = 1;
              if (!m->isConst() && holdsShared(c->getArg(0)->getType()))
                out = "call to '" + callee->getQualifiedNameAsString() + "' on an object" + why;
            }
            for (unsigned i = first; i < c->getNumArgs(); ++i) {
              QualType at = c->getArg(i)->getType();
              QualType pt = i - first < callee->getNumParams() ? callee->getParamDecl(i - first)->getType() : QualType();
              bool mutRef = !pt.isNull() && (pt->isReferenceType() || pt->isPointerType()) &&
                            !pt->getPointeeType().isConstQualified();
              if ((mutRef || pt.isNull()) && holdsShared(at))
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
  std::string unusedPointerStruct() {
    std::string name = "struct pork_unused_ptr";
    if (types_.insert(name).second) out_.decls.emplace_back(name, name + " {\n  unsigned long id;\n};\n");
    return name;
  }
  // The field when e reads one (through implicit casts): its identity in C.
  // Only null matters to the model: id 0 is null, any other id an object
  // the proof knows nothing about.
  const FieldDecl* unusedPointerRead(const Expr* e) {
    const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
    const FieldDecl* f = m != nullptr ? asField(m->getMemberDecl()) : nullptr;
    return unusedPointer(f) ? f : nullptr;
  }
  Text unusedPointerId(const Expr* e) {
    const auto* m = cast<MemberExpr>(e->IgnoreParenImpCasts());
    allowUnusedPointer_ = true;
    Text x = member(*m);
    allowUnusedPointer_ = false;
    if (!x) return x;
    return "(" + *x + ").id";
  }
  bool nullConstant(const Expr* e) {
    return e->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull) != Expr::NPCK_NotNull;
  }
  Text unusedPointerUse(const FieldDecl& f) {
    return fail("pointer member '" + f.getNameAsString() + "' of type " + f.getType().getAsString() +
                " (not translated yet)");
  }

  Text fieldInit(const FieldDecl& f, const Expr* e) {
    if (unusedPointer(&f)) {
      if (nullConstant(e)) return std::string("(struct pork_unused_ptr){0}");
      return unusedPointerUse(f);
    }
    if (owning_.owning(&f)) return ownedValue(f, e);
    return expr(e);
  }

  Text uniqueStruct(const ClassTemplateSpecializationDecl& spec) {
    const TemplateArgumentList& args = spec.getTemplateArgs();
    if (args.size() != 2 || args[0].getKind() != TemplateArgument::Type) return fail("type " + recordName(spec));
    QualType t = args[0].getAsType();
    if (t->isArrayType()) return fail("std::unique_ptr<T[]> (not translated yet)");
    const auto* del = dyn_cast_or_null<ClassTemplateSpecializationDecl>(args[1].getAsType()->getAsCXXRecordDecl());
    if (del == nullptr || del->getSpecializedTemplate()->getQualifiedNameAsString() != "std::default_delete")
      return fail("std::unique_ptr with a custom deleter (not translated yet)");
    if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition() &&
                                                         rd->getDefinition()->isPolymorphic())
      return fail("std::unique_ptr to a polymorphic type (not translated yet)");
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

  // Har en flyttad T delar med ett bestämt värde efteråt? En flyttad
  // std::unique_ptr är tom ([unique.ptr.single.ctor], [unique.ptr.single.asgn]),
  // också som fält i en klass med implicit flytt, i en pair/tuple eller i en
  // optional.
  bool hasUniqueParts(QualType t, int depth = 0) {
    t = t.getCanonicalType().getNonReferenceType().getUnqualifiedType();
    if (depth > 16) return false;
    if (uniqueSpec(t) != nullptr) return true;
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
    if (sm_.isInSystemHeader(rd->getLocation())) {
      // Andra std-typer (vector<unique_ptr<T>> ...): flyttade har ospecificerat
      // innehåll, som Stone inte låter läsas; inga delar att tömma här.
      return false;
    }
    for (const FieldDecl* f : allFields(*rd))
      if (!f->getType()->isReferenceType() && hasUniqueParts(f->getType(), depth + 1)) return true;
    return false;
  }

  // C-satser som tömmer unique_ptr-delarna i den flyttade vägen `path`.
  Text clearMoved(QualType t, const std::string& path, int depth = 0) {
    t = t.getCanonicalType().getNonReferenceType().getUnqualifiedType();
    if (depth > 16) return fail("move of a deeply nested type");
    if (uniqueSpec(t) != nullptr) return path + ".has = 0; ";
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
    if (rd == nullptr || !rd->hasDefinition() || sm_.isInSystemHeader(rd->getDefinition()->getLocation())) return out;
    for (const FieldDecl* f : allFields(*rd->getDefinition()))
      if (!f->getType()->isReferenceType()) {
        TRY(x, clearMoved(f->getType(), path + "." + f->getNameAsString(), depth + 1));
        out += x;
      }
    return out;
  }

  // Källan till en flytt (std::move(x) eller static_cast<T&&>(x)), om den är
  // en väg; annars nullptr.
  const Expr* movedPath(const Expr* arg) {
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
  Text movedValue(const Expr* arg) {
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

  static std::string uniqueDeref(const std::string& o, const std::string& member) {
    return "(*(__CPROVER_assert(" + o + ".has, " +
           quoted("precondition of 'std::unique_ptr::" + member + "': get() != nullptr") + "), &" + o + ".v))";
  }

  // Ett nytt unique_ptr-värde ur x: en flytt ur en väg (std::move(q)) tömmer q
  // ([unique.ptr.single.ctor]: u.get() == nullptr efteråt).
  Text uniqueFrom(const Expr* x) {
    if (uniqueSpec(x->getType()) == nullptr) return fail("std::unique_ptr from " + x->getType().getAsString());
    if (x->isLValue()) return fail("std::unique_ptr from an lvalue");
    return movedValue(x);
  }

  Text uniqueConstruct(const CXXConstructExpr& c) {
    std::vector<const Expr*> args;
    for (const Expr* a : c.arguments())
      if (!isa<CXXDefaultArgExpr>(a)) args.push_back(a);
    TRY(ct, cType(c.getType()));
    if (args.empty() || (args.size() == 1 && args[0]->getType()->isNullPtrType())) return "((" + ct + "){0})";
    if (args.size() == 1 && uniqueSpec(args[0]->getType()) == uniqueSpec(c.getType())) return uniqueFrom(args[0]);
    return fail("constructor of " + recordName(*uniqueSpec(c.getType())) + " (not translated yet)");
  }

  Text uniqueCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
    std::string member = memberName(md);
    unsigned nargs = c.getNumArgs() - first;
    TRY(o, objectExpr(object));
    if (member == "operator bool" && nargs == 0) return "(" + o + ").has";
    if (!isPath(object)) return fail("std::unique_ptr::" + member + " on a temporary");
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
      TRY(x, uniqueFrom(a));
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
  std::optional<Text> uniqueFunction(const CallExpr& c, const FunctionDecl& callee) {
    std::string n = callee.getQualifiedNameAsString();
    if (n == "std::make_unique" && uniqueSpec(c.getType()) != nullptr) {
      QualType t = uniqueSpec(c.getType())->getTemplateArgs()[0].getAsType();
      auto ct = cType(c.getType());
      if (!ct) return Text(std::unexpected(ct.error()));
      // SLV-77: en egen konstruktor av T med argumenten.
      if (const auto* ce = makeUniqueConstruct(callee); ce != nullptr && ce->getConstructor()->isUserProvided() &&
                                                       !ce->getConstructor()->isCopyOrMoveConstructor() &&
                                                       !sm_.isInSystemHeader(ce->getConstructor()->getLocation())) {
        auto vt = cType(t);
        if (!vt) return Text(std::unexpected(vt.error()));
        std::string tmp = "pork_mu" + std::to_string(++loops_);
        auto call = makeUniqueCall(*ce->getConstructor(), c, "&" + tmp);
        if (!call) return call;
        // Konstruktorn fyller i temporären; före den har den ett godtyckligt
        // värde, aldrig ett oinitierat (cbmc 6.11.0, unionkopior).
        return Text("({ " + *vt + " " + tmp + " = " + nondet(*vt) + "; " + *call + "; ((" + *ct + "){1, " + tmp +
                    "}); })");
      }
      if (c.getNumArgs() == 0) {
        auto v = valueInit(t);
        if (!v) return v;
        return Text("((" + *ct + "){1, " + *v + "})");
      }
      if (c.getNumArgs() == 1) {
        QualType at = c.getArg(0)->getType().getNonReferenceType().getUnqualifiedType();
        if (ctx_.hasSameType(at.getCanonicalType(), t.getCanonicalType()) ||
            (t->isArithmeticType() && at->isArithmeticType())) {
          auto v = optionalPayload(c.getArg(0), t);
          if (!v) return v;
          return Text("((" + *ct + "){1, " + *v + "})");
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

  // --- std::pair och std::tuple (SLV-56) -------------------------------------

  Text tupleStruct(const ClassTemplateSpecializationDecl& spec) {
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
  Text tupleOf(QualType t, const std::vector<const Expr*>& args) {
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

  Text tupleConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec) {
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
  std::optional<std::size_t> tupleIndex(const FunctionDecl& callee, const ClassTemplateSpecializationDecl& spec) {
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
  Text elementEq(QualType t, const std::string& a, const std::string& b) {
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
  Text elementOrder(QualType t, const std::string& a, const std::string& b) {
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
  std::optional<Text> tupleFunction(const CallExpr& c, const FunctionDecl& callee) {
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

  std::optional<Text> tupleRelational(const CXXRewrittenBinaryOperator& rw) {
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

  Text tupleCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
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

  Text record(const CXXRecordDecl& decl) {
    const CXXRecordDecl* rd = decl.getDefinition();
    if (rd == nullptr) return fail("incomplete type " + recordName(decl));
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
        spec != nullptr && sm_.isInSystemHeader(rd->getLocation()))  // SLV-76
      for (QualType a : tupleElements(*spec))  // också ett pack (tuple, variant)
        if (userMove(a))
          return fail("type " + recordName(*rd) + " over " + a.getAsString() +
                      ", whose move runs a user-provided move constructor (not translated yet)");
    if (const auto* spec = optionalSpec(rd)) return optionalStruct(*spec);
    if (const auto* spec = expectedSpec(ctx_.getCanonicalTagType(rd))) return expectedStruct(*spec);
    if (const auto* spec = unexpectedSpec(ctx_.getCanonicalTagType(rd))) return unexpectedStruct(*spec);
    if (const auto* spec = sequenceSpec(rd)) return vectorStruct(*spec);
    if (const auto* spec = priorityQueueSpec(rd)) return priorityQueueStruct(*spec);
    if (const auto* spec = variantSpec(rd)) return variantStruct(*spec);
    if (const auto* spec = tupleSpec(rd)) return tupleStruct(*spec);
    if (const auto* spec = uniqueSpec(ctx_.getCanonicalTagType(rd))) return uniqueStruct(*spec);
    if (const auto* spec = assocSpec(ctx_.getCanonicalTagType(rd))) return assocStruct(*spec);
    if (const auto* spec = silverSpanSpec(ctx_.getCanonicalTagType(rd))) return spanStruct(*spec);
    if (const auto* spec = viewSpec(ctx_.getCanonicalTagType(rd))) return viewStruct(*spec);
    if (pathDecl(ctx_.getCanonicalTagType(rd)) != nullptr) return pathStruct();
    if (fromCharsResult(ctx_.getCanonicalTagType(rd))) {  // ptr as an index into the text
      std::string name = "struct pork_fcr";
      if (!types_.contains(name)) {
        types_.insert(name);
        out_.decls.emplace_back(name, name + " {\n  unsigned long pos;\n  int ec;\n};\n");
      }
      return name;
    }
    if (sm_.isInSystemHeader(rd->getLocation()))
      return fail("type " + recordName(*rd) + " (trusted type) is not supported yet");
    // SLV-40: i C är en kopia alltid bitvis. En egen kopierings-/flyttfunktion
    // (STN-72) körs i C++ vid varje kopia, också i ett yttre objekts implicita
    // kopiering; översättningen vore inte exakt (SLV-2). SLV-76: en egen
    // flyttkonstruktor anropas där den körs (construct); en implicit flytt som
    // skulle köra den, och std-typer över klassen, översätts inte.
    for (const CXXConstructorDecl* c : rd->ctors())
      if (c->isCopyConstructor() && c->isUserProvided())
        return fail("type " + recordName(*rd) + " with a user-provided copy or move (not translated yet)");
    for (const CXXMethodDecl* m : rd->methods())
      if ((m->isCopyAssignmentOperator() || m->isMoveAssignmentOperator()) && m->isUserProvided())
        return fail("type " + recordName(*rd) + " with a user-provided copy or move (not translated yet)");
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
          fields += "  _Bool " + f->getNameAsString() + " : " + std::to_string(width) + ";\n";
        } else if (ft->isIntegerType() && !ft->isEnumeralType() && width >= 1 && width <= intBits &&
                   width <= ctx_.getTypeSize(ft)) {
          fields += std::string("  ") + (ft->isSignedIntegerType() ? "int " : "unsigned int ") + f->getNameAsString() +
                    " : " + std::to_string(width) + ";\n";
        } else {
          return fail("bit-field '" + f->getNameAsString() + "' of type " + f->getType().getAsString() + " and width " +
                      std::to_string(width));
        }
        if (!names.insert(f->getNameAsString()).second)
          return fail("field '" + f->getNameAsString() + "' of " + recordName(*rd) + " hides a base class field");
        continue;
      }
      if (!names.insert(f->getNameAsString()).second)
        return fail("field '" + f->getNameAsString() + "' of " + recordName(*rd) + " hides a base class field");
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
      } else if (owning_.owning(f)) {
        TRY(t, ownedStruct(*f));
        ft = t;
      } else if (unusedPointer(f)) {
        ft = unusedPointerStruct();
      } else {
        TRY(t, cType(f->getType()));
        ft = t;
      }
      fields += "  " + ft + " " + f->getNameAsString() + ";\n";
    }
    if (fields.empty()) fields = "  char pork_empty;\n";
    out_.decls.emplace_back(name, name + " {\n" + fields + "};\n");
    return name;
  }

  // Fälten i en klass med baserna först (C-structen är platt: en metod i den
  // härledda klassen når basens fält som self->f). Ett namnlöst bitfält är
  // bara utfyllnad och finns inte i C-structen (record()); SLV-87: varje
  // uppräkning av structens fält går härigenom.
  static std::vector<const FieldDecl*> allFields(const CXXRecordDecl& rd) {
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
  std::optional<std::string> baseConstructorProblem(const CXXRecordDecl& rd) {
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
  Text optionalStruct(const ClassTemplateSpecializationDecl& spec) {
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
  static std::string optionalDeref(const std::string& o, const std::string& member) {
    return "(*(__CPROVER_assert(" + o + ".has, " +
           quoted("precondition of 'std::optional::" + member + "': has_value()") + "), &" + o + ".v))";
  }

  static std::string optionalHelper(const std::string& structName) {
    return ident(structName.substr(std::string("struct ").size()));
  }

  // Värde av typen T i en optional<T>: skalärer castas (int -> long), structar inte.
  Text optionalPayload(const Expr* arg, QualType valueType) {
    if (optionalSpec(arg->getType())) return fail("std::optional converted from another std::optional");
    return convertedTo(arg, valueType);
  }

  // SLV-71: ett argument som std-koden konverterar till T (pair/tuple/optional-
  // konstruktorer: `std::pair<int, int> p(d, 0)`). Konverteringen sker inne i
  // std utan en ImplicitCastExpr hos anroparen, men har samma regler: flyttal
  // -> heltal utanför intervallet och ett smalare flyttal som svämmar över är
  // odefinierat, och --silver-strict kontrollerar heltal som tappar värdet.
  Text convertedTo(const Expr* arg, QualType to) {
    TRY(x, expr(arg));
    return convertedValue(arg->getType(), to, x, arg);
  }

  // [expr.arith.conv]: typen för `a + b` med aritmetiska a och b (enum som
  // sin underliggande typ).
  QualType arithmeticCommon(QualType a, QualType b) const {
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
  Text convertedValue(QualType from, QualType to, const std::string& x, const Expr* constant = nullptr,
                      bool accumulated = false) {
    to = to.getNonReferenceType().getUnqualifiedType().getCanonicalType();
    if (to->getAsCXXRecordDecl() != nullptr) return x;
    from = from.getNonReferenceType().getUnqualifiedType().getCanonicalType();
    if (ctx_.hasSameType(from, to)) return x;
    if (from->isRealFloatingType() && to->isIntegralOrEnumerationType() && !to->isBooleanType())
      return floatToInt(from, to, x);
    if (from->isRealFloatingType() && to->isRealFloatingType() && ctx_.getFloatingTypeOrder(to, from) < 0)
      return narrowFloat(from, to, x);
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

  Text optionalConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec) {
    TRY(name, cType(c.getType()));
    if (c.getNumArgs() == 0 || isNullopt(c.getArg(0)->getType())) return "(" + name + "){0}";
    if (c.getNumArgs() != 1) return fail("constructor of " + recordName(spec));
    TRY(v, optionalPayload(c.getArg(0), optionalValue(spec)));
    return "(" + name + "){1, " + v + "}";
  }

  // Objektet i ett anrop till en modellerad std-typ. Genom en pekare
  // (`p->size()`, `p->has_value()`) är objektet pekarens mål.
  // `u->push_back(x)` med en unique_ptr: operator-> översätts redan till målet.
  Text objectExpr(const Expr* object) {
    TRY(o, expr(object));
    const auto* arrow = dyn_cast<CXXOperatorCallExpr>(strip(object));
    if (object->getType()->isPointerType() && (arrow == nullptr || arrow->getOperator() != OO_Arrow))
      return "(*" + o + ")";
    return o;
  }

  // SLV-113: std::expected<T, E> as {has, v, e} ({has, e} for T void),
  // std::unexpected<E> as {e}.
  static QualType expectedValue(const ClassTemplateSpecializationDecl& spec) {
    return spec.getTemplateArgs()[0].getAsType();
  }
  static QualType expectedError(const ClassTemplateSpecializationDecl& spec) {
    return spec.getTemplateArgs()[1].getAsType();
  }

  Text expectedStruct(const ClassTemplateSpecializationDecl& spec) {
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

  Text unexpectedStruct(const ClassTemplateSpecializationDecl& spec) {
    std::string name = "struct u_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
    if (types_.contains(name)) return name;
    TRY(e, cType(spec.getTemplateArgs()[0].getAsType()));
    types_.insert(name);
    out_.decls.emplace_back(name, name + " {\n  " + e + " e;\n};\n");
    return name;
  }

  Text unexpectedConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec) {
    TRY(name, cType(c.getType()));
    if (c.getNumArgs() != 1) return fail("constructor of " + recordName(spec) + " with these arguments");
    TRY(e, convertedTo(c.getArg(0), spec.getTemplateArgs()[0].getAsType()));
    return "(" + name + "){" + e + "}";
  }

  // A value: from a T, from a std::unexpected<G> (the error, converted to
  // E), or the default (T value-initialised, for a scalar T or void).
  Text expectedConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec) {
    TRY(name, cType(c.getType()));
    QualType vt = expectedValue(spec);
    if (c.getNumArgs() == 0) {
      if (!vt->isVoidType() && !vt->isScalarType())
        return fail("default constructor of " + recordName(spec) + " (not translated yet)");
      return "(" + name + "){1}";
    }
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
  Text expectedConverted(const Expr* from, const ClassTemplateSpecializationDecl& to) {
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

  Text expectedCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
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
    return fail("std::expected::" + member + " is not supported");
  }

  // Anrop till en medlem i std::optional, modellerat direkt.
  Text optionalCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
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
        return "({ " + name + " " + t + " = " + o + "; __CPROVER_assert(" + t + ".has, " +
               quoted("precondition of 'std::optional::" + member + "': has_value()") + "); " + t + ".v; })";
      }
      return optionalDeref(o, member);
    }
    if (member == "value_or" && c.getNumArgs() == first + 1) {
      TRY(o, objectValue());
      TRY(d, optionalPayload(c.getArg(first), optionalValue(spec)));
      return helper + "__value_or(" + o + ", " + d + ")";
    }
    if (member == "reset" && isPath(object)) {
      TRY(o, objectValue());
      return "(" + o + " = (" + name + "){0})";
    }
    if (member == "operator=" && c.getNumArgs() == first + 1 && isPath(object)) {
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
    return fail("std::optional::" + member + " is not supported");
  }

  // --- std::vector<T> ---------------------------------------------------------

  // SLV-85: kapaciteten (plats i modellen) och största storleken för indata.
  unsigned capacity() const { return options_.vectorBound + options_.vectorGrowth; }
  // the bounds are macros in the C text (boundsDecl), so that the core
  // can prove the same program again with larger ones (CFunction::widePrefix).
  //
  // SLV-130: an array of the model has PORK_CAP elements (arrayCap); every
  // comparison and loop limit with the capacity is PORK_LIM, which is
  // PORK_CAP in model A and no limit in model B. A loop that model A stops at
  // the capacity then runs to the true size in model B, and the prover's
  // loop bound, a finding of the model, stops it instead.
  std::string bound() const { return "PORK_LIM"; }
  static std::string arrayCap() { return "PORK_CAP"; }
  // Varje användning är en gräns på indata eller godtyckligt tillstånd.
  // SLV-130: the size of a std::vector of model B is no bound there; any
  // other use is (otherBound_).
  std::string inputBound(bool modelBVector = false) {
    ++inputBounds_;
    if (!modelBVector) otherBound_ = true;
    return "PORK_BOUND";
  }

  // SLV-130: a std::vector whose elements are integers (not bool or enum:
  // they need no assumption of a valid value) can have model B, its data in an
  // object of its own of exactly size elements.
  static bool modelBVector(const ClassTemplateSpecializationDecl& spec) {
    if (sequenceName(spec) != "std::vector") return false;
    QualType et = optionalValue(spec).getCanonicalType();
    return et->isIntegerType() && !et->isBooleanType() && !et->isEnumeralType();
  }

  // SLV-130: a type that holds a std::vector (itself, a field, an element, a
  // template argument), or one pork does not look through.
  bool mentionsVector(QualType t, int depth = 0) const {
    if (depth > 8) return true;
    t = t.getNonReferenceType().getCanonicalType();
    if (const auto* at = dyn_cast<ArrayType>(t.getTypePtr())) return mentionsVector(at->getElementType(), depth + 1);
    if (t->isPointerType()) return mentionsVector(t->getPointeeType(), depth + 1);
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr) return false;
    if (vectorSpec(rd) != nullptr) return true;
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (QualType a : typeArguments(*spec))  // a pack too: std::tuple<std::vector<int>>
        if (mentionsVector(a, depth + 1)) return true;
    // a closure: a capture by copy is a copy expression of its own, which
    // modelBFits sees; one by reference holds no vector
    if (rd->isLambda() || rd->isInStdNamespace() || !rd->hasDefinition()) return false;
    for (const CXXBaseSpecifier& b : rd->getDefinition()->bases())
      if (mentionsVector(b.getType(), depth + 1)) return true;
    for (const FieldDecl* f : rd->getDefinition()->fields())
      if (mentionsVector(f->getType(), depth + 1)) return true;
    return false;
  }

  // SLV-130: a reference parameter of the function to a std::vector of model B.
  const ParmVarDecl* modelBParam(const Expr* e) const {
    const auto* d = dyn_cast<DeclRefExpr>(e);
    const auto* p = d != nullptr ? dyn_cast<ParmVarDecl>(d->getDecl()) : nullptr;
    if (p == nullptr || p->getDeclContext() != &fd_ || !p->getType()->isLValueReferenceType()) return nullptr;
    const auto* spec = vectorSpec(p->getType().getNonReferenceType());
    return spec != nullptr && modelBVector(*spec) ? p : nullptr;
  }

  // SLV-130: every std::vector in the function is a reference parameter used
  // in place: size, empty, [], at, front and back on it, or passed on by
  // reference to a function of the program or as a span. Nothing makes,
  // copies or resizes a vector, and no loop runs over one by itself, so the
  // data of each is the caller's object, shared in C only where C++ shares it.
  // SLV-133: the integer value parameters that the body divides by (`/`, `%`,
  // `/=`, `%=` with the parameter itself as the divisor), as C names.
  std::vector<std::string> divisorParams() {
    std::vector<std::string> names;
    if (!fd_.hasBody()) return names;
    std::vector<const Stmt*> todo{fd_.getBody()};
    while (!todo.empty()) {
      const Stmt* s = todo.back();
      todo.pop_back();
      if (s == nullptr) continue;
      if (isa<LambdaExpr>(s)) continue;
      if (const auto* b = dyn_cast<BinaryOperator>(s)) {
        BinaryOperatorKind op = b->getOpcode();
        if (op == BO_Div || op == BO_Rem || op == BO_DivAssign || op == BO_RemAssign)
          if (const auto* r = dyn_cast<DeclRefExpr>(b->getRHS()->IgnoreParenImpCasts()))
            if (const auto* p = dyn_cast<ParmVarDecl>(r->getDecl());
                p != nullptr && p->getDeclContext() == &fd_ && p->getType()->isIntegerType() &&
                !p->getType()->isBooleanType() && !p->getType()->isEnumeralType()) {
              std::string n = varName(*p, p->getFunctionScopeIndex());
              if (std::ranges::find(names, n) == names.end()) names.push_back(n);
            }
      }
      for (const Stmt* c : s->children()) todo.push_back(c);
    }
    return names;
  }

  bool modelBFits() const {
    const auto* body = fd_.getBody();
    if (body == nullptr || mentionsVector(fd_.getReturnType())) return false;
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_);
        md != nullptr && mentionsVector(ctx_.getCanonicalTagType(md->getParent())))
      return false;
    for (const ParmVarDecl* p : fd_.parameters()) {
      if (!mentionsVector(p->getType())) continue;
      const auto* spec = vectorSpec(p->getType().getNonReferenceType());
      if (!p->getType()->isLValueReferenceType() || spec == nullptr || !modelBVector(*spec)) return false;
    }
    ParentMap pm(const_cast<Stmt*>(body));
    auto parent = [&](const Stmt* s) -> const Stmt* { return pm.getParent(const_cast<Stmt*>(s)); };
    auto inPlace = [&](const DeclRefExpr* d) {
      const Stmt* c = d;
      const Stmt* p = parent(c);
      while (p != nullptr && (isa<ParenExpr>(p) || (isa<ImplicitCastExpr>(p) &&
                                                    cast<ImplicitCastExpr>(p)->getCastKind() == CK_NoOp))) {
        c = p;
        p = parent(c);
      }
      if (p == nullptr) return false;
      if (const auto* m = dyn_cast<MemberExpr>(p); m != nullptr && m->getBase() == c) {
        const auto* call = dyn_cast_or_null<CXXMemberCallExpr>(parent(m));
        if (call == nullptr || call->getCallee()->IgnoreParens() != m || call->getMethodDecl() == nullptr) return false;
        static const std::set<std::string> fine = {"size", "empty", "operator[]", "at", "front", "back"};
        return fine.contains(memberName(*call->getMethodDecl()));
      }
      if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(p))
        return oc->getOperator() == OO_Subscript && oc->getNumArgs() == 2 && oc->getArg(0) == c;
      // a capture by reference (PORK_POST's [&]) is no copy
      if (const auto* le = dyn_cast<LambdaExpr>(p)) {
        auto capture = le->capture_begin();
        for (const Expr* init : le->capture_inits()) {
          if (init == c) return capture->getCaptureKind() == LCK_ByRef;
          ++capture;
        }
        return false;
      }
      if (const auto* ce = dyn_cast<CXXConstructExpr>(p))
        return silverSpanSpec(ce->getType()) != nullptr && ce->getNumArgs() == 1 && ce->getArg(0) == c;
      if (const auto* call = dyn_cast<CallExpr>(p); call != nullptr && !isa<CXXMemberCallExpr, CXXOperatorCallExpr>(call)) {
        const FunctionDecl* callee = call->getDirectCallee();
        if (callee == nullptr || isTrustedCallee(*callee, sm_)) return false;
        for (unsigned i = 0; i < call->getNumArgs() && i < callee->getNumParams(); ++i)
          if (call->getArg(i) == c) {
            QualType pt = callee->getParamDecl(i)->getType();
            return pt->isLValueReferenceType() &&
                   ctx_.hasSameUnqualifiedType(pt.getNonReferenceType(), d->getType().getNonReferenceType());
          }
      }
      return false;
    };
    bool fits = true;
    std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
      if (s == nullptr || !fits) return;
      if (const auto* ds = dyn_cast<DeclStmt>(s))
        for (const Decl* d : ds->decls())
          if (const auto* v = dyn_cast<VarDecl>(d); v != nullptr && mentionsVector(v->getType())) fits = false;
      if (const auto* e = dyn_cast<Expr>(s); e != nullptr && !e->isTypeDependent() && mentionsVector(e->getType())) {
        if (isa<ParenExpr>(e) || (isa<ImplicitCastExpr>(e) && cast<ImplicitCastExpr>(e)->getCastKind() == CK_NoOp)) {
          // checked at the parameter below
        } else if (const auto* d = dyn_cast<DeclRefExpr>(e); d != nullptr && modelBParam(d) != nullptr) {
          if (!inPlace(d)) fits = false;
        } else {
          fits = false;
        }
      }
      for (const Stmt* c : s->children()) walk(c);
    };
    walk(body);
    return fits;
  }

  // The macros of model B, once in a program. PORK_VECTOR_B is defined by
  // the core for the proof in model B; the fuzzer runs model A.
  void needModelB() {
    if (std::ranges::any_of(out_.decls, [](const auto& d) { return d.first == "pork_model_b"; })) return;
    out_.decls.emplace_back("proto:malloc", "void *malloc(unsigned long);\n");
    out_.decls.emplace_back(
        "pork_model_b",
        "#ifdef PORK_VECTOR_B\n"
        "#define PORK_VB_INPUT(v, T) do { __CPROVER_assume((v).size <= 9223372036854775807ul / sizeof(T)); "
        "(v).data = (T *)malloc((v).size * sizeof(T)); __CPROVER_assume((v).data != 0); } while (0)\n"
        "#define PORK_VB_ONLY_A __CPROVER_assert(0, \"pork: an operation of model A in model B\")\n"
        "#else\n"
        "#define PORK_VB_INPUT(v, T) __CPROVER_assume((v).size <= PORK_BOUND)\n"
        "#define PORK_VB_ONLY_A ((void)0)\n"
        "#endif\n");
  }

  // SLV-116: a path is its text, a bounded char sequence like std::string.
  // Only the representation: copies, moves and members of a class; every
  // path operation is declined (not translated yet).
  Text pathStruct() {
    std::string name = "struct pork_path";
    out_.assumptions.insert("std::filesystem::path size <= " + std::to_string(options_.vectorBound));
    out_.bounded = true;
    otherBound_ = true;
    if (types_.contains(name)) return name;
    types_.insert(name);
    out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n  char data[" + arrayCap() +
                                      "];\n};\n");
    return name;
  }

  Text vectorStruct(const ClassTemplateSpecializationDecl& spec) {
    std::string name = "struct v_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
    if (types_.contains(name)) return name;
    TRY(et, cType(optionalValue(spec)));  // första templateargumentet: elementtypen
    types_.insert(name);
    const std::string seq = sequenceName(spec);
    out_.assumptions.insert(seq + " size <= " + std::to_string(options_.vectorBound));
    out_.bounded = true;
    // SLV-130: in model B the data is an object of its own (PORK_VB_INPUT).
    const bool modelB = modelBVector(spec);
    if (modelB) {
      needModelB();
      out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n#ifdef PORK_VECTOR_B\n  " + et +
                                        " *data;\n#else\n  " + et + " data[" + arrayCap() + "];\n#endif\n};\n");
    } else {
      otherBound_ = true;
      out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n  " + et + " data[" + arrayCap() + "];\n};\n");
    }
    const std::string onlyA = modelB ? "  PORK_VB_ONLY_A;\n" : "";
    // Hjälpare för objekt som inte är en väg (t.ex. ett returvärde).
    std::string h = optionalHelper(name);
    auto helper = [&](const std::string& op, const std::string& params, const std::string& cond,
                      const std::string& index) {
      out_.decls.emplace_back(
          h + "__" + ident(op),
          "static " + et + " " + h + "__" + ident(op) + "(" + name + " o" + params + ")\n{\n  __CPROVER_assert(" +
              cond + ", " + quoted(vectorMessage(seq, op)) + ");\n  return o.data[" + index + "];\n}\n");
    };
    helper("operator[]", ", unsigned long i", "i < o.size", "i");
    helper("at", ", unsigned long i", "i < o.size", "i");
    helper("front", "", "o.size > 0", "0");
    helper("back", "", "o.size > 0", "o.size - 1");
    // assign(n, x) utan kontroll (den står vid anropet, med C++-raden). Loopen
    // stannar vid N även om kontrollen fallerar (cbmc fortsätter efter en
    // assert), så data aldrig skrivs utanför.
    out_.decls.emplace_back(
        h + "__assign",
        "static void " + h + "__assign(" + name + "* o, unsigned long n, " + et + " x)\n{\n" +
            onlyA + "  for (unsigned long i = 0; i < n && i < " + bound() + "; ++i)\n    o->data[i] = x;\n  o->size = n <= " +
            bound() + " ? n : " + bound() + ";\n}\n");
    // resize(n, x): nya element [size, n) får x. Samma gräns som assign.
    out_.decls.emplace_back(
        h + "__resize",
        "static void " + h + "__resize(" + name + "* o, unsigned long n, " + et + " x)\n{\n" +
            onlyA + "  for (unsigned long i = o->size; i < n && i < " + bound() + "; ++i)\n    o->data[i] = x;\n  o->size = n <= " +
            bound() + " ? n : " + bound() + ";\n}\n");
    if (seq == "std::string") {
      // replace(pos, count, x) med r = min(count, size - pos) uträknat vid
      // anropet, och kontrollerna där (C++-raden). Looparna stannar vid N.
      out_.decls.emplace_back(
          h + "__replace", "static void " + h + "__replace(" + name + "* o, unsigned long p, unsigned long r, " + name +
                               " x)\n{\n  if (p > o->size || r > o->size - p) return;\n  " + name + " t = *o;\n" +
                               "  for (unsigned long i = 0; i < x.size && p + i < " + bound() + "; ++i)\n" +
                               "    t.data[p + i] = x.data[i];\n" +
                               "  for (unsigned long i = p + r; i < o->size && i - r + x.size < " + bound() + "; ++i)\n" +
                               "    t.data[i - r + x.size] = o->data[i];\n" +
                               "  unsigned long n = o->size - r + x.size;\n  t.size = n <= " + bound() + " ? n : " + bound() +
                               ";\n  *o = t;\n}\n");
      // Lika: samma längd och samma tecken. append utan kontroll (den står
      // vid anropet, med C++-raden); loopen stannar vid N.
      out_.decls.emplace_back(
          h + "__eq", "static _Bool " + h + "__eq(" + name + " a, " + name + " b)\n{\n" +
                          "  if (a.size != b.size) return 0;\n  for (unsigned long i = 0; i < a.size && i < " + bound() +
                          "; ++i)\n    if (a.data[i] != b.data[i]) return 0;\n  return 1;\n}\n");
      out_.decls.emplace_back(
          h + "__append", "static void " + h + "__append(" + name + "* o, " + name + " x)\n{\n" +
                              "  for (unsigned long i = 0; i < x.size && o->size < " + bound() +
                              "; ++i)\n    o->data[o->size++] = x.data[i];\n}\n");
    }
    return name;
  }

  // "abc" som std::string: en sammansatt literal. Längre än N: fyndet att
  // strängen inte ryms, och bara de första N tecknen. Literalen når strängen
  // genom en const char*-parameter, så den slutar vid första NUL ("a\0b" är "a").
  Text stringLiteral(const ClassTemplateSpecializationDecl& spec, const StringLiteral& lit) {
    TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
    llvm::StringRef bytes = lit.getBytes();
    bytes = bytes.take_until([](char ch) { return ch == '\0'; });
    std::size_t n = std::min<std::size_t>(bytes.size(), capacity());
    std::string data;
    for (std::size_t i = 0; i < n; ++i)
      data += (i ? ", " : "") + std::to_string(static_cast<int>(static_cast<signed char>(bytes[i])));
    std::string value = "((" + name + "){" + std::to_string(n) + "ul, {" + (data.empty() ? "0" : data) + "}})";
    if (bytes.size() <= capacity()) return value;
    return "(__CPROVER_assert(0, " + quoted(vectorGrowMessage("std::string")) + "), " + value + ")";
  }

  // Ett argument som std::string: en sträng, eller en literal (till const char*).
  Text stringArg(const ClassTemplateSpecializationDecl& spec, const Expr* e) {
    if (const auto* lit = dyn_cast<StringLiteral>(e->IgnoreParenImpCasts())) return stringLiteral(spec, *lit);
    if (stringSpec(e->getType()) == nullptr) return fail("std::string operand of type " + e->getType().getAsString());
    return expr(e);
  }

  // o += x: längden kontrolleras vid anropet (C++-raden).
  Text stringAppend(const ClassTemplateSpecializationDecl& spec, const std::string& o, const std::string& x) {
    TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
    std::string h = optionalHelper(name);
    return "({ " + name + " pork_sx = " + x + "; __CPROVER_assert(" + o + ".size + pork_sx.size <= " + bound() +
           ", " + quoted(vectorGrowMessage("std::string")) + "); " + h + "__append(&" + o + ", pork_sx); })";
  }

  // contracts/pork_string.h (kPorkStringC) en gång i programmet: sökning och
  // ordning för std::string och std::string_view, testade mot libstdc++
  // (tests/unit/PorkStringTest.cpp).
  void needStringHelpers() {
    const std::string key = "pork_string_h";
    if (std::ranges::none_of(out_.decls, [&](const auto& d) { return d.first == key; }))
      out_.decls.emplace_back(key, std::string(kPorkStringC) + "\n");
  }

  // `CT var = x; ` för en teckenföljd som operand: en std::string, en
  // std::string_view eller en strängliteral (som sträng när objektet är en
  // sträng, `spec`, annars som en vy av typen `viewType`).
  Text seqDecl(const Expr* e, const ClassTemplateSpecializationDecl* spec, QualType viewType, const std::string& var) {
    if (const auto* lit = dyn_cast<StringLiteral>(e->IgnoreParenImpCasts())) {
      if (spec != nullptr) {
        TRY(t, cType(ctx_.getCanonicalTagType(spec)));
        TRY(x, stringLiteral(*spec, *lit));
        return t + " " + var + " = " + x + "; ";
      }
      TRY(t, cType(viewType));
      TRY(x, viewLiteral(viewType, *lit));
      return t + " " + var + " = " + x + "; ";
    }
    QualType t = e->getType().getNonReferenceType().getUnqualifiedType();
    if (stringSpec(t) == nullptr && viewSpec(t) == nullptr)
      return fail("operand of type " + e->getType().getAsString() + " (expected a string, a string_view or a literal)");
    TRY(ct, cType(t));
    TRY(x, expr(e));
    return ct + " " + var + " = " + x + "; ";
  }

  // compare(x) och compare(pos, n, x) på en sträng eller en vy ([string.compare],
  // [string.view.ops]), x en sträng, en vy eller en literal: ett int med samma
  // tecken som den lexikografiska ordningen; beloppet är ospecificerat och därför
  // godtyckligt. compare(pos, n, x) jämför substr(pos, n) och kastar
  // std::out_of_range om pos > size() (SLV-43). nullopt för andra överlagringar.
  std::optional<Text> compareCall(const CallExpr& c, const Expr* object, unsigned first,
                                  const ClassTemplateSpecializationDecl* spec) {
    unsigned nargs = c.getNumArgs() - first;
    if (nargs != 1 && nargs != 3) return std::nullopt;
    QualType ot = object->getType().getNonReferenceType().getUnqualifiedType();
    QualType viewType = viewSpec(ot) != nullptr ? ot : QualType();
    std::string type = viewType.isNull() ? "std::string" : "std::string_view";
    auto ct = cType(ot);
    if (!ct) return Text(std::unexpected(ct.error()));
    auto o = objectExpr(object);
    if (!o) return o;
    std::string k = std::to_string(++loops_);
    std::string w = "pork_co" + k, x = "pork_cx" + k, p = "pork_cp" + k, n = "pork_cn" + k, sign = "pork_cs" + k,
                r = "pork_cr" + k;
    auto d = seqDecl(c.getArg(first + nargs - 1), viewType.isNull() ? spec : nullptr, viewType, x);
    if (!d) return d;
    std::string sub = w + ".data, " + w + ".size";
    std::string range;
    if (nargs == 3) {
      auto pos = expr(c.getArg(first));
      if (!pos) return pos;
      auto cnt = expr(c.getArg(first + 1));
      if (!cnt) return cnt;
      range = "unsigned long " + p + " = (unsigned long)(" + *pos + "); unsigned long " + n + " = (unsigned long)(" +
              *cnt + "); __CPROVER_assert(" + p + " <= " + w + ".size, " +
              quoted(type + "::compare throws std::out_of_range: pos > size()") + "); if (" + p + " > " + w +
              ".size) " + p + " = " + w + ".size; if (" + n + " > " + w + ".size - " + p + ") " + n + " = " + w +
              ".size - " + p + "; ";
      sub = w + ".data + " + p + ", " + n;
    }
    needStringHelpers();
    return Text("({ " + *ct + " " + w + " = " + *o + "; " + *d + range + "int " + sign + " = pork_s_compare(" + sub +
                ", " + x + ".data, " + x + ".size); int " + r + " = " + nondet("int") + "; __CPROVER_assume(" + sign +
                " < 0 ? " + r + " < 0 : " + sign + " > 0 ? " + r + " > 0 : " + r + " == 0); " + r + "; })");
  }

  // find, rfind, find_first_of, find_first_not_of, find_last_of,
  // find_last_not_of, contains, starts_with, ends_with på en sträng eller en vy
  // ([string.find], [string.view.find], [string.starts.with] ...): ett tecken
  // eller en teckenföljd, och en position (standard 0, för rfind npos). Inga
  // förvillkor. nullopt för andra medlemmar och överlagringar.
  std::optional<Text> searchCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                                 const ClassTemplateSpecializationDecl* spec) {
    std::string member = memberName(md);
    if (member == "compare") return compareCall(c, object, first, spec);
    static const std::set<std::string> members = {"find",          "rfind",           "find_first_of",
                                                  "find_first_not_of", "find_last_of", "find_last_not_of",
                                                  "contains",      "starts_with",     "ends_with"};
    bool ofSet = member.starts_with("find_first_") || member.starts_with("find_last_");
    bool fromBack = member == "rfind" || member.starts_with("find_last_");
    if (!members.contains(member)) return std::nullopt;
    unsigned nargs = c.getNumArgs() - first;
    auto given = [&](unsigned i) { return i < nargs && !isa<CXXDefaultArgExpr>(c.getArg(first + i)); };
    bool takesPos = member == "find" || member == "rfind" || ofSet;
    if (nargs < 1 || nargs > (takesPos ? 2u : 1u)) return std::nullopt;
    QualType ot = object->getType().getNonReferenceType().getUnqualifiedType();
    QualType viewType = viewSpec(ot) != nullptr ? ot : QualType();
    auto ct = cType(ot);
    if (!ct) return Text(std::unexpected(ct.error()));
    auto o = objectExpr(object);
    if (!o) return o;
    std::string k = std::to_string(++loops_);
    std::string w = "pork_so" + k, x = "pork_sx" + k, pv = "pork_sp" + k;
    const Expr* arg = c.getArg(first);
    bool isChar = arg->getType()->isAnyCharacterType();
    std::string decl;
    if (isChar) {
      auto v = expr(arg);
      if (!v) return v;
      decl = "char " + x + " = (char)(" + *v + "); ";
    } else {
      auto d = seqDecl(arg, viewType.isNull() ? spec : nullptr, viewType, x);
      if (!d) return d;
      decl = *d;
    }
    std::string pos = fromBack ? "PORK_NPOS" : "0ul";
    if (given(1)) {
      auto v = expr(c.getArg(first + 1));
      if (!v) return v;
      pos = "(unsigned long)(" + *v + ")";
    }
    needStringHelpers();
    std::string hay = w + ".data, " + w + ".size, ";
    std::string needle = isChar ? x : x + ".data, " + x + ".size";
    std::string call;
    if (member == "starts_with" || member == "ends_with") {
      call = isChar ? "(" + w + ".size > 0 && " + w + ".data[" + (member == "starts_with" ? "0" : w + ".size - 1") +
                          "] == " + x + ")"
                    : "(_Bool)pork_s_" + member + "(" + hay + needle + ")";
    } else if (ofSet) {
      // A single char is a set of one ([string.find]: the char overloads
      // search for basic_string(1, c)).
      std::string set = isChar ? "&" + x + ", 1ul" : needle;
      bool want = !member.ends_with("_not_of");
      call = std::string(fromBack ? "pork_s_find_last_in(" : "pork_s_find_first_in(") + hay + set + ", " + pv +
             ", " + (want ? "1" : "0") + ")";
    } else {
      std::string fn = std::string("pork_s_") + (member == "rfind" ? "rfind" : "find") + (isChar ? "_char" : "");
      call = fn + "(" + hay + needle + ", " + pv + ")";
      if (member == "contains") call = "(" + call + " != PORK_NPOS)";
    }
    return Text("({ " + *ct + " " + w + " = " + *o + "; " + decl + "unsigned long " + pv + " = " + pos + "; " + call +
                "; })");
  }

  // substr(pos, count) på en sträng ([string.substr]): out_of_range om pos >
  // size() (ett kast, SLV-43), annars de min(count, size() - pos) tecknen från
  // pos i en ny sträng.
  Text stringSubstr(const CallExpr& c, const Expr* object, unsigned first, const ClassTemplateSpecializationDecl& spec) {
    unsigned nargs = c.getNumArgs() - first;
    auto given = [&](unsigned i) { return i < nargs && !isa<CXXDefaultArgExpr>(c.getArg(first + i)); };
    TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
    TRY(o, objectExpr(object));
    TRY(z, zero(ctx_.getCanonicalTagType(&spec)));
    std::string pos = "0ul", count = "(unsigned long)-1";
    if (given(0)) {
      TRY(x, expr(c.getArg(first)));
      pos = "(unsigned long)(" + x + ")";
    }
    if (given(1)) {
      TRY(x, expr(c.getArg(first + 1)));
      count = "(unsigned long)(" + x + ")";
    }
    return substrValue(name, z, o, pos, count, "std::string::substr throws std::out_of_range: pos > size()");
  }

  // Delsträngen [pos, pos + min(count, size - pos)) av o; pos > size är ett kast.
  Text substrValue(const std::string& name, const std::string& z, const std::string& o, const std::string& pos,
                   const std::string& count, const std::string& message) {
    std::string k = std::to_string(++loops_);
    std::string w = "pork_bw" + k, p = "pork_bp" + k, r = "pork_br" + k, t = "pork_bt" + k, i = "pork_bi" + k;
    return "({ " + name + " " + w + " = " + o + "; unsigned long " + p + " = " + pos + "; __CPROVER_assert(" + p +
           " <= " + w + ".size, " + quoted(message) + "); if (" +
           p + " > " + w + ".size) " + p + " = " + w + ".size; unsigned long " + r + " = " + w + ".size - " + p +
           "; if (" + count + " < " + r + ") " + r + " = " + count + "; " + name + " " + t + " = " + z +
           "; for (unsigned long " + i + " = 0; " + i + " < " + r + "; ++" + i + ") " + t + ".data[" + i + "] = " +
           w + ".data[" + p + " + " + i + "]; " + t + ".size = " + r + "; " + t + "; })";
  }

  // a < b, a <= b, a > b, a >= b för två strängar eller två vyer (lexikografiskt,
  // tecken som unsigned char).
  Text seqOrder(OverloadedOperatorKind op, const std::string& ct, const std::string& x, const std::string& y) {
    needStringHelpers();
    const char* rel = op == OO_Less ? " < 0" : op == OO_LessEqual ? " <= 0" : op == OO_Greater ? " > 0"
                      : op == OO_GreaterEqual ? " >= 0" : "";
    std::string k = std::to_string(++loops_);
    std::string a = "pork_oa" + k, b = "pork_ob" + k;
    // <=> (SLV-60): libstdc++ ger compare() <=> 0, alltså tecknet, som strong_ordering.
    std::string cast = op == OO_Spaceship ? "(signed char)" : "";
    return "({ " + ct + " " + a + " = " + x + "; " + ct + " " + b + " = " + y + "; " + cast + "(pork_s_compare(" + a +
           ".data, " + a + ".size, " + b + ".data, " + b + ".size)" + rel + "); })";
  }

  // SLV-47/55: r = min(cnt, size - pos) tecken vid pos byts mot x; pos > size
  // kastar std::out_of_range (SLV-43), resultatet ska rymmas. Värdet är strängen.
  Text stringReplace(const ClassTemplateSpecializationDecl& spec, const Expr* object, const std::string& pos,
                     const std::string& cnt, const std::string& x, const std::string& member) {
    TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
    TRY(o, objectExpr(object));
    std::string k = std::to_string(++loops_);
    std::string p = "pork_rp" + k, n = "pork_rc" + k, v = "pork_rx" + k, r = "pork_rr" + k;
    return "({ unsigned long " + p + " = (unsigned long)(" + pos + "); unsigned long " + n + " = (unsigned long)(" +
           cnt + "); " + name + " " + v + " = " + x + "; __CPROVER_assert(" + p + " <= " + o + ".size, " +
           quoted("std::string::" + member + " throws std::out_of_range: pos > size()") + "); unsigned long " + r +
           " = " + p + " <= " + o + ".size ? (" + n + " < " + o + ".size - " + p + " ? " + n + " : " + o + ".size - " +
           p + ") : 0; __CPROVER_assert(" + o + ".size - " + r + " + " + v + ".size <= " + bound() + ", " +
           quoted(vectorGrowMessage("std::string")) + "); " + optionalHelper(name) + "__replace(&" + o + ", " + p +
           ", " + r + ", " + v + "); " + o + "; })";
  }

  // basic_string(n, c) som värde (SLV-73).
  Text stringFilled(const ClassTemplateSpecializationDecl& spec, const Expr* n, const Expr* ch) {
    if (auto big = tooLarge("std::string", n)) return fail(*big);
    TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
    TRY(z, zero(ctx_.getCanonicalTagType(&spec)));
    TRY(nx, expr(n));
    TRY(cx, expr(ch));
    std::string k = std::to_string(++loops_), t = "pork_ft" + k, m = "pork_fn" + k;
    return "({ unsigned long " + m + " = (unsigned long)(" + nx + "); __CPROVER_assert(" + m + " <= " + bound() +
           ", " + quoted(vectorGrowMessage("std::string")) + "); " + name + " " + t + " = " + z + "; " +
           optionalHelper(name) + "__assign(&" + t + ", " + m + ", " + cx + "); " + t + "; })";
  }

  // SLV-80, [string.replace]: replace(i1, i2, str), (i1, i2, "literal") och
  // (i1, i2, n, c) är replace(i1 - begin(), i2 - i1, ...); förvillkoret är att
  // [begin(), i1) och [i1, i2) är giltiga intervall. Att i1 och i2 pekar in i
  // strängen har Stone visat (STN-150); här kontrolleras att C-texten är densamma.
  Text stringIterReplace(const CallExpr& c, const Expr* object, const ClassTemplateSpecializationDecl& spec) {
    unsigned nargs = c.getNumArgs();
    if (nargs < 3 || iterSpec(c.getArg(0)->getType()) == nullptr || iterSpec(c.getArg(1)->getType()) == nullptr)
      return fail("std::string::replace with these arguments (not translated yet)");
    if (!isPath(object)) return fail("std::string::replace on a temporary");
    auto ij = iterPair(c.getArg(0), c.getArg(1));
    if (!ij) return fail("std::string::replace: " + ij.error());
    TRY(o, objectExpr(object));
    TRY(ci, expr(ij->first.container));
    if (ci != o) return fail("std::string::replace with iterators into another container");
    TRY(x, replacement(spec, c, 2, nargs));
    std::string k = std::to_string(++loops_), b = "pork_rb" + k, e = "pork_re" + k;
    std::string cnt = "({ unsigned long " + b + " = " + ij->first.index + "; unsigned long " + e + " = " +
                      ij->second.index + "; __CPROVER_assert(" + b + " <= " + e + ", " +
                      quoted("precondition of 'std::string::replace': [i1, i2) is a valid range") + "); " + e + " - " +
                      b + "; })";
    return stringReplace(spec, object, ij->first.index, cnt, x, "replace");
  }

  // SLV-80, SLV-82: ersättningen i replace, argumenten [from, to) efter
  // positionen eller iteratorerna ([string.replace]), som ett strängvärde som
  // beräknas före bytet: str, "literal", en string_view, en klammerlista,
  // ("literal", n), (n, c) och ett iteratorpar (j1, j2). Stone har visat att
  // ersättningen inte refererar in i strängen (STN-150).
  Text replacement(const ClassTemplateSpecializationDecl& spec, const CallExpr& c, unsigned from, unsigned to) {
    Text no = fail("std::string::replace with these arguments (not translated yet)");
    unsigned m = to - from;
    const Expr* a = c.getArg(from);
    if (m == 1) {
      if (isa<StringLiteral>(a->IgnoreParenImpCasts()) || stringSpec(a->getType()) != nullptr)
        return stringArg(spec, a);
      if (viewSpec(a->getType()) != nullptr) return stringFromView(ctx_.getCanonicalTagType(&spec), a);
      if (const auto* sl = dyn_cast<CXXStdInitializerListExpr>(a->IgnoreImplicit())) {
        const auto* il = dyn_cast<InitListExpr>(sl->getSubExpr()->IgnoreImplicit());
        if (il == nullptr) return no;
        return listSequence(*il, ctx_.getCanonicalTagType(&spec), spec);
      }
      return no;
    }
    if (m != 2) return no;
    const Expr* b = c.getArg(from + 1);
    if (a->getType()->isIntegerType() && !a->getType()->isAnyCharacterType() && b->getType()->isAnyCharacterType())
      return stringFilled(spec, a, b);
    if (const auto* lit = dyn_cast<StringLiteral>(a->IgnoreParenImpCasts());
        lit != nullptr && b->getType()->isIntegerType() && !b->getType()->isAnyCharacterType())
      return literalPrefix(spec, *lit, b);
    if (iterSpec(a->getType()) != nullptr && iterSpec(b->getType()) != nullptr) return iterString(spec, a, b);
    return no;
  }

  // ("literal", n): de första n tecknen i literalens array, som slutar med
  // NUL, så [s, s + n) är ett giltigt intervall när n <= längden + 1
  // (förvillkor). NUL inuti literalen räknas, till skillnad från "literal".
  Text literalPrefix(const ClassTemplateSpecializationDecl& spec, const StringLiteral& lit, const Expr* n) {
    TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
    TRY(z, zero(ctx_.getCanonicalTagType(&spec)));
    TRY(nx, expr(n));
    llvm::StringRef bytes = lit.getBytes();
    std::string len = std::to_string(bytes.size() + 1) + "ul";
    std::string data;
    for (char ch : bytes) data += std::to_string(static_cast<int>(static_cast<signed char>(ch))) + ", ";
    data += "0";
    std::string k = std::to_string(++loops_);
    std::string m = "pork_pn" + k, a = "pork_pa" + k, t = "pork_pt" + k, i = "pork_pi" + k;
    return "({ unsigned long " + m + " = (unsigned long)(" + nx + "); __CPROVER_assert(" + m + " <= " + len + ", " +
           quoted("precondition of 'std::string::replace': [s, s + n) is a valid range") + "); __CPROVER_assert(" +
           m + " <= " + bound() + ", " + quoted(vectorGrowMessage("std::string")) + "); static const char " + a +
           "[] = {" + data + "}; " + name + " " + t + " = " + z + "; for (unsigned long " + i + " = 0; " + i + " < " +
           m + " && " + i + " < " + len + " && " + i + " < " + bound() + "; ++" + i + ") " + t + ".data[" + i +
           "] = " + a + "[" + i + "]; " + t + ".size = " + m + " <= " + len + " && " + m + " <= " + bound() + " ? " +
           m + " : 0ul; " + t + "; })";
  }

  // (j1, j2): tecknen i [j1, j2) i en sträng eller vector<char>, som
  // basic_string(j1, j2); förvillkoret är att [j1, j2) är ett giltigt intervall.
  Text iterString(const ClassTemplateSpecializationDecl& spec, const Expr* j1, const Expr* j2) {
    auto p = iterPair(j1, j2);
    if (!p) return fail("std::string::replace: " + p.error());
    const ClassTemplateSpecializationDecl* src = sequenceSpec(p->first.container->getType());
    if (src == nullptr || optionalValue(*src).getCanonicalType() != optionalValue(spec).getCanonicalType())
      return fail("std::string::replace with iterators over this container (not translated yet)");
    TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
    TRY(z, zero(ctx_.getCanonicalTagType(&spec)));
    TRY(o, expr(p->first.container));
    std::string k = std::to_string(++loops_);
    std::string b = "pork_jb" + k, e = "pork_je" + k, n = "pork_jn" + k, t = "pork_jt" + k, i = "pork_ji" + k;
    return "({ unsigned long " + b + " = " + p->first.index + "; unsigned long " + e + " = " + p->second.index +
           "; __CPROVER_assert(" + b + " <= " + e + ", " +
           quoted("precondition of 'std::string::replace': [j1, j2) is a valid range") + "); unsigned long " + n +
           " = " + b + " <= " + e + " ? " + e + " - " + b + " : 0ul; __CPROVER_assert(" + n + " <= " + bound() +
           ", " + quoted(vectorGrowMessage("std::string")) + "); " + name + " " + t + " = " + z +
           "; for (unsigned long " + i + " = 0; " + i + " < " + n + " && " + i + " < " + bound() + "; ++" + i + ") " +
           t + ".data[" + i + "] = " + o + ".data[" + b + " + " + i + "]; " + t + ".size = " + n + " <= " + bound() +
           " ? " + n + " : " + bound() + "; " + t + "; })";
  }

  Text stringCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                  const ClassTemplateSpecializationDecl& spec) {
    std::string member = memberName(md);
    unsigned nargs = c.getNumArgs() - first;
    if (auto r = searchCall(c, md, object, first, &spec)) return *r;
    if (member == "substr" && nargs <= 2) return stringSubstr(c, object, first, spec);
    if (member == "length" && nargs == 0) {
      TRY(o, objectExpr(object));
      return o + ".size";
    }
    if ((member == "operator=" || member == "operator+=") && nargs == 1) {
      const Expr* a = c.getArg(first);
      bool isString = stringSpec(a->getType()) != nullptr;
      if (member == "operator=" && isString) return vectorCall(c, md, object, first, spec);
      if (!isPath(object)) return fail("std::string::" + member + " on a temporary");
      TRY(o, objectExpr(object));
      if (member == "operator+=" && a->getType()->isAnyCharacterType()) {  // s += 'c': push_back
        TRY(x, expr(a));
        return "(__CPROVER_assert(" + o + ".size < " + bound() + ", " + quoted(vectorGrowMessage("std::string")) +
               "), " + o + ".data[" + o + ".size] = " + x + ", " + o + ".size = " + o + ".size + 1)";
      }
      TRY(x, stringArg(spec, a));
      if (member == "operator=") return "(" + o + " = " + x + ")";
      return stringAppend(spec, o, x);
    }
    // SLV-47: replace(pos, count, str) ([string.replace]): out_of_range om
    // pos > size() (ett kast, SLV-43), r = min(count, size() - pos) tecken byts
    // mot str, längden ska rymmas.
    if (member == "replace" && nargs == 3 && c.getArg(first)->getType()->isIntegerType() &&
        c.getArg(first + 1)->getType()->isIntegerType()) {
      if (!isPath(object)) return fail("std::string::replace on a temporary");
      TRY(pos, expr(c.getArg(first)));
      TRY(cnt, expr(c.getArg(first + 1)));
      TRY(x, replacement(spec, c, first + 2, first + 3));
      return stringReplace(spec, object, pos, cnt, x, "replace");
    }
    // SLV-55: erase(pos, n) är replace(pos, n, "") och insert(pos, str) är
    // replace(pos, 0, str) ([string.erase], [string.insert]): samma kontroller.
    auto given = [&](unsigned i) { return i < nargs && !isa<CXXDefaultArgExpr>(c.getArg(first + i)); };
    if (member == "erase" && nargs <= 2 && (!given(0) || c.getArg(first)->getType()->isIntegerType())) {
      if (!isPath(object)) return fail("std::string::erase on a temporary");
      std::string pos = "0ul", cnt = "(unsigned long)-1";
      if (given(0)) {
        TRY(x, expr(c.getArg(first)));
        pos = x;
      }
      if (given(1)) {
        TRY(x, expr(c.getArg(first + 1)));
        cnt = x;
      }
      TRY(empty, zero(ctx_.getCanonicalTagType(&spec)));
      return stringReplace(spec, object, pos, cnt, empty, "erase");
    }
    // SLV-73: insert(pos, n, c) och replace(pos, count, n, c) med n kopior av c
    // ([string.insert]/[string.replace]: som replace(pos, count, basic_string(n, c))),
    // och replace(pos, count, str, pos2, count2) med str.substr(pos2, count2)
    // (out_of_range om pos2 > str.size()).
    auto filled = [&](const Expr* n, const Expr* ch) { return stringFilled(spec, n, ch); };
    auto isInt = [&](unsigned i) { return c.getArg(first + i)->getType()->isIntegerType(); };
    auto isChar = [&](unsigned i) { return c.getArg(first + i)->getType()->isAnyCharacterType(); };
    if (member == "insert" && nargs == 3 && isInt(0) && isInt(1) && !isChar(1) && isChar(2)) {
      if (!isPath(object)) return fail("std::string::insert on a temporary");
      TRY(pos, expr(c.getArg(first)));
      TRY(x, filled(c.getArg(first + 1), c.getArg(first + 2)));
      return stringReplace(spec, object, pos, "0ul", x, "insert");
    }
    if (member == "replace" && nargs == 4 && isInt(0) && isInt(1) && isInt(2) && !isChar(2) && isChar(3)) {
      if (!isPath(object)) return fail("std::string::replace on a temporary");
      TRY(pos, expr(c.getArg(first)));
      TRY(cnt, expr(c.getArg(first + 1)));
      TRY(x, filled(c.getArg(first + 2), c.getArg(first + 3)));
      return stringReplace(spec, object, pos, cnt, x, "replace");
    }
    if (member == "replace" && (nargs == 4 || nargs == 5) && isInt(0) && isInt(1) &&
        stringSpec(c.getArg(first + 2)->getType()) != nullptr && isInt(3)) {
      if (!isPath(object)) return fail("std::string::replace on a temporary");
      TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
      TRY(z, zero(ctx_.getCanonicalTagType(&spec)));
      TRY(pos, expr(c.getArg(first)));
      TRY(cnt, expr(c.getArg(first + 1)));
      TRY(str, expr(c.getArg(first + 2)));
      TRY(pos2, expr(c.getArg(first + 3)));
      std::string cnt2 = "(unsigned long)-1";
      if (given(4)) {
        TRY(x, expr(c.getArg(first + 4)));
        cnt2 = "(unsigned long)(" + x + ")";
      }
      // [string.replace]: pos > size() kastar före pos2 > str.size().
      TRY(o, objectExpr(object));
      std::string k = std::to_string(++loops_), q = "pork_rq" + k;
      TRY(sub, substrValue(name, z, str, "(unsigned long)(" + pos2 + ")", cnt2,
                           "std::string::replace throws std::out_of_range: pos2 > str.size()"));
      TRY(rep, stringReplace(spec, object, q, cnt, sub, "replace"));
      return "({ unsigned long " + q + " = (unsigned long)(" + pos + "); __CPROVER_assert(" + q + " <= " + o +
             ".size, " + quoted("std::string::replace throws std::out_of_range: pos > size()") + "); " + rep + "; })";
    }
    // SLV-82: replace(pos, count, "literal", n).
    if (member == "replace" && nargs == 4 && isInt(0) && isInt(1) &&
        isa<StringLiteral>(c.getArg(first + 2)->IgnoreParenImpCasts()) && isInt(3) && !isChar(3)) {
      if (!isPath(object)) return fail("std::string::replace on a temporary");
      TRY(pos, expr(c.getArg(first)));
      TRY(cnt, expr(c.getArg(first + 1)));
      TRY(x, replacement(spec, c, first + 2, first + 4));
      return stringReplace(spec, object, pos, cnt, x, "replace");
    }
    if (member == "insert" && nargs == 2 && c.getArg(first)->getType()->isIntegerType() &&
        !c.getArg(first + 1)->getType()->isIntegerType()) {
      if (!isPath(object)) return fail("std::string::insert on a temporary");
      TRY(pos, expr(c.getArg(first)));
      TRY(x, stringArg(spec, c.getArg(first + 1)));
      return stringReplace(spec, object, pos, "0ul", x, "insert");
    }
    // s[s.size()] på en const sträng är definierat och ger '\0' ([string.access]).
    // Bara const-överlagringen: den ger const char&, så ingen skrivning når dit.
    if (member == "operator[]" && nargs == 1 && md.isConst() && isPath(object)) {
      TRY(o, objectExpr(object));
      TRY(i, expr(c.getArg(first)));
      if (std::string key = "pork_nul"; std::ranges::none_of(out_.decls, [&](const auto& d) { return d.first == key; }))
        out_.decls.emplace_back(key, "static const char pork_nul = 0;\n");
      return "(*({ unsigned long pork_si = (" + i + "); __CPROVER_assert(pork_si <= " + o + ".size, " +
             quoted("precondition of 'std::string::operator[]': index <= size()") + "); pork_si < " + o +
             ".size ? (const char*)&" + o + ".data[pork_si] : &pork_nul; }))";
    }
    return vectorCall(c, md, object, first, spec);
  }

  // SLV-47: (n, x) och (n) för std::vector/std::string; nullopt för andra
  // konstruktorer.
  // Sekvens ur en klammerlista (std::initializer_list<T> som första argument,
  // resten standardargument): elementen i tur och ordning. Fler än
  // --vector-bound element är ett fynd, som för push_back.
  std::optional<Text> listConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec) {
    if (c.getNumArgs() < 1) return std::nullopt;
    for (unsigned i = 1; i < c.getNumArgs(); ++i)
      if (!isa<CXXDefaultArgExpr>(c.getArg(i))) return std::nullopt;
    const auto* sl = dyn_cast<CXXStdInitializerListExpr>(c.getArg(0)->IgnoreImplicit());
    if (sl == nullptr) return std::nullopt;
    const auto* il = dyn_cast<InitListExpr>(sl->getSubExpr()->IgnoreImplicit());
    if (il == nullptr) return Text(fail("constructor of " + recordName(spec) + " from a list that is not a literal list"));
    return listSequence(*il, c.getType(), spec);
  }

  // Sekvensen (typ `type`) med elementen i listan, i tur och ordning.
  Text listSequence(const InitListExpr& lst, QualType type, const ClassTemplateSpecializationDecl& spec) {
    const InitListExpr* il = &lst;
    auto name = cType(type);
    if (!name) return Text(std::unexpected(name.error()));
    auto empty = zero(type);
    if (!empty) return empty;
    std::string t = "pork_lv" + std::to_string(++loops_);
    std::string body = "({ " + *name + " " + t + " = " + *empty + "; ";
    unsigned n = il->getNumInits();
    if (auto big = tooLarge(sequenceName(spec), n, il->getBeginLoc())) return fail(*big);
    for (unsigned k = 0; k < n; ++k) {
      auto x = optionalPayload(il->getInit(k), optionalValue(spec));
      if (!x) return x;
      if (k < capacity()) body += t + ".data[" + std::to_string(k) + "] = " + *x + "; ";
    }
    unsigned kept = std::min<unsigned>(n, capacity());
    return Text(body + t + ".size = " + std::to_string(kept) + "ul; " + t + "; })");
  }

  std::optional<Text> countConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec) {
    const CXXConstructorDecl* ctor = c.getConstructor();
    unsigned given = 0;
    for (unsigned i = 0; i < c.getNumArgs(); ++i)
      if (!isa<CXXDefaultArgExpr>(c.getArg(i))) ++given;
    if (given < 1 || given > 2 || ctor->getNumParams() < given) return std::nullopt;
    if (!ctor->getParamDecl(0)->getType()->isIntegerType()) return std::nullopt;
    bool isString = stringSpec(&spec) != nullptr;
    if (given == 1 && isString) return std::nullopt;  // basic_string(n) finns inte
    if (given == 2) {
      QualType vt = ctor->getParamDecl(1)->getType().getNonReferenceType().getUnqualifiedType();
      if (!ctx_.hasSameType(vt.getCanonicalType(), optionalValue(spec).getCanonicalType())) return std::nullopt;
    }
    if (auto big = tooLarge(sequenceName(spec), c.getArg(0))) return Text(fail(*big));
    auto name = cType(c.getType());
    if (!name) return Text(std::unexpected(name.error()));
    auto n = expr(c.getArg(0));
    if (!n) return n;
    Text x = given == 2 ? optionalPayload(c.getArg(1), optionalValue(spec)) : valueInit(optionalValue(spec));
    if (!x) return x;
    auto empty = zero(c.getType());
    if (!empty) return empty;
    std::string k = std::to_string(++loops_);
    std::string t = "pork_nv" + k, count = "pork_nn" + k;
    return Text("({ unsigned long " + count + " = (unsigned long)(" + *n + "); " + *name + " " + t + " = " + *empty +
                "; __CPROVER_assert(" + count + " <= " + bound() + ", " + quoted(vectorGrowMessage(sequenceName(spec))) +
                "); " + optionalHelper(*name) + "__assign(&" + t + ", " + count + ", " + *x + "); " + t + "; })");
  }

  // Jämförelser på std::strong_ordering/weak_ordering (SLV-60): mot literalen 0
  // (`o < 0`, `0 > o`) eller två ordningar (`o == std::strong_ordering::less`).
  std::optional<Text> orderingFunction(const CallExpr& c) {
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
    if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
    QualType a = c.getArg(0)->getType(), b = c.getArg(1)->getType();
    if (!(isOrdering(a) && (isOrdering(b) || isLiteralZero(b))) && !(isLiteralZero(a) && isOrdering(b)))
      return std::nullopt;
    OverloadedOperatorKind op = oc->getOperator();
    const char* sym = op == OO_EqualEqual ? "==" : op == OO_ExclaimEqual ? "!=" : op == OO_Less ? "<"
                      : op == OO_LessEqual ? "<=" : op == OO_Greater ? ">" : op == OO_GreaterEqual ? ">=" : nullptr;
    if (sym == nullptr) return std::nullopt;
    auto side = [&](const Expr* e) -> Text {
      if (isLiteralZero(e->getType())) return std::string("0");
      return expr(e);
    };
    auto x = side(c.getArg(0));
    if (!x) return x;
    auto y = side(c.getArg(1));
    if (!y) return y;
    return Text("(" + *x + " " + sym + " " + *y + ")");
  }

  // Fria funktioner på std::string: ==, != och +.
  std::optional<Text> stringFunction(const CallExpr& c) {
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
    if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
    const Expr* a = c.getArg(0);
    const Expr* b = c.getArg(1);
    const ClassTemplateSpecializationDecl* spec = stringSpec(a->getType());
    if (spec == nullptr) spec = stringSpec(b->getType());
    if (spec == nullptr) return std::nullopt;
    OverloadedOperatorKind op = oc->getOperator();
    bool order = op == OO_Less || op == OO_LessEqual || op == OO_Greater || op == OO_GreaterEqual || op == OO_Spaceship;
    if (op != OO_EqualEqual && op != OO_ExclaimEqual && op != OO_Plus && !order) return std::nullopt;
    auto name = cType(ctx_.getCanonicalTagType(spec));
    if (!name) return Text(std::unexpected(name.error()));
    auto x = stringArg(*spec, a);
    if (!x) return x;
    auto y = stringArg(*spec, b);
    if (!y) return y;
    if (order) return seqOrder(op, *name, *x, *y);
    if (op == OO_Plus) {
      auto app = stringAppend(*spec, "pork_sa", *y);
      if (!app) return app;
      return Text("({ " + *name + " pork_sa = " + *x + "; " + *app + "; pork_sa; })");
    }
    return Text(std::string(op == OO_ExclaimEqual ? "!" : "") + optionalHelper(*name) + "__eq(" + *x + ", " + *y + ")");
  }

  // Värdeinitiering T{} (resize(n)): fältinitierare, annars värdeinitierade fält.
  Text valueInit(QualType t) {
    t = t.getCanonicalType().getUnqualifiedType();
    if (optionalSpec(t) || sequenceSpec(t) || uniqueSpec(t) || assocSpec(t)) return zero(t);
    if (const auto* spec = variantSpec(t)) return variantDefault(*spec);
    if (const auto* spec = tupleSpec(t)) {
      TRY(ct, cType(t));
      std::string parts;
      std::vector<QualType> els = tupleElements(*spec);
      for (std::size_t i = 0; i < els.size(); ++i) {
        TRY(x, valueInit(els[i]));
        parts += (i ? ", " : "") + x;
      }
      return "((" + ct + "){" + (parts.empty() ? "0" : parts) + "})";
    }
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr) return zero(t);
    rd = rd->getDefinition();
    if (rd == nullptr) return fail("incomplete type " + t.getAsString());
    if (sm_.isInSystemHeader(rd->getLocation())) return fail("value of " + recordName(*rd));
    if (rd->hasUserProvidedDefaultConstructor()) return fail("user-provided constructor of " + recordName(*rd));
    if (auto p = baseConstructorProblem(*rd)) return fail(*p);
    TRY(ct, cType(t));
    // SLV-87: designerat, i structens ordning (basernas fält först).
    std::string parts;
    for (const FieldDecl* f : allFields(*rd)) {
      std::string v;
      if (f->hasInClassInitializer()) {
        TRY(x, fieldInit(*f, f->getInClassInitializer()));
        v = x;
      } else {
        TRY(x, valueInit(f->getType()));
        v = x;
      }
      parts += (parts.empty() ? "." : ", .") + f->getNameAsString() + " = " + v;
    }
    if (parts.empty()) return "(" + ct + "){0}";
    return "(" + ct + "){" + parts + "}";
  }

  // std::span<const T>: { size, const T* data }. Namnet från spanens USR, så
  // att anropare och anropad i olika TU:er får samma typ.
  Text spanStruct(const ClassTemplateSpecializationDecl& spec) {
    std::string name = "struct p_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
    if (types_.contains(name)) return name;
    // SLV-67: en fast storlek N ska rymmas inom gränsen: loopar och index
    // över spans begränsas till --vector-bound.
    if (std::optional<uint64_t> n = spanExtent(spec); n && *n > capacity())
      return fail(recordName(spec) + " with extent " + std::to_string(*n) + " above --vector-bound + --vector-growth");
    TRY(et, cType(spanElement(spec)));
    types_.insert(name);
    out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n  " + (writableSpan(spec) ? "" : "const ") + et +
                                      " *data;\n};\n");
    return name;
  }

  static std::string spanMessage(const std::string& op) {
    if (op == "front" || op == "back") return "precondition of 'std::span::" + op + "': !empty()";
    return "precondition of 'std::span::" + op + "': index < size()";
  }

  // Metoder på en span (SLV-96): en parameter eller lokal är en väg; annars (ett
  // anropsresultat, `s.subspan(1)[0]`) en kopia i en statement expression.
  // subspan/first/last ger en ny {size, data} med förvillkoren i [span.sub].
  bool innerPart_ = false;  // SLV-120: translating the inner part of a chain

  // SLV-120: `std::span<const T>(a)` over an owned array larger than the
  // model (SLV-68 declines it), when it is only the object of subspan, first
  // or last: the array, else nullptr.
  const Expr* largeArraySpan(const Expr* object, uint64_t& n) const {
    const Expr* e = object;
    for (;;) {
      e = e->IgnoreImplicit()->IgnoreParens();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
      else if (const auto* f = dyn_cast<CXXFunctionalCastExpr>(e)) e = f->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
      else break;
    }
    const auto* ce = dyn_cast<CXXConstructExpr>(e);
    if (ce == nullptr || ce->getNumArgs() != 1 || silverSpanSpec(ce->getType()) == nullptr) return nullptr;
    const Expr* src = ce->getArg(0)->IgnoreParenImpCasts();
    const ConstantArrayType* at = ownedArray(src->getType());
    if (at == nullptr || !isPath(src) ||
        !ctx_.hasSameUnqualifiedType(at->getElementType(), spanElement(*silverSpanSpec(ce->getType()))))
      return nullptr;
    n = at->getSize().getZExtValue();
    return n > capacity() ? src : nullptr;
  }

  Text spanCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
    std::string member = memberName(md);
    bool named = silverSpanParam(object) != nullptr || silverSpanLocal(object) != nullptr;
    if (!named && silverSpanSpec(object->getType()) == nullptr)
      return fail("std::span::" + member + " on something else than a span");
    // SLV-120: a part of a large owned array. The whole span exists only in
    // this call; the part it gives is a span like any other, so it has at
    // most --vector-bound elements (the size every proof of a span assumes).
    uint64_t arrayN = 0;
    bool narrowing = member == "subspan" || member == "first" || member == "last";
    const Expr* array = narrowing ? largeArraySpan(object, arrayN) : nullptr;
    // A chain (`std::span(a).subspan(k).first<16>()`): the inner part may be
    // large, only the part this call gives is bounded.
    bool chained = false;
    if (narrowing && array == nullptr)
      if (const auto* inner = dyn_cast<CXXMemberCallExpr>(object->IgnoreImplicit()->IgnoreParens()))
        if (const auto* imd = inner->getMethodDecl(); imd != nullptr && silverSpanSpec(inner->getType()) != nullptr) {
          std::string im = memberName(*imd);
          uint64_t ignored = 0;
          chained = (im == "subspan" || im == "first" || im == "last") &&
                    largeArraySpan(inner->getImplicitObjectArgument(), ignored) != nullptr;
        }
    bool bounded = (array != nullptr || chained) && !innerPart_;
    std::string value;
    if (array != nullptr) {
      TRY(st, cType(object->getType().getNonReferenceType().getUnqualifiedType()));
      TRY(a, expr(array));
      value = "((" + st + "){" + std::to_string(arrayN) + "ul, (" + a + ").v})";
    } else {
      bool outer = innerPart_;
      innerPart_ = chained;
      auto v = objectExpr(object);
      innerPart_ = outer;
      if (!v) return v;
      value = *v;
    }
    auto partBound = [&](const std::string& size) -> std::string {
      if (!bounded) return "";
      return "__CPROVER_assert(" + size + " <= " + inputBound() + ", " +
             quoted("a part of an array as a std::span has at most --vector-bound elements") + "); ";
    };
    std::string o = value, pre;
    if (!named) {
      TRY(st, cType(object->getType().getNonReferenceType().getUnqualifiedType()));
      o = "pork_sp" + std::to_string(++loops_);
      pre = st + " " + o + " = " + value + "; ";
    }
    // Argument i, utan ett standardargument (subspan(off) = subspan(off, dynamic_extent)).
    std::vector<const Expr*> args;
    for (unsigned i = first; i < c.getNumArgs(); ++i)
      if (!isa<CXXDefaultArgExpr>(c.getArg(i))) args.push_back(c.getArg(i));
    std::size_t nargs = args.size();
    auto result = [&](const std::string& body) { return pre.empty() ? body : "({ " + pre + body + "; })"; };
    if (member == "size" && nargs == 0) return result(o + ".size");
    if (member == "empty" && nargs == 0) return result("(" + o + ".size == 0)");
    // first<N>() and last<N>(): the count is the template argument.
    std::optional<std::string> fixedCount;
    if ((member == "first" || member == "last") && nargs == 0)
      if (const TemplateArgumentList* ta = md.getTemplateSpecializationArgs();
          ta != nullptr && ta->size() == 1 && ta->get(0).getKind() == TemplateArgument::Integral)
        fixedCount = llvm::toString(ta->get(0).getAsIntegral(), 10) + "ul";
    if ((member == "subspan" && (nargs == 1 || nargs == 2)) ||
        ((member == "first" || member == "last") && (nargs == 1 || fixedCount))) {
      TRY(rt, cType(c.getType()));
      std::string k = "pork_sk" + std::to_string(++loops_);
      std::string decl = pre, cond, size, data;
      if (fixedCount) {
        decl += "unsigned long " + k + " = " + *fixedCount + "; ";
      } else {
        TRY(a, expr(args[0]));
        decl += "unsigned long " + k + " = " + a + "; ";
      }
      if (member == "subspan") {
        cond = k + " <= " + o + ".size";
        std::string message = "precondition of 'std::span::subspan': offset <= size()";
        if (nargs == 2) {
          std::string n = "pork_sn" + std::to_string(loops_);
          TRY(b, expr(args[1]));
          decl += "unsigned long " + n + " = " + b + "; ";
          cond += " && " + n + " <= " + o + ".size - " + k;
          message = "precondition of 'std::span::subspan': offset <= size() && count <= size() - offset";
          size = n;
        } else {
          size = o + ".size - " + k;
        }
        data = o + ".data + " + k;
        return "({ " + decl + "__CPROVER_assert(" + cond + ", " + quoted(message) + "); " + partBound(size) + "(" + rt +
               "){" + size + ", " + data + "}; })";
      }
      cond = k + " <= " + o + ".size";
      data = member == "first" ? o + ".data" : o + ".data + (" + o + ".size - " + k + ")";
      return "({ " + decl + "__CPROVER_assert(" + cond + ", " +
             quoted("precondition of 'std::span::" + member + "': count <= size()") + "); " + partBound(k) + "(" + rt +
             "){" + k + ", " + data + "}; })";
    }
    std::string cond, slot;
    if ((member == "front" || member == "back") && nargs == 0) {
      cond = o + ".size > 0";
      slot = member == "front" ? "0" : o + ".size - 1";
    } else if (member == "operator[]" && nargs == 1) {
      TRY(i, expr(args[0]));
      if (named) {
        cond = "(" + i + ") < " + o + ".size";
        slot = "(" + i + ")";
      } else {
        std::string ix = "pork_si" + std::to_string(++loops_);
        pre += "unsigned long " + ix + " = " + i + "; ";
        cond = ix + " < " + o + ".size";
        slot = ix;
      }
    } else {
      return fail("std::span::" + member + " is not supported");
    }
    if (!named)
      return "({ " + pre + "__CPROVER_assert(" + cond + ", " + quoted(spanMessage(member)) + "); " + o + ".data[" +
             slot + "]; })";
    return "(*(__CPROVER_assert(" + cond + ", " + quoted(spanMessage(member)) + "), &" + o + ".data[" + slot + "]))";
  }

  // span<const T> skapad vid ett anrop: från en vektor (som är en väg) pekar
  // den in i vektorns data, från en annan span-parameter är den en kopia.
  // SLV-83: från en temporär vektor (`f(make_bytes())`) pekar spannet in i en
  // sammansatt literal `(V[1]){ e }`, som i C lever till det omslutande
  // blockets slut, minst lika länge som temporären i C++ (satsens slut).
  Text spanFrom(QualType spanType, const Expr* src) {
    if (silverSpanParam(src) != nullptr) return expr(src);
    TRY(t, cType(spanType));
    TRY(v, expr(src));
    if (isPath(src)) return "((" + t + "){" + v + ".size, " + v + ".data})";
    TRY(vt, cType(src->getType().getUnqualifiedType()));
    std::string h = optionalHelper(t) + "__from_temporary";
    if (!types_.contains(h)) {
      types_.insert(h);
      out_.decls.emplace_back(h, "static " + t + " " + h + "(const " + vt + " *v)\n{\n  return (" + t +
                                     "){v->size, v->data};\n}\n");
    }
    return h + "((" + vt + "[1]){" + v + "})";
  }

  // --- std::string_view (SLV-45) -----------------------------------------------

  // { size, const char* data }, som en span<const char>. size <= N gäller
  // alltid: en vy kommer från en sträng (size <= N), en literal som
  // kontrolleras vid skapandet, en del av en annan vy eller testramen.
  Text viewStruct(const ClassTemplateSpecializationDecl& spec) {
    std::string name = "struct p_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
    if (types_.contains(name)) return name;
    types_.insert(name);
    out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n  const char *data;\n};\n");
    std::string h = optionalHelper(name);
    out_.decls.emplace_back(h + "__eq", "static _Bool " + h + "__eq(" + name + " a, " + name + " b)\n{\n" +
                                            "  if (a.size != b.size) return 0;\n  for (unsigned long i = 0; i < a.size && i < " +
                                            bound() + "; ++i)\n    if (a.data[i] != b.data[i]) return 0;\n  return 1;\n}\n");
    return name;
  }

  static std::string viewMessage(const std::string& op, const std::string& cond) {
    return "precondition of 'std::string_view::" + op + "': " + cond;
  }

  // "abc" som vy: tecknen fram till första NUL (konstruktorn tar const char*
  // och räknar med traits::length) i en statisk array, som i C++ lever hela
  // programmet. Längre än N: ett fynd, och bara de första N tecknen.
  Text viewLiteral(QualType viewType, const StringLiteral& lit) {
    TRY(name, cType(viewType));
    llvm::StringRef bytes = lit.getBytes();
    bytes = bytes.take_until([](char ch) { return ch == '\0'; });
    std::size_t n = std::min<std::size_t>(bytes.size(), capacity());
    std::string data;
    for (std::size_t i = 0; i < n; ++i) data += std::to_string(static_cast<int>(static_cast<signed char>(bytes[i]))) + ", ";
    std::string array = "pork_lit_" + hash8(bytes.take_front(n).str()) + "_" + std::to_string(n);
    out_.decls.emplace_back(array, "static const char " + array + "[] = {" + data + "0};\n");
    std::string value = "((" + name + "){" + std::to_string(n) + "ul, " + array + "})";
    if (bytes.size() <= capacity()) return value;
    return "(__CPROVER_assert(0, " +
           quoted("std::string_view longer than " + std::to_string(capacity()) +
                  " characters (raise --vector-growth)") +
           "), " + value + ")";
  }

  // Varför en vy in i e (en std::string som är en väg) skulle peka på en
  // kopia i C, eller nullopt. `const T&`-parametrar och *this i en const-metod
  // är värden i C; en lokal const-referens kan vara en kopia (SLV-42).
  std::optional<std::string> viewSourceProblem(const Expr* e) const {
    for (;;) {
      e = strip(e);
      if (const auto* c = dyn_cast<ImplicitCastExpr>(e);
          c != nullptr && (c->getCastKind() == CK_LValueToRValue || c->getCastKind() == CK_NoOp ||
                           c->getCastKind() == CK_UncheckedDerivedToBase || c->getCastKind() == CK_DerivedToBase)) {
        e = c->getSubExpr();
        continue;
      }
      if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
        const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
        if (vd == nullptr || !vd->hasLocalStorage()) return "std::string_view into a variable with static storage";
        if (const auto* ref = vd->getType()->getAs<ReferenceType>()) {
          if (pointers_.contains(vd)) return std::nullopt;
          if (isa<ParmVarDecl>(vd) && ref->getPointeeType().isConstQualified())
            return "std::string_view into a const std::string& parameter";
          return "std::string_view into a local const reference";
        }
        return std::nullopt;
      }
      if (isa<CXXThisExpr>(e)) {
        if (selfIsPointer()) return std::nullopt;
        return "std::string_view into *this of a const method";
      }
      if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_Deref) {
        e = u->getSubExpr();
        continue;
      }
      if (const auto* m = dyn_cast<MemberExpr>(e)) {
        const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
        if (f == nullptr) return "std::string_view into this expression";
        if (f->getType()->isReferenceType()) return std::nullopt;  // en pekare i C (kontextreferens)
        e = m->getBase();
        continue;
      }
      if (const auto* c = dyn_cast<CXXMemberCallExpr>(e)) {  // v[i], front(), value(): elementet i objektet
        e = c->getImplicitObjectArgument();
        continue;
      }
      if (const auto* c = dyn_cast<CXXOperatorCallExpr>(e); c != nullptr && c->getNumArgs() >= 1 &&
                                                            (c->getOperator() == OO_Subscript || c->getOperator() == OO_Star)) {
        e = c->getArg(0);
        continue;
      }
      return "std::string_view into this expression";
    }
  }

  // std::string -> std::string_view (operator basic_string_view): en vy in i
  // strängens data. Strängen ska vara en väg vars lagring är densamma i C.
  Text viewFromString(QualType viewType, const Expr* object) {
    if (!isPath(object)) return fail("std::string_view into a temporary std::string");
    if (auto why = viewSourceProblem(object)) return fail(*why);
    TRY(t, cType(viewType));
    TRY(o, expr(object));
    return "((" + t + "){" + o + ".size, " + o + ".data})";
  }

  Text viewConstruct(const CXXConstructExpr& c) {
    const CXXConstructorDecl* ctor = c.getConstructor();
    if (ctor->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
    if (c.getNumArgs() == 0) return zero(c.getType());
    if (c.getNumArgs() == 1 && ctor->getNumParams() == 1)
      if (const StringLiteral* lit = stringLiteralArg(c.getArg(0), ctor->getParamDecl(0)->getType()))
        return viewLiteral(c.getType(), *lit);
    return fail("constructor of std::string_view");
  }

  // std::string(v): tecknen kopieras; längre än N är ett fynd (som +=).
  Text stringFromView(QualType stringType, const Expr* view) {
    TRY(st, cType(stringType));
    TRY(vt, cType(view->getType().getNonReferenceType().getUnqualifiedType()));
    TRY(v, expr(view));
    TRY(z, zero(stringType));
    std::string k = std::to_string(++loops_);
    std::string fv = "pork_fv" + k, fs = "pork_fs" + k, fi = "pork_fi" + k;
    return "({ " + vt + " " + fv + " = " + v + "; " + st + " " + fs + " = " + z + "; __CPROVER_assert(" + fv +
           ".size <= " + bound() + ", " + quoted(vectorGrowMessage("std::string")) + "); for (unsigned long " + fi +
           " = 0; " + fi + " < " + fv + ".size && " + fi + " < " + bound() + "; ++" + fi + ") " + fs + ".data[" + fi +
           "] = " + fv + ".data[" + fi + "]; " + fs + ".size = " + fv + ".size <= " + bound() + " ? " + fv + ".size : " +
           bound() + "; " + fs + "; })";
  }

  // Metoder på en vy. Objektet utvärderas en gång (en temporär), utom där
  // metoden ändrar vyn (remove_prefix/suffix, =): där är det en väg.
  Text viewCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
    if (auto r = searchCall(c, md, object, first, nullptr)) return *r;
    std::string member = memberName(md);
    unsigned nargs = c.getNumArgs() - first;
    auto given = [&](unsigned i) { return i < nargs && !isa<CXXDefaultArgExpr>(c.getArg(first + i)); };
    TRY(vt, cType(object->getType().getNonReferenceType().getUnqualifiedType()));
    TRY(o, objectExpr(object));
    std::string k = std::to_string(++loops_);
    std::string w = "pork_vw" + k;
    if ((member == "size" || member == "length") && nargs == 0) return "(" + o + ").size";
    if (member == "empty" && nargs == 0) return "((" + o + ").size == 0)";
    if ((member == "operator[]" || member == "at" || member == "front" || member == "back") &&
        nargs == (member == "operator[]" || member == "at" ? 1u : 0u)) {
      std::string index = member == "front" ? "0ul" : member == "back" ? w + ".size - 1" : "";
      if (index.empty()) {
        TRY(i, expr(c.getArg(first)));
        index = "(unsigned long)(" + i + ")";
      }
      std::string i = "pork_vi" + k;
      std::string cond = member == "front" || member == "back" ? w + ".size > 0" : i + " < " + w + ".size";
      std::string msg = viewMessage(member, member == "front" || member == "back" ? "!empty()" : "index < size()");
      return "(*({ " + vt + " " + w + " = " + o + "; unsigned long " + i + " = " + index + "; " +
             check(cond, msg, member == "at" ? "std::out_of_range" : "") + "; &" + w + ".data[" + i + "]; }))";
    }
    if (member == "substr" && nargs <= 2) {
      std::string pos = "0ul";
      if (given(0)) {
        TRY(x, expr(c.getArg(first)));
        pos = "(unsigned long)(" + x + ")";
      }
      std::string pv = "pork_vp" + k, rv = "pork_vr" + k;
      std::string limit;
      if (given(1)) {
        TRY(x, expr(c.getArg(first + 1)));
        limit = "if ((unsigned long)(" + x + ") < " + rv + ") " + rv + " = (unsigned long)(" + x + "); ";
      }
      // pos > size() kastar std::out_of_range ([string.view.ops]): ett fynd (SLV-43).
      return "({ " + vt + " " + w + " = " + o + "; unsigned long " + pv + " = " + pos + "; __CPROVER_assert(" + pv +
             " <= " + w + ".size, " + quoted(viewMessage("substr", "pos <= size()")) + "); if (" + pv + " > " + w +
             ".size) " + pv + " = " + w + ".size; unsigned long " + rv + " = " + w + ".size - " + pv + "; " + limit +
             "(" + vt + "){" + rv + ", " + w + ".data + " + pv + "}; })";
    }
    if ((member == "remove_prefix" || member == "remove_suffix") && nargs == 1) {
      if (!isPath(object)) return fail("std::string_view::" + member + " on a temporary");
      TRY(x, expr(c.getArg(first)));
      std::string nv = "pork_vn" + k;
      std::string move = member == "remove_prefix" ? o + ".data = " + o + ".data + " + nv + "; " : "";
      return "({ unsigned long " + nv + " = (unsigned long)(" + x + "); __CPROVER_assert(" + nv + " <= " + o +
             ".size, " + quoted(viewMessage(member, "n <= size()")) + "); if (" + nv + " <= " + o + ".size) { " + move +
             o + ".size = " + o + ".size - " + nv + "; } })";
    }
    if (member == "operator=" && nargs == 1) {
      if (!isPath(object)) return fail("std::string_view::operator= on a temporary");
      TRY(x, expr(c.getArg(first)));
      return "(" + o + " = " + x + ")";
    }
    return fail("std::string_view::" + member + " is not supported");
  }

  // Fria funktioner på vyer: == och !=.
  std::optional<Text> viewFunction(const CallExpr& c) {
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
    if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
    if (viewSpec(c.getArg(0)->getType()) == nullptr || viewSpec(c.getArg(1)->getType()) == nullptr) return std::nullopt;
    OverloadedOperatorKind op = oc->getOperator();
    bool order = op == OO_Less || op == OO_LessEqual || op == OO_Greater || op == OO_GreaterEqual || op == OO_Spaceship;
    if (op != OO_EqualEqual && op != OO_ExclaimEqual && !order) return std::nullopt;
    auto name = cType(c.getArg(0)->getType().getNonReferenceType().getUnqualifiedType());
    if (!name) return Text(std::unexpected(name.error()));
    auto x = expr(c.getArg(0));
    if (!x) return x;
    auto y = expr(c.getArg(1));
    if (!y) return y;
    if (order) return seqOrder(op, *name, *x, *y);
    return Text(std::string(op == OO_ExclaimEqual ? "!" : "") + optionalHelper(*name) + "__eq(" + *x + ", " + *y + ")");
  }

  // Statisk kontroll av modellens plats: en sekvens med ett konstant antal
  // element större än platsen (--vector-bound + --vector-growth) kan aldrig
  // byggas i modellen, så Silver avböjs utan bevisaren, med raden och den gräns
  // som räcker. Ett antal som inte är konstant prövas av bevisaren som förut.
  std::optional<std::string> tooLarge(const std::string& seq, std::uint64_t count, SourceLocation at) const {
    if (count <= capacity()) return std::nullopt;
    PresumedLoc p = sm_.getPresumedLoc(sm_.getExpansionLoc(at));
    std::string where = p.isValid() ? " at " + llvm::sys::path::filename(p.getFilename()).str() + ":" +
                                          std::to_string(p.getLine())
                                    : "";
    return std::string(kModelLimit) + seq + " of " + std::to_string(count) + " elements" + where +
           " is larger than the model (" + std::to_string(capacity()) + "; raise --vector-bound to " +
           std::to_string(count) + ")";
  }
  std::optional<std::string> tooLarge(const std::string& seq, const Expr* n) const {
    Expr::EvalResult r;
    if (n->isValueDependent() || !n->EvaluateAsInt(r, ctx_)) return std::nullopt;
    const llvm::APSInt& v = r.Val.getInt();
    if (v.isNegative() || v.getActiveBits() > 64) return std::nullopt;
    return tooLarge(seq, v.getZExtValue(), n->getExprLoc());
  }

  std::string vectorGrowMessage(const std::string& seq = "std::vector") const {
    return seq + " may grow beyond " + std::to_string(capacity()) + " elements (raise --vector-growth)";
  }

  static std::string vectorMessage(const std::string& seq, const std::string& op) {
    if (op == "front" || op == "back") return "precondition of '" + seq + "::" + op + "': !empty()";
    return "precondition of '" + seq + "::" + op + "': index < size()";
  }

  // Elementets uttryck (o, i) -> (kontroll, o.data[i]) för v[i], at, front, back.
  // `object` är objektets C-text, `path` om den får utvärderas två gånger.
  Text vectorElement(const std::string& seq, const std::string& member, const std::string& o, bool path,
                     const std::string& index, const std::string& helper) {
    std::string cond, slot;
    if (member == "front" || member == "back") {
      cond = o + ".size > 0";
      slot = member == "front" ? "0" : o + ".size - 1";
    } else {
      cond = index + " < " + o + ".size";
      slot = index;
    }
    if (!path) {
      // Ett värde (t.ex. ett returvärde): en kopia, och kontrollen vid anropet
      // (inte i en hjälpfunktion), så att fyndet får källraden.
      std::string t = "pork_seq" + std::to_string(++loops_);
      std::string ix = "pork_seqi" + std::to_string(loops_);
      std::string decl = "struct " + helper + " " + t + " = " + o + "; ";
      if (member == "front" || member == "back") {
        cond = t + ".size > 0";
        slot = member == "front" ? "0" : t + ".size - 1";
      } else {
        decl += "unsigned long " + ix + " = " + index + "; ";
        cond = ix + " < " + t + ".size";
        slot = ix;
      }
      return "({ " + decl + check(cond, vectorMessage(seq, member), member == "at" ? "std::out_of_range" : "") + "; " +
             t + ".data[" + slot + "]; })";
    }
    // STN-20: ett index med en sidoeffekt (`v[i++]`) räknas ut en gång.
    if (index.find("/*pork_se") != std::string::npos) {
      std::string ix = "pork_seqi" + std::to_string(++loops_);
      return "(*({ unsigned long " + ix + " = " + index + "; " +
             check(ix + " < " + o + ".size", vectorMessage(seq, member), member == "at" ? "std::out_of_range" : "") +
             "; &" + o + ".data[" + ix + "]; }))";
    }
    return "(*(" + check(cond, vectorMessage(seq, member), member == "at" ? "std::out_of_range" : "") + ", &" + o +
           ".data[" + slot + "]))";
  }

  // SLV-103: std::priority_queue<T, std::vector<T>, Compare> är vektorns
  // struct ({ size, data[N] }), elementen i den ordning de kom. top() är ett
  // största element enligt jämföraren (det första av dem; vilket av flera
  // lika som C++ ger är ospecificerat men de är lika i ordningen), pop() tar
  // bort det genom att flytta det sista elementet dit. Ingen heap: bara
  // värdena och storleken syns utåt. Jämföraren: std::less eller
  // std::greater (<T>, <>, std::ranges::) på heltal, enum och std::pair av
  // dem; annat avböjs.
  struct QueueOrder {
    QualType element;
    bool greater;
  };

  Text queueOrderLess(QualType t, const std::string& a, const std::string& b) {
    t = t.getCanonicalType().getUnqualifiedType();
    if (t->isIntegralOrEnumerationType()) return "(" + a + " < " + b + ")";
    if (const auto* spec = tupleSpec(t); spec != nullptr && spec->getName() == "pair") {
      std::vector<QualType> el = tupleElements(*spec);
      TRY(f, queueOrderLess(el[0], a + ".first", b + ".first"));
      TRY(r, queueOrderLess(el[0], b + ".first", a + ".first"));
      TRY(g, queueOrderLess(el[1], a + ".second", b + ".second"));
      return "(" + f + " || (!" + r + " && " + g + "))";
    }
    return fail("std::priority_queue of " + t.getAsString() +
                " (the model orders integers, enumerations and std::pair of them; not translated yet)");
  }

  std::expected<QueueOrder, std::string> queueOrder(const ClassTemplateSpecializationDecl& spec) {
    const TemplateArgumentList& args = spec.getTemplateArgs();
    QualType element = args[0].getAsType();
    if (vectorSpec(args[1].getAsType()) == nullptr)
      return std::unexpected("std::priority_queue over " + args[1].getAsType().getAsString() +
                             " (the model is over std::vector; not translated yet)");
    QualType cmp = args[2].getAsType().getCanonicalType();
    const CXXRecordDecl* rd = cmp->getAsCXXRecordDecl();
    std::string name = rd != nullptr ? rd->getQualifiedNameAsString() : "";
    std::string shown = rd != nullptr ? recordName(*rd) : cmp.getAsString();
    if (name == "std::less" || name == "std::ranges::less") return QueueOrder{element, false};
    if (name == "std::greater" || name == "std::ranges::greater") return QueueOrder{element, true};
    // [alg.sorting]: jämföraren ska vara en strikt svag ordning; <=, >=, == och
    // != är inte det (a <= a är sant), så kön är odefinierad.
    for (const char* bad : {"less_equal", "greater_equal", "equal_to", "not_equal_to"})
      if (name == std::string("std::") + bad || name == std::string("std::ranges::") + bad)
        return std::unexpected("std::priority_queue with the comparator " + shown +
                               ", which is not a strict weak ordering ([alg.sorting])");
    return std::unexpected("std::priority_queue with the comparator " + shown +
                           " (the model knows std::less and std::greater; not translated yet)");
  }

  Text priorityQueueStruct(const ClassTemplateSpecializationDecl& spec) {
    auto order = queueOrder(spec);
    if (!order) return fail(order.error());
    TRY(name, cType(spec.getTemplateArgs()[1].getAsType()));
    std::string h = optionalHelper(name);
    if (types_.contains(h + "__best")) return name;
    types_.insert(h + "__best");
    out_.assumptions.insert("std::priority_queue size <= " + std::to_string(options_.vectorBound));
    TRY(et, cType(order->element));
    // Index för ett största element: det första b där inget senare är större.
    TRY(lt, order->greater ? queueOrderLess(order->element, "o->data[i]", "o->data[b]")
                           : queueOrderLess(order->element, "o->data[b]", "o->data[i]"));
    out_.decls.emplace_back(h + "__best", "static unsigned long " + h + "__best(const " + name +
                                              "* o)\n{\n  unsigned long b = 0;\n  for (unsigned long i = 1; i < o->size && i < " +
                                              bound() + "; ++i)\n    if (" + lt + ") b = i;\n  return b;\n}\n");
    return name;
  }

  Text priorityQueueCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                         const ClassTemplateSpecializationDecl& spec) {
    TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
    std::string h = optionalHelper(name);
    std::string member = memberName(md);
    const std::string q = "std::priority_queue";
    QualType vt = spec.getTemplateArgs()[0].getAsType();
    if (isThis(object)) return fail(q + " as 'this'");
    TRY(o, objectExpr(object));
    unsigned nargs = c.getNumArgs() - first;
    if (member == "size" && nargs == 0) return o + ".size";
    if (member == "empty" && nargs == 0) return "(" + o + ".size == 0)";
    if (!isPath(object)) return fail(q + "::" + member + " on a temporary");
    std::string nonEmpty = "__CPROVER_assert(" + o + ".size > 0, " + quoted("precondition of '" + q + "::" + member + "': !empty()") + ")";
    if (member == "top" && nargs == 0) return "(*({ " + nonEmpty + "; &" + o + ".data[" + h + "__best(&" + o + ")]; }))";
    if (member == "pop" && nargs == 0)
      return "({ " + nonEmpty + "; " + o + ".data[" + h + "__best(&" + o + ")] = " + o + ".data[" + o + ".size - 1]; " + o +
             ".size = " + o + ".size - 1; (void)0; })";
    std::string x;
    if (member == "push" && nargs == 1) {
      TRY(v, optionalPayload(c.getArg(first), vt));
      x = v;
    } else if (member == "emplace" && nargs == 1 &&
               (ctx_.hasSameType(c.getArg(first)->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType(),
                                 vt.getCanonicalType()) ||
                (c.getArg(first)->getType()->isArithmeticType() && vt->isArithmeticType() && !vt->isEnumeralType()))) {
      TRY(v, optionalPayload(c.getArg(first), vt));
      x = v;
    } else if (const auto* pair = tupleSpec(vt); member == "emplace" && nargs == 2 && pair != nullptr &&
                                                 pair->getName() == "pair") {
      // emplace(a, b) för ett std::pair: pair(a, b), med konverteringarna (SLV-71).
      std::vector<QualType> el = tupleElements(*pair);
      TRY(ct, cType(vt));
      TRY(a, convertedTo(c.getArg(first), el[0]));
      TRY(b, convertedTo(c.getArg(first + 1), el[1]));
      x = "(" + ct + "){" + a + ", " + b + "}";
    } else {
      return fail(q + "::" + member + " with these arguments (not translated yet)");
    }
    return "(__CPROVER_assert(" + o + ".size < " + bound() + ", " + quoted(vectorGrowMessage(q)) + "), " + o + ".data[" +
           o + ".size] = " + x + ", " + o + ".size = " + o + ".size + 1)";
  }

  Text vectorCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                  const ClassTemplateSpecializationDecl& spec) {
    TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
    std::string h = optionalHelper(name);
    std::string member = memberName(md);
    const std::string seq = sequenceName(spec);
    if (isThis(object)) return fail(seq + " as 'this'");
    TRY(o, objectExpr(object));
    bool path = isPath(object);
    unsigned nargs = c.getNumArgs() - first;
    if (member == "size" && nargs == 0) return o + ".size";
    if (member == "empty" && nargs == 0) return "(" + o + ".size == 0)";
    if ((member == "front" || member == "back") && nargs == 0) return vectorElement(seq, member, o, path, "", h);
    if ((member == "operator[]" || member == "at") && nargs == 1) {
      TRY(i, expr(c.getArg(first)));
      return vectorElement(seq, member, o, path, "(" + i + ")", h);
    }
    if (!path) return fail(seq + "::" + member + " on a temporary");
    if (member == "push_back" && nargs == 1) {
      TRY(x, optionalPayload(c.getArg(first), optionalValue(spec)));
      return "(__CPROVER_assert(" + o + ".size < " + bound() + ", " + quoted(vectorGrowMessage(seq)) + "), " + o +
             ".data[" + o + ".size] = " + x + ", " + o + ".size = " + o + ".size + 1)";
    }
    // std::deque::push_front(x) and emplace_front(x) (one argument of
    // the element type): the elements move one place towards the end, then
    // x is the first; pop_front() requires !empty() and moves them back.
    const bool list = listSpec(ctx_.getCanonicalTagType(&spec)) != nullptr;
    if (list && (member == "operator[]" || member == "at" || member == "data" || member == "reserve" ||
                 member == "capacity"))
      return fail(seq + "::" + member + " is not supported");
    if (list && (member == "push_front" || member == "emplace_front" || member == "pop_front"))
      if (auto why = listMoves(object, &c, seq, member)) return fail(*why);
    if (list && (member == "sort" || member == "reverse" || member == "remove" || member == "unique" ||
                 member == "splice" || member == "merge"))
      return listOperation(c, object, first, spec, o, seq, member);
    if (dequeSpec(ctx_.getCanonicalTagType(&spec)) != nullptr || list) {
      std::string k = std::to_string(++loops_);
      std::string i = "pork_di" + k, x = "pork_dx" + k;
      if ((member == "push_front" || member == "emplace_front") && nargs == 1) {
        // A reference or pointer to an element stays valid across push_front
        // ([deque.modifiers]/1) and Stone allows it, but the model moves the
        // elements: it would see the new first element in its place.
        if (elementHeld(object))
          return fail(seq + "::" + member + " while a reference or pointer to an element is held (not translated yet)");
        TRY(ct, cType(optionalValue(spec)));
        TRY(v, optionalPayload(c.getArg(first), optionalValue(spec)));
        // The value first: x may be an element of the deque ([sequence.reqmts]).
        return "({ " + ct + " " + x + " = " + v + "; __CPROVER_assert(" + o + ".size < " + bound() + ", " +
               quoted(vectorGrowMessage(seq)) + "); if (" + o + ".size < " + bound() + ") { for (unsigned long " + i +
               " = " + bound() + " - 1; " + i + " > 0; --" + i + ") if (" + i + " <= " + o + ".size) " + o + ".data[" +
               i + "] = " + o + ".data[" + i + " - 1]; " + o + ".data[0] = " + x + "; " + o + ".size = " + o + ".size + 1; } })";
      }
      if (member == "pop_front" && nargs == 0)
        return "({ __CPROVER_assert(" + o + ".size > 0, " +
               quoted("precondition of '" + seq + "::pop_front': !empty()") + "); if (" + o +
               ".size > 0) { for (unsigned long " + i + " = 1; " + i + " < " + o + ".size; ++" + i + ") " + o +
               ".data[" + i + " - 1] = " + o + ".data[" + i + "]; " + o + ".size = " + o + ".size - 1; } })";
    }
    // assign(antal, värde); inte iterator- eller initieringslistvarianterna.
    if (member == "assign" && nargs == 2 && c.getArg(first)->getType()->isIntegerType()) {
      if (auto big = tooLarge(seq, c.getArg(first))) return fail(*big);
      TRY(n, expr(c.getArg(first)));
      TRY(x, optionalPayload(c.getArg(first + 1), optionalValue(spec)));
      std::string count = "(unsigned long)(" + n + ")";
      return "(__CPROVER_assert(" + count + " <= " + bound() + ", " + quoted(vectorGrowMessage(seq)) + "), " + h +
             "__assign(&" + o + ", " + count + ", " + x + "))";
    }
    // assign(first, last) is clear() then insert(begin(), first,
    // last) ([sequence.reqmts]); the range is not one of o (Stone, and
    // rangeInsert declines a range of o).
    if (member == "assign" && nargs == 2 && !c.getArg(first)->getType()->isIntegerType() && path) {
      TRY(ins, rangeInsert(o, spec, seq, member, "0ul", c.getArg(first), c.getArg(first + 1)));
      return "(" + o + ".size = 0, (void)" + ins + ")";
    }
    // resize(n) och resize(n, x).
    if (member == "resize" && (nargs == 1 || nargs == 2)) {
      if (auto big = tooLarge(seq, c.getArg(first))) return fail(*big);
      TRY(n, expr(c.getArg(first)));
      std::string x;
      if (nargs == 2) {
        TRY(v, optionalPayload(c.getArg(first + 1), optionalValue(spec)));
        x = v;
      } else {
        TRY(v, valueInit(optionalValue(spec)));
        x = v;
      }
      std::string count = "(unsigned long)(" + n + ")";
      return "(__CPROVER_assert(" + count + " <= " + bound() + ", " + quoted(vectorGrowMessage(seq)) + "), " + h +
             "__resize(&" + o + ", " + count + ", " + x + "))";
    }
    // emplace_back: elementet byggs ur argumenten. Inga argument (värde-
    // initierat), ett av elementets egen typ, ett aritmetiskt argument till ett
    // aritmetiskt element (konverteringen sker inne i std, kontrolleras som
    // SLV-71), eller en strängliteral till ett std::string-element; annat avböjs.
    // Resultatet är referensen till det nya elementet.
    if (member == "emplace_back" && nargs <= 1) {
      QualType vt = optionalValue(spec);
      std::string x;
      if (nargs == 0) {
        TRY(v, valueInit(vt));
        x = v;
      } else {
        const Expr* arg = c.getArg(first);
        const auto* lit = dyn_cast<StringLiteral>(arg->IgnoreParenImpCasts());
        const ClassTemplateSpecializationDecl* str = stringSpec(vt);
        if (lit != nullptr && lit->isOrdinary() && str != nullptr) {
          TRY(v, stringLiteral(*str, *lit));
          x = v;
        } else if (QualType at = arg->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
                   ctx_.hasSameType(at, vt.getCanonicalType()) ||
                   (at->isArithmeticType() && vt->isArithmeticType() && !vt->isEnumeralType())) {
          TRY(v, optionalPayload(arg, vt));
          x = v;
        } else {
          return fail(seq + "::emplace_back with an argument of type " + arg->getType().getAsString());
        }
      }
      return "(*(__CPROVER_assert(" + o + ".size < " + bound() + ", " + quoted(vectorGrowMessage(seq)) + "), " + o +
             ".data[" + o + ".size] = " + x + ", " + o + ".size = " + o + ".size + 1, &" + o + ".data[" + o +
             ".size - 1]))";
    }
    // reserve(n) ändrar varken storlek eller element; bara n utvärderas.
    // (length_error för n > max_size() modelleras inte, som bad_alloc.)
    if (member == "reserve" && nargs == 1) {
      TRY(n, expr(c.getArg(first)));
      return discarded(c.getArg(first), n);
    }
    if (member == "pop_back" && nargs == 0)
      return "(__CPROVER_assert(" + o + ".size > 0, " + quoted("precondition of '" + seq + "::pop_back': !empty()") + "), " +
             o + ".size = " + o + ".size - 1)";
    if (member == "clear" && nargs == 0) return "(" + o + ".size = 0)";
    if (member == "operator=" && nargs == 1 && sequenceSpec(c.getArg(first)->getType())) {
      TRY(x, expr(c.getArg(first)));
      return "(" + o + " = " + x + ")";
    }
    return fail(seq + "::" + member + " is not supported");
  }

  // PORK_POST-villkoren som ett C-uttryck, med resultatet som `result`.
  // overrides_ avgör vad parametrarna betyder (ingångsvärden i funktionen).
  Text postText(const std::vector<const LambdaExpr*>& posts, const std::string& result) {
    std::string all;
    for (const LambdaExpr* le : posts) {
      const CXXMethodDecl* op = le->getCallOperator();
      if (op->getNumParams() == 1) overrides_[op->getParamDecl(0)] = result;
      const Expr* cond = postConditionExpr(*le);
      if (cond == nullptr) return fail("unsupported PORK_POST");
      inContract_ = true;
      auto translated = expr(cond);
      inContract_ = false;
      TRY(c, std::move(translated));
      all += (all.empty() ? "" : " && ") + std::string("(") + c + ")";
    }
    return all;
  }

  // --- std::variant<A, B, ...> -------------------------------------------------

  Text variantStruct(const ClassTemplateSpecializationDecl& spec) {
    std::string name = "struct x_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
    if (types_.contains(name)) return name;
    std::string members;
    std::vector<QualType> alts = variantAlternatives(spec);
    for (std::size_t k = 0; k < alts.size(); ++k) {
      TRY(at, cType(alts[k]));
      members += "    " + at + " a" + std::to_string(k) + ";\n";
    }
    types_.insert(name);
    out_.decls.emplace_back(name, name + " {\n  unsigned long index;\n  union {\n" + members + "  } u;\n};\n");
    return name;
  }

  // Alternativets nummer, eller fel om typen inte finns exakt en gång.
  std::expected<std::size_t, std::string> altIndex(const ClassTemplateSpecializationDecl& spec, QualType t) {
    std::vector<QualType> alts = variantAlternatives(spec);
    std::optional<std::size_t> found;
    for (std::size_t k = 0; k < alts.size(); ++k)
      if (ctx_.hasSameUnqualifiedType(alts[k], t.getNonReferenceType())) {
        if (found) return fail("std::variant with " + t.getAsString() + " more than once");
        found = k;
      }
    if (!found) return fail(t.getAsString() + " is not an alternative of " + recordName(spec));
    return *found;
  }

  Text variantOf(const ClassTemplateSpecializationDecl& spec, std::size_t k, const std::string& value) {
    TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
    return "(" + name + "){" + std::to_string(k) + "ul, {.a" + std::to_string(k) + " = " + value + "}}";
  }

  // Standardvärdet: första alternativet, värdeinitierat.
  Text variantDefault(const ClassTemplateSpecializationDecl& spec) {
    QualType a0 = variantAlternatives(spec).front();
    std::string v;
    if (const CXXRecordDecl* rd = a0->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition() &&
                                                             !sm_.isInSystemHeader(rd->getLocation())) {
      TRY(x, defaultValue(*rd->getDefinition()));
      v = x;
    } else {
      TRY(x, zero(a0));
      v = x;
    }
    return variantOf(spec, 0, v);
  }

  // Alternativ k i v (en väg): ett lvalue med kontroll att k är aktivt.
  static std::string variantAlt(const std::string& v, std::size_t k, const std::string& what) {
    return "(*(__CPROVER_assert(" + v + ".index == " + std::to_string(k) + "ul, " +
           quoted("precondition of '" + what + "': holds_alternative") + "), &" + v + ".u.a" + std::to_string(k) + "))";
  }

  // Fria funktioner för std::variant: holds_alternative, get, visit.
  std::optional<Text> variantFunction(const CallExpr& c, const FunctionDecl& callee) {
    std::string name = callee.getQualifiedNameAsString();
    if (name == "std::visit") return visit(c);
    if (name != "std::holds_alternative" && name != "std::get") return std::nullopt;
    if (c.getNumArgs() != 1) return std::nullopt;
    const Expr* object = c.getArg(0);
    const auto* spec = variantSpec(object->getType());
    if (spec == nullptr) return std::nullopt;
    QualType alt;
    if (name == "std::holds_alternative") {
      const TemplateArgumentList* targs = callee.getTemplateSpecializationArgs();
      if (targs == nullptr || targs->size() < 1 || targs->get(0).getKind() != TemplateArgument::Type)
        return fail("std::holds_alternative without a type");
      alt = targs->get(0).getAsType();
    } else {
      alt = callee.getReturnType().getNonReferenceType();
    }
    auto k = altIndex(*spec, alt);
    if (!k) return std::unexpected(k.error());
    TRY(v, expr(object));
    if (name == "std::holds_alternative") return Text("(" + v + ".index == " + std::to_string(*k) + "ul)");
    if (!isPath(object)) return fail("std::get on a temporary");
    return Text(variantAlt(v, *k, "std::get"));
  }

  Text variantCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                   const ClassTemplateSpecializationDecl& spec) {
    std::string member = memberName(md);
    if (isThis(object)) return fail("std::variant as 'this'");
    TRY(o, objectExpr(object));
    unsigned nargs = c.getNumArgs() - first;
    if (member == "index" && nargs == 0) return o + ".index";
    if (member == "operator=" && nargs == 1 && isPath(object)) {
      const Expr* arg = c.getArg(first);
      TRY(x, expr(arg));
      if (variantSpec(arg->getType())) return "(" + o + " = " + x + ")";
      auto k = altIndex(spec, arg->getType());
      if (!k) return std::unexpected(k.error());
      TRY(v, variantOf(spec, *k, x));
      return "(" + o + " = " + v + ")";
    }
    return fail("std::variant::" + member + " is not supported");
  }

  // o == x, o != x, o == p för std::optional (fria operatorer i <optional>).
  std::optional<Text> optionalCompare(const CallExpr& c, const FunctionDecl& callee) {
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
    if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
    OverloadedOperatorKind op = oc->getOperator();
    if (op != OO_EqualEqual && op != OO_ExclaimEqual) return std::nullopt;
    const Expr* a = c.getArg(0);
    const Expr* b = c.getArg(1);
    bool ao = optionalSpec(a->getType()) != nullptr, bo = optionalSpec(b->getType()) != nullptr;
    if (!ao && !bo) return std::nullopt;
    if (isNullopt(a->getType()) || isNullopt(b->getType())) {
      const Expr* o = ao ? a : b;
      TRY(x, expr(o));
      return Text(op == OO_EqualEqual ? "(!" + x + ".has)" : x + ".has");
    }
    TRY(x, expr(a));
    TRY(y, expr(b));
    std::string eq;
    if (ao && bo) {
      if (optionalValue(*optionalSpec(a->getType()))->getAsCXXRecordDecl() != nullptr)
        return fail("std::optional comparison of structs");
      eq = "(" + x + ".has == " + y + ".has && (!" + x + ".has || " + x + ".v == " + y + ".v))";
    } else if (ao) {
      eq = "(" + x + ".has && " + x + ".v == " + y + ")";
    } else {
      eq = "(" + y + ".has && " + y + ".v == " + x + ")";
    }
    (void)callee;
    return Text(op == OO_EqualEqual ? eq : "(!" + eq + ")");
  }

  // --- Lambdor ---------------------------------------------------------------

  // En instans av operator() blir en C-funktion: fångster med referens som
  // pekare, kopior som värden, sedan parametrarna.
  Text lambdaFunction(const CXXMethodDecl& op, const LambdaExpr& le) {
    if (auto it = lambdaNames_.find(&op); it != lambdaNames_.end()) return it->second;
    std::string name = out_.name + "__l" + std::to_string(lambdaNames_.size());
    lambdaNames_[&op] = name;

    auto savedPointers = pointers_;
    auto savedNullables = nullables_;
    Self savedSelf = self_;
    const FunctionDecl* savedReturnOf = std::exchange(returnOf_, &op);
    std::string savedPost = std::exchange(postCheck_, std::string());
    // SLV-74: lambdakroppen är en egen funktion: dess return förstör inte den
    // omgivande funktionens lokaler.
    auto savedScopes = std::exchange(scopes_, {});
    auto savedBreak = std::exchange(breakDepth_, {});
    auto savedContinue = std::exchange(continueDepth_, {});
    // STN-175: a check in the lambda throws out of the lambda, which is a
    // call: it stays an assertion (catchJump finds no try block).
    auto savedTries = std::exchange(tries_, {});
    auto savedHandler = std::exchange(handlerDepth_, 0u);
    auto savedCaught = std::exchange(caught_, {});  // a capture of e is not translated
    pointers_.clear();
    nullables_.clear();
    self_ = Self::none;
    auto restore = [&] {
      pointers_ = savedPointers;
      nullables_ = savedNullables;
      self_ = savedSelf;
      returnOf_ = savedReturnOf;
      postCheck_ = savedPost;
      scopes_ = std::move(savedScopes);
      breakDepth_ = std::move(savedBreak);
      continueDepth_ = std::move(savedContinue);
      tries_ = std::move(savedTries);
      handlerDepth_ = savedHandler;
      caught_ = std::move(savedCaught);
    };

    auto build = [&]() -> Text {
      std::string params;
      auto add = [&](const std::string& p) { params += (params.empty() ? "" : ", ") + p; };
      for (const LambdaCapture& cap : le.captures()) {
        const auto* vd = llvm::cast<VarDecl>(cap.getCapturedVar());
        TRY(ct, cType(vd->getType().getNonReferenceType()));
        bool byRef = cap.getCaptureKind() == LCK_ByRef;
        if (byRef) pointers_.insert(vd);
        add(ct + (byRef ? " *" : " ") + varName(*vd));
      }
      for (unsigned i = 0; i < op.getNumParams(); ++i) {
        const ParmVarDecl* p = op.getParamDecl(i);
        QualType t = p->getType();
        bool pointer = viaPointer(t, &op);
        if (const auto* ref = t->getAs<ReferenceType>()) t = ref->getPointeeType();
        TRY(ct, cType(t));
        if (pointer) pointers_.insert(p);
        add(ct + (pointer ? " *" : " ") + varName(*p, i));
      }
      std::string ret = "void";
      if (!op.getReturnType()->isVoidType()) {
        TRY(r, cType(op.getReturnType()));
        ret = r;
      }
      const auto* body = dyn_cast_or_null<CompoundStmt>(op.getBody());
      if (body == nullptr) return fail("lambda body is not a block");
      for (const Stmt* s : body->body())
        if (preCondition(s) != nullptr) return fail("PORK_PRE in a lambda");
      TRY(b, stmt(body));
      lambdaDefs_ += lineOf(le.getBeginLoc()) + "static " + ret + " " + name + "(" + (params.empty() ? "void" : params) +
                     ")\n" + b;
      return name;
    };
    Text r = build();
    restore();
    return r;
  }

  // Argument för fångsterna vid ett anrop. `snapshot`: kopiorna som togs när
  // lambdavariabeln skapades (namn), annars värdet nu.
  std::string captureArgs(const LambdaExpr& le, const VarDecl* lambdaVar) {
    std::string args;
    for (const LambdaCapture& cap : le.captures()) {
      const auto* vd = llvm::cast<VarDecl>(cap.getCapturedVar());
      std::string n = varName(*vd);
      std::string a;
      if (cap.getCaptureKind() == LCK_ByRef)
        a = pointers_.contains(vd) ? n : "&" + n;
      else if (lambdaVar != nullptr)
        a = varName(*lambdaVar) + "__" + n;
      else
        a = pointers_.contains(vd) ? "(*" + n + ")" : n;
      args += (args.empty() ? "" : ", ") + a;
    }
    return args;
  }

  Text lambdaCall(const CXXMethodDecl& op, const LambdaExpr& le, const VarDecl* lambdaVar,
                  const std::vector<std::string>& args) {
    TRY(name, lambdaFunction(op, le));
    std::string all = captureArgs(le, lambdaVar);
    for (const std::string& a : args) all += (all.empty() ? "" : ", ") + a;
    return name + "(" + all + ")";
  }

  // Ett argument till en lambda/funktion: adress för T&, annars värdet.
  Text argument(const FunctionDecl& callee, unsigned i, const Expr* arg) {
    if (i < callee.getNumParams() && viaPointer(callee.getParamDecl(i)->getType(), &callee))
      return pointerArgument(callee.getParamDecl(i)->getType(), arg);
    return expr(arg);
  }

  // SLV-48: en iterator i en std::vector/std::string är ett index i
  // behållaren, som är en stabil väg (stablePath). begin() är 0, end() är size;
  // Stones lånemodell har visat att behållaren inte ändras så att iteratorn
  // blir ogiltig medan den används.
  struct Iter {
    const Expr* container;
    std::string index;
  };

  // Samma typ, eller heltal till ett unsigned heltal (definierad
  // konvertering, [conv.integral]: char till std::uint8_t).
  bool convertible(QualType from, QualType to) const {
    from = from.getCanonicalType().getUnqualifiedType();
    to = to.getCanonicalType().getUnqualifiedType();
    if (ctx_.hasSameType(from, to)) return true;
    return from->isIntegerType() && !from->isBooleanType() && to->isUnsignedIntegerType() && !to->isBooleanType();
  }

  // `s.begin(), s.end()` på samma span (en stabil väg): spannet, annars nullptr.
  const Expr* wholeSpan(const Expr* first, const Expr* last) const {
    auto call = [&](const Expr* e, llvm::StringRef name) -> const Expr* {
      for (;;) {
        e = strip(e);
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
        else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
        else if (const auto* ce = dyn_cast<CXXConstructExpr>(e); ce != nullptr && ce->getNumArgs() == 1) e = ce->getArg(0);
        else if (const auto* ic = dyn_cast<ImplicitCastExpr>(e); ic != nullptr && ic->getCastKind() == CK_NoOp) e = ic->getSubExpr();
        else break;
      }
      const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
      if (mc == nullptr || mc->getNumArgs() != 0 || mc->getMethodDecl() == nullptr ||
          memberName(*mc->getMethodDecl()) != name)
        return nullptr;
      const Expr* object = mc->getImplicitObjectArgument();
      if (silverSpanSpec(object->getType().getNonReferenceType()) == nullptr || !stablePath(object)) return nullptr;
      return object;
    };
    const Expr* a = call(first, "begin");
    const Expr* b = call(last, "end");
    if (a == nullptr || b == nullptr) return nullptr;
    const auto* da = dyn_cast<DeclRefExpr>(strip(a));
    const auto* db = dyn_cast<DeclRefExpr>(strip(b));
    if (da == nullptr || db == nullptr || da->getDecl() != db->getDecl()) return nullptr;  // samma span-variabel
    return a;
  }
  // does the function declare a local reference or pointer whose
  // initializer names the variable or field of object (`int& r = d[0];`)?
  // Then it may still refer to an element of the container.
  bool elementHeld(const Expr* object) const {
    std::set<const ValueDecl*> roots;
    std::function<void(const Stmt*, std::set<const ValueDecl*>&)> names = [&](const Stmt* st,
                                                                            std::set<const ValueDecl*>& out) {
      if (st == nullptr) return;
      if (const auto* d = dyn_cast<DeclRefExpr>(st)) out.insert(d->getDecl());
      if (const auto* m = dyn_cast<MemberExpr>(st)) out.insert(m->getMemberDecl());
      if (isa<CXXThisExpr>(st)) out.insert(nullptr);
      for (const Stmt* k : st->children()) names(k, out);
    };
    names(object, roots);
    bool held = false;
    std::function<void(const Stmt*)> scan = [&](const Stmt* st) {
      if (st == nullptr || held) return;
      if (const auto* ds = dyn_cast<DeclStmt>(st))
        for (const Decl* d : ds->decls())
          if (const auto* vd = dyn_cast<VarDecl>(d);
              vd != nullptr && vd->getInit() != nullptr &&
              (vd->getType()->isReferenceType() || vd->getType()->isPointerType())) {
            std::set<const ValueDecl*> used;
            names(vd->getInit(), used);
            for (const ValueDecl* r : roots)
              if (r != nullptr && used.contains(r)) held = true;
            if (roots.contains(nullptr) && used.contains(nullptr)) held = true;
          }
      if (const auto* rf = dyn_cast<CXXForRangeStmt>(st)) {
        std::set<const ValueDecl*> used;
        names(rf->getRangeInit(), used);
        for (const ValueDecl* r : roots)
          if (r != nullptr && used.contains(r)) held = true;
      }
      for (const Stmt* k : st->children()) scan(k);
    };
    scan(fd_.getBody());
    return held;
  }

  // std::list's own operations ([list.ops]) on the model: sort() and
  // reverse() as std::sort and std::reverse over the whole list; remove(x)
  // and unique() pack the elements that stay towards the front and give the
  // number removed; splice(pos, other) inserts all of other at pos and
  // empties it; merge(other) requires both lists sorted, merges them
  // stably (equal elements of *this first) and empties other. Every one
  // moves elements, so listMoves applies to the list and to other. The
  // comparisons are those of numbers and enumerations; other element types,
  // comparators and predicates are not translated yet.
  Text listOperation(const CallExpr& c, const Expr* object, unsigned first, const ClassTemplateSpecializationDecl& spec,
                     const std::string& o, const std::string& seq, const std::string& member) {
    unsigned nargs = c.getNumArgs() - first;
    if (auto why = listMoves(object, &c, seq, member)) return fail(*why);
    QualType et = optionalValue(spec).getCanonicalType();
    const bool scalar = et->isIntegralOrEnumerationType() || et->isRealFloatingType();
    TRY(ct, cType(et));
    std::string k = std::to_string(++loops_);
    std::string i = "pork_li" + k, j = "pork_lj" + k, t = "pork_lt" + k, n = "pork_ln" + k + "x";
    auto sortedCheck = [&](const std::string& v, const std::string& what) {
      return "for (unsigned long " + i + " = 1; " + i + " < " + v + ".size && " + i + " < " + bound() + "; ++" + i +
             ") __CPROVER_assert(!(" + v + ".data[" + i + "] < " + v + ".data[" + i + " - 1]), " +
             quoted("precondition of '" + seq + "::merge': " + what + " is sorted") + "); ";
    };
    auto noNaN = [&](const std::string& v) {
      if (!et->isRealFloatingType()) return std::string();
      return "for (unsigned long " + i + " = 0; " + i + " < " + v + ".size && " + i + " < " + bound() + "; ++" + i +
             ") __CPROVER_assert(" + v + ".data[" + i + "] == " + v + ".data[" + i + "], " +
             quoted("precondition of '" + seq + "::" + member + "': operator< is a strict weak ordering (no NaN)") +
             "); ";
    };
    if (member == "reverse" && nargs == 0)
      return "({ for (unsigned long " + i + " = 0; " + i + " < " + o + ".size / 2; ++" + i + ") { " + ct + " " + t +
             " = " + o + ".data[" + i + "]; " + o + ".data[" + i + "] = " + o + ".data[" + o + ".size - 1 - " + i +
             "]; " + o + ".data[" + o + ".size - 1 - " + i + "] = " + t + "; } })";
    if (!scalar) return fail(seq + "::" + member + " over a non-scalar element type (not translated yet)");
    if (member == "sort" && nargs == 0)
      // Insertion sort: stable, as list::sort ([list.ops]/28).
      return "({ " + noNaN(o) + "for (unsigned long " + i + " = 1; " + i + " < " + o + ".size; ++" + i + ") { " + ct +
             " " + t + " = " + o + ".data[" + i + "]; unsigned long " + j + " = " + i + "; while (" + j + " > 0 && " +
             t + " < " + o + ".data[" + j + " - 1]) { " + o + ".data[" + j + "] = " + o + ".data[" + j + " - 1]; " + j +
             " = " + j + " - 1; } " + o + ".data[" + j + "] = " + t + "; } })";
    if (member == "remove" && nargs == 1) {
      TRY(x, optionalPayload(c.getArg(first), optionalValue(spec)));
      // The value first: it may be an element of the list.
      return "({ " + ct + " " + t + " = " + x + "; unsigned long " + j + " = 0; for (unsigned long " + i + " = 0; " +
             i + " < " + o + ".size; ++" + i + ") if (!(" + o + ".data[" + i + "] == " + t + ")) { " + o + ".data[" +
             j + "] = " + o + ".data[" + i + "]; " + j + " = " + j + " + 1; } unsigned long " + n + " = " + o +
             ".size - " + j + "; " + o + ".size = " + j + "; " + n + "; })";
    }
    if (member == "unique" && nargs == 0)
      return "({ unsigned long " + j + " = " + o + ".size > 0 ? 1ul : 0ul; for (unsigned long " + i + " = 1; " + i +
             " < " + o + ".size; ++" + i + ") if (!(" + o + ".data[" + i + "] == " + o + ".data[" + j + " - 1])) { " +
             o + ".data[" + j + "] = " + o + ".data[" + i + "]; " + j + " = " + j + " + 1; } unsigned long " + n +
             " = " + o + ".size - " + j + "; " + o + ".size = " + j + "; " + n + "; })";
    if ((member == "splice" && nargs == 2) || (member == "merge" && nargs == 1)) {
      const Expr* other = c.getArg(first + (member == "splice" ? 1 : 0));
      if (!stablePath(other) || listSpec(other->getType()) == nullptr)
        return fail(seq + "::" + member + " from an expression that is not a list variable (not translated yet)");
      TRY(ot, expr(other));
      if (ot == o) return fail(seq + "::" + member + " of a list into itself");
      if (auto why = listMoves(other, &c, seq, member)) return fail(*why);
      std::string pos = "0ul";
      if (member == "splice") {
        auto px = iterOf(c.getArg(first));
        if (!px) return fail(px.error());
        TRY(pc, expr(px->container));
        if (pc != o) return fail(seq + "::splice with a position in another list");
        pos = px->index;
      }
      std::string f = "pork_lf" + k;
      std::string grow = "__CPROVER_assert(" + o + ".size + " + ot + ".size <= " + bound() + ", " +
                         quoted(vectorGrowMessage(seq)) + "); ";
      std::string fits = o + ".size + " + ot + ".size <= " + bound();
      if (member == "splice")
        return "({ unsigned long " + f + " = " + pos + "; __CPROVER_assert(" + f + " <= " + o + ".size, " +
               quoted("precondition of '" + seq + "::splice': pos in [begin(), end()]") + "); " + grow + "if (" + f +
               " <= " + o + ".size && " + fits + ") { for (unsigned long " + i + " = " + o + ".size; " + i + " > " +
               f + "; --" + i + ") " + o + ".data[" + i + " - 1 + " + ot + ".size] = " + o + ".data[" + i +
               " - 1]; for (unsigned long " + i + " = 0; " + i + " < " + ot + ".size; ++" + i + ") " + o +
               ".data[" + f + " + " + i + "] = " + ot + ".data[" + i + "]; " + o + ".size = " + o + ".size + " + ot +
               ".size; " + ot + ".size = 0; } })";
      // merge: from the back, so that *this needs no copy; equal elements
      // of *this come first ([list.ops]/24, stable).
      return "({ " + noNaN(o) + noNaN(ot) + sortedCheck(o, "*this") + sortedCheck(ot, "x") + grow + "if (" + fits +
             ") { unsigned long " + i + " = " + o + ".size, " + j + " = " + ot + ".size, " + f + " = " + o +
             ".size + " + ot + ".size; while (" + j + " > 0) { if (" + i + " > 0 && " + ot + ".data[" + j +
             " - 1] < " + o + ".data[" + i + " - 1]) { " + o + ".data[" + f + " - 1] = " + o + ".data[" + i +
             " - 1]; " + i + " = " + i + " - 1; } else { " + o + ".data[" + f + " - 1] = " + ot + ".data[" + j +
             " - 1]; " + j + " = " + j + " - 1; } " + f + " = " + f + " - 1; } " + o + ".size = " + o + ".size + " +
             ot + ".size; " + ot + ".size = 0; } })";
    }
    return fail(seq + "::" + member + " with these arguments (not translated yet)");
  }

  // an operation that moves the elements of the std::list object
  // (insert, erase, push_front, pop_front) is translated only when the
  // function holds nothing into it that C++ keeps valid across the
  // operation but the model would move: no local reference or pointer from
  // it, no range-for over it, and at most one iterator variable into it,
  // which then takes the operation's result (`it = l.erase(it);`,
  // `it = l.insert(it, x);`). Otherwise the reason, else nullopt.
  std::optional<std::string> listMoves(const Expr* object, const Expr* call, const std::string& seq,
                                       const std::string& member) {
    std::string no = seq + "::" + member + " while an iterator, reference or pointer into the list is held (not translated yet)";
    if (elementHeld(object)) return no;
    std::set<const ValueDecl*> roots;
    std::function<void(const Stmt*, std::set<const ValueDecl*>&)> names = [&](const Stmt* st,
                                                                            std::set<const ValueDecl*>& out) {
      if (st == nullptr) return;
      if (const auto* d = dyn_cast<DeclRefExpr>(st)) out.insert(d->getDecl());
      if (const auto* m = dyn_cast<MemberExpr>(st)) out.insert(m->getMemberDecl());
      for (const Stmt* k : st->children()) names(k, out);
    };
    names(object, roots);
    std::set<const VarDecl*> iters;
    std::function<void(const Stmt*)> scan = [&](const Stmt* st) {
      if (st == nullptr) return;
      if (const auto* ds = dyn_cast<DeclStmt>(st))
        for (const Decl* d : ds->decls())
          if (const auto* vd = dyn_cast<VarDecl>(d); vd != nullptr && iterSpec(vd->getType()) != nullptr) {
            std::set<const ValueDecl*> used;
            if (vd->getInit() != nullptr) names(vd->getInit(), used);
            for (const ValueDecl* r : roots)
              if (used.contains(r)) iters.insert(vd);
          }
      for (const Stmt* k : st->children()) scan(k);
    };
    scan(fd_.getBody());
    if (iters.empty()) return std::nullopt;
    if (iters.size() > 1) return no;
    // The one iterator is declared with the operation's result
    // (`auto it = l.insert_after(p, x);`).
    if (const Expr* init = (*iters.begin())->getInit(); init != nullptr && stripped(init) == stripped(call))
      return std::nullopt;
    // The one iterator takes the result: `it = l.erase(it)`.
    const Stmt* at = call;
    for (;;) {
      auto ps = ctx_.getParents(*at);
      if (ps.size() != 1 || ps[0].get<Stmt>() == nullptr) return no;
      const Stmt* up = ps[0].get<Stmt>();
      if (isa<ImplicitCastExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, ParenExpr, ExprWithCleanups>(up) ||
          (isa<CXXConstructExpr>(up) && cast<CXXConstructExpr>(up)->getNumArgs() == 1)) {
        at = up;
        continue;
      }
      const auto* op = dyn_cast<CXXOperatorCallExpr>(up);
      if (op == nullptr || op->getOperator() != OO_Equal || op->getNumArgs() != 2 || op->getArg(1) != at)
        return no;
      const auto* lhs = dyn_cast<DeclRefExpr>(op->getArg(0)->IgnoreParenImpCasts());
      if (lhs == nullptr || lhs->getDecl() != *iters.begin()) return no;
      return std::nullopt;
    }
  }

  // `a.begin(), a.end()` (or cbegin, cend) on the same std::array
  // variable: the array, otherwise nullptr.
  const Expr* wholeArray(const Expr* first, const Expr* last) const {
    auto call = [&](const Expr* e, bool begin) -> const Expr* {
      for (;;) {
        e = strip(e);
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
        else if (const auto* ic = dyn_cast<ImplicitCastExpr>(e); ic != nullptr && ic->getCastKind() == CK_NoOp) e = ic->getSubExpr();
        else break;
      }
      const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
      if (mc == nullptr || mc->getNumArgs() != 0 || mc->getMethodDecl() == nullptr) return nullptr;
      std::string name = memberName(*mc->getMethodDecl());
      if (begin ? (name != "begin" && name != "cbegin") : (name != "end" && name != "cend")) return nullptr;
      const Expr* object = mc->getImplicitObjectArgument();
      QualType t = object->getType().getNonReferenceType();
      if (stdArraySpec(t) == nullptr || ownedArray(t) == nullptr || !stablePath(object)) return nullptr;
      return object;
    };
    const Expr* a = call(first, true);
    const Expr* b = call(last, false);
    if (a == nullptr || b == nullptr) return nullptr;
    const auto* da = dyn_cast<DeclRefExpr>(strip(a));
    const auto* db = dyn_cast<DeclRefExpr>(strip(b));
    if (da == nullptr || db == nullptr || da->getDecl() != db->getDecl()) return nullptr;
    return a;
  }
  std::expected<Iter, std::string> iterOf(const Expr* e) {
    for (;;) {
      e = strip(e);
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) {
        e = m->getSubExpr();
      } else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) {
        e = b->getSubExpr();
      } else if (const auto* ic = dyn_cast<ImplicitCastExpr>(e);
                 ic != nullptr && (ic->getCastKind() == CK_ConstructorConversion || ic->getCastKind() == CK_NoOp)) {
        e = ic->getSubExpr();
      } else if (const auto* ce = dyn_cast<CXXConstructExpr>(e);
                 ce != nullptr && ce->getNumArgs() == 1 && iterSpec(ce->getArg(0)->getType()) != nullptr) {
        e = ce->getArg(0);  // kopia, eller iterator -> const_iterator
      } else {
        break;
      }
    }
    if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
      const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
      if (vd != nullptr && iters_.contains(vd)) return Iter{iters_.at(vd), varName(*vd)};
      return fail("iterator '" + dr->getDecl()->getNameAsString() + "' from outside the function (not translated yet)");
    }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
      const CXXMethodDecl* md = mc->getMethodDecl();
      const Expr* object = mc->getImplicitObjectArgument();
      if (md != nullptr && sequenceSpec(md->getParent()) != nullptr && mc->getNumArgs() == 0) {
        std::string member = memberName(*md);
        bool begin = member == "begin" || member == "cbegin";
        if ((member == "before_begin" || member == "cbefore_begin") && forwardList(object->getType())) {
          if (!stablePath(object))
            return fail("iterator into a container that is not a variable or field (not translated yet)");
          return Iter{object, "(~0ul)"};
        }
        if (begin || member == "end" || member == "cend") {
          if (!stablePath(object))
            return fail("iterator into a container that is not a variable or field (not translated yet)");
          if (begin) return Iter{object, "0ul"};
          TRY(o, expr(object));
          return Iter{object, "(" + o + ").size"};
        }
      }
      if (md != nullptr)
        if (auto a = assocIter(*mc, *md, object)) return *a;
      if (md != nullptr && sequenceSpec(md->getParent()) != nullptr && mc->getNumArgs() >= 1 &&
          iterSpec(mc->getArg(0)->getType()) != nullptr) {
        std::string member = memberName(*md);
        if (member == "erase" || member == "insert" || member == "erase_after" || member == "insert_after")
          return seqEdit(*mc, *md, object);
      }
    }
    if (const auto* c = dyn_cast<CallExpr>(e)) {
      if (std::optional<std::expected<Iter, std::string>> f = extremeLoop(*c)) return *f;
      if (std::optional<std::expected<Iter, std::string>> f = findLoop(*c)) return *f;
      if (std::optional<std::expected<Iter, std::string>> f = copyLoop(*c)) return *f;
      if (std::optional<std::expected<Iter, std::string>> f = transformLoop(*c)) return *f;
      if (std::optional<std::expected<Iter, std::string>> st = iterStep(*c)) return *st;
    }
    return fail("iterator expression (not translated yet)");
  }

  // SLV-55: v.erase(pos), v.erase(first, last), v.insert(pos, x) på en
  // std::vector/std::string som är en stabil väg ([sequence.reqmts]). Resultatet
  // är iteratorn som standarden ger: index för elementet efter de borttagna,
  // eller för det insatta. Elementen flyttas i en loop som stannar vid N.
  std::expected<Iter, std::string> seqEdit(const CXXMemberCallExpr& mc, const CXXMethodDecl& md, const Expr* object) {
    std::string member = memberName(md);
    // forward_list's insert_after(p, ...) is insert at p + 1, and
    // erase_after(p) erase at p + 1; erase_after(p, last) erases (p, last).
    // p must not be end(): p + 1 <= size() (insert) or < size() (erase).
    const bool after = member == "insert_after" || member == "erase_after";
    const ClassTemplateSpecializationDecl* spec = sequenceSpec(md.getParent());
    std::string seq = sequenceName(*spec);
    if (!stablePath(object)) return fail(seq + "::" + member + " on a container that is not a variable or field");
    TRY(o, expr(object));
    auto inThis = [&](const Expr* it) -> std::expected<Iter, std::string> {
      auto r = iterOf(it);
      if (!r) return r;
      TRY(c, expr(r->container));
      if (c != o) return fail(seq + "::" + member + " with an iterator into another container");
      return r;
    };
    if (listSpec(ctx_.getCanonicalTagType(spec)) != nullptr)
      if (auto why = listMoves(object, &mc, seq, member)) return fail(*why);
    if (after) member = member == "insert_after" ? "insert" : "erase";
    auto atPos = [&](const Expr* it) -> std::expected<Iter, std::string> {
      auto r = inThis(it);
      if (r && after) r->index = "(" + r->index + " + 1ul)";
      return r;
    };
    std::string k = std::to_string(++loops_);
    std::string f = "pork_ef" + k, l = "pork_el" + k, i = "pork_ei" + k, x = "pork_ex" + k;
    unsigned nargs = mc.getNumArgs();
    if (member == "erase" && (nargs == 1 || nargs == 2)) {
      auto ax = atPos(mc.getArg(0));
      if (!ax) return std::unexpected(ax.error());
      const Iter& a = *ax;
      std::string last, cond, msg;
      if (nargs == 2) {
        auto bx = inThis(mc.getArg(1));
      if (!bx) return std::unexpected(bx.error());
      const Iter& b = *bx;
        last = b.index;
        cond = f + " <= " + l + " && " + l + " <= " + o + ".size";
        msg = "precondition of '" + seq + "::erase': [first, last) is a valid range";
      } else {
        last = f + " + 1";
        cond = f + " < " + o + ".size";
        msg = after ? "precondition of '" + seq + "::erase_after': the iterator after pos is dereferenceable"
                    : "precondition of '" + seq + "::erase': pos != end()";
      }
      // One element: the shift runs over the fixed indices 0 .. N + G - 1
      // and moves where i >= pos, so every read and write is at a known
      // index (a prover handles that much faster than an index that
      // depends on pos; the same elements move). A range keeps the loop
      // from pos, whose distance l - f is not fixed.
      std::string shift =
          nargs == 1 ? "for (unsigned long " + i + " = 0; " + i + " + 1 < " + bound() + "; ++" + i + ") if (" + i +
                           " >= " + f + " && " + i + " + 1 < " + o + ".size) " + o + ".data[" + i + "] = " + o +
                           ".data[" + i + " + 1]; "
                     : "for (unsigned long " + i + " = " + f + "; " + i + " + (" + l + " - " + f + ") < " + o +
                           ".size; ++" + i + ") " + o + ".data[" + i + "] = " + o + ".data[" + i + " + (" + l +
                           " - " + f + ")]; ";
      return Iter{object, "({ unsigned long " + f + " = " + a.index + "; unsigned long " + l + " = " + last +
                              "; __CPROVER_assert(" + cond + ", " + quoted(msg) + "); if (" + cond + ") { " + shift +
                              o + ".size = " + o + ".size - (" + l + " - " + f + "); } " + f + "; })"};
    }
    auto isList = [](const Expr* e) {
      e = e->IgnoreImplicit();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr()->IgnoreImplicit();
      return isa<CXXStdInitializerListExpr>(e);
    };
    if (member == "insert" && nargs == 2 && iterSpec(mc.getArg(1)->getType()) == nullptr &&
        md.getNumParams() == 2 && !md.getParamDecl(1)->getType()->isIntegerType() && !isList(mc.getArg(1))) {
      QualType et = optionalValue(*spec);
      const Expr* arg = mc.getArg(1);
      QualType at = arg->getType().getNonReferenceType().getUnqualifiedType();
      if (!ctx_.hasSameType(at.getCanonicalType(), et.getCanonicalType()) && !isa<StringLiteral>(arg->IgnoreParenImpCasts()) &&
          !(et->isArithmeticType() && at->isArithmeticType()))
        return fail(seq + "::insert of a " + arg->getType().getAsString() + " (not translated yet)");
      auto ax = atPos(mc.getArg(0));
      if (!ax) return std::unexpected(ax.error());
      const Iter& a = *ax;
      TRY(ct, cType(et));
      TRY(v, optionalPayload(arg, et));
      std::string cond = f + " <= " + o + ".size";
      // Värdet först: x kan vara ett element i behållaren ([sequence.reqmts]).
      return Iter{object, "({ " + ct + " " + x + " = " + v + "; unsigned long " + f + " = " + a.index +
                              "; __CPROVER_assert(" + cond + ", " +
                              quoted("precondition of '" + seq + "::insert': pos in [begin(), end()]") +
                              "); __CPROVER_assert(" + o + ".size < " + bound() + ", " +
                              quoted(vectorGrowMessage(seq)) + "); if (" + cond + " && " + o + ".size < " + bound() +
                              ") { for (unsigned long " + i + " = " + bound() + " - 1; " + i + " > 0; --" + i + ") if (" + i +
                              " > " + f + " && " + i + " <= " + o + ".size) " + o + ".data[" + i + "] = " + o + ".data[" +
                              i + " - 1]; " + o + ".data[" + f +
                              "] = " + x + "; " + o + ".size = " + o + ".size + 1; } " + f + "; })"};
    }
    // SLV-84: insert(pos, i, j) och insert(pos, {a, b}) ([sequence.reqmts]).
    if (member == "insert" && (nargs == 3 || nargs == 2)) {
      auto px = atPos(mc.getArg(0));
      if (!px) return std::unexpected(px.error());
      TRY(text, rangeInsert(o, *spec, seq, member, px->index, mc.getArg(1), nargs == 3 ? mc.getArg(2) : nullptr));
      return Iter{object, text};
    }
    return fail(seq + "::" + member + " with these arguments (not translated yet)");
  }

  // SLV-84: insert the range [first, last), or the list `first` when
  // last is null, into the sequence o at index pos ([sequence.reqmts]):
  // elements from pos move n steps, then the source is copied in. The
  // source is a range of another sequence (not o: Stone, STN-137), a whole
  // span, a whole std::array, or a literal list. The text has the value of
  // pos. Shared by insert, the range constructor and assign.
  std::expected<std::string, std::string> rangeInsert(const std::string& o, const ClassTemplateSpecializationDecl& spec,
                                                     const std::string& seq, const std::string& member,
                                                     const std::string& pos, const Expr* first, const Expr* last) {
    auto isList = [](const Expr* e) {
      e = e->IgnoreImplicit();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr()->IgnoreImplicit();
      return isa<CXXStdInitializerListExpr>(e);
    };
    // SLV-84: insert(pos, i, j) och insert(pos, {a, b}) ([sequence.reqmts]):
    // elementen från pos flyttas n steg, sedan kopieras källan in. i och j
    // pekar inte in i behållaren (Stone, STN-137); en lista är en temporär.
    std::string k = std::to_string(++loops_);
    std::string f = "pork_ef" + k, l = "pork_el" + k, i = "pork_ei" + k, x = "pork_ex" + k;
    std::string src = "pork_es" + k, from, to, decl, range;
    std::string data = src + "->data", size = src + "->size";
    // Hela en span, insert(pos, s.begin(), s.end()).
    // Spannet har {size, data} i modellen; det pekar inte in i behållaren
    // (Stone, STN-137).
    const Expr* spanObject = last != nullptr ? wholeSpan(first, last) : nullptr;
    const Expr* arrayObject = last != nullptr ? wholeArray(first, last) : nullptr;
    if (arrayObject != nullptr) {
      // the whole of a std::array, `a.begin(), a.end()`: its N
      // elements. It is another object than the container (Stone).
      const ConstantArrayType* at = ownedArray(arrayObject->getType().getNonReferenceType());
      if (at == nullptr || !convertible(at->getElementType(), optionalValue(spec)))
        return fail(seq + "::" + member + " from another element type");
      TRY(ca, expr(arrayObject));
      TRY(st, cType(arrayObject->getType().getNonReferenceType().getUnqualifiedType()));
      decl = "const " + st + " *" + src + " = &" + ca + "; ";
      from = "0ul";
      to = std::to_string(at->getSize().getZExtValue()) + "ul";
      data = src + "->v";
      size = to;
    } else if (spanObject != nullptr) {
      const auto* sspec = silverSpanSpec(spanObject->getType().getNonReferenceType());
      if (sspec == nullptr || !convertible(spanElement(*sspec), optionalValue(spec)))
        return fail(seq + "::" + member + " from another element type");
      TRY(cs, expr(spanObject));
      TRY(st, cType(spanObject->getType().getNonReferenceType().getUnqualifiedType()));
      decl = "const " + st + " *" + src + " = &" + cs + "; ";
      from = "0ul";
      to = src + "->size";
    } else if (last != nullptr) {
      if (iterSpec(first->getType()) == nullptr || iterSpec(last->getType()) == nullptr)
        return fail(seq + "::" + member + " with these arguments (not translated yet)");
      auto ix = iterOf(first);
      if (!ix) return std::unexpected(ix.error());
      auto jx = iterOf(last);
      if (!jx) return std::unexpected(jx.error());
      const ClassTemplateSpecializationDecl* from_spec = sequenceSpec(ix->container->getType());
      if (from_spec == nullptr || !convertible(optionalValue(*from_spec), optionalValue(spec)))
        return fail(seq + "::" + member + " from another element type");
      TRY(ci, expr(ix->container));
      TRY(cj, expr(jx->container));
      if (ci != cj) return fail(seq + "::insert with iterators into different containers");
      if (ci == o) return fail(seq + "::" + member + " of a range in the same container");
      TRY(st, cType(ix->container->getType().getNonReferenceType().getUnqualifiedType()));
      decl = "const " + st + " *" + src + " = &" + ci + "; ";
      from = ix->index;
      to = jx->index;
      range = "__CPROVER_assert(" + l + " <= " + x + " && " + x + " <= " + src + "->size, " +
              quoted("precondition of '" + seq + "::" + member + "': [i, j) is a valid range") + "); ";
    } else {
      const Expr* a = first->IgnoreImplicit();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(a)) a = m->getSubExpr()->IgnoreImplicit();
      const auto* il = isList(first) ? dyn_cast<CXXStdInitializerListExpr>(a) : nullptr;
      const auto* lst = il != nullptr ? dyn_cast<InitListExpr>(il->getSubExpr()->IgnoreImplicit()) : nullptr;
      if (lst == nullptr) return fail(seq + "::" + member + " with these arguments (not translated yet)");
      QualType vt = ctx_.getCanonicalTagType(&spec);
      TRY(st, cType(vt));
      TRY(list, listSequence(*lst, vt, spec));
      decl = st + " pork_esv" + k + " = " + list + "; const " + st + " *" + src + " = &pork_esv" + k + "; ";
      from = "0ul";
      to = src + "->size";
    }
    TRY(et, cType(optionalValue(spec)));
    std::string n = "(" + x + " - " + l + ")";
    std::string ok = f + " <= " + o + ".size && " + l + " <= " + x + " && " + x + " <= " + size + " && " + o +
                     ".size + " + n + " <= " + bound();
    return std::string("({ " + decl + "unsigned long " + f + " = " + pos + "; unsigned long " + l +
                            " = " + from + "; unsigned long " + x + " = " + to + "; __CPROVER_assert(" + f + " <= " + o +
                            ".size, " + quoted("precondition of '" + seq + "::insert': pos in [begin(), end()]") +
                            "); " + range + "__CPROVER_assert(" + l + " > " + x + " || " + o + ".size + " + n + " <= " +
                            bound() + ", " + quoted(vectorGrowMessage(seq)) + "); if (" + ok + ") { for (unsigned long " +
                            i + " = " + o + ".size; " + i + " > " + f + "; --" + i + ") " + o + ".data[" + i + " - 1 + " +
                            n + "] = " + o + ".data[" + i + " - 1]; for (unsigned long " + i + " = 0; " + i + " < " + n +
                            "; ++" + i + ") " + o + ".data[" + f + " + " + i + "] = (" + et + ")" + data + "[" + l + " + " + i +
                            "]; " + o + ".size = " + o + ".size + " + n + "; } " + f + "; })");
  }

  // Algoritmer som skriver eller tar ett
  // delintervall, över std::vector/std::string med skalära element. Förvillkoren
  // ([alg.copy], [alg.fill], [alg.reverse], [alg.sort], [accumulate]): [first,
  // last) ett giltigt intervall, målet rymmer det, och för copy att d_first
  // inte ligger i [first, last).
  struct AlgoRange {
    Iter first, last;
    std::string o, f, l, et;
    const ClassTemplateSpecializationDecl* spec;
    // STN-191: a range of pointers into an owned array or a std::array has
    // its elements in `.v` and its size N in the type; no spec.
    std::string data = ".data";
    std::string size;  // empty: o.size
    QualType element;  // null: the spec's value type
  };
  static std::string sizeOf(const AlgoRange& r) { return r.size.empty() ? r.o + ".size" : r.size; }
  QualType elementOf(const AlgoRange& r) { return r.element.isNull() ? optionalValue(*r.spec) : r.element; }
  std::expected<AlgoRange, std::string> algoRange(const std::string& n, const Expr* x, const Expr* y, bool scalar) {
    auto p = iterPair(x, y);
    if (!p) return std::unexpected(n + ": " + p.error());
    const auto* spec = sequenceSpec(p->first.container->getType());
    if (spec == nullptr) return fail(n + " over this container (not translated yet)");
    QualType et = optionalValue(*spec).getCanonicalType();
    if (scalar && !et->isIntegralOrEnumerationType() && !et->isRealFloatingType())
      return fail(n + " with a non-scalar element type (not translated yet)");
    if (!et->isScalarType()) return fail(n + " with a non-scalar element type (not translated yet)");
    TRY(o, expr(p->first.container));
    TRY(ct, cType(et));
    std::string k = std::to_string(++loops_);
    return AlgoRange{p->first, p->second, o, "pork_af" + k, "pork_al" + k, ct, spec};
  }
  // STN-191: two positions of the same array or data() as Stone permits them:
  // `std::sort(a, a + 4)`, `std::fill(v.data(), v.data() + v.size(), 0)`.
  std::optional<std::expected<AlgoRange, std::string>> positionRange(const std::string& n, const Expr* x, const Expr* y,
                                                                      bool scalar) {
    auto first = array_positions::position(x, ctx_);
    auto last = array_positions::position(y, ctx_);
    if (!first || !last || first->key != last->key || first->at > last->at) return std::nullopt;
    QualType et = first->element;
    if (!et->isScalarType() || (scalar && !et->isIntegralOrEnumerationType() && !et->isRealFloatingType()))
      return std::expected<AlgoRange, std::string>(fail(n + " with a non-scalar element type (not translated yet)"));
    auto o = expr(first->array);
    if (!o) return std::expected<AlgoRange, std::string>(std::unexpected(o.error()));
    auto ct = cType(et);
    if (!ct) return std::expected<AlgoRange, std::string>(std::unexpected(ct.error()));
    std::string k = std::to_string(++loops_);
    AlgoRange r{{x, ""}, {y, ""}, *o, "pork_af" + k, "pork_al" + k, *ct, nullptr};
    r.element = et;
    if (first->sized) {
      r.first.index = "0ul";
      r.last.index = last->at == 0 ? std::string("0ul") : "(" + *o + ").size";
    } else {
      r.data = ".v";
      r.size = std::to_string(first->n) + "ul";
      r.first.index = std::to_string(first->at) + "ul";
      r.last.index = std::to_string(last->at) + "ul";
    }
    return r;
  }

  std::string rangeHead(const AlgoRange& r, const std::string& n) const {
    return "unsigned long " + r.f + " = " + r.first.index + "; unsigned long " + r.l + " = " + r.last.index +
           "; __CPROVER_assert(" + r.f + " <= " + r.l + " && " + r.l + " <= " + sizeOf(r) + ", " +
           quoted("precondition of '" + n + "': [first, last) is a valid range") + "); ";
  }
  // Loopvillkoret: inom intervallet och modellens storlek.
  std::string inRange(const AlgoRange& r, const std::string& i) const {
    return i + " < " + r.l + " && " + i + " < " + sizeOf(r) + " && " + i + " < " + bound();
  }

  // std::copy(first, last, d_first): resultatet är d_first + (last - first).
  std::optional<std::expected<Iter, std::string>> copyLoop(const CallExpr& c) {
    const FunctionDecl* fd = c.getDirectCallee();
    if (fd == nullptr || isa<CXXOperatorCallExpr>(c) || fd->getQualifiedNameAsString() != "std::copy") return std::nullopt;
    const std::string n = "std::copy";
    if (c.getNumArgs() != 3) return fail(n + " with these arguments (not translated yet)");
    if (const Expr* a = wholeArray(c.getArg(0), c.getArg(1))) return copyFromArray(*a, c.getArg(2));
    auto r = algoRange(n, c.getArg(0), c.getArg(1), false);
    if (!r) return std::unexpected(r.error());
    auto d = iterOf(c.getArg(2));
    if (!d) return std::unexpected(n + ": " + d.error());
    const auto* dspec = sequenceSpec(d->container->getType());
    if (dspec == nullptr || !ctx_.hasSameType(optionalValue(*dspec).getCanonicalType(), optionalValue(*r->spec).getCanonicalType()))
      return fail(n + " into another element type (not translated yet)");
    TRY(dobj, expr(d->container));
    std::string k = std::to_string(loops_);
    std::string dd = "pork_ad" + k, i = "pork_ai" + k;
    std::string overlap = dobj == r->o ? "__CPROVER_assert(!(" + r->f + " <= " + dd + " && " + dd + " < " + r->l + "), " +
                                             quoted("precondition of 'std::copy': d_first is not in [first, last)") + "); "
                                       : "";
    return Iter{d->container,
                "({ " + rangeHead(*r, n) + "unsigned long " + dd + " = " + d->index + "; __CPROVER_assert(" + dd +
                    " <= " + dobj + ".size && " + r->l + " - " + r->f + " <= " + dobj + ".size - " + dd + ", " +
                    quoted("precondition of 'std::copy': the destination holds [first, last)") + "); " + overlap +
                    "for (unsigned long " + i + " = " + r->f + "; " + inRange(*r, i) + " && " + dd + " + (" + i +
                    " - " + r->f + ") < " + dobj + ".size; ++" + i + ") " + dobj + ".data[" + dd + " + (" + i + " - " +
                    r->f + ")] = " + r->o + ".data[" + i + "]; " + dd + " + (" + r->l + " - " + r->f + "); })"};
  }

  // SLV-95: std::copy(a.begin(), a.end(), d_first) with a a whole std::array:
  // its N elements go to d_first + i, and the result is d_first + N.
  // a is another object than the destination (Stone), so there is no
  // overlap to check; the destination must hold N elements from d_first.
  std::expected<Iter, std::string> copyFromArray(const Expr& a, const Expr* dFirst) {
    const std::string n = "std::copy";
    const ConstantArrayType* at = ownedArray(a.getType().getNonReferenceType());
    if (at == nullptr) return fail(n + " from this array (not translated yet)");
    auto d = iterOf(dFirst);
    if (!d) return std::unexpected(n + ": " + d.error());
    const auto* dspec = sequenceSpec(d->container->getType());
    QualType et = at->getElementType().getCanonicalType().getUnqualifiedType();
    if (dspec == nullptr || !ctx_.hasSameType(et, optionalValue(*dspec).getCanonicalType()))
      return fail(n + " into another element type (not translated yet)");
    if (!et->isScalarType()) return fail(n + " with a non-scalar element type (not translated yet)");
    TRY(ca, expr(&a));
    TRY(dobj, expr(d->container));
    std::string k = std::to_string(++loops_);
    std::string dd = "pork_ad" + k, i = "pork_ai" + k;
    std::string size = std::to_string(at->getSize().getZExtValue()) + "ul";
    return Iter{d->container,
                "({ unsigned long " + dd + " = " + d->index + "; __CPROVER_assert(" + dd + " <= " + dobj +
                    ".size && " + size + " <= " + dobj + ".size - " + dd + ", " +
                    quoted("precondition of 'std::copy': the destination holds [first, last)") + "); for (unsigned long " +
                    i + " = 0ul; " + i + " < " + size + " && " + dd + " + " + i + " < " + dobj + ".size; ++" + i + ") " +
                    dobj + ".data[" + dd + " + " + i + "] = (" + ca + ").v[" + i + "]; " + dd + " + " + size + "; })"};
  }

  // std::transform(first, last, d_first, op) with one input sequence
  // ([alg.transform]): out[d + i] = op(in[first + i]) for each i, and the
  // result d_first + (last - first). The standard does not fix the order in
  // which op is applied, so op is a lambda that captures nothing by
  // reference (and is not mutable), and in the same container d_first is
  // first itself (allowed, [alg.transform] Remarks) or outside [first, last)
  // with no overlap. op's result is converted to the destination's element
  // type as by an assignment (SLV-71).
  std::optional<std::expected<Iter, std::string>> transformLoop(const CallExpr& c) {
    const FunctionDecl* fd = c.getDirectCallee();
    if (fd == nullptr || isa<CXXOperatorCallExpr>(c) || fd->getQualifiedNameAsString() != "std::transform")
      return std::nullopt;
    const std::string n = "std::transform";
    if (c.getNumArgs() != 4) return fail(n + " with these arguments (not translated yet)");
    auto r = algoRange(n, c.getArg(0), c.getArg(1), true);
    if (!r) return std::unexpected(r.error());
    auto d = iterOf(c.getArg(2));
    if (!d) return std::unexpected(n + ": " + d.error());
    const auto* dspec = sequenceSpec(d->container->getType());
    if (dspec == nullptr) return fail(n + " into this container (not translated yet)");
    QualType dt = optionalValue(*dspec).getCanonicalType();
    if (!dt->isIntegralOrEnumerationType() && !dt->isRealFloatingType())
      return fail(n + " into a non-scalar element type (not translated yet)");
    const Expr* p = c.getArg(3);
    for (;;) {
      p = p->IgnoreImplicit();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(p)) p = m->getSubExpr();
      else if (const auto* ce = dyn_cast<CXXConstructExpr>(p); ce != nullptr && ce->getNumArgs() == 1) p = ce->getArg(0);
      else break;
    }
    const LambdaExpr* le = dyn_cast<LambdaExpr>(p);
    const VarDecl* var = nullptr;
    if (le == nullptr) {
      const auto* dr = dyn_cast<DeclRefExpr>(p->IgnoreParenImpCasts());
      var = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      if (var == nullptr || !lambdaVars_.contains(var)) return fail(n + " needs a lambda");
      le = lambdaVars_.at(var);
    }
    for (const LambdaCapture& cap : le->captures())
      if (cap.capturesThis() || cap.getCaptureKind() == LCK_ByRef)
        return fail(n + " with a lambda that captures by reference (the order of the calls is not fixed)");
    QualType et = optionalValue(*r->spec);
    const CXXMethodDecl* op = callOperatorFor(*le, et);
    if (op == nullptr || op->getNumParams() != 1) return fail("no lambda call operator for " + et.getAsString());
    if (!op->isConst()) return fail(n + " with a mutable lambda (the order of the calls is not fixed)");
    QualType rt = op->getReturnType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
    if (!rt->isIntegralOrEnumerationType() && !rt->isRealFloatingType())
      return fail(n + " with a lambda that returns a non-scalar (not translated yet)");
    TRY(dobj, expr(d->container));
    std::string k = std::to_string(loops_);
    std::string dd = "pork_ad" + k, i = "pork_ai" + k, t = "pork_at" + k;
    std::string elem = r->o + ".data[" + i + "]";
    std::string arg = viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + elem : elem;
    TRY(call, lambdaCall(*op, *le, var, {arg}));
    TRY(rct, cType(rt));
    TRY(conv, convertedValue(rt, dt, t));
    std::string overlap = dobj == r->o ? "__CPROVER_assert(" + dd + " == " + r->f + " || " + dd + " + (" + r->l +
                                             " - " + r->f + ") <= " + r->f + " || " + r->l + " <= " + dd + ", " +
                                             quoted("precondition of 'std::transform': d_first is first or the "
                                                    "ranges do not overlap") + "); "
                                       : "";
    return Iter{d->container,
                "({ " + rangeHead(*r, n) + "unsigned long " + dd + " = " + d->index + "; __CPROVER_assert(" + dd +
                    " <= " + dobj + ".size && " + r->l + " - " + r->f + " <= " + dobj + ".size - " + dd + ", " +
                    quoted("precondition of 'std::transform': the destination holds [first, last)") + "); " +
                    overlap + "for (unsigned long " + i + " = " + r->f + "; " + inRange(*r, i) + " && " + dd + " + (" +
                    i + " - " + r->f + ") < " + dobj + ".size; ++" + i + ") { " + rct + " " + t + " = " + call + "; " +
                    dobj + ".data[" + dd + " + (" + i + " - " + r->f + ")] = " + conv + "; } " + dd + " + (" + r->l +
                    " - " + r->f + "); })"};
  }

  // std::fill, std::reverse, std::sort (operator<), std::ranges::sort(c),
  // std::accumulate(first, last, init).
  std::optional<Text> algoCall(const CallExpr& c) {
    const FunctionDecl* fd = c.getDirectCallee();
    if (fd == nullptr) return std::nullopt;
    std::string n = fd->getQualifiedNameAsString();
    const Expr* first = nullptr;
    const Expr* last = nullptr;
    const Expr* whole = nullptr;  // ranges::sort(c)
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c)) {
      if (oc->getOperator() != OO_Call || n != "std::ranges::__sort_fn::operator()") return std::nullopt;
      n = "std::ranges::sort";
      bool defaults = true;  // jämförare och projektion som standardargument (less, identity)
      for (unsigned i = 2; i < c.getNumArgs(); ++i) defaults = defaults && isa<CXXDefaultArgExpr>(c.getArg(i));
      if (c.getNumArgs() < 2 || !defaults || sequenceSpec(c.getArg(1)->getType()) == nullptr || !stablePath(c.getArg(1)))
        return Text(fail(n + " with these arguments (not translated yet)"));
      whole = c.getArg(1);
    } else if (n == "std::fill" || n == "std::reverse" || n == "std::sort" || n == "std::accumulate") {
      unsigned want = n == "std::reverse" || n == "std::sort" ? 2 : 3;
      if (c.getNumArgs() != want) return Text(fail(n + " with these arguments (not translated yet)"));
      first = c.getArg(0);
      last = c.getArg(1);
    } else {
      return std::nullopt;
    }
    AlgoRange r;
    if (whole != nullptr) {
      const auto* spec = sequenceSpec(whole->getType());
      QualType et = optionalValue(*spec).getCanonicalType();
      if (!et->isIntegralOrEnumerationType() && !et->isRealFloatingType())
        return Text(fail(n + " with a non-scalar element type (not translated yet)"));
      TRY(o, expr(whole));
      TRY(ct, cType(et));
      std::string k = std::to_string(++loops_);
      r = AlgoRange{{whole, "0ul"}, {whole, "(" + o + ").size"}, o, "pork_af" + k, "pork_al" + k, ct, spec};
    } else if (auto pr = positionRange(n, first, last, n != "std::fill")) {  // STN-191
      if (!*pr) return Text(std::unexpected(pr->error()));
      r = **pr;
    } else {
      auto ar = algoRange(n, first, last, n != "std::fill");
      if (!ar) return Text(std::unexpected(ar.error()));
      r = *ar;
    }
    std::string k = std::to_string(loops_);
    std::string i = "pork_ai" + k, j = "pork_aj" + k, t = "pork_at" + k;
    std::string head = rangeHead(r, n);
    // SLV-71: fill konverterar värdet till elementtypen vid varje
    // tilldelning (`*first = value`), accumulate summan till startvärdets typ
    // (`init = init + *first`). Kontrollen ligger i loopen: ett tomt
    // intervall konverterar inget.
    if (n == "std::fill") {
      const Expr* value = c.getArg(2);
      QualType vt = value->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
      TRY(vct, cType(vt));
      TRY(v, expr(value));
      TRY(conv, convertedValue(vt, elementOf(r), t));
      return Text("({ " + head + vct + " " + t + " = " + v + "; for (unsigned long " + i + " = " + r.f + "; " +
                  inRange(r, i) + "; ++" + i + ") " + r.o + r.data + "[" + i + "] = " + conv + "; })");
    }
    if (n == "std::accumulate") {
      QualType rt = c.getType().getCanonicalType();
      if (!rt->isIntegralOrEnumerationType() && !rt->isRealFloatingType())
        return Text(fail(n + " with a non-scalar result (not translated yet)"));
      QualType et = elementOf(r).getCanonicalType();
      if (!et->isIntegralOrEnumerationType() && !et->isRealFloatingType())
        return Text(fail(n + " over non-scalar elements (not translated yet)"));
      TRY(rct, cType(rt));
      TRY(init, expr(c.getArg(2)));
      TRY(sct, cType(arithmeticCommon(rt, et)));
      TRY(sum, convertedValue(arithmeticCommon(rt, et), rt,
                              "((" + sct + ")" + t + " + (" + sct + ")" + r.o + r.data + "[" + i + "])", nullptr, true));
      return Text("({ " + head + rct + " " + t + " = " + init + "; for (unsigned long " + i + " = " + r.f + "; " +
                  inRange(r, i) + "; ++" + i + ") " + t + " = " + sum + "; " + t + "; })");
    }
    if (n == "std::reverse")
      return Text("({ " + head + "for (unsigned long " + i + " = 0; " + i + " < (" + r.l + " - " + r.f + ") / 2 && " +
                  r.l + " <= " + sizeOf(r) + " && " + i + " < " + bound() + "; ++" + i + ") { " + r.et + " " + t +
                  " = " + r.o + r.data + "[" + r.f + " + " + i + "]; " + r.o + r.data + "[" + r.f + " + " + i + "] = " + r.o +
                  r.data + "[" + r.l + " - 1 - " + i + "]; " + r.o + r.data + "[" + r.l + " - 1 - " + i + "] = " + t + "; } })");
    // sort: insättningssortering. För flyttal är < en strikt svag ordning
    // bara utan NaN ([alg.sorting]).
    std::string nan;
    if (elementOf(r)->isRealFloatingType())
      nan = "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) + "; ++" + i + ") __CPROVER_assert(" + r.o +
            r.data + "[" + i + "] == " + r.o + r.data + "[" + i + "], " +
            quoted("precondition of '" + n + "': operator< is a strict weak ordering (no NaN)") + "); ";
    return Text("({ " + head + nan + "for (unsigned long " + i + " = " + r.f + " + 1; " + inRange(r, i) + "; ++" + i +
                ") { " + r.et + " " + t + " = " + r.o + r.data + "[" + i + "]; unsigned long " + j + " = " + i +
                "; while (" + j + " > " + r.f + " && " + t + " < " + r.o + r.data + "[" + j + " - 1]) { " + r.o +
                r.data + "[" + j + "] = " + r.o + r.data + "[" + j + " - 1]; " + j + " = " + j + " - 1; } " + r.o + r.data + "[" +
                j + "] = " + t + "; } })");
  }

  // std::max_element / std::min_element(first, last) utan jämförare, för
  // tal och enum: första största (minsta) elementet, last om intervallet är tomt.
  std::optional<std::expected<Iter, std::string>> extremeLoop(const CallExpr& c) {
    const FunctionDecl* fd = c.getDirectCallee();
    if (fd == nullptr || isa<CXXOperatorCallExpr>(c)) return std::nullopt;
    std::string n = fd->getQualifiedNameAsString();
    if (n != "std::max_element" && n != "std::min_element") return std::nullopt;
    if (c.getNumArgs() != 2) return fail(n + " with a comparator (not translated yet)");
    auto p = iterPair(c.getArg(0), c.getArg(1));
    if (!p) return std::unexpected(n + ": " + p.error());
    if (sequenceSpec(p->first.container->getType()) == nullptr) return fail(n + " over this container (not translated yet)");
    QualType et = optionalValue(*sequenceSpec(p->first.container->getType())).getCanonicalType();
    if (!et->isIntegralOrEnumerationType() && !et->isRealFloatingType())
      return fail(n + " with a non-scalar element type (not translated yet)");
    TRY(o, expr(p->first.container));
    std::string k = std::to_string(++loops_);
    std::string f = "pork_mf" + k, l = "pork_ml" + k, b = "pork_mb" + k, i = "pork_mi" + k;
    std::string better = n == "std::max_element" ? o + ".data[" + b + "] < " + o + ".data[" + i + "]"
                                                 : o + ".data[" + i + "] < " + o + ".data[" + b + "]";
    return Iter{p->first.container,
                "({ unsigned long " + f + " = " + p->first.index + "; unsigned long " + l + " = " + p->second.index +
                    "; __CPROVER_assert(" + f + " <= " + l + ", " +
                    quoted("precondition of '" + n + "': [first, last) is a valid range") + "); unsigned long " + b +
                    " = " + f + " < " + l + " ? " + f + " : " + l + "; for (unsigned long " + i + " = " + f +
                    " + 1; " + i + " < " + l + " && " + i + " < " + o + ".size; ++" + i + ") if (" + better + ") " +
                    b + " = " + i + "; " + b + "; })"};
  }

  // begin/end/find/erase(it) som iteratorer (SLV-58).
  std::optional<std::expected<Iter, std::string>> assocIter(const CXXMemberCallExpr& mc, const CXXMethodDecl& md,
                                                            const Expr* object) {
    const auto* spec = assocSpec(ctx_.getCanonicalTagType(md.getParent()));
    if (spec == nullptr) return std::nullopt;
    std::string member = memberName(md);
    std::string n = assocName(*spec);
    if (!stablePath(object)) return fail("iterator into a container that is not a variable or field (not translated yet)");
    auto name = cType(ctx_.getCanonicalTagType(spec));
    if (!name) return std::unexpected(name.error());
    std::string h = optionalHelper(*name);
    auto o = expr(object);
    if (!o) return std::unexpected(o.error());
    if ((member == "end" || member == "cend") && mc.getNumArgs() == 0) return Iter{object, bound()};
    if ((member == "begin" || member == "cbegin") && mc.getNumArgs() == 0) {
      if (!assocOrdered(*spec)) return fail("iteration over " + n + " (its order is unspecified; not translated yet)");
      return Iter{object, h + "__after(" + *o + ", " + bound() + ")"};
    }
    if (member == "find" && mc.getNumArgs() == 1) {
      auto x = assocArg(mc.getArg(0), assocKey(*spec));
      if (!x) return std::unexpected(x.error());
      return Iter{object, h + "__find(" + *o + ", " + *x + ")"};
    }
    if (member == "erase" && mc.getNumArgs() == 1 && assocIterType(mc.getArg(0)->getType())) {
      if (!assocOrdered(*spec)) return fail(n + "::erase(iterator) (the next element is unspecified; not translated yet)");
      auto it = iterOf(mc.getArg(0));
      if (!it) return it;
      auto c = expr(it->container);
      if (!c) return std::unexpected(c.error());
      if (*c != *o) return fail(n + "::erase with an iterator into another container");
      std::string k = std::to_string(++loops_);
      std::string sv = "pork_eb" + k, nx = "pork_en" + k;
      return Iter{object, "({ unsigned long " + sv + " = " + it->index + "; __CPROVER_assert(" + sv + " < " +
                              bound() + ", " + quoted("precondition of '" + n + "::erase': pos != end()") +
                              "); unsigned long " + nx + " = " + h + "__after(" + *o + ", " + sv + "); if (" + sv +
                              " < " + bound() + ") { " + *o + ".used[" + sv + "] = 0; " + *o + ".size = " + *o +
                              ".size - 1; } " + nx + "; })"};
    }
    return fail(n + "::" + member + " as an iterator (not translated yet)");
  }

  // *it: elementet, med kontrollen it < end() (sedan i gräns, så data aldrig
  // läses utanför när kontrollen fallerar).
  Text iterDeref(const Expr* e) {
    auto it = iterOf(e);
    if (!it) return std::unexpected(it.error());
    TRY(o, expr(it->container));
    std::string k = "pork_ii" + std::to_string(++loops_);
    if (assocSpec(it->container->getType()) != nullptr)  // SLV-58: platsen, end() är N
      return "(*({ unsigned long " + k + " = " + it->index + "; __CPROVER_assert(" + k + " < " + bound() + ", " +
             quoted(iterMessage(*it, "operator*", "it != end()")) + "); &" + o + ".data[" + k + " < " + bound() +
             " ? " + k + " : 0]; }))";
    return "(*({ unsigned long " + k + " = " + it->index + "; __CPROVER_assert(" + k + " < " + o + ".size, " +
           quoted(iterMessage(*it, "operator*", "it != end()")) + "); &" + o + ".data[" + k + " < " + o + ".size ? " +
           k + " : 0]; }))";
  }

  std::string iterMessage(const Iter& it, const std::string& op, const std::string& cond) {
    const auto* as = assocSpec(it.container->getType());
    std::string cn = as != nullptr ? assocName(*as) : sequenceName(*sequenceSpec(it.container->getType()));
    return "precondition of '" + cn + "::iterator::" + op +
           "': " + cond;
  }

  // Ett index flyttat n steg: resultatet ska ligga i [0, size()].
  Text iterMove(const Iter& it, const std::string& n, const std::string& op) {
    if (assocSpec(it.container->getType()) != nullptr) return fail(op + " on an iterator into " +
                                                                    assocName(*assocSpec(it.container->getType())) +
                                                                    " (not translated yet)");
    TRY(o, expr(it.container));
    std::string k = "pork_ia" + std::to_string(++loops_);
    return "({ long " + k + " = (long)(" + it.index + ") + (long)(" + n + "); __CPROVER_assert(" + k + " >= 0 && " + k +
           " <= (long)" + o + ".size, " + quoted(iterMessage(it, op, "the result is in [begin(), end()]")) +
           "); (unsigned long)" + k + "; })";
  }

  // Två iteratorer i samma behållare (C-texten för behållaren är densamma).
  std::expected<std::pair<Iter, Iter>, std::string> iterPair(const Expr* x, const Expr* y) {
    auto a = iterOf(x);
    if (!a) return std::unexpected(a.error());
    auto b = iterOf(y);
    if (!b) return std::unexpected(b.error());
    TRY(ca, expr(a->container));
    TRY(cb, expr(b->container));
    if (ca != cb) return fail("iterators into different containers");
    return std::pair{*a, *b};
  }

  // Iteratorvariabeln som ett anrop ändrar (++it, it = x): bara en lokal.
  const VarDecl* iterVar(const Expr* e) {
    const auto* dr = dyn_cast<DeclRefExpr>(strip(e));
    const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    return vd != nullptr && iters_.contains(vd) ? vd : nullptr;
  }

  // Ett heltalsargument, eller standardvärdet 1 (std::next/prev).
  Text countArg(const Expr* e) {
    if (isa<CXXDefaultArgExpr>(e)) return std::string("1");
    return expr(e);
  }

  // Iteratoroperationer som ger en iterator: ++/--, = , +=/-=, + och -, next/prev.
  std::optional<std::expected<Iter, std::string>> iterStep(const CallExpr& c) {
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
    OverloadedOperatorKind op = oc != nullptr ? oc->getOperator() : OO_None;
    auto var = [&](const Expr* e) -> std::expected<std::pair<const VarDecl*, Iter>, std::string> {
      const VarDecl* vd = iterVar(e);
      if (vd == nullptr) return fail("change of an iterator that is not a local variable (not translated yet)");
      return std::pair{vd, Iter{iters_.at(vd), varName(*vd)}};
    };
    if (op == OO_PlusPlus || op == OO_MinusMinus) {
      auto v = var(c.getArg(0));
      if (!v) return std::unexpected(v.error());
      bool inc = op == OO_PlusPlus;
      auto o = expr(v->second.container);
      if (!o) return std::unexpected(o.error());
      std::string n = v->second.index;
      if (const auto* as = assocSpec(v->second.container->getType())) {  // SLV-58: nästa nyckel
        if (!assocOrdered(*as)) return fail("iteration over " + assocName(*as) + " (not translated yet)");
        auto name = cType(ctx_.getCanonicalTagType(as));
        if (!name) return std::unexpected(name.error());
        std::string h = optionalHelper(*name);
        std::string check = "__CPROVER_assert(" + n + (inc ? " < " : " != ") + bound() + (inc ? "" : " || 1") + ", " +
                            quoted(iterMessage(v->second, inc ? "operator++" : "operator--",
                                               inc ? "it != end()" : "it != begin()")) + "); ";
        if (!inc)  // --it: en föregående nyckel ska finnas
          check = "__CPROVER_assert(" + h + "__before(" + *o + ", " + n + ") < " + bound() + ", " +
                  quoted(iterMessage(v->second, "operator--", "it != begin()")) + "); ";
        std::string next = n + " = " + h + (inc ? "__after(" : "__before(") + *o + ", " + n + ")";
        if (c.getNumArgs() == 2) {
          std::string k = "pork_io" + std::to_string(++loops_);
          return Iter{v->second.container, "({ unsigned long " + k + " = " + n + "; " + check + next + "; " + k + "; })"};
        }
        return Iter{v->second.container, "({ " + check + next + "; " + n + "; })"};
      }
      const bool fwd = forwardList(v->second.container->getType());  // ++ from before_begin()
      std::string check = "__CPROVER_assert(" +
                          (inc ? (fwd ? "(" + n + " < " + *o + ".size || " + n + " == ~0ul)" : n + " < " + *o + ".size")
                               : n + " > 0") + ", " +
                          quoted(iterMessage(v->second, inc ? "operator++" : "operator--",
                                             inc ? "it != end()" : "it != begin()")) + "); ";
      std::string next = n + " = " + n + (inc ? " + 1" : " - 1");
      if (c.getNumArgs() == 2) {  // it++: det gamla värdet
        std::string k = "pork_io" + std::to_string(++loops_);
        return Iter{v->second.container, "({ unsigned long " + k + " = " + n + "; " + check + next + "; " + k + "; })"};
      }
      return Iter{v->second.container, "({ " + check + next + "; " + n + "; })"};
    }
    if (op == OO_Equal && c.getNumArgs() == 2) {
      auto v = var(c.getArg(0));
      if (!v) return std::unexpected(v.error());
      auto p = iterPair(c.getArg(0), c.getArg(1));
      if (!p) return fail("assignment of an iterator into another container");
      return Iter{v->second.container, "(" + v->second.index + " = " + p->second.index + ")"};
    }
    if ((op == OO_PlusEqual || op == OO_MinusEqual) && c.getNumArgs() == 2) {
      auto v = var(c.getArg(0));
      if (!v) return std::unexpected(v.error());
      auto n = expr(c.getArg(1));
      if (!n) return std::unexpected(n.error());
      std::string d = op == OO_PlusEqual ? *n : "-(long)(" + *n + ")";
      auto m = iterMove(v->second, d, op == OO_PlusEqual ? "operator+=" : "operator-=");
      if (!m) return std::unexpected(m.error());
      return Iter{v->second.container, "(" + v->second.index + " = " + *m + ")"};
    }
    if ((op == OO_Plus || op == OO_Minus) && c.getNumArgs() == 2 && iterSpec(c.getType()) != nullptr) {
      bool left = iterSpec(c.getArg(0)->getType()) != nullptr;  // it + n, n + it, it - n
      if (!left && op == OO_Minus) return std::nullopt;
      auto it = iterOf(c.getArg(left ? 0 : 1));
      if (!it) return std::unexpected(it.error());
      auto n = expr(c.getArg(left ? 1 : 0));
      if (!n) return std::unexpected(n.error());
      auto m = iterMove(*it, op == OO_Plus ? *n : "-(long)(" + *n + ")", op == OO_Plus ? "operator+" : "operator-");
      if (!m) return std::unexpected(m.error());
      return Iter{it->container, *m};
    }
    const FunctionDecl* f = c.getDirectCallee();
    std::string name = f != nullptr && oc == nullptr ? f->getQualifiedNameAsString() : "";
    if ((name == "std::next" || name == "std::prev") && c.getNumArgs() == 2) {
      auto it = iterOf(c.getArg(0));
      if (!it) return std::unexpected(it.error());
      auto n = countArg(c.getArg(1));
      if (!n) return std::unexpected(n.error());
      auto m = iterMove(*it, name == "std::next" ? *n : "-(long)(" + *n + ")", name.substr(5));
      if (!m) return std::unexpected(m.error());
      return Iter{it->container, *m};
    }
    return std::nullopt;
  }

  // Genomsökning av [start, end) i en behållare: find, find_if, find_if_not,
  // any_of, all_of, none_of, count, count_if; std:: med iteratorer i samma
  // behållare (first <= last är ett förvillkor) och std::ranges:: över en
  // behållare utan projektion.
  struct Scan {
    std::string algo;
    const Expr* container;
    std::string start, end, pre, match;
  };
  std::optional<std::expected<Scan, std::string>> scan(const CallExpr& c) {
    static const std::set<std::string> algos{"find", "find_if", "find_if_not", "any_of",
                                             "all_of", "none_of", "count", "count_if"};
    const FunctionDecl* f = c.getDirectCallee();
    if (f == nullptr) return std::nullopt;
    Scan out;
    const Expr* what = nullptr;
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c); oc != nullptr && oc->getOperator() == OO_Call) {
      const auto* md = dyn_cast<CXXMethodDecl>(f);
      std::string n = md != nullptr ? md->getParent()->getQualifiedNameAsString() : "";
      if (!n.starts_with("std::ranges::__") || !n.ends_with("_fn")) return std::nullopt;
      out.algo = n.substr(15, n.size() - 18);
      if (!algos.contains(out.algo)) return std::nullopt;
      std::string full = "std::ranges::" + out.algo;
      if (c.getNumArgs() < 3 || iterSpec(c.getArg(1)->getType()) != nullptr)
        return fail(full + " over iterators (not translated yet)");
      for (unsigned i = 3; i < c.getNumArgs(); ++i)
        if (!isa<CXXDefaultArgExpr>(c.getArg(i))) return fail(full + " with a projection (not translated yet)");
      const Expr* range = c.getArg(1);
      what = c.getArg(2);
      if (sequenceSpec(range->getType()) == nullptr) return fail(full + " over a non-sequence");
      if (!stablePath(range)) return fail("iterator into a container that is not a variable or field (not translated yet)");
      out.container = range;
      auto o = expr(range);
      if (!o) return std::unexpected(o.error());
      out.start = "0ul";
      out.end = "(" + *o + ").size";
    } else if (std::string en = f->getQualifiedNameAsString();
               (en == "std::erase" || en == "std::erase_if") && c.getNumArgs() == 2 &&
               sequenceSpec(c.getArg(0)->getType()) != nullptr) {
      // SLV-55: std::erase(c, x), std::erase_if(c, pred) ([vector.erasure],
      // [string.erasure]) över hela behållaren.
      out.algo = en.substr(5);
      if (!stablePath(c.getArg(0))) return fail(en + " on a container that is not a variable or field");
      out.container = c.getArg(0);
      what = c.getArg(1);
      auto o = expr(out.container);
      if (!o) return std::unexpected(o.error());
      out.start = "0ul";
      out.end = "(" + *o + ").size";
    } else {
      std::string n = f->getQualifiedNameAsString();
      if (!n.starts_with("std::") || !algos.contains(n.substr(5))) return std::nullopt;
      out.algo = n.substr(5);
      if (c.getNumArgs() != 3) return fail(n + " with an execution policy (not translated yet)");
      auto p = iterPair(c.getArg(0), c.getArg(1));
      if (!p) return std::unexpected(n + ": " + p.error());
      out.container = p->first.container;
      what = c.getArg(2);
      out.start = p->first.index;
      out.end = p->second.index;
      out.pre = "__CPROVER_assert(pork_fs <= pork_fe, " +
                quoted("precondition of '" + n + "': [first, last) is a valid range") + "); ";
    }
    const ClassTemplateSpecializationDecl* spec = sequenceSpec(out.container->getType());
    if (spec == nullptr) return fail("std::" + out.algo + " over this container (not translated yet)");
    QualType et = optionalValue(*spec);
    auto o = expr(out.container);
    if (!o) return std::unexpected(o.error());
    std::string elem = *o + ".data[pork_fs]";
    if (out.algo != "find" && out.algo != "count" && out.algo != "erase") {
      const Expr* p = what;
      for (;;) {
        p = p->IgnoreImplicit();
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(p)) p = m->getSubExpr();
        else if (const auto* ce = dyn_cast<CXXConstructExpr>(p); ce != nullptr && ce->getNumArgs() == 1)
          p = ce->getArg(0);
        else break;
      }
      const LambdaExpr* le = dyn_cast<LambdaExpr>(p);
      const VarDecl* var = nullptr;
      if (le == nullptr) {
        const auto* dr = dyn_cast<DeclRefExpr>(p->IgnoreParenImpCasts());
        var = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
        if (var == nullptr || !lambdaVars_.contains(var)) return fail("std::" + out.algo + " needs a lambda");
        le = lambdaVars_.at(var);
      }
      const CXXMethodDecl* op = callOperatorFor(*le, et);
      if (op == nullptr || op->getNumParams() != 1) return fail("no lambda call operator for " + et.getAsString());
      // Som parametern i lambdaFunction (SLV-59: också const T& med en sträng).
      std::string arg = viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + elem : elem;
      auto call = lambdaCall(*op, *le, var, {arg});
      if (!call) return std::unexpected(call.error());
      out.match = "(" + *call + ")";
    } else {
      QualType ct = et.getCanonicalType();
      if (!(ct->isIntegralOrEnumerationType() || ct->isRealFloatingType()) ||
          !(what->getType()->isIntegralOrEnumerationType() || what->getType()->isRealFloatingType()))
        return fail("std::" + out.algo + " with a non-scalar element type (not translated yet)");
      auto x = expr(what);
      if (!x) return std::unexpected(x.error());
      auto t = cType(what->getType());
      if (!t) return std::unexpected(t.error());
      out.pre += *t + " pork_fx = " + *x + "; ";
      out.match = "(" + elem + " == pork_fx)";
    }
    return out;
  }

  // Unika namn per genomsökning (en kan stå i en annan).
  std::string scanText(const Scan& sc, const std::string& body) {
    std::string k = std::to_string(++loops_);
    std::string text = "({ unsigned long pork_fs = " + sc.start + "; unsigned long pork_fe = " + sc.end + "; " + sc.pre +
                       body + " })";
    for (const char* v : {"pork_fs", "pork_fe", "pork_fx", "pork_fn", "pork_fw"})
      for (std::string::size_type at = 0; (at = text.find(v, at)) != std::string::npos;) {
        text.insert(at + std::string(v).size(), k);
        at += std::string(v).size() + k.size();
      }
    return text;
  }
  // Index för första elementet där `hit` gäller, annars slutet.
  std::string scanFirst(const Scan& sc, const std::string& hit) {
    return scanText(sc, "while (pork_fs < pork_fe && pork_fs < " + bound() + " && !" + hit +
                            ") pork_fs = pork_fs + 1; pork_fs;");
  }

  std::optional<std::expected<Iter, std::string>> findLoop(const CallExpr& c) {
    auto sc = scan(c);
    if (!sc) return std::nullopt;
    if (!*sc) return std::unexpected((*sc).error());
    const std::string& a = (*sc)->algo;
    if (a != "find" && a != "find_if" && a != "find_if_not") return std::nullopt;
    return Iter{(*sc)->container, scanFirst(**sc, a == "find_if_not" ? "(!" + (*sc)->match + ")" : (*sc)->match)};
  }

  // any_of, all_of, none_of (bool) och count, count_if (antal).
  std::optional<Text> scanCall(const CallExpr& c) {
    auto sc = scan(c);
    if (!sc) return std::nullopt;
    if (!*sc) return Text(std::unexpected((*sc).error()));
    const Scan& s = **sc;
    if (s.algo == "erase" || s.algo == "erase_if") {
      // De som inte matchar flyttas fram i ordning; resultatet är antalet borttagna.
      TRY(o, expr(s.container));
      return Text(scanText(s, "unsigned long pork_fw = 0; for (; pork_fs < pork_fe && pork_fs < " + bound() +
                                  "; pork_fs = pork_fs + 1) if (!" + s.match + ") { " + o + ".data[pork_fw] = " + o +
                                  ".data[pork_fs]; pork_fw = pork_fw + 1; } unsigned long pork_fn = " + o +
                                  ".size - pork_fw; " + o + ".size = pork_fw; pork_fn;"));
    }
    if (s.algo == "count" || s.algo == "count_if")
      return Text(scanText(s, "long pork_fn = 0; for (; pork_fs < pork_fe && pork_fs < " + bound() +
                                  "; pork_fs = pork_fs + 1) if " + s.match + " pork_fn = pork_fn + 1; pork_fn;"));
    std::string first = scanFirst(s, s.algo == "all_of" ? "(!" + s.match + ")" : s.match);
    std::string end = "pork_fe" + std::to_string(loops_);  // samma nummer som scanText gav
    // first slutar med `pork_fsK; })`: jämför i stället med slutet.
    std::string k = std::to_string(loops_);
    std::string tail = "pork_fs" + k + "; })";
    if (!first.ends_with(tail)) return Text(fail("internal: scan text"));
    first.resize(first.size() - tail.size());
    std::string cmp = s.algo == "any_of" ? " < " : " >= ";
    return Text(first + "pork_fs" + k + cmp + end + "; })");
  }

  // Anrop på iteratorer: jämförelse (samma behållare), *it, it[n], it - it,
  // std::distance, och de som ger en iterator (iterStep). Allt annat med en
  // iterator översätts inte än.
  std::optional<Text> iteratorCall(const CallExpr& c) {
    if (auto r = scanCall(c)) return *r;
    bool involves = iterSpec(c.getType()) != nullptr;
    for (const Expr* a : c.arguments()) involves = involves || iterSpec(a->getType()) != nullptr;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c))
      involves = involves || iterSpec(mc->getImplicitObjectArgument()->getType()) != nullptr;
    // STN-191: a range of positions in an array or data() (`std::sort(a, a + 4)`).
    if (!involves && c.getNumArgs() >= 2 && c.getArg(0)->getType()->isPointerType() &&
        array_positions::position(c.getArg(0), ctx_))
      if (auto r = algoCall(c)) return *r;
    if (!involves) return std::nullopt;
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
    OverloadedOperatorKind op = oc != nullptr ? oc->getOperator() : OO_None;
    bool two = c.getNumArgs() == 2 && iterSpec(c.getArg(0)->getType()) != nullptr &&
               iterSpec(c.getArg(1)->getType()) != nullptr;
    if ((op == OO_EqualEqual || op == OO_ExclaimEqual) && two) {
      auto p = iterPair(c.getArg(0), c.getArg(1));
      if (!p) return Text(fail("comparison of " + p.error()));
      return Text("(" + p->first.index + (op == OO_EqualEqual ? " == " : " != ") + p->second.index + ")");
    }
    if (op == OO_Minus && two) {  // it - it: difference_type
      auto p = iterPair(c.getArg(0), c.getArg(1));
      if (!p) return Text(fail("difference of " + p.error()));
      if (assocSpec(p->first.container->getType()) != nullptr) return Text(fail("difference of map iterators"));
      return Text("((long)(" + p->first.index + ") - (long)(" + p->second.index + "))");
    }
    const FunctionDecl* f = c.getDirectCallee();
    std::string name = f != nullptr && oc == nullptr ? f->getQualifiedNameAsString() : "";
    if (name == "std::distance" && two) {
      auto p = iterPair(c.getArg(0), c.getArg(1));
      if (!p) return Text(fail("std::distance of " + p.error()));
      if (assocSpec(p->first.container->getType()) != nullptr)
        return Text(fail("std::distance over a std::map or std::set (not translated yet)"));
      return Text("((long)(" + p->second.index + ") - (long)(" + p->first.index + "))");
    }
    if (op == OO_Star && c.getNumArgs() == 1 && iterSpec(c.getArg(0)->getType()) != nullptr)
      return iterDeref(c.getArg(0));
    if (op == OO_Subscript && c.getNumArgs() == 2 && iterSpec(c.getArg(0)->getType()) != nullptr) {  // it[n]
      auto it = iterOf(c.getArg(0));
      if (!it) return Text(std::unexpected(it.error()));
      TRY(n, expr(c.getArg(1)));
      TRY(o, expr(it->container));
      TRY(m, iterMove(*it, n, "operator[]"));
      std::string k = "pork_ii" + std::to_string(++loops_);
      return Text("(*({ unsigned long " + k + " = " + m + "; __CPROVER_assert(" + k + " < " + o + ".size, " +
                  quoted(iterMessage(*it, "operator[]", "it + n != end()")) + "); &" + o + ".data[" + k + " < " + o +
                  ".size ? " + k + " : 0]; }))");
    }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c);
        mc != nullptr && mc->getMethodDecl() != nullptr &&
        assocSpec(ctx_.getCanonicalTagType(mc->getMethodDecl()->getParent())) != nullptr && iterSpec(c.getType()) != nullptr) {
      auto it = iterOf(&c);
      if (!it) return Text(std::unexpected(it.error()));
      return Text(it->index);
    }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c); mc != nullptr && mc->getMethodDecl() != nullptr &&
                                                          sequenceSpec(mc->getMethodDecl()->getParent()) != nullptr &&
                                                          iterSpec(c.getType()) != nullptr) {
      std::string member = memberName(*mc->getMethodDecl());
      if (member == "erase" || member == "insert" || member == "erase_after" || member == "insert_after") {
        auto it = iterOf(&c);
        if (!it) return Text(std::unexpected(it.error()));
        return Text(it->index);
      }
    }
    // assign(first, last) with iterators of a sequence.
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c);
        mc != nullptr && mc->getMethodDecl() != nullptr &&
        ((memberName(*mc->getMethodDecl()) == "assign" && mc->getNumArgs() == 2) ||
         (memberName(*mc->getMethodDecl()) == "splice" && listSpec(mc->getMethodDecl()->getParent()) != nullptr)))
      if (const auto* spec = sequenceSpec(mc->getMethodDecl()->getParent())) {
        if (!stablePath(mc->getImplicitObjectArgument()))
          return Text(fail(sequenceName(*spec) + "::" + memberName(*mc->getMethodDecl()) +
                           " on a container that is not a variable or field"));
        return vectorCall(c, *mc->getMethodDecl(), mc->getImplicitObjectArgument(), 0, *spec);
      }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c);
        mc != nullptr && mc->getMethodDecl() != nullptr && memberName(*mc->getMethodDecl()) == "replace")
      if (const auto* spec = stringSpec(ctx_.getCanonicalTagType(mc->getMethodDecl()->getParent())))
        return stringIterReplace(c, mc->getImplicitObjectArgument(), *spec);
    if (iterSpec(c.getType()) != nullptr)  // ett uttryckssteg: ++it; it = x; it += n;
      if (auto st = iterStep(c)) {
        if (!*st) return Text(std::unexpected((*st).error()));
        return Text((*st)->index);
      }
    if (auto r = copyLoop(c)) {
      if (!*r) return Text(std::unexpected((*r).error()));
      return Text((*r)->index);
    }
    if (auto r = transformLoop(c)) {
      if (!*r) return Text(std::unexpected((*r).error()));
      return Text((*r)->index);
    }
    if (auto r = algoCall(c)) return *r;
    return Text(fail("iterator operation " + (f != nullptr ? f->getQualifiedNameAsString() : std::string("call")) +
                     " (not translated yet)"));
  }

  // a < b med C++20-omskrivning (<=>) på iteratorer: indexen i samma behållare.
  std::optional<Text> iterRelational(const CXXRewrittenBinaryOperator& rw) {
    CXXRewrittenBinaryOperator::DecomposedForm d = rw.getDecomposedForm();
    if (iterSpec(d.LHS->getType()) == nullptr || iterSpec(d.RHS->getType()) == nullptr) return std::nullopt;
    auto p = iterPair(d.LHS, d.RHS);
    if (!p) return Text(fail("comparison of " + p.error()));
    return Text("(" + p->first.index + " " + BinaryOperator::getOpcodeStr(d.Opcode).str() + " " + p->second.index +
                ")");
  }

  // a < b med C++20-omskrivning ((a <=> b) < 0) på strängar och vyer: tecknet
  // av pork_s_compare. Operanderna är strängar, vyer eller literaler.
  std::optional<Text> seqRelational(const CXXRewrittenBinaryOperator& rw) {
    CXXRewrittenBinaryOperator::DecomposedForm d = rw.getDecomposedForm();
    if (!BinaryOperator::isRelationalOp(d.Opcode)) return std::nullopt;
    auto kind = [](const Expr* e) {
      QualType t = e->getType().getNonReferenceType();
      if (stringSpec(t) != nullptr) return 1;
      if (viewSpec(t) != nullptr) return 2;
      if (isa<StringLiteral>(e->IgnoreParenImpCasts())) return 3;
      return 0;
    };
    int l = kind(d.LHS), r = kind(d.RHS);
    if (l == 0 || r == 0 || (l == 3 && r == 3)) return std::nullopt;
    const Expr* str = l == 1 ? d.LHS : r == 1 ? d.RHS : nullptr;
    const Expr* view = l == 2 ? d.LHS : r == 2 ? d.RHS : nullptr;
    const ClassTemplateSpecializationDecl* spec = str != nullptr ? stringSpec(str->getType()) : nullptr;
    QualType viewType = view != nullptr ? view->getType().getNonReferenceType().getUnqualifiedType() : QualType();
    std::string k = std::to_string(++loops_);
    std::string a = "pork_oa" + k, b = "pork_ob" + k;
    auto da = seqDecl(d.LHS, spec, viewType, a);
    if (!da) return da;
    auto db = seqDecl(d.RHS, spec, viewType, b);
    if (!db) return db;
    needStringHelpers();
    return Text("({ " + *da + *db + "(pork_s_compare(" + a + ".data, " + a + ".size, " + b + ".data, " + b +
                ".size) " + BinaryOperator::getOpcodeStr(d.Opcode).str() + " 0); })");
  }

  // std::visit(f, v) -> (v.index == 0 ? f0(..., v.u.a0) : f1(..., v.u.a1)).
  Text visit(const CallExpr& c) {
    if (c.getNumArgs() != 2) return fail("std::visit with more than one variant");
    const Expr* visitor = c.getArg(0)->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(visitor)) visitor = m->getSubExpr()->IgnoreImplicit();
    const LambdaExpr* le = dyn_cast<LambdaExpr>(visitor);
    const VarDecl* var = nullptr;
    if (le == nullptr) {
      const auto* dr = dyn_cast<DeclRefExpr>(visitor->IgnoreParenImpCasts());
      var = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      if (var == nullptr || !lambdaVars_.contains(var)) return fail("std::visit needs a lambda");
      le = lambdaVars_.at(var);
    }
    const Expr* object = c.getArg(1);
    const auto* spec = variantSpec(object->getType());
    if (spec == nullptr) return fail("std::visit over a non-variant");
    if (!isPath(object)) return fail("std::visit over a temporary");
    TRY(v, expr(object));
    std::vector<QualType> alts = variantAlternatives(*spec);
    std::string out;
    for (std::size_t k = alts.size(); k-- > 0;) {
      const CXXMethodDecl* op = callOperatorFor(*le, alts[k]);
      if (op == nullptr) return fail("no lambda call operator for " + alts[k].getAsString());
      std::string slot = v + ".u.a" + std::to_string(k);
      // Som parametern i lambdaFunction (SLV-59: också const T& med en sträng).
      std::string arg = viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + slot : slot;
      TRY(call, lambdaCall(*op, *le, var, {arg}));
      out = out.empty() ? call : "(" + v + ".index == " + std::to_string(k) + "ul ? " + call + " : " + out + ")";
    }
    return out;
  }

  Text zero(QualType t) {
    TRY(ct, cType(t));
    bool compound = t.getCanonicalType()->getAsCXXRecordDecl() != nullptr || t->isArrayType();
    return compound ? "(" + ct + "){0}" : "((" + ct + ")0)";
  }

  // Antaganden om godtyckliga indata: flyttal ändliga, enums inom sitt intervall.
  std::string assumeValid(QualType t, const std::string& path) {
    t = t.getCanonicalType();
    if (isOrdering(t)) return "  __CPROVER_assume(" + path + " >= -1 && " + path + " <= 1);\n";
    if (const auto* at = ownedArray(t)) {
      std::string k = "pork_k" + std::to_string(++loops_);
      std::string inner = assumeValid(at->getElementType(), path + ".v[" + k + "]");
      if (inner.empty()) return "";
      std::string n = llvm::toString(at->getSize(), 10, false) + "ul";
      return "  for (unsigned long " + k + " = 0; " + k + " < " + n + "; ++" + k + ") {\n" + inner + "  }\n";
    }
    if (const auto* bt = t->getAs<BuiltinType>()) {
      // SLV-64: en bool i indata är 0 eller 1 (en annan representation är UB
      // att skapa); testramens godtyckliga struct ger annars fältet andra bitar.
      if (bt->getKind() == BuiltinType::Bool) return "  __CPROVER_assume(" + path + " == 0 || " + path + " == 1);\n";
      const char* sfx = bt->getKind() == BuiltinType::Float    ? "f"
                        : bt->getKind() == BuiltinType::Double ? "d"
                        : bt->getKind() == BuiltinType::LongDouble ? "ld"
                                                                    : nullptr;
      if (sfx == nullptr) return "";
      return std::string("  __CPROVER_assume(!__CPROVER_isnan") + sfx + "(" + path +
             ") && !__CPROVER_isinf" + sfx + "(" + path + "));\n";
    }
    const TagDecl* tag = t->getAsTagDecl();
    // En enum kan ha andra värden än de uppräknade (`static_cast<E>(7)`), också
    // från Silver-funktioner: med fast typ alla värden av den underliggande
    // typen, annars intervallet ([dcl.enum]/8).
    if (const auto* ed = dyn_cast_or_null<EnumDecl>(tag)) {
      const EnumDecl* def = ed->getDefinition();
      if (def == nullptr || def->isFixed()) return "";
      auto range = enumRange(*def);
      if (!range) return "";
      return "  __CPROVER_assume((long long)" + path + " >= " + std::to_string(range->first) + "LL && (long long)" +
             path + " < " + std::to_string(range->second) + "LL);\n";
    }
    if (const auto* spec = optionalSpec(dyn_cast_or_null<CXXRecordDecl>(tag)))
      return assumeValid(optionalValue(*spec), path + ".v");
    if (const auto* spec = assocSpec(t)) return assocValid(*spec, path);
    if (const auto* spec = uniqueSpec(t)) {
      std::string inner = assumeValid(spec->getTemplateArgs()[0].getAsType(), path + ".v");
      if (inner.empty()) return "";
      return "  if (" + path + ".has) {\n" + inner + "  }\n";
    }
    if (const auto* spec = tupleSpec(dyn_cast_or_null<CXXRecordDecl>(tag))) {
      std::string out;
      std::vector<QualType> els = tupleElements(*spec);
      for (std::size_t i = 0; i < els.size(); ++i) out += assumeValid(els[i], path + "." + tupleField(*spec, i));
      return out;
    }
    if (const auto* spec = variantSpec(dyn_cast_or_null<CXXRecordDecl>(tag))) {
      std::vector<QualType> alts = variantAlternatives(*spec);
      std::string out = "  __CPROVER_assume(" + path + ".index < " + std::to_string(alts.size()) + "ul);\n";
      for (std::size_t k = 0; k < alts.size(); ++k) {
        std::string inner = assumeValid(alts[k], path + ".u.a" + std::to_string(k));
        if (!inner.empty()) out += "  if (" + path + ".index == " + std::to_string(k) + "ul) {\n" + inner + "  }\n";
      }
      return out;
    }
    if (pathDecl(t) != nullptr) return "  __CPROVER_assume(" + path + ".size <= " + inputBound() + ");\n";
    if (const auto* spec = sequenceSpec(dyn_cast_or_null<CXXRecordDecl>(tag)); spec != nullptr && modelBVector(*spec)) {
      // SLV-130: size <= the bound in model A; in model B any size, the data
      // an object of its own. The elements need no assumption.
      auto et = cType(optionalValue(*spec));
      if (!et) return "";  // the error is in out_ already (fail)
      needModelB();
      inputBound(true);
      return "  PORK_VB_INPUT(" + path + ", " + *et + ");\n";
    }
    if (const auto* spec = sequenceSpec(dyn_cast_or_null<CXXRecordDecl>(tag))) {
      std::string k = "pork_k" + std::to_string(++loops_);
      std::string inner = assumeValid(optionalValue(*spec), path + ".data[" + k + "]");
      std::string out = "  __CPROVER_assume(" + path + ".size <= " + inputBound() + ");\n";
      if (!inner.empty())
        out += "  for (unsigned long " + k + " = 0; " + k + " < " + bound() + "; ++" + k + ") {\n" + inner + "  }\n";
      return out;
    }
    std::string out;
    if (const auto* rd = dyn_cast_or_null<CXXRecordDecl>(tag); rd != nullptr && rd->getDefinition())
      for (const FieldDecl* f : allFields(*rd->getDefinition())) {
        if (reads_ != nullptr && !reads_->contains(f)) continue;  // läses inte
        std::string field = path + "." + f->getNameAsString();
        if (const auto* ref = f->getType()->getAs<LValueReferenceType>()) {
          // Kontextreferens: ett eget objekt med godtyckligt innehåll. Stone
          // garanterar att det inte är samma som något annat argument.
          const CXXRecordDecl* target = ref->getPointeeType()->getAsCXXRecordDecl();
          if (target != nullptr && target->hasDefinition() && target->getDefinition()->isPolymorphic()) continue;
          QualType pt = ref->getPointeeType().getUnqualifiedType();
          auto ct = cType(pt);
          if (!ct) continue;  // felet står redan i out_ via fail
          std::string obj = "pork_r" + std::to_string(++loops_);
          out += "  " + *ct + " " + obj + " = " + nondet(*ct) + ";\n" + assumeValid(pt, obj) + "  " + field + " = &" + obj +
                 ";\n";
          continue;
        }
        if (owning_.owning(f)) {
          std::string inner = assumeValid(f->getType()->getPointeeType(), field + ".v");
          if (!inner.empty()) out += "  if (" + field + ".has) {\n" + inner + "  }\n";
          continue;
        }
        out += assumeValid(f->getType(), field);
      }
    return out;
  }

  // --- Litteraler -----------------------------------------------------------

  Text intLiteral(const llvm::APSInt& v, QualType t) {
    t = t.getCanonicalType();
    if (const auto* ed = dyn_cast_or_null<EnumDecl>(t->getAsTagDecl())) t = ed->getIntegerType();
    const auto* bt = t->getAs<BuiltinType>();
    if (bt == nullptr) return fail("integer constant of type " + t.getAsString());
    if (bt->getKind() == BuiltinType::Bool) return std::string(v.getBoolValue() ? "1" : "0");
    std::string digits;
    if (v.isSigned() && v.isMinSignedValue() && v.getBitWidth() > 1) {
      llvm::APSInt one(llvm::APInt(v.getBitWidth(), 1), false);
      digits = "(" + llvm::toString(v + one, 10) + " - 1";  // INT_MIN går inte att skriva direkt
    } else {
      digits = llvm::toString(v, 10);
      if (digits.front() == '-') digits = "(" + digits;
    }
    bool paren = digits.front() == '(';
    const char* suffix = nullptr;
    switch (bt->getKind()) {
      case BuiltinType::Int: suffix = ""; break;
      case BuiltinType::UInt: suffix = "u"; break;
      case BuiltinType::Long: suffix = "l"; break;
      case BuiltinType::ULong: suffix = "ul"; break;
      case BuiltinType::LongLong: suffix = "ll"; break;
      case BuiltinType::ULongLong: suffix = "ull"; break;
      default: break;
    }
    if (suffix != nullptr) return digits + suffix + (paren ? ")" : "");
    TRY(ct, cType(t));
    return "((" + ct + ")" + digits + (paren ? ")" : "") + ")";
  }

  Text floatLiteral(const llvm::APFloat& v, QualType t) {
    const auto* bt = t.getCanonicalType()->getAs<BuiltinType>();
    if (bt == nullptr) return fail("floating constant of type " + t.getAsString());
    char buf[64];
    const char* suffix = "";
    if (bt->getKind() == BuiltinType::Float) {
      std::snprintf(buf, sizeof buf, "%.9g", static_cast<double>(v.convertToFloat()));
      suffix = "f";
    } else if (bt->getKind() == BuiltinType::Double) {
      std::snprintf(buf, sizeof buf, "%.17g", v.convertToDouble());
    } else {
      return fail("floating constant of type " + t.getAsString());
    }
    std::string s = buf;
    if (s.find_first_of("ni") != std::string::npos) return fail("non-finite constant");
    if (s.find_first_of(".e") == std::string::npos) s += ".0";
    s += suffix;
    return s.front() == '-' ? "(" + s + ")" : s;
  }

  Text constant(const APValue& v, QualType t) {
    if (v.isInt()) return intLiteral(v.getInt(), t);
    if (v.isFloat()) return floatLiteral(v.getFloat(), t);
    // SLV-44: en konstant tabell (STN-75), också av structar.
    if (v.isArray()) {
      const ConstantArrayType* at = ctx_.getAsConstantArrayType(t);
      if (at == nullptr) return fail("constant of type " + t.getAsString() + " is not supported");
      TRY(ct, cType(t));
      std::string parts;
      for (unsigned k = 0; k < v.getArraySize(); ++k) {
        const APValue& el = k < v.getArrayInitializedElts() ? v.getArrayInitializedElt(k) : v.getArrayFiller();
        TRY(x, constant(el, at->getElementType()));
        parts += (parts.empty() ? "" : ", ") + x;
      }
      return "(" + ct + "){{" + parts + "}}";
    }
    if (v.isStruct() && isOrdering(t)) {  // std::strong_ordering::less m.fl. (SLV-60)
      if (v.getStructNumFields() != 1 || !v.getStructField(0).isInt())
        return fail("constant of type " + t.getAsString() + " is not supported");
      return "((signed char)" + llvm::toString(v.getStructField(0).getInt(), 10) + ")";
    }
    if (v.isStruct() && stdArraySpec(t) != nullptr) {
      const ConstantArrayType* at = ownedArray(t);
      if (at == nullptr || v.getStructNumFields() != 1) return fail("constant of type " + t.getAsString() + " is not supported");
      return constant(v.getStructField(0), QualType(at, 0));
    }
    if (v.isStruct()) {
      const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
      if (rd == nullptr || !rd->hasDefinition() || v.getStructNumBases() != 0 || sm_.isInSystemHeader(rd->getLocation()))
        return fail("constant of type " + t.getAsString() + " is not supported");
      TRY(ct, cType(t));
      std::string parts;
      unsigned k = 0;
      for (const FieldDecl* f : rd->getDefinition()->fields()) {
        if (f->isUnnamedBitField()) {  // SLV-87: finns inte i C-structen
          ++k;
          continue;
        }
        TRY(x, constant(v.getStructField(k++), f->getType()));
        parts += (parts.empty() ? "" : ", ") + x;
      }
      return "(" + ct + "){" + parts + "}";
    }
    return fail("constant of type " + t.getAsString() + " is not supported");
  }

  // --- Uttryck --------------------------------------------------------------

  std::string varName(const VarDecl& vd, unsigned index = 0) {
    std::string n = vd.getNameAsString();
    if (n.empty()) n = "pork_p" + std::to_string(index);
    // SLV-107: ett utvidgat parameterpaket (`T... t`) ger flera parametrar
    // med samma namn; i C får de sitt index.
    if (const auto* pv = dyn_cast<ParmVarDecl>(&vd); pv != nullptr && !n.starts_with("pork_p"))
      if (const auto* fd = dyn_cast_or_null<FunctionDecl>(pv->getDeclContext()))
        for (const ParmVarDecl* other : fd->parameters())
          if (other != pv && other->getName() == pv->getName())
            return n + "_pork" + std::to_string(pv->getFunctionScopeIndex());
    return n;
  }

  std::string selfValue() const { return selfIsPointer() ? "(*self)" : "self"; }
  std::string selfPointer() const { return selfIsPointer() ? "self" : "&self"; }

  static bool isThis(const Expr* e) {
    e = strip(e);
    if (isa<CXXThisExpr>(e)) return true;
    const auto* u = dyn_cast<UnaryOperator>(e);
    return u != nullptr && u->getOpcode() == UO_Deref && isa<CXXThisExpr>(strip(u->getSubExpr()));
  }

  Text expr(const Expr* e) {
    // STN-20, andra stycket: en `++`, `--`, `=` eller `op=` inne i ett uttryck
    // får en markör. Översättningen får inte skriva den två gånger (en
    // kontroll och en åtkomst med samma text): då ändras variabeln två
    // gånger. run() kräver att varje markör står exakt en gång.
    if (e != nullptr && inputExpr(e)) return fail("input from a stream is not translated yet (STN-171)");
    if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->isIncrementDecrementOp() && !atStatementLevel(e))
      return markedSideEffect(e);
    if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->isAssignmentOp() && !atStatementLevel(e))
      return markedSideEffect(e);
    return unmarkedExpr(e);
  }

  Text markedSideEffect(const Expr* e) {
    TRY(t, unmarkedExpr(e));
    std::string m = "/*pork_se" + std::to_string(++sideEffectMarks_) + "*/";
    issuedMarks_.push_back(m);
    return "(" + m + t + ")";
  }

  // Står e som en egen sats (värdet används inte): `i++;`, steget i for,
  // en grens enda sats. Inte i en initierare, ett returvärde eller ett villkor.
  bool atStatementLevel(const Expr* e) const {
    const Stmt* at = e;
    for (;;) {
      DynTypedNodeList ps = ctx_.getParentMapContext().getParents(*at);
      if (ps.empty()) return false;
      const Stmt* up = ps[0].get<Stmt>();
      if (up == nullptr) return false;  // en initierare (VarDecl)
      if (isa<ParenExpr, FullExpr>(up)) {
        at = up;
        continue;
      }
      if (const auto* c = dyn_cast<CStyleCastExpr>(up); c != nullptr && c->getCastKind() == CK_ToVoid) {
        at = up;
        continue;
      }
      if (isa<CompoundStmt, CaseStmt, DefaultStmt, LabelStmt>(up)) return true;
      if (const auto* f = dyn_cast<ForStmt>(up)) return f->getInc() == at || f->getBody() == at;
      if (const auto* i = dyn_cast<IfStmt>(up)) return i->getThen() == at || i->getElse() == at;
      if (const auto* w = dyn_cast<WhileStmt>(up)) return w->getBody() == at;
      if (const auto* d = dyn_cast<DoStmt>(up)) return d->getBody() == at;
      if (const auto* b = dyn_cast<BinaryOperator>(up); b != nullptr && b->getOpcode() == BO_Comma) {
        at = up;  // en kommakedja på satsnivå (STN-18)
        continue;
      }
      return false;
    }
  }

  // SLV-108: ett värde som kastas (en sats som bara är ett uttryck, (void)x,
  // vänsterledet i a, b, argumenten i en utskrift). Frama-C tar bort ett
  // uttryck utan sidoeffekt innan Eva ser det (`(void)(w * h);` blir en tom
  // sats), och då larmar Eva inte för spill eller division med noll i det. En
  // lokal med uttrycket som initierare står kvar, och cbmc och ESBMC bevisar
  // samma sak i den. Tilldelningar, ++/-- och void står kvar ändå; en array
  // kan inte initiera en lokal. Ett anrop står kvar: i C är det ett anrop
  // (egen funktion, kontrakt) eller en std-modell vars kontroller är anrop
  // (`__CPROVER_assert` blir `pork_eva_check` för Eva) och vars ändringar är
  // sidoeffekter; i C är modellen ibland void (`s += "x"`, `ranges::sort`),
  // som inte kan initiera en lokal. Ett bitfält får inte stå i __typeof__: + 0 befordrar det till int,
  // som inte kan spilla.
  static bool keepsItself(const Expr* e) {
    if (e->getType()->isVoidType() || e->getType()->isArrayType()) return true;
    const Expr* x = e->IgnoreParens();
    if (const auto* fe = dyn_cast<FullExpr>(x)) x = fe->getSubExpr()->IgnoreParens();
    if (const auto* b = dyn_cast<BinaryOperator>(x)) return b->isAssignmentOp();
    if (const auto* u = dyn_cast<UnaryOperator>(x)) return u->isIncrementDecrementOp();
    if (isa<CallExpr>(x)) return true;
    return false;
  }

  std::string discarded(const Expr* e, const std::string& t) {
    if (keepsItself(e)) return "((void)(" + t + "))";
    std::string d = "pork_dv" + std::to_string(++loops_);
    std::string type = e->refersToBitField() ? "__typeof__((" + t + ") + 0)" : "__typeof__((" + t + "))";
    return "({ " + type + " " + d + " = (" + t + "); (void)" + d + "; })";
  }

  Text unmarkedExpr(const Expr* e) {
    if (!caught_.empty())
      if (std::optional<Text> t = caughtObject(e)) return *t;
    // vector<bool>: proxyn är elementet (se VectorBool.hpp).
    if (const Expr* el = bitRead(e)) return expr(el);
    if (auto [el, x] = bitWrite(e); el != nullptr) {
      TRY(l, expr(el));
      TRY(r, expr(x));
      return "(" + l + " = " + r + ")";
    }
    if (const auto* rw = dyn_cast<CXXRewrittenBinaryOperator>(e)) {
      if (auto r = iterRelational(*rw)) return *r;  // SLV-48
      if (auto r = seqRelational(*rw)) return *r;
      if (auto r = arrayRelational(*rw)) return *r;
      if (auto r = tupleRelational(*rw)) return *r;
      return expr(rw->getSemanticForm());  // a != b -> !(a == b)
    }  // a != b -> !(a == b)
    if (const auto* p = dyn_cast<ParenExpr>(e)) {
      TRY(x, expr(p->getSubExpr()));
      return "(" + x + ")";
    }
    if (const auto* d = dyn_cast<CXXDeleteExpr>(e)) {  // SLV-75: delete f (T utan egen destruktor)
      const FieldDecl* f = owningField(d->getArgument());
      if (f == nullptr || d->isArrayForm()) return fail("delete-expression");
      TRY(x, expr(d->getArgument()));
      TRY(destroy, ownedDestruction(f->getType()->getPointeeType().getUnqualifiedType(), x));  // SLV-77
      return "(" + (destroy.empty() ? "" : destroy + ", ") + x + ".has = 0, (void)0)";
    }
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) return expr(w->getSubExpr());
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return expr(m->getSubExpr());
    if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) return expr(b->getSubExpr());
    if (const auto* s = dyn_cast<SubstNonTypeTemplateParmExpr>(e)) return expr(s->getReplacement());
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(e)) return expr(d->getExpr());
    if (const auto* d = dyn_cast<CXXDefaultInitExpr>(e)) return expr(d->getExpr());
    if (const auto* c = dyn_cast<ConstantExpr>(e)) {
      if (c->hasAPValueResult()) return constant(c->getAPValueResult(), c->getType());
      return expr(c->getSubExpr());
    }
    if (const auto* c = dyn_cast<CastExpr>(e)) return castExpr(*c);
    if (const auto* u = dyn_cast<UnaryExprOrTypeTraitExpr>(e)) {  // sizeof/alignof: värdet (Stone kräver konstant)
      std::optional<llvm::APSInt> v = u->getIntegerConstantExpr(ctx_);
      if (!v) return fail("sizeof/alignof that is not a constant");
      return intLiteral(*v, u->getType());
    }
    if (const auto* i = dyn_cast<IntegerLiteral>(e)) return intLiteral(llvm::APSInt(i->getValue(), i->getType()->isUnsignedIntegerType()), i->getType());
    if (const auto* f = dyn_cast<FloatingLiteral>(e)) return floatLiteral(f->getValue(), f->getType());
    if (const auto* b = dyn_cast<CXXBoolLiteralExpr>(e)) return std::string(b->getValue() ? "1" : "0");
    if (isa<CXXNullPtrLiteralExpr>(e)) return std::string("0");
    if (const auto* c = dyn_cast<CharacterLiteral>(e)) return std::to_string(c->getValue());
    if (const auto* d = dyn_cast<DeclRefExpr>(e)) return declRef(*d);
    if (const auto* m = dyn_cast<MemberExpr>(e)) return member(*m);
    if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) return subscript(*a);
    if (const auto* u = dyn_cast<UnaryOperator>(e)) return unary(*u);
    if (const auto* b = dyn_cast<BinaryOperator>(e)) {
      if (b->getOpcode() == BO_Cmp && isOrdering(b->getType()) && b->getLHS()->getType()->isIntegralOrEnumerationType() &&
          b->getRHS()->getType()->isIntegralOrEnumerationType()) {  // SLV-60
        TRY(ct, cType(b->getLHS()->getType()));
        TRY(x, expr(b->getLHS()));
        TRY(y, expr(b->getRHS()));
        std::string k = std::to_string(++loops_);
        std::string l = "pork_ql" + k, r = "pork_qr" + k;
        return "({ " + ct + " " + l + " = " + x + "; " + ct + " " + r + " = " + y + "; (signed char)(" + l + " < " + r +
               " ? -1 : " + l + " > " + r + " ? 1 : 0); })";
      }
      if (b->getOpcode() == BO_Cmp || b->isPtrMemOp())
        return fail(std::string("operator ") + b->getOpcodeStr().str());
      // Stone godtar att en pekare (lånevärde) flyttas; i C är get_if-pekaren
      // bunden till sin dolda lokal, så det översätts inte (än).
      if (b->isAssignmentOp() && b->getLHS()->getType()->isPointerType() &&
          !(b->getOpcode() == BO_Assign && owningField(b->getLHS()) != nullptr)) {  // SLV-75 nedan
        const auto* dr = dyn_cast<DeclRefExpr>(strip(b->getLHS()));
        const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
        if (vd == nullptr || !observing_.contains(vd)) return fail("assignment to a pointer");
      }
      // SLV-75: ett ägande fält jämfört med null, eller tilldelat.
      if (b->isEqualityOp() && (owningField(b->getLHS()) != nullptr || owningField(b->getRHS()) != nullptr)) {
        const Expr* f = owningField(b->getLHS()) != nullptr ? b->getLHS() : b->getRHS();
        const Expr* other = f == b->getLHS() ? b->getRHS() : b->getLHS();
        if (other->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull) == Expr::NPCK_NotNull)
          return fail("comparison of an owning field with a pointer");
        TRY(x, expr(f));
        return std::string(b->getOpcode() == BO_EQ ? "!" : "") + "(" + x + ").has";
      }
      if (b->getOpcode() == BO_Assign) {
        if (const FieldDecl* f = owningField(b->getLHS())) {
          TRY(l, expr(b->getLHS()));
          TRY(r, ownedValue(*f, b->getRHS()));
          return "(" + l + " = " + r + ")";
        }
      }
      // SLV-117: a pointer member against null.
      if (b->isEqualityOp() && (unusedPointerRead(b->getLHS()) != nullptr || unusedPointerRead(b->getRHS()) != nullptr)) {
        const Expr* f = unusedPointerRead(b->getLHS()) != nullptr ? b->getLHS() : b->getRHS();
        const Expr* other = f == b->getLHS() ? b->getRHS() : b->getLHS();
        if (!nullConstant(other)) return unusedPointerUse(*unusedPointerRead(f));
        TRY(id, unusedPointerId(f));
        return "(" + id + (b->getOpcode() == BO_EQ ? " == 0)" : " != 0)");
      }
      if (b->isEqualityOp())  // from_chars_result::ptr against S.data() + k
        if (auto r = fromCharsPtrCompare(*b)) return *r;
      // SLV-50: bara jämförelse med null; två objekt är aldrig samma i beviset.
      if (b->isEqualityOp() && b->getLHS()->getType()->isPointerType() &&
          b->getLHS()->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull) == Expr::NPCK_NotNull &&
          b->getRHS()->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull) == Expr::NPCK_NotNull)
        return fail("pointer comparison");
      TRY(l, compared(*b, b->getLHS()));
      TRY(r, compared(*b, b->getRHS()));
      // [expr.ass]/1: the right operand of every assignment is sequenced
      // before the left; C leaves them unsequenced. When the right side may
      // change something (`v[1] = clear_and_seven(v)`), it runs first, into a
      // local, and the left side's address and checks come after.
      if (b->isAssignmentOp() && !effectFree(b->getRHS())) {
        TRY(rt, cType(b->getRHS()->getType()));
        std::string k = "pork_ar" + std::to_string(++loops_);
        std::string done = "(" + l + " " + b->getOpcodeStr().str() + " " + k + ")";
        if (const auto* ca = dyn_cast<CompoundAssignOperator>(b))
          if (auto narrowed = narrowCompound(*ca, l, k)) {
            if (!*narrowed) return *narrowed;
            done = **narrowed;
          }
        return "({ " + rt + " " + k + " = " + r + "; " + done + "; })";
      }
      if (auto shifted = signedShiftLeft(*b, l, r)) return *shifted;
      if (const auto* ca = dyn_cast<CompoundAssignOperator>(b))
        if (auto narrowed = narrowCompound(*ca, l, r)) return *narrowed;
      if (b->getOpcode() == BO_Comma) return "(" + discarded(b->getLHS(), l) + ", " + r + ")";  // SLV-108
      return "(" + l + " " + b->getOpcodeStr().str() + " " + r + ")";
    }
    if (const auto* c = dyn_cast<ConditionalOperator>(e)) {
      TRY(k, expr(c->getCond()));
      TRY(a, expr(c->getTrueExpr()));
      TRY(b, expr(c->getFalseExpr()));
      return "(" + k + " ? " + a + " : " + b + ")";
    }
    if (isa<CallExpr>(e)) return call(*llvm::cast<CallExpr>(e));
    if (const auto* c = dyn_cast<CXXConstructExpr>(e)) return construct(*c);
    if (const auto* i = dyn_cast<InitListExpr>(e)) return initList(*i);
    if (const auto* pl = dyn_cast<CXXParenListInitExpr>(e)) return parenListInit(*pl);
    if (isa<ImplicitValueInitExpr>(e)) return zero(e->getType());
    // SLV-107: `int()`, `T()` för en skalär: värdeinitiering, alltså noll.
    if (isa<CXXScalarValueInitExpr>(e)) return zero(e->getType());
    if (isa<UnaryExprOrTypeTraitExpr>(e)) {
      Expr::EvalResult r;
      if (e->EvaluateAsInt(r, ctx_)) return intLiteral(r.Val.getInt(), e->getType());
    }
    return fail("expression " + quotedSource(e->getSourceRange()) + " at " + where(e->getBeginLoc()) +
                " is not supported (" + e->getStmtClassName() + ")");
  }

  Text castExpr(const CastExpr& c) {
    const Expr* sub = c.getSubExpr();
    switch (c.getCastKind()) {
      case CK_LValueToRValue:
      case CK_NoOp:
      case CK_ConstructorConversion:
      case CK_UserDefinedConversion:  // anropet (konstruktor/konverteringsfunktion) ligger under
        return expr(sub);
      case CK_IntegralCast:
        if (const auto* ed = unfixedEnum(c.getType()); ed != nullptr && !constantInEnum(*sub, *ed)) {
          TRY(x, expr(sub));
          return intToEnum(sub->getType(), c.getType(), *ed, x);
        }
        if (options_.strict && !fits(sub->getType(), c.getType()) && !constantFits(*sub, c.getType())) {
          TRY(x, expr(sub));
          return intToInt(sub->getType(), c.getType(), x);
        }
        // SLV-121: an implicit conversion is checked in every Silver run; an
        // explicit one (static_cast, also the implicit node clang
        // puts inside it) only with --silver-strict. So is a constant that
        // does not fit: `unsigned all = -1;` means that, whatever the input.
        if (const auto* ic = dyn_cast<ImplicitCastExpr>(&c);
            ic != nullptr && !ic->isPartOfExplicitCast() && !sub->isIntegerConstantExpr(ctx_) &&
            !fits(sub->getType(), c.getType()) && !indexCheckedBySize(*ic)) {
          TRY(x, expr(sub));
          return implicitIntToInt(sub->getType(), c.getType(), x);
        }
        [[fallthrough]];
      case CK_FloatingCast:
        if (c.getCastKind() == CK_FloatingCast && ctx_.getFloatingTypeOrder(c.getType(), sub->getType()) < 0) {
          TRY(x, expr(sub));
          return narrowFloat(sub->getType(), c.getType(), x);
        }
        [[fallthrough]];
      case CK_IntegralToFloating:
      case CK_IntegralToBoolean:
      case CK_FloatingToBoolean: {
        TRY(t, cType(c.getType()));
        TRY(x, expr(sub));
        return "((" + t + ")" + x + ")";
      }
      case CK_PointerToBoolean: {
        if (unusedPointerRead(sub) != nullptr) {
          TRY(id, unusedPointerId(sub));
          return "(" + id + " != 0)";
        }
        TRY(x, expr(sub));
        if (owningField(sub) != nullptr) return "(" + x + ").has";
        return "(" + x + " != 0)";
      }
      case CK_NullToPointer:
        return std::string("0");
      case CK_ToVoid: {
        TRY(x, expr(sub));
        return discarded(sub, x);
      }
      case CK_FloatingToIntegral: {
        TRY(x, expr(sub));
        return floatToInt(sub->getType(), c.getType(), x);
      }
      case CK_DerivedToBase:
      case CK_UncheckedDerivedToBase:
        return baseCopy(c, *sub);
      default:
        return fail(std::string("cast ") + c.getCastKindName() + " is not supported");
    }
  }

  // SLV-46: en härledd klass som const-bas (`const Base&`-argument, objektet i
  // en const-metod, slicing `Base b = d;`) är en kopia av basdelen, fält för
  // fält ur den platta structen (allFields): `const T&` är redan ett värde i C.
  // En icke-const bas skulle vara en pekare in i den härledda structen, en
  // konvertering mellan olika structtyper som inte är exakt C (SLV-2).
  Text baseCopy(const CastExpr& c, const Expr& sub, bool constTarget = false) {
    const CXXRecordDecl* base = c.getType()->getAsCXXRecordDecl();
    if (base == nullptr || !base->hasDefinition()) return fail("conversion to an incomplete base class");
    if (c.isGLValue() && !c.getType().isConstQualified() && !constTarget)
      return fail("conversion to the non-const base class " + recordName(*base) + " (not translated yet)");
    TRY(bt, cType(c.getType().getUnqualifiedType()));
    TRY(dt, cType(sub.getType().getUnqualifiedType()));
    TRY(x, expr(&sub));
    std::vector<const FieldDecl*> fields = allFields(*base->getDefinition());
    if (fields.empty()) return "(" + discarded(&sub, x) + ", (" + bt + "){0})";
    std::string t = "pork_db" + std::to_string(++loops_), init;
    for (const FieldDecl* f : fields) {
      if (!init.empty()) init += ", ";
      init += "." + f->getNameAsString() + " = " + t + "." + f->getNameAsString();
    }
    return "({ " + dt + " " + t + " = " + x + "; (" + bt + "){" + init + "}; })";
  }

  // Heltalskonstant (t.ex. 1 i `x - 1` med unsigned long x) vars värde ryms i
  // `to`: ingen kontroll behövs.
  bool constantFits(const Expr& e, QualType to) const {
    std::optional<llvm::APSInt> v = e.getIntegerConstantExpr(ctx_);
    if (!v) return false;
    unsigned bits = ctx_.getIntWidth(to);
    bool targetSigned = to->isSignedIntegerOrEnumerationType();
    llvm::APSInt lo = llvm::APSInt::getMinValue(bits, !targetSigned), hi = llvm::APSInt::getMaxValue(bits, !targetSigned);
    return llvm::APSInt::compareValues(*v, lo) >= 0 && llvm::APSInt::compareValues(*v, hi) <= 0;
  }

  // En enum utan fast underliggande typ: bara värdena i dess intervall finns
  // (det minsta bitfältet som rymmer alla uppräknade värden). Att konvertera
  // ett annat värde till den är odefinierat ([expr.static.cast]).
  static const EnumDecl* unfixedEnum(QualType t) {
    const auto* et = t.getCanonicalType()->getAs<EnumType>();
    const EnumDecl* ed = et != nullptr ? et->getDecl()->getDefinition() : nullptr;
    return ed != nullptr && !ed->isFixed() ? ed : nullptr;
  }

  // Intervallet [lo, hi) för en enum utan fast typ ([dcl.enum]/8), som clangs
  // EnumDecl::getValueRange men i long long. nullopt om gränserna inte ryms.
  static std::optional<std::pair<long long, long long>> enumRange(const EnumDecl& ed) {
    unsigned neg = ed.getNumNegativeBits(), pos = ed.getNumPositiveBits();
    unsigned exp = neg != 0 ? std::max(neg, pos + 1) - 1 : pos;
    if (exp > 62) return std::nullopt;
    long long hi = 1LL << exp;
    return std::pair{neg != 0 ? -hi : 0LL, hi};
  }

  bool constantInEnum(const Expr& e, const EnumDecl& ed) const {
    std::optional<llvm::APSInt> v = e.getIntegerConstantExpr(ctx_);
    auto range = enumRange(ed);
    if (!v || !range) return false;
    if (v->isSigned() ? v->getSignificantBits() > 64 : v->getActiveBits() > 63) return false;
    return v->getExtValue() >= range->first && v->getExtValue() < range->second;
  }

  Text intToEnum(QualType from, QualType to, const EnumDecl& ed, const std::string& x) {
    TRY(f, cType(from));
    TRY(t, cType(to));
    auto range = enumRange(ed);
    if (!range) return fail("conversion to an enum whose values do not fit in long long");
    std::string cond = "(long long)pork_cv >= " + std::to_string(range->first) + "LL && (long long)pork_cv < " +
                       std::to_string(range->second) + "LL";
    if (!from->isSignedIntegerOrEnumerationType())  // stora unsigned-värden blir negativa i long long
      cond = "(unsigned long long)pork_cv < 9223372036854775808ULL && " + cond;
    return checkedConversion(f, t, x, cond, "conversion to enum out of range");
  }

  // Ryms alla värden av heltalstypen `from` i `to`?
  bool fits(QualType from, QualType to) const {
    unsigned fb = ctx_.getIntWidth(from), tb = ctx_.getIntWidth(to);
    bool fs = from->isSignedIntegerOrEnumerationType(), ts = to->isSignedIntegerOrEnumerationType();
    if (fs == ts) return fb <= tb;
    if (!fs) return fb < tb;  // unsigned -> signed: måste vara strikt bredare
    return false;             // signed -> unsigned: negativa värden ryms aldrig
  }

  // Kontrollerad konvertering av x till `to`: ett GNU statement expression vid
  // användningen, så att assertionen får källraden (#line), inte en hjälpfunktions.
  // `cond` är villkoret över pork_cv, värdet av x i typen `f`.
  Text checkedConversion(const std::string& f, const std::string& t, const std::string& x,
                         const std::string& cond, const char* message) {
    return "({ " + f + " pork_cv = " + x + "; __CPROVER_assert(" + cond + ", \"" + message +
           "\"); (" + t + ")pork_cv; })";
  }

  // SLV-115: an operand of a relational comparison that the usual arithmetic
  // conversions turn from signed into unsigned (`u < i`, `k < v.size()` with an
  // int k). Defined in C++, but a negative value compares as a large unsigned
  // one, so `-1 < 1u` is false. Equality is left alone (`x == -1` names the
  // maximum value on purpose). It comes before the general check of implicit
  // conversions (SLV-121), which would otherwise give a less precise finding.
  Text compared(const BinaryOperator& b, const Expr* operand) {
    const auto* ic = dyn_cast<ImplicitCastExpr>(operand);
    if (!b.isRelationalOp() || ic == nullptr || ic->getCastKind() != CK_IntegralCast)
      return expr(operand);
    const Expr* sub = ic->getSubExpr();
    if (!ic->getType()->isUnsignedIntegerType() || !sub->getType()->isSignedIntegerOrEnumerationType() ||
        constantFits(*sub, ic->getType()))
      return expr(operand);
    TRY(f, cType(sub->getType()));
    TRY(t, cType(ic->getType()));
    TRY(x, expr(sub));
    return checkedConversion(f, t, x, "(long long)pork_cv >= 0LL",
                             "signed operand of a comparison with unsigned is negative");
  }

  // --silver-strict: heltal -> heltal som kan tappa värdet (definierat eller
  // implementationsdefinierat i C++, men fel värde).
  Text intToInt(QualType from, QualType to, const std::string& x) {
    TRY(f, cType(from));
    TRY(t, cType(to));
    // fits() är falsk, så källan är signed och målet smalare eller unsigned,
    // eller källan unsigned och målet inte bredare. Målet är som mest 64 bitar.
    unsigned bits = ctx_.getIntWidth(to);
    bool targetSigned = to->isSignedIntegerOrEnumerationType();
    std::string hi = llvm::toString(llvm::APSInt::getMaxValue(bits, !targetSigned), 10);
    std::string cond;
    if (from->isSignedIntegerOrEnumerationType()) {
      if (targetSigned) {  // smalare än källan, så gränserna ryms i long long
        std::string lo = llvm::toString(llvm::APSInt::getMinValue(bits, false), 10);
        cond = "(long long)pork_cv >= " + lo + "LL && (long long)pork_cv <= " + hi + "LL";
      } else {
        cond = "(long long)pork_cv >= 0LL";
        if (ctx_.getIntWidth(from) > bits) cond += " && (unsigned long long)pork_cv <= " + hi + "ULL";
      }
    } else {
      cond = "(unsigned long long)pork_cv <= " + hi + "ULL";
    }
    return checkedConversion(f, t, x, cond, "integer conversion out of range");
  }

  // SLV-121: an implicit integer conversion without --silver-strict. As
  // intToInt, except that a char type (char, signed char, unsigned char,
  // char8_t) is a byte: between two of them nothing is checked, and a wider
  // value fits a byte when it fits signed or unsigned char. `char c =
  // std::tolower(u);` and a `[](unsigned char c)` over a std::string are
  // the usual way to write byte code, not a lost value.
  // The index of a bounds-checked operator[] or at() that turns from signed
  // into an unsigned type at least as wide: a negative value becomes at
  // least 2^(width - 1), above any size, so the bounds check (`index <
  // size()`) finds it. Checking the conversion too only doubles the work.
  std::set<const ImplicitCastExpr*> checkedIndex_;
  bool indexCheckedBySize(const ImplicitCastExpr& ic) const {
    QualType from = ic.getSubExpr()->getType().getCanonicalType(), to = ic.getType().getCanonicalType();
    return checkedIndex_.contains(&ic) && from->isSignedIntegerType() && to->isUnsignedIntegerType() &&
           ctx_.getIntWidth(to) >= ctx_.getIntWidth(from);
  }

  bool isByte(QualType t) const {
    t = t.getCanonicalType();
    return (t->isCharType() || t->isChar8Type()) && ctx_.getIntWidth(t) == 8;
  }

  Text implicitIntToInt(QualType from, QualType to, const std::string& x) {
    if (!isByte(to)) return intToInt(from, to, x);
    TRY(t, cType(to));
    if (isByte(from)) return "((" + t + ")" + x + ")";
    TRY(f, cType(from));
    std::string cond = from->isSignedIntegerOrEnumerationType()
                           ? "(long long)pork_cv >= -128LL && (long long)pork_cv <= 255LL"
                           : "(unsigned long long)pork_cv <= 255ULL";
    return checkedConversion(f, t, x, cond, "integer conversion out of range");
  }

  // Ett smalare flyttal (double -> float): ett ändligt värde utanför målets
  // intervall är odefinierat ([conv.double]); i C blir det ±inf (SLV-9).
  Text narrowFloat(QualType from, QualType to, const std::string& x) {
    TRY(f, cType(from));
    TRY(t, cType(to));
    const auto* bt = to.getCanonicalType()->getAs<BuiltinType>();
    const char* sfx = bt == nullptr                                  ? nullptr
                      : bt->getKind() == BuiltinType::Float          ? "f"
                      : bt->getKind() == BuiltinType::Double         ? "d"
                                                                     : nullptr;
    if (sfx == nullptr) return fail("floating-point conversion to " + to.getAsString());
    return checkedConversion(f, t, x, std::string("!__CPROVER_isinf") + sfx + "((" + t + ")pork_cv)",
                             "floating-point conversion overflow");
  }

  // Flyttal -> heltal är odefinierat om värdet inte ryms.
  Text floatToInt(QualType from, QualType to, const std::string& x) {
    TRY(f, cType(from));
    TRY(t, cType(to));
    if (to->isBooleanType()) return fail("float to bool via integral cast");
    unsigned bits = ctx_.getIntWidth(to);
    auto pow2 = [](unsigned n) { return llvm::toString(llvm::APInt::getOneBitSet(n + 1, n), 10, false); };
    std::string cond;
    if (to->isSignedIntegerOrEnumerationType())
      cond = "(long double)pork_cv > -" + pow2(bits - 1) + ".0L - 1.0L && (long double)pork_cv < " + pow2(bits - 1) + ".0L";
    else
      cond = "(long double)pork_cv > -1.0L && (long double)pork_cv < " + pow2(bits) + ".0L";
    return checkedConversion(f, t, x, cond, "float-to-integer conversion out of range");
  }

  Text declRef(const DeclRefExpr& d) {
    const ValueDecl* decl = d.getDecl();
    if (auto it = overrides_.find(decl); it != overrides_.end()) return it->second;
    if (const auto* ec = dyn_cast<EnumConstantDecl>(decl)) return intLiteral(ec->getInitVal(), d.getType());
    // STN-84: en bindning är sitt bindningsuttryck; för en tuple-lik typ
    // std::get<i> på den dolda variabeln (hållarvariabelns initierare).
    if (const auto* bd = dyn_cast<BindingDecl>(decl)) {
      if (const VarDecl* holding = bd->getHoldingVar()) {
        if (holding->getInit() == nullptr) return fail("structured binding '" + bd->getNameAsString() + "'");
        return expr(holding->getInit());
      }
      if (bd->getBinding() == nullptr) return fail("structured binding '" + bd->getNameAsString() + "'");
      return expr(bd->getBinding());
    }
    const auto* vd = dyn_cast<VarDecl>(decl);
    if (vd == nullptr) return fail("reference to " + decl->getNameAsString());
    if (iters_.contains(vd)) return fail("iterator '" + vd->getNameAsString() + "' used as a value (not translated yet)");
    if (vd->hasLocalStorage()) {
      std::string n = varName(*vd);
      return pointers_.contains(vd) ? "(*" + n + ")" : n;
    }
    return constantVar(*vd);
  }

  Text constantVar(const VarDecl& vd) {
    const VarDecl* init = nullptr;
    if (vd.getAnyInitializer(init) != nullptr)
      if (const APValue* v = init->evaluateValue()) return constant(*v, vd.getType());
    return fail("variable '" + vd.getNameAsString() + "' is not a constant");
  }

  // std::from_chars for an integer, [charconv.from.chars].
  static const Expr* peel(const Expr* e) { return strip(e)->IgnoreParenImpCasts(); }

  static bool fromCharsResult(QualType t) {
    const auto* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    return rd != nullptr && rd->getName() == "from_chars_result" && rd->isInStdNamespace();
  }

  static bool isFromChars(const FunctionDecl& f) {
    return f.getName() == "from_chars" && f.isInStdNamespace();
  }

  // `S.data()`: S, a variable of type std::string or std::string_view (const
  // or not, a reference or not).
  const VarDecl* dataOf(const Expr* e) {
    const auto* mc = dyn_cast<CXXMemberCallExpr>(peel(e));
    if (mc == nullptr || mc->getNumArgs() != 0 || mc->getMethodDecl() == nullptr ||
        mc->getMethodDecl()->getName() != "data")
      return nullptr;
    QualType ot = mc->getImplicitObjectArgument()->getType().getNonReferenceType().getUnqualifiedType();
    if (stringSpec(ot) == nullptr && viewSpec(ot) == nullptr) return nullptr;
    const auto* dr = dyn_cast<DeclRefExpr>(peel(mc->getImplicitObjectArgument()));
    const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    return vd != nullptr && vd->hasLocalStorage() ? vd : nullptr;
  }

  // `S.data()` (k = nullptr) or `S.data() + k`.
  const VarDecl* dataPlus(const Expr* e, const Expr*& k) {
    k = nullptr;
    if (const VarDecl* v = dataOf(e)) return v;
    const auto* b = dyn_cast<BinaryOperator>(peel(e));
    if (b == nullptr || b->getOpcode() != BO_Add) return nullptr;
    k = b->getRHS();
    return dataOf(b->getLHS());
  }

  // S cannot change in the function: its type is const, or every use of it
  // reads (a const member function, a copy, a value read). Then S.data() and
  // S.size() are the same at the call and at every comparison.
  bool textUnchanged(const VarDecl& v) {
    if (v.getType().getNonReferenceType().isConstQualified()) return true;
    struct Uses : RecursiveASTVisitor<Uses> {
      const VarDecl& v;
      ASTContext& ctx;
      bool changed = false;
      Uses(const VarDecl& v, ASTContext& ctx) : v(v), ctx(ctx) {}
      bool VisitDeclRefExpr(DeclRefExpr* d) {
        if (d->getDecl() != &v) return true;
        const Stmt* at = d;
        for (;;) {
          DynTypedNodeList ps = ctx.getParentMapContext().getParents(*at);
          const Stmt* p = ps.empty() ? nullptr : ps[0].get<Stmt>();
          if (p == nullptr) {
            changed = true;
            return false;
          }
          if (const auto* ic = dyn_cast<ImplicitCastExpr>(p)) {
            if (ic->getCastKind() == CK_LValueToRValue) return true;
            if (ic->getCastKind() == CK_NoOp && ic->getType().isConstQualified()) return true;
            at = p;
            continue;
          }
          if (isa<ParenExpr>(p)) {
            at = p;
            continue;
          }
          if (const auto* me = dyn_cast<MemberExpr>(p)) {
            const auto* md = dyn_cast<CXXMethodDecl>(me->getMemberDecl());
            if (md != nullptr && md->isConst()) return true;
          }
          if (const auto* ce = dyn_cast<CXXConstructExpr>(p))
            if (ce->getConstructor()->isCopyConstructor() && ce->getNumArgs() == 1) return true;
          changed = true;
          return false;
        }
      }
    } uses(v, ctx_);
    uses.TraverseStmt(const_cast<Stmt*>(fd_.getBody()));
    return !uses.changed;
  }

  // `std::from_chars(S.data(), S.data() + S.size(), value)`: S, or nullptr
  // when the call does not have that form.
  const VarDecl* fromCharsText(const CallExpr& c) {
    const FunctionDecl* f = c.getDirectCallee();
    if (f == nullptr || !isFromChars(*f) || c.getNumArgs() < 3) return nullptr;
    for (unsigned i = 3; i < c.getNumArgs(); ++i)
      if (!isa<CXXDefaultArgExpr>(c.getArg(i))) return nullptr;  // base 10 only
    QualType vt = c.getArg(2)->getType().getNonReferenceType().getUnqualifiedType();
    if (!vt->isIntegerType() || vt->isBooleanType() || vt->isAnyCharacterType() || vt->isEnumeralType())
      return nullptr;
    const VarDecl* s = dataOf(c.getArg(0));
    const Expr* k = nullptr;
    if (s == nullptr || dataPlus(c.getArg(1), k) != s || k == nullptr) return nullptr;
    const auto* size = dyn_cast<CXXMemberCallExpr>(peel(k));
    if (size == nullptr || size->getMethodDecl() == nullptr || size->getMethodDecl()->getName() != "size") return nullptr;
    const auto* dr = dyn_cast<DeclRefExpr>(peel(size->getImplicitObjectArgument()));
    if (dr == nullptr || dr->getDecl() != s || !textUnchanged(*s)) return nullptr;
    return s;
  }

  // The value of errc's enumerator, from the result type.
  std::optional<std::string> errcValue(const CallExpr& c, llvm::StringRef name) {
    const auto* rd = c.getType()->getAsCXXRecordDecl();
    if (rd == nullptr) return std::nullopt;
    for (const FieldDecl* f : rd->fields())
      if (const auto* ed = f->getType()->getAsEnumDecl())
        for (const EnumConstantDecl* e : ed->enumerators())
          if (e->getName() == name) return std::to_string(e->getInitVal().getSExtValue());
    return std::nullopt;
  }

  // [charconv.from.chars]: the digits are not modelled. pos is in [0, size];
  // ec is 0, invalid_argument or result_out_of_range; invalid_argument
  // exactly when no character matched (pos == 0, ptr == first); value is
  // unchanged unless ec is 0, and then unknown. Every real result fits.
  // SLV-114: std::format(fmt, args...) to a std::string whose text is
  // not modelled. The format string is checked at compile time
  // ([format.fmt.string]), so with arguments of arithmetic type, bool, char
  // or std::string(_view) and no dynamic width or precision the call cannot
  // throw format_error ([format.err.report]). The result is an unknown
  // std::string, as long as the fixed text at least, within the bound
  // (`assuming std::format result unknown`). The arguments are evaluated.
  static const StringLiteral* formatLiteral(const Stmt* s) {
    if (s == nullptr) return nullptr;
    if (const auto* lit = dyn_cast<StringLiteral>(s)) return lit;
    for (const Stmt* child : s->children())
      if (const StringLiteral* lit = formatLiteral(child)) return lit;
    return nullptr;
  }

  // The length of the fixed text, or nothing for a dynamic width or
  // precision (`{:{}}`) or a field this model does not read.
  static std::optional<unsigned long> formatFixedLength(llvm::StringRef f) {
    unsigned long n = 0;
    for (std::size_t i = 0; i < f.size(); ++i) {
      if (f[i] == '{' && i + 1 < f.size() && f[i + 1] == '{') { ++n; ++i; continue; }
      if (f[i] == '}' && i + 1 < f.size() && f[i + 1] == '}') { ++n; ++i; continue; }
      if (f[i] == '{') {
        std::size_t end = f.find('}', i);
        if (end == llvm::StringRef::npos || f.substr(i + 1, end - i - 1).contains('{')) return std::nullopt;
        i = end;
        continue;
      }
      ++n;
    }
    return n;
  }

  std::optional<Text> formatCall(const CallExpr& c, const FunctionDecl& callee) {
    if (callee.getQualifiedNameAsString() != "std::format" || c.getNumArgs() < 1) return std::nullopt;
    if (sequenceSpec(c.getType()->getAsCXXRecordDecl()) == nullptr ||
        sequenceName(*sequenceSpec(c.getType()->getAsCXXRecordDecl())) != "std::string")
      return Text(fail("std::format to another type than std::string (not translated yet)"));
    const StringLiteral* lit = formatLiteral(c.getArg(0));
    if (lit == nullptr || !lit->isOrdinary()) return Text(fail("std::format without a literal format string"));
    std::optional<unsigned long> fixed = formatFixedLength(lit->getString());
    if (!fixed) return Text(fail("std::format with a dynamic width or precision (not translated yet)"));
    // A longer fixed text than the bound would make the assumption false
    // (every proof after it vacuous).
    if (*fixed > options_.vectorBound)
      return Text(fail("std::format with more fixed text than the string bound (" +
                       std::to_string(options_.vectorBound) + "; raise --vector-bound)"));
    std::string eval;
    for (unsigned i = 1; i < c.getNumArgs(); ++i) {
      const Expr* a = c.getArg(i);
      QualType t = a->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
      const auto* seq = sequenceSpec(t->getAsCXXRecordDecl());
      bool text = (seq != nullptr && sequenceName(*seq) == "std::string") || viewSpec(t) != nullptr;
      if (!t->isArithmeticType() && !text)
        return Text(fail("std::format of " + t.getAsString() + " (not translated yet)"));
      TRY(x, expr(a));
      // A variable, not `(void)(x);`: esbmc drops an unused expression
      // statement with its checks (a division by zero went unseen).
      std::string v = "pork_fa" + std::to_string(++loops_);
      eval += "__typeof__(" + x + ") " + v + " = " + x + "; (void)" + v + "; ";
    }
    TRY(ct, cType(c.getType()));
    std::string r = "pork_fmt" + std::to_string(++loops_);
    out_.assumptions.insert("std::format result unknown");
    return Text("({ " + eval + ct + " " + r + " = " + nondet(ct) + "; __CPROVER_assume(" + r + ".size >= " +
                std::to_string(*fixed) + "ul && " + r + ".size <= " + inputBound() + "); " + r + "; })");
  }

  std::optional<Text> fromCharsCall(const CallExpr& c, const FunctionDecl& callee) {
    if (!isFromChars(callee)) return std::nullopt;
    const VarDecl* s = fromCharsText(c);
    if (s == nullptr)
      return Text(fail("std::from_chars other than `std::from_chars(s.data(), s.data() + s.size(), value)` for an "
                       "integer, with s a string or view that the function does not change"));
    auto inval = errcValue(c, "invalid_argument");
    auto range = errcValue(c, "result_out_of_range");
    if (!inval || !range) return Text(fail("std::errc without invalid_argument or result_out_of_range"));
    QualType vt = c.getArg(2)->getType().getNonReferenceType().getUnqualifiedType();
    TRY(ct, cType(vt));
    TRY(rt, cType(c.getType()));
    TRY(text, expr(cast<CXXMemberCallExpr>(peel(c.getArg(0)))->getImplicitObjectArgument()));
    TRY(value, expr(c.getArg(2)));
    std::string k = std::to_string(++loops_);
    std::string n = "pork_fn" + k, pos = "pork_fp" + k, ec = "pork_fe" + k;
    return Text("({ unsigned long " + n + " = (" + text + ").size; unsigned long " + pos + " = " + nondet("unsigned long") +
                "; int " + ec + " = " + nondet("int") + "; __CPROVER_assume(" + pos + " <= " + n + " && (" + ec +
                " == 0 || " + ec + " == " + *inval + " || " + ec + " == " + *range + ") && ((" + ec + " == " + *inval +
                ") == (" + pos + " == 0))); if (" + ec + " == 0) " + value + " = " + nondet(ct) + "; (" + rt + "){" +
                pos + ", " + ec + "}; })");
  }

  // `r.ptr == S.data() + k` (or S.data(), !=, either side), where r holds the
  // result of fromCharsCall on the same S and is never assigned again: the
  // index pos against k.
  std::optional<Text> fromCharsPtrCompare(const BinaryOperator& b) {
    auto ptrOf = [&](const Expr* e) -> const MemberExpr* {
      const auto* m = dyn_cast<MemberExpr>(peel(e));
      if (m != nullptr && fromCharsResult(m->getBase()->getType()) && m->getMemberDecl()->getName() == "ptr") return m;
      // a structured binding `end` of `auto [end, ec] = ...`
      const auto* dr = dyn_cast<DeclRefExpr>(peel(e));
      const auto* bd = dr != nullptr ? dyn_cast<BindingDecl>(dr->getDecl()) : nullptr;
      if (bd != nullptr && bd->getBinding() != nullptr) return ptrOfBinding(bd->getBinding());
      return nullptr;
    };
    const MemberExpr* m = ptrOf(b.getLHS());
    const Expr* other = b.getRHS();
    if (m == nullptr) {
      m = ptrOf(b.getRHS());
      other = b.getLHS();
    }
    if (m == nullptr) return std::nullopt;
    const auto* dr = dyn_cast<DeclRefExpr>(peel(m->getBase()));
    const auto* holder = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    const char* form = "std::from_chars_result::ptr compared with something other than s.data() + k of the text it "
                       "was parsed from (held in a const variable)";
    if (holder == nullptr || !holder->getType().isConstQualified() || holder->getInit() == nullptr)
      return Text(fail(form));
    const auto* call = dyn_cast<CallExpr>(stripInit(holder->getInit()));
    const VarDecl* s = call != nullptr ? fromCharsText(*call) : nullptr;
    const Expr* k = nullptr;
    if (s == nullptr || dataPlus(other, k) != s) return Text(fail(form));
    TRY(r, expr(m->getBase()));
    std::string idx = "0ul";
    if (k != nullptr) {
      TRY(x, expr(k));
      idx = "(unsigned long)(" + x + ")";
    }
    return Text("((" + r + ").pos " + (b.getOpcode() == BO_EQ ? "==" : "!=") + " " + idx + ")");
  }

  static const MemberExpr* ptrOfBinding(const Expr* e) {
    const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
    if (m != nullptr && fromCharsResult(m->getBase()->getType()) && m->getMemberDecl()->getName() == "ptr") return m;
    return nullptr;
  }

  static const Expr* stripInit(const Expr* e) {
    for (;;) {
      e = e->IgnoreParenImpCasts();
      if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
      else if (const auto* t = dyn_cast<MaterializeTemporaryExpr>(e)) e = t->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
      else if (const auto* c = dyn_cast<CXXConstructExpr>(e); c != nullptr && c->getNumArgs() == 1 &&
                                                               c->getConstructor()->isCopyOrMoveConstructor())
        e = c->getArg(0);
      else return e;
    }
  }

  Text member(const MemberExpr& m) {
    if (const auto* vd = dyn_cast<VarDecl>(m.getMemberDecl())) return constantVar(*vd);
    if (fromCharsResult(m.getBase()->getType())) {
      if (m.getMemberDecl()->getName() != "ec")
        return fail("std::from_chars_result::ptr outside a comparison with the text it was parsed from");
      TRY(b, expr(m.getBase()));
      return "(" + b + ").ec";
    }
    const FieldDecl* f = asField(m.getMemberDecl());
    if (f == nullptr) return fail("member " + m.getMemberDecl()->getNameAsString());
    if (unusedPointer(f) && !allowUnusedPointer_) return unusedPointerUse(*f);
    std::string name = f->getNameAsString();
    if (m.isArrow())
      if (auto p = readPosition(m.getBase())) {  // STN-191
        TRY(el, positionElement(*p, std::to_string(p->at) + "ul"));
        return el + "." + name;
      }
    // Basklassens fält via this: C-structen är platt (allFields).
    const Expr* base = m.getBase();
    for (;;) {
      const auto* c = dyn_cast<ImplicitCastExpr>(strip(base));
      if (c == nullptr || (c->getCastKind() != CK_UncheckedDerivedToBase && c->getCastKind() != CK_DerivedToBase)) break;
      base = c->getSubExpr();
    }
    if (f->getType()->isReferenceType()) {  // kontextreferens: pekaren i structen
      if (isThis(base)) {
        if (self_ == Self::none) return fail("'this' outside a method");
        return std::string("(*") + (selfIsPointer() ? "self->" : "self.") + name + ")";
      }
      if (m.isArrow()) return fail("reference field '" + name + "' through a pointer");
      TRY(b, expr(base));
      return "(*" + b + "." + name + ")";
    }
    if (isThis(base)) {
      if (self_ == Self::none) return fail("'this' outside a method");
      return selfIsPointer() ? "self->" + name : "self." + name;
    }
    if (const FieldDecl* of = m.isArrow() ? owningField(base) : nullptr) {  // this->f->m (SLV-75)
      TRY(b, expr(base));
      return ownedDeref(b, *of) + "." + name;
    }
    if (m.isArrow() && !isThis(m.getBase()) && isa<DeclRefExpr>(m.getBase()->IgnoreParenImpCasts())) {  // x->f, get_if
      TRY(b, expr(m.getBase()));
      return b + "->" + name;
    }
    if (m.isArrow()) {  // o->f med std::optional::operator->: (*o).f
      const auto* oc = dyn_cast<CXXOperatorCallExpr>(strip(m.getBase()));
      if (oc != nullptr && oc->getOperator() == OO_Arrow && iterSpec(oc->getArg(0)->getType()) != nullptr) {
        TRY(d, iterDeref(oc->getArg(0)));
        return d + "." + name;
      }
      if (oc != nullptr && oc->getOperator() == OO_Arrow && uniqueSpec(oc->getArg(0)->getType()) != nullptr) {
        if (!isPath(oc->getArg(0))) return fail("std::unique_ptr::operator-> on a temporary");
        TRY(o, expr(oc->getArg(0)));
        return uniqueDeref(o, "operator->") + "." + name;
      }
      if (oc == nullptr || oc->getOperator() != OO_Arrow || !optionalSpec(oc->getArg(0)->getType()))
        return fail("member access through pointer");
      const Expr* object = oc->getArg(0);
      TRY(o, expr(object));
      if (!isPath(object)) return fail("std::optional::operator-> on a temporary");
      return optionalDeref(o, "operator->") + "." + name;
    }
    // SLV-58: m.insert(x).second: assocCall ger `inserted` direkt. Bara de
    // anrop som ger pair<iterator, bool> (inte m.at(k).second, ett fält).
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(strip(m.getBase()->IgnoreImplicit()));
        mc != nullptr && mc->getMethodDecl() != nullptr &&
        assocSpec(ctx_.getCanonicalTagType(mc->getMethodDecl()->getParent())) != nullptr &&
        llvm::is_contained(std::initializer_list<llvm::StringRef>{"insert", "emplace", "try_emplace", "insert_or_assign"},
                           mc->getMethodDecl()->getName())) {
      if (name != "second") return fail("the iterator in the result of " + displayName(*mc->getMethodDecl()) +
                                        " (not translated yet)");
      return expr(mc);
    }
    TRY(b, expr(base));  // utan omvandlingen till basen (platt struct): ett lvalue
    return b + "." + name;
  }

  Text unary(const UnaryOperator& u) {
    if (u.getOpcode() == UO_AddrOf) return address(u.getSubExpr());  // SLV-50
    if (u.getOpcode() == UO_Deref && isThis(u.getSubExpr())) return selfValue();
    if (u.getOpcode() == UO_Deref && isa<CXXThisExpr>(strip(u.getSubExpr()))) return selfValue();
    if (u.getOpcode() == UO_Deref)
      if (auto p = readPosition(u.getSubExpr())) return positionElement(*p, std::to_string(p->at) + "ul");
    TRY(x, expr(u.getSubExpr()));
    if (u.isIncrementDecrementOp()) {
      QualType t = u.getSubExpr()->getType();
      if (t->isIntegerType() && !t->isBooleanType() && ctx_.getIntWidth(t) < ctx_.getIntWidth(ctx_.IntTy))
        return narrowIncrement(u, t, x);
    }
    switch (u.getOpcode()) {
      case UO_Plus: return "(+" + x + ")";
      case UO_Minus: return "(-" + x + ")";
      case UO_Not: return "(~" + x + ")";
      case UO_LNot: return "(!" + x + ")";
      case UO_PreInc: return "(++" + x + ")";
      case UO_PreDec: return "(--" + x + ")";
      case UO_PostInc: return "(" + x + "++)";
      case UO_PostDec: return "(" + x + "--)";
      case UO_Deref: {  // get_if-pekare och observerande pekare (Stone har kontrollerat null)
        if (const FieldDecl* f = owningField(u.getSubExpr())) return ownedDeref(x, *f);
        const auto* dr = dyn_cast<DeclRefExpr>(u.getSubExpr()->IgnoreParenImpCasts());
        const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
        if (vd == nullptr || (!nullables_.contains(vd) && !observing_.contains(vd)))
          return fail("dereference of this pointer");
        return "(*" + x + ")";
      }
      default: return fail(std::string("operator ") + UnaryOperator::getOpcodeStr(u.getOpcode()).str());
    }
  }

  // ++/-- på en typ smalare än int: C++ räknar i int och konverterar tillbaka
  // ([expr.pre.incr]: ++x är x += 1), så additionen kan inte svämma över och
  // konverteringen är definierad (modulo, C++20). Med --silver-strict kontrolleras
  // konverteringen (SLV-30). C:s ++ på char räknas av bevisaren i char.
  Text narrowIncrement(const UnaryOperator& u, QualType t, const std::string& x) {
    TRY(ct, cType(t));
    std::string step = std::string("(int)pork_old ") + (u.isIncrementOp() ? "+" : "-") + " 1";
    std::string back = "(" + ct + ")(" + step + ")";
    if (options_.strict && !fits(ctx_.IntTy, t)) {
      TRY(checked, intToInt(ctx_.IntTy, t, "(" + step + ")"));
      back = checked;
    }
    return "({ " + ct + "* pork_p = &(" + x + "); " + ct + " pork_old = *pork_p; *pork_p = " + back + "; " +
           (u.isPrefix() ? "*pork_p" : "pork_old") + "; })";
  }

  // a << b med signed a i C++20 och senare ([expr.shift]): värdet är a × 2^b modulo
  // 2^N, så ett resultat som inte ryms är definierat. Bara ett skiftavstånd som
  // är negativt eller minst bredden är odefinierat. I C och före C++20 är
  // överspillet odefinierat, och med --silver-strict räknas det som ett ändrat
  // värde: då står skiftet kvar som i C, och bevisaren kontrollerar det.
  std::optional<Text> signedShiftLeft(const BinaryOperator& b, const std::string& l, const std::string& r) {
    if (b.getOpcode() != BO_Shl && b.getOpcode() != BO_ShlAssign) return std::nullopt;
    if (!ctx_.getLangOpts().CPlusPlus20 || options_.strict) return std::nullopt;
    const auto* ca = dyn_cast<CompoundAssignOperator>(&b);
    QualType comp = ca != nullptr ? ca->getComputationResultType() : b.getType();
    if (!comp->isSignedIntegerType()) return std::nullopt;
    auto cc = cType(comp);
    auto cu = cType(ctx_.getCorrespondingUnsignedType(comp));
    if (!cc) return Text(std::unexpected(cc.error()));
    if (!cu) return Text(std::unexpected(cu.error()));
    std::string width = std::to_string(ctx_.getIntWidth(comp));
    auto shift = [&](const std::string& value) {
      return "({ " + *cc + " pork_sa = " + value + "; long long pork_sd = (long long)(" + r +
             "); __CPROVER_assert(pork_sd >= 0 && pork_sd < " + width +
             ", \"shift distance out of range\"); (" + *cc + ")((" + *cu + ")pork_sa << pork_sd); })";
    };
    if (ca == nullptr) return Text(shift(l));
    auto ct = cType(b.getLHS()->getType());
    if (!ct) return Text(std::unexpected(ct.error()));
    return Text("({ " + *ct + "* pork_p = &(" + l + "); *pork_p = (" + *ct + ")" + shift("(" + *cc + ")*pork_p") +
                "; *pork_p; })");
  }

  // x op= y räknas i beräkningstypen och konverteras sedan tillbaka till x:s typ
  // ([expr.ass]). Konverteringen syns inte som en cast i AST:n: ett smalare
  // flyttal kontrolleras alltid (SLV-9), ett heltal som kan tappa värdet med
  // --silver-strict (SLV-30). nullopt: ingen kontroll behövs.
  // An expression that changes nothing and calls nothing: names, literals,
  // members, built-in subscripts, casts and operators other than assignment,
  // ++/-- and comma. Anything else may have an effect.
  static bool effectFree(const Expr* e) {
    e = e->IgnoreParens();
    if (isa<DeclRefExpr, IntegerLiteral, FloatingLiteral, CharacterLiteral, CXXBoolLiteralExpr, CXXNullPtrLiteralExpr,
            StringLiteral, UnaryExprOrTypeTraitExpr>(e))
      return true;
    if (const auto* m = dyn_cast<MemberExpr>(e)) return effectFree(m->getBase());
    if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) return effectFree(a->getBase()) && effectFree(a->getIdx());
    if (const auto* c = dyn_cast<CastExpr>(e)) return effectFree(c->getSubExpr());
    if (const auto* u = dyn_cast<UnaryOperator>(e)) return !u->isIncrementDecrementOp() && effectFree(u->getSubExpr());
    if (const auto* b = dyn_cast<BinaryOperator>(e))
      return !b->isAssignmentOp() && b->getOpcode() != BO_Comma && effectFree(b->getLHS()) && effectFree(b->getRHS());
    if (const auto* c = dyn_cast<ConditionalOperator>(e))
      return effectFree(c->getCond()) && effectFree(c->getTrueExpr()) && effectFree(c->getFalseExpr());
    return false;
  }

  std::optional<Text> narrowCompound(const CompoundAssignOperator& ca, const std::string& l, const std::string& r) {
    QualType t = ca.getLHS()->getType(), comp = ca.getComputationResultType();
    bool floating = t->isRealFloatingType() && comp->isRealFloatingType() && ctx_.getFloatingTypeOrder(t, comp) < 0;
    bool integer = options_.strict && t->isIntegerType() && !t->isBooleanType() && comp->isIntegerType() &&
                   !fits(comp, t);
    if (!floating && !integer) return std::nullopt;
    auto ct = cType(t);
    auto cc = cType(comp);
    if (!ct) return Text(std::unexpected(ct.error()));
    if (!cc) return Text(std::unexpected(cc.error()));
    std::string op = BinaryOperator::getOpcodeStr(BinaryOperator::getOpForCompoundAssignment(ca.getOpcode())).str();
    std::string value = "((" + *cc + ")*pork_p " + op + " (" + r + "))";
    Text back = floating ? narrowFloat(comp, t, value) : intToInt(comp, t, value);
    if (!back) return back;
    return Text("({ " + *ct + "* pork_p = &(" + l + "); *pork_p = " + *back + "; *pork_p; })");
  }

  // &(väg) för ett T&-argument.
  // STN-17, STN-39: memset, memcpy och memmove över hela objekt och
  // std::bit_cast, i de former Stone godtar (Memset.hpp, LocalCheck). Objekten
  // har samma fält i C, så bytena i C-objektet ger samma värden: memset och
  // omtolkningar blir memset/memcpy i C över hela C-objektet; en kopia av
  // samma typ blir en tilldelning. Prototyperna i stället för string.h.
  void byteDecls() {
    out_.decls.emplace_back("proto:pork_bytes",
                            "void *memset(void *, int, unsigned long);\n"
                            "void *memcpy(void *, const void *, unsigned long);\n");
  }
  // SLV-11 för omtolkade bitar (STN-39): bitarna i lv (av typen t) är ett
  // värde: en bool har byten 0 eller 1, en enum utan fast typ ligger i sitt
  // intervall, elementvis i en array. Påståenden att lägga efter kopian, eller
  // "" när varje bitmönster är ett värde. En bool prövas på källans byte (src,
  // på byte `at`): ESBMC normaliserar en _Bool som bytes kopieras in i.
  Text validBits(QualType t, const std::string& lv, const std::string& src, const std::string& at = "0") {
    t = t.getCanonicalType().getUnqualifiedType();
    if (const auto* arr = ownedArray(t)) {
      std::string k = "pork_q" + std::to_string(++loops_);
      TRY(size, cType(arr->getElementType()));
      TRY(inner, validBits(arr->getElementType(), lv + ".v[" + k + "]", src,
                           "(" + at + ") + " + k + " * sizeof(" + size + ")"));
      if (inner.empty()) return std::string();
      return "for (unsigned long " + k + " = 0; " + k + " < " + llvm::toString(arr->getSize(), 10, false) + "ul; ++" +
             k + ") { " + inner + " } ";
    }
    if (t->isBooleanType())
      return "__CPROVER_assert(((const unsigned char *)&(" + src + "))[" + at +
             "] <= 1, \"reinterpreted bits that are not a bool\"); ";
    if (const EnumDecl* ed = unfixedEnum(t)) {
      auto range = enumRange(*ed);
      if (!range) return fail("reinterpreting bits as an enum whose values do not fit in long long");
      std::string cond = "(long long)(" + lv + ") >= " + std::to_string(range->first) + "LL && (long long)(" + lv +
                         ") < " + std::to_string(range->second) + "LL";
      if (!ed->getIntegerType()->isSignedIntegerOrEnumerationType())
        cond = "(unsigned long long)(" + lv + ") < 9223372036854775808ULL && " + cond;
      return "__CPROVER_assert(" + cond + ", \"conversion to enum out of range\"); ";
    }
    return std::string();
  }

  std::optional<Text> byteCall(const CallExpr& c) {
    if (auto m = memsetWhole(c)) {
      byteDecls();
      TRY(x, expr(m->second));
      TRY(v, expr(c.getArg(1)));
      return "memset(&(" + x + "), " + v + ", sizeof(" + x + "))";
    }
    if (auto m = memcpyWhole(c)) {
      TRY(x, expr(m->xRef));
      if (m->literal != nullptr) {
        byteDecls();
        if (m->literal->getCharByteWidth() != 1) return fail("wide string literal in memcpy");
        std::string l = "\"";
        for (unsigned char ch : m->literal->getBytes()) {  // oktalt: inga escape- eller trigraffällor
          char buf[5];
          std::snprintf(buf, sizeof buf, "\\%03o", ch);
          l += buf;
        }
        l += "\"";
        return "memcpy(&(" + x + "), " + l + ", sizeof(" + x + "))";
      }
      TRY(y, expr(m->yRef));
      QualType tx = m->x->getType().getNonReferenceType();
      QualType ty = m->y->getType().getNonReferenceType();
      if (ctx_.hasSameUnqualifiedType(tx, ty)) return "(" + x + " = " + y + ")";
      byteDecls();
      TRY(check, validBits(tx, x, y));
      if (check.empty()) return "memcpy(&(" + x + "), &(" + y + "), sizeof(" + x + "))";
      return "({ memcpy(&(" + x + "), &(" + y + "), sizeof(" + x + ")); " + check + "(void)0; })";
    }
    if (const FunctionDecl* fd = c.getDirectCallee(); fd != nullptr && c.getNumArgs() == 1 &&
                                                       sm_.isInSystemHeader(fd->getLocation()) &&
                                                       fd->getQualifiedNameAsString() == "std::bit_cast") {
      TRY(to, cType(c.getType()));
      TRY(from, cType(c.getArg(0)->getType().getUnqualifiedType()));
      TRY(a, expr(c.getArg(0)));
      byteDecls();
      // Kopian och SLV-11-kontrollen på anropsstället, så att ett fel får
      // raden i källan. Egna namn per anrop: bit_cast kan stå i bit_cast.
      std::string n = std::to_string(++loops_);
      std::string v = "pork_bv" + n, t = "pork_bt" + n;
      TRY(check, validBits(c.getType(), t, v));
      return "({ " + from + " " + v + " = " + a + "; " + to + " " + t + "; memcpy(&" + t + ", &" + v + ", sizeof " + t +
             "); " + check + t + "; })";
    }
    return std::nullopt;
  }

  Text address(const Expr* e) {
    if (isThis(e)) {
      if (self_ == Self::none) return fail("'this' outside a method");
      return selfPointer();
    }
    if (isa<MaterializeTemporaryExpr>(strip(e)))
      return fail("temporary passed as non-const reference");
    TRY(x, expr(e));
    return "&" + x;
  }

  // SLV-59: en referensparameter är en pekare i C om den är T& (som förut)
  // eller const std::string& i en funktion som översätts (inte ett kontrakt):
  // en std::string_view in i den pekar då på anroparens sträng, som i C++.
  bool viaPointer(QualType param, const FunctionDecl* callee) const {
    const auto* ref = param->getAs<ReferenceType>();
    if (ref == nullptr) return false;
    QualType t = ref->getPointeeType();
    if (!t.isConstant(ctx_)) return true;
    std::set<const CXXRecordDecl*> seen;
    return callee != nullptr && !isTrustedCallee(*callee, sm_) && holdsString(t, seen);
  }

  // *this i en const-metod: en pekare om klassen innehåller en std::string och
  // metoden översätts (SLV-59), annars ett värde.
  bool constSelfPointer(const CXXMethodDecl& md) const {
    if (!md.isConst() || !md.isInstance() || isTrustedCallee(md, sm_)) return false;
    std::set<const CXXRecordDecl*> seen;
    return holdsString(ctx_.getCanonicalTagType(md.getParent()), seen);
  }

  // Innehåller ett T en std::string (fält, baser, arrayelement, typargument
  // till std-typer), som en vy kan peka in i?
  bool holdsString(QualType t, std::set<const CXXRecordDecl*>& seen) const {
    t = t.getCanonicalType().getNonReferenceType();
    while (const auto* at = ctx_.getAsArrayType(t)) t = at->getElementType().getCanonicalType();
    if (stringSpec(t) != nullptr) return true;
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (!seen.insert(rd).second) return false;
    if (sm_.isInSystemHeader(rd->getLocation())) {
      if (viewSpec(t) != nullptr) return false;
      if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
        for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
          if (a.getKind() == TemplateArgument::Type && holdsString(a.getAsType(), seen)) return true;
          if (a.getKind() == TemplateArgument::Pack)
            for (const TemplateArgument& b : a.pack_elements())
              if (b.getKind() == TemplateArgument::Type && holdsString(b.getAsType(), seen)) return true;
        }
      return false;
    }
    for (const CXXBaseSpecifier& b : rd->bases())
      if (holdsString(b.getType(), seen)) return true;
    for (const FieldDecl* f : rd->fields())
      if (!f->getType()->isReferenceType() && holdsString(f->getType(), seen)) return true;
    return false;
  }

  // Argumentet till en sådan parameter: adressen till en väg, annars till en
  // kopia som lever i anroparens block (en C++-temporär lever till slutet av
  // det fullständiga uttrycket; Stone har underkänt lån som lever längre).
  Text pointerArgument(QualType param, const Expr* arg) {
    QualType t = param->getPointeeType();
    // SLV-76: T&& från std::move(x): x själv (flyttkonstruktorn ändrar källan).
    if (param->isRValueReferenceType())
      if (const Expr* src = movedPath(arg)) return address(src);
    if (!t.isConstant(ctx_) || isPath(arg)) return address(arg);
    TRY(ct, cType(t.getUnqualifiedType()));
    TRY(x, expr(arg));
    return "&((" + ct + "[1]){ " + x + " })[0]";
  }

  // Alltid kontrakt: pork::trusted och systemheaders. (Egna funktioner utan
  // definition här avgörs av Silver, se CFunction::externals.)
  static bool isTrustedCallee(const FunctionDecl& callee, const SourceManager& sm) {
    return hasAnnotation(callee, "pork::trusted") || sm.isInSystemHeader(callee.getLocation());
  }

  // std::hypot(float, float) -> std__hypot__float__float
  Text contractFor(const FunctionDecl& callee) {
    if (const auto* md = dyn_cast<CXXMethodDecl>(&callee); md != nullptr && md->isInstance())
      return fail("call to trusted member function '" + displayName(callee) + "'");
    std::string name = ident(trustName(callee));
    std::string params;
    for (const ParmVarDecl* p : callee.parameters()) {
      QualType t = p->getType();
      bool pointer = viaPointer(t, &callee);  // samma C-signatur som en översättning (SLV-59)
      if (const auto* ref = t->getAs<ReferenceType>()) t = ref->getPointeeType();
      if (isConstCharPointer(t)) {  // bara för strängliteraler (StringLiteralArg.hpp)
        name += "__const_char_ptr";
        params += (params.empty() ? "" : ", ") + std::string("const char *");
        continue;
      }
      TRY(ct, cType(t));
      name += "__" + ident(ct);
      params += (params.empty() ? "" : ", ") + ct + (pointer ? " *" : "");
    }
    // PR2 (granskning 2026-12-04): utan parametrar `name__void`, aldrig det
    // nakna namnet: bevisarna har egna modeller för libc-namn (`rand`), som
    // annars ersätter ett saknat kontrakt.
    if (callee.parameters().empty()) name += "__void";
    QualType rt = callee.getReturnType();
    std::string ret = "void";
    if (!rt->isVoidType()) {
      if (const auto* ref = rt->getAs<ReferenceType>()) {
        if (!ref->getPointeeType().isConstant(ctx_))
          return fail("trusted '" + displayName(callee) + "' returns a non-const reference");
        rt = ref->getPointeeType();
      }
      TRY(r, cType(rt));
      ret = r;
    }
    if (!out_.contracts.contains(name)) {
      out_.contracts.emplace(name, trustName(callee));
      out_.decls.emplace_back(name, ret + " " + name + "(" + (params.empty() ? "void" : params) + ");\n");
    }
    return name;
  }

  Text call(const CallExpr& c) {
    if (oldValue(&c) != nullptr) {  // SLV-51: kopian från ingången
      auto it = olds_.find(&c);
      if (it == olds_.end()) return fail("PORK_OLD outside PORK_POST");
      return it->second;
    }
    if (preCondition(&c) != nullptr) return fail("PORK_PRE inside the body");
    if (auto r = byteCall(c)) return *r;  // STN-17, STN-39
    if (const Expr* a = moveArg(&c)) return expr(a);  // en kopia; x används inte igen (Stone)
    // STN-182: `__builtin_expect(e, c)` gives e.
    if (const FunctionDecl* f = c.getDirectCallee();
        f != nullptr && (f->getBuiltinID() == Builtin::BI__builtin_expect ||
                         f->getBuiltinID() == Builtin::BI__builtin_expect_with_probability)) {
      for (unsigned i = 1; i < c.getNumArgs(); ++i)
        if (c.getArg(i)->HasSideEffects(f->getASTContext())) return fail("__builtin_expect with side effects in its hint");
      TRY(e, expr(c.getArg(0)));
      return "(" + e + ")";
    }
    if (auto r = iteratorCall(c)) return *r;
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c); oc != nullptr && isMemberwiseAssign(*oc) &&
                                                          uniqueSpec(oc->getArg(0)->getType()) != nullptr)
      if (const auto* md = dyn_cast_or_null<CXXMethodDecl>(c.getDirectCallee()))  // SLV-77: förstör det gamla
        return uniqueCall(c, *md, oc->getArg(0), 1);
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c); oc != nullptr && isMemberwiseAssign(*oc)) {
      if (userMove(oc->getArg(0)->getType()))  // SLV-76
        return fail("assignment of " + oc->getArg(0)->getType().getAsString() +
                    ", which contains a type with a user-provided move constructor (not translated yet)");
      if (destroysOnAssign(oc->getArg(0)->getType()))
        return fail("assignment of " + oc->getArg(0)->getType().getAsString() +
                    ", which may run a user-provided destructor in a std member (not translated yet)");
      TRY(l, expr(oc->getArg(0)));
      TRY(r, movedValue(oc->getArg(1)));
      return "(" + l + " = " + r + ")";
    }
    const FunctionDecl* callee = c.getDirectCallee();
    if (callee == nullptr) return fail("indirect call");
    if (auto r = fromCharsCall(c, *callee)) return *r;
    if (auto r = formatCall(c, *callee)) return *r;
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c); oc != nullptr && oc->getOperator() == OO_Call) {
      const auto* dr = dyn_cast<DeclRefExpr>(oc->getArg(0)->IgnoreParenImpCasts());
      const auto* var = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      // STN-147: [...] { ... }(args): fångsterna med värdena nu.
      const Expr* obj = oc->getArg(0)->IgnoreImplicit();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(obj)) obj = m->getSubExpr()->IgnoreImplicit();
      if (const auto* le = dyn_cast<LambdaExpr>(obj->IgnoreParens())) {
        const auto& op = llvm::cast<CXXMethodDecl>(*callee);
        std::vector<std::string> args;
        for (unsigned i = 1; i < oc->getNumArgs(); ++i) {
          TRY(a, argument(op, i - 1, oc->getArg(i)));
          args.push_back(a);
        }
        return lambdaCall(op, *le, nullptr, args);
      }
      if (var != nullptr && lambdaVars_.contains(var)) {
        const auto& op = llvm::cast<CXXMethodDecl>(*callee);
        std::vector<std::string> args;
        for (unsigned i = 1; i < oc->getNumArgs(); ++i) {
          TRY(a, argument(op, i - 1, oc->getArg(i)));
          args.push_back(a);
        }
        return lambdaCall(op, *lambdaVars_.at(var), var, args);
      }
    }
    if (sm_.isInSystemHeader(callee->getLocation()))
      if (std::optional<std::string> why = destroysInStd(c, *callee)) return fail(*why);  // SLV-74
    if (sm_.isInSystemHeader(callee->getLocation())) {
      if (auto r = variantFunction(c, *callee)) return *r;
      if (auto r = optionalCompare(c, *callee)) return *r;
      if (auto r = orderingFunction(c)) return *r;
      if (auto r = stringFunction(c)) return *r;
      if (auto r = viewFunction(c)) return *r;
      if (auto r = arrayFunction(c, *callee)) return *r;
      if (auto r = tupleFunction(c, *callee)) return *r;
      if (auto r = uniqueFunction(c, *callee)) return *r;
    }

    const Expr* object = nullptr;
    unsigned first = 0;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c)) {
      object = mc->getImplicitObjectArgument();
    } else if (const auto* md = dyn_cast<CXXMethodDecl>(callee);
               md != nullptr && md->isInstance() && isa<CXXOperatorCallExpr>(&c)) {
      object = c.getArg(0);
      first = 1;
    } else if (const auto* sm = dyn_cast<CXXMethodDecl>(callee);
               sm != nullptr && sm->isStatic() && isa<CXXOperatorCallExpr>(&c)) {
      first = 1;  // STN-164: static operator(): argument 0 är objektet, ingen parameter
    }

    // Ett dispatchande anrop får aldrig bindas till en av implementationerna
    // (t.ex. basens kropp om den råkar finnas i programmet).
    if (const auto* md = dyn_cast<CXXMethodDecl>(callee); md != nullptr && isDispatch(c, *md, object))
      return dispatchCall(c, *md, first);

    if (const auto* md = dyn_cast<CXXMethodDecl>(callee); md != nullptr && md->isInstance()) {
      // SLV-121: the index of a bounds-checked operator[] or at().
      if (std::string m = memberName(*md); (m == "operator[]" || m == "at") && c.getNumArgs() == first + 1) {
        QualType owner = ctx_.getCanonicalTagType(md->getParent());
        if (stdArraySpec(owner) != nullptr || vectorSpec(md->getParent()) != nullptr ||
            dequeSpec(md->getParent()) != nullptr || stringSpec(md->getParent()) != nullptr ||
            silverSpanSpec(owner) != nullptr || viewSpec(owner) != nullptr)
          if (const auto* ic = dyn_cast<ImplicitCastExpr>(c.getArg(first)->IgnoreParens()))
            checkedIndex_.insert(ic);
      }
      if (const auto* spec = optionalSpec(md->getParent()))
        return optionalCall(c, *md, object, first, *spec);
      if (const auto* spec = expectedSpec(ctx_.getCanonicalTagType(md->getParent())))
        return expectedCall(c, *md, object, first, *spec);
      if (unexpectedSpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr) {
        if (memberName(*md) != "error" || c.getNumArgs() != first)
          return fail("std::unexpected::" + memberName(*md) + " is not supported");
        TRY(o, objectExpr(object));
        return "(" + o + ").e";
      }
      if (tupleSpec(md->getParent()) != nullptr) return tupleCall(c, *md, object, first);
      if (uniqueSpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr) return uniqueCall(c, *md, object, first);
      if (const auto* spec = assocSpec(ctx_.getCanonicalTagType(md->getParent())))
        return assocCall(c, *md, object, first, *spec);
      if (const auto* conv = dyn_cast<CXXConversionDecl>(md);
          conv != nullptr && stringSpec(md->getParent()) != nullptr && viewSpec(conv->getConversionType()) != nullptr)
        return viewFromString(conv->getConversionType(), object);
      if (const auto* spec = stringSpec(md->getParent()))
        return stringCall(c, *md, object, first, *spec);
      if (const auto* spec = vectorSpec(md->getParent()))
        return vectorCall(c, *md, object, first, *spec);
      if (const auto* spec = dequeSpec(md->getParent()))
        return vectorCall(c, *md, object, first, *spec);
      if (const auto* spec = listSpec(md->getParent()))
        return vectorCall(c, *md, object, first, *spec);
      if (const auto* spec = priorityQueueSpec(md->getParent()))
        return priorityQueueCall(c, *md, object, first, *spec);
      if (silverSpanSpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr)
        return spanCall(c, *md, object, first);
      if (viewSpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr) return viewCall(c, *md, object, first);
      if (const auto* spec = variantSpec(md->getParent()))
        return variantCall(c, *md, object, first, *spec);
      if (stdArraySpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr)
        return arrayCall(c, *md, object, first);
    }

    std::string name;
    if (isTrustedCallee(*callee, sm_)) {
      TRY(n, contractFor(*callee));
      name = n;
    } else {
      name = cFunctionName(*callee);
      if (inContract_) out_.contractCallees.insert(usrOf(*callee));
      if (!callee->isDefined()) {  // definierad i en annan TU, eller betrodd via trust-filen
        auto contract = contractFor(*callee);
        out_.externals[name] = contract ? *contract : std::string();
        out_.contracts.emplace(name, trustName(*callee));
      }
    }

    std::string args;
    auto add = [&](const std::string& a) { args += (args.empty() ? "" : ", ") + a; };
    if (object != nullptr) {
      const auto* md = llvm::cast<CXXMethodDecl>(callee);
      if (constSelfPointer(*md)) {  // SLV-59
        if (isThis(object)) {
          if (self_ == Self::none) return fail("'this' outside a method");
          add(selfPointer());
        } else {
          TRY(o, pointerArgument(ctx_.getLValueReferenceType(object->getType().withConst()), object));
          add(o);
        }
      } else if (md->isConst()) {
        if (isThis(object)) {
          if (self_ == Self::none) return fail("'this' outside a method");
          add(selfValue());
        } else {
          TRY(o, expr(object));
          add(o);
        }
      } else {
        TRY(o, address(object));
        add(o);
      }
    }
    // STN-175: std::cyl_bessel_j throws std::domain_error for nu < 0
    // or x < 0 (contracts/std.c). In a try block with a handler for it, the
    // arguments are computed once and the call jumps to the handler then.
    if (std::string tn = trustName(*callee); (tn == "std::cyl_bessel_j" || tn == "std::cyl_bessel_jf") &&
                                              object == nullptr && c.getNumArgs() == 2 && first == 0)
      if (std::optional<std::string> jump = catchJump("std::domain_error", nullptr)) {
        TRY(t0, cType(callee->getParamDecl(0)->getType()));
        TRY(t1, cType(callee->getParamDecl(1)->getType()));
        TRY(a0, expr(c.getArg(0)));
        TRY(a1, expr(c.getArg(1)));
        std::string k = std::to_string(++loops_);
        std::string n0 = "pork_bj0_" + k, n1 = "pork_bj1_" + k;
        return "({ " + t0 + " " + n0 + " = " + a0 + "; " + t1 + " " + n1 + " = " + a1 + "; if (" + n0 + " < 0 || " + n1 +
               " < 0) { " + *jump + " } " + name + "(" + n0 + ", " + n1 + "); })";
      }
    for (unsigned i = first; i < c.getNumArgs(); ++i) {
      unsigned pi = i - first;
      if (pi >= callee->getNumParams()) return fail("variadic call");
      QualType pt = callee->getParamDecl(pi)->getType();
      if (const StringLiteral* lit = stringLiteralArg(c.getArg(i), pt)) {
        add(cStringLiteral(*lit));
      } else if (viaPointer(pt, callee)) {
        TRY(a, pointerArgument(pt, c.getArg(i)));
        add(a);
      } else {
        TRY(a, expr(c.getArg(i)));
        add(a);
      }
    }
    return name + "(" + args + ")";
  }

  // Anrop till en egen konstruktor med objektet `self` (en pekare) först.
  // Ett element i taget med en egen standardkonstruktor ([dcl.init.general]:
  // elementen initieras i ordning från index 0).
  Text constructEach(const CXXConstructExpr& c, const ConstantArrayType& at, const CXXConstructorDecl& ctor) {
    if (ctor.getMinRequiredArguments() != 0 || c.getNumArgs() != 0)
      return fail("array of " + recordName(*ctor.getParent()) + " built by a constructor with arguments");
    TRY(ct, cType(c.getType()));
    std::string k = std::to_string(++loops_);
    std::string t = "pork_ea" + k, i = "pork_ei" + k;
    std::string n = llvm::toString(at.getSize(), 10, false) + "ul";
    TRY(call, constructorCall(ctor, c, "&" + t + ".v[" + i + "]"));
    // Godtyckligt värde före konstruktorerna, aldrig oinitierat (cbmc 6.11.0).
    return "({ " + ct + " " + t + " = " + nondet(ct) + "; for (unsigned long " + i + " = 0; " + i + " < " + n + "; ++" +
           i + ") " + call + "; " + t + "; })";
  }

  Text constructorCall(const CXXConstructorDecl& ctor, const CXXConstructExpr& c, const std::string& self) {
    std::string name = cFunctionName(ctor);
    if (inContract_) out_.contractCallees.insert(usrOf(ctor));
    if (!ctor.isDefined()) {  // i en annan TU: Silver kopplar ihop via USR
      out_.externals[name] = std::string();
      out_.contracts.emplace(name, trustName(ctor));
    }
    std::string args = self;
    for (unsigned i = 0; i < c.getNumArgs(); ++i) {
      if (i >= ctor.getNumParams()) return fail("variadic constructor call");
      QualType pt = ctor.getParamDecl(i)->getType();
      if (const StringLiteral* lit = stringLiteralArg(c.getArg(i), pt)) {
        args += ", " + cStringLiteral(*lit);
      } else if (viaPointer(pt, &ctor)) {
        TRY(a, pointerArgument(pt, c.getArg(i)));
        args += ", " + a;
      } else {
        TRY(a, expr(c.getArg(i)));
        args += ", " + a;
      }
    }
    return name + "(" + args + ")";
  }

  // SLV-77: konstruktorn som std::make_unique<T>(args...) kör: new T(...) i
  // den instansierade kroppen.
  const CXXConstructExpr* makeUniqueConstruct(const FunctionDecl& callee) {
    struct Find : RecursiveASTVisitor<Find> {
      const CXXConstructExpr* found = nullptr;
      bool VisitCXXNewExpr(CXXNewExpr* n) {
        if (found == nullptr) found = n->getConstructExpr();
        return true;
      }
    } find;
    if (const FunctionDecl* def = callee.getDefinition(); def != nullptr && def->hasBody())
      find.TraverseStmt(const_cast<Stmt*>(def->getBody()));
    return find.found;
  }

  // Anropet av T:s konstruktor med make_unique:s argument (de vidarebefordras
  // i ordning): värdeparametrar med kontrollerad konvertering, referenser som
  // i ett vanligt anrop men bara till samma typ.
  Text makeUniqueCall(const CXXConstructorDecl& ctor, const CallExpr& c, const std::string& self) {
    if (c.getNumArgs() != ctor.getNumParams()) return fail("std::make_unique with default arguments (not translated yet)");
    std::string name = cFunctionName(ctor);
    if (inContract_) out_.contractCallees.insert(usrOf(ctor));
    if (!ctor.isDefined()) {
      out_.externals[name] = std::string();
      out_.contracts.emplace(name, trustName(ctor));
    }
    std::string args = self;
    for (unsigned i = 0; i < c.getNumArgs(); ++i) {
      QualType pt = ctor.getParamDecl(i)->getType();
      const Expr* a = c.getArg(i);
      if (pt->isReferenceType()) {
        if (!ctx_.hasSameUnqualifiedType(pt.getNonReferenceType(), a->getType().getNonReferenceType()))
          return fail("std::make_unique with an argument converted to a reference (not translated yet)");
        if (viaPointer(pt, &ctor)) {
          TRY(x, pointerArgument(pt, a));
          args += ", " + x;
        } else {
          TRY(x, expr(a));
          args += ", " + x;
        }
      } else {
        TRY(x, convertedTo(a, pt));
        args += ", " + x;
      }
    }
    return name + "(" + args + ")";
  }

  // SLV-39: initieringslistan som tilldelningar till self->f, i ordning.
  Text ctorInits(const CXXConstructorDecl& ctor) {
    std::string out;
    for (const CXXCtorInitializer* init : ctor.inits()) {
      std::string at = lineOf(init->getSourceLocation());
      const Expr* e = init->getInit();
      if (init->isDelegatingInitializer()) {
        const auto* ce = dyn_cast<CXXConstructExpr>(e->IgnoreImplicit());
        if (ce == nullptr) return fail("delegating initializer");
        TRY(call, constructorCall(*ce->getConstructor(), *ce, "self"));
        out += at + call + ";\n";
        continue;
      }
      if (init->isBaseInitializer()) {
        // En bas utan fält bidrar inget till C-structen, men dess konstruktor
        // kan ha förvillkor och kod (SLV-92): bara en trivial eller implicit
        // standardkonstruktor utan egna baskonstruktorer hoppas över.
        const CXXRecordDecl* base = init->getBaseClass()->getAsCXXRecordDecl();
        if (base != nullptr && base->hasDefinition() && allFields(*base->getDefinition()).empty()) {
          const auto* ce = dyn_cast<CXXConstructExpr>(e->IgnoreImplicit());
          const CXXConstructorDecl* bc = ce == nullptr ? nullptr : ce->getConstructor();
          if (bc != nullptr && (bc->isTrivial() || (!bc->isUserProvided() && bc->isDefaultConstructor() &&
                                                    !baseConstructorProblem(*base->getDefinition()))))
            continue;
          return fail("constructor of the base class " + recordName(*base) + " (not translated yet)");
        }
        return fail("base initializer (not translated yet)");
      }
      const FieldDecl* f = init->getMember();
      if (f == nullptr) return fail("member initializer");
      std::string field = "self->" + f->getNameAsString();
      if (f->getType()->isReferenceType()) {
        const auto* ref = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
        const auto* p = ref == nullptr ? nullptr : dyn_cast<ParmVarDecl>(ref->getDecl());
        if (p == nullptr) return fail("reference field '" + f->getNameAsString() + "'");
        if (!pointers_.contains(p))
          return fail("reference field '" + f->getNameAsString() + "' bound to a const reference parameter");
        out += at + field + " = " + varName(*p, p->getFunctionScopeIndex()) + ";\n";
        continue;
      }
      TRY(x, fieldInit(*f, e));
      out += at + field + " = " + x + ";\n";
    }
    return out;
  }

  Text construct(const CXXConstructExpr& c) {
    const CXXConstructorDecl* ctor = c.getConstructor();
    if (const ConstantArrayType* at = ctx_.getAsConstantArrayType(c.getType())) {
      // `D d[3];` med implicit standardkonstruktor: fältinitierarna i varje
      // element; med en egen: konstruktorn för varje element i tur och ordning.
      if (ctor->isUserProvided() && ctor->isDefaultConstructor() && !sm_.isInSystemHeader(ctor->getLocation()))
        return constructEach(c, *at, *ctor);
      if (ctor->isUserProvided() || !ctor->isDefaultConstructor() || sm_.isInSystemHeader(ctor->getLocation()))
        return fail("array of " + recordName(*ctor->getParent()) + " built by a constructor (not translated yet)");
      std::uint64_t n = at->getSize().getZExtValue();
      if (n > 4096) return fail("array initializer with more than 4096 elements");
      TRY(ct, cType(c.getType()));
      TRY(one, defaultValue(*ctor->getParent()));
      std::string parts;
      for (std::uint64_t k = 0; k < n; ++k) parts += (k == 0 ? "" : ", ") + one;
      return "(" + ct + "){{" + parts + "}}";
    }
    if (const auto* spec = optionalSpec(ctor->getParent()); spec != nullptr && !ctor->isCopyOrMoveConstructor())
      return optionalConstruct(c, *spec);
    if (const auto* spec = expectedSpec(c.getType()); spec != nullptr && !ctor->isCopyOrMoveConstructor())
      return expectedConstruct(c, *spec);
    if (const auto* spec = unexpectedSpec(c.getType()); spec != nullptr && !ctor->isCopyOrMoveConstructor())
      return unexpectedConstruct(c, *spec);
    if (const auto* spec = tupleSpec(ctor->getParent())) return tupleConstruct(c, *spec);
    if (uniqueSpec(c.getType()) != nullptr) return uniqueConstruct(c);
    // std::array<P, N> a; med P en klass: P:s standardkonstruktor för varje
    // element (den egna i tur och ordning, annars fältinitierarna).
    if (const ConstantArrayType* at = ownedArray(c.getType());
        at != nullptr && stdArraySpec(c.getType()) != nullptr && c.getNumArgs() == 0 && ctor->isDefaultConstructor() &&
        !ctor->isUserProvided()) {
      const CXXRecordDecl* el = at->getElementType()->getAsCXXRecordDecl();
      if (el != nullptr && el->hasDefinition() && !sm_.isInSystemHeader(el->getLocation())) {
        for (const CXXConstructorDecl* ec : el->getDefinition()->ctors())
          if (ec->isDefaultConstructor() && ec->isUserProvided()) return constructEach(c, *at, *ec);
        TRY(ct, cType(c.getType()));
        TRY(one, defaultValue(*el->getDefinition()));
        std::string parts;
        for (std::uint64_t k = 0; k < at->getSize().getZExtValue() && k < 4096; ++k)
          parts += (k == 0 ? "" : ", ") + one;
        return "(" + ct + "){{" + parts + "}}";
      }
    }
    if (const auto* spec = variantSpec(ctor->getParent())) {
      if (ctor->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
      if (c.getNumArgs() == 0) return variantDefault(*spec);
      if (c.getNumArgs() == 1) {
        auto k = altIndex(*spec, c.getArg(0)->getType());
        if (!k) return std::unexpected(k.error());
        TRY(x, expr(c.getArg(0)));
        return variantOf(*spec, *k, x);
      }
      return fail("constructor of " + recordName(*spec));
    }
    if (viewSpec(c.getType()) != nullptr) return viewConstruct(c);
    if (silverSpanSpec(c.getType()) != nullptr) {
      if (const Expr* src = spanSource(&c, ctx_)) return spanFrom(c.getType(), src);
      // a span from a std::vector that is a path points into its data
      // (also std::span<T>, whose writes then change the vector), and a span
      // parameter or local becomes a span of const elements or of dynamic
      // extent with the same data.
      if (c.getNumArgs() == 1) {
        const auto* to = silverSpanSpec(c.getType());
        const Expr* src = c.getArg(0)->IgnoreParenImpCasts();
        if (isStdVectorOf(src->getType(), spanElement(*to), ctx_) && isPath(src) && !spanExtent(*to)) {
          TRY(t, cType(c.getType()));
          TRY(v, expr(src));
          return "((" + t + "){" + v + ".size, " + v + ".data})";
        }
        const Expr* arg = c.getArg(0);
        if (const auto* from = silverSpanSpec(arg->getType());
            from != nullptr && (silverSpanParam(arg) != nullptr || silverSpanLocal(arg) != nullptr) &&
            ctx_.hasSameUnqualifiedType(spanElement(*from), spanElement(*to)) && (writableSpan(*from) || !writableSpan(*to)) &&
            (!spanExtent(*to) || spanExtent(*to) == spanExtent(*from))) {
          if (ctx_.hasSameUnqualifiedType(arg->getType(), c.getType())) return expr(arg);
          TRY(t, cType(c.getType()));
          TRY(v, expr(arg));
          return "((" + t + "){" + v + ".size, " + v + ".data})";
        }
      }
      // SLV-96: kopia av en annan lokal span (`u = t`), till samma typ eller
      // till dynamisk storlek. Källan skapades bara på sätten i SLV-96, så
      // size <= gränsen gäller också för kopian, och Stone håller det den
      // pekar in i vid liv.
      if (c.getNumArgs() == 1 && silverSpanLocal(c.getArg(0)) != nullptr) {
        const Expr* src = c.getArg(0);
        const auto* from = silverSpanSpec(src->getType());
        const auto* to = silverSpanSpec(c.getType());
        if (ctx_.hasSameUnqualifiedType(src->getType(), c.getType())) return expr(src);
        if (!spanExtent(*to) && ctx_.hasSameUnqualifiedType(spanElement(*from), spanElement(*to))) {
          TRY(t, cType(c.getType()));
          TRY(v, expr(src));
          return "((" + t + "){" + v + ".size, " + v + ".data})";
        }
      }
      // En standardkonstruerad span med dynamisk storlek är tom ([span.cons]/2).
      if (c.getNumArgs() == 0 && !spanExtent(*silverSpanSpec(c.getType()))) {
        TRY(t, cType(c.getType()));
        return "((" + t + "){0ul, 0})";
      }
      if (c.getNumArgs() == 1) {
        // SLV-68: från en ägd array (T[N] eller std::array<T, N>, en väg) pekar
        // spanen in i arrayens struct. N > --vector-bound avvisas: den anropade
        // funktionens bevis antar size <= gränsen.
        const Expr* src = c.getArg(0)->IgnoreParenImpCasts();
        if (const ConstantArrayType* at = ownedArray(src->getType());
            at != nullptr && isPath(src) &&
            ctx_.hasSameUnqualifiedType(at->getElementType(), spanElement(*silverSpanSpec(c.getType())))) {
          uint64_t n = at->getSize().getZExtValue();
          if (n > capacity())
            return fail("std::span from an array of " + std::to_string(n) + " elements above --vector-bound + --vector-growth");
          TRY(t, cType(c.getType()));
          TRY(a, expr(src));
          return "((" + t + "){" + std::to_string(n) + "ul, (" + a + ").v})";
        }
      }
      return fail("constructor of " + recordName(*ctor->getParent()));
    }
    if (priorityQueueSpec(ctor->getParent()) != nullptr) {
      if (ctor->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
      // Utan argument (jämföraren och behållaren som standardargument): tom.
      bool defaults = true;
      for (const Expr* a : c.arguments()) defaults = defaults && isa<CXXDefaultArgExpr>(a);
      if (defaults) return zero(c.getType());
      return fail("std::priority_queue constructor with arguments (not translated yet)");
    }
    if (const auto* spec = sequenceSpec(ctor->getParent())) {
      if (ctor->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
      if (c.getNumArgs() == 0) return zero(c.getType());
      // std::string(v) med en vy (SLV-45).
      if (stringSpec(spec) != nullptr && c.getNumArgs() >= 1 && viewSpec(c.getArg(0)->getType()) != nullptr &&
          (c.getNumArgs() == 1 || isa<CXXDefaultArgExpr>(c.getArg(1))))
        return stringFromView(c.getType(), c.getArg(0));
      // SLV-47: basic_string(n, c) och vector(n, x): n kopior; vector(n): n
      // värdeinitierade element. Allokatorn som standardargument.
      if (std::optional<Text> filled = countConstruct(c, *spec)) return *filled;
      // vector{a, b, c} och string{'a', 'b'}: initializer_list-konstruktorn.
      if (std::optional<Text> listed = listConstruct(c, *spec)) return *listed;
      // T(first, last) is a range inserted into an empty sequence
      // ([sequence.reqmts]); the allocator as a default argument.
      if ((c.getNumArgs() == 2 || (c.getNumArgs() == 3 && isa<CXXDefaultArgExpr>(c.getArg(2)))) &&
          !isa<CXXDefaultArgExpr>(c.getArg(1)) && !c.getArg(0)->getType()->isIntegerType() &&
          ctx_.hasSameUnqualifiedType(c.getArg(0)->getType(), c.getArg(1)->getType())) {
        TRY(ct, cType(c.getType()));
        TRY(z, zero(c.getType()));
        std::string t = "pork_rc" + std::to_string(++loops_);
        TRY(ins, rangeInsert(t, *spec, sequenceName(*spec), ctor->getNameAsString(), "0ul", c.getArg(0), c.getArg(1)));
        return "({ " + ct + " " + t + " = " + z + "; (void)" + ins + "; " + t + "; })";
      }
      // std::string s = "abc" (och en temporär till const std::string&).
      if (stringSpec(spec) != nullptr && c.getNumArgs() >= 1 && ctor->getNumParams() >= 1)
        if (const StringLiteral* lit = stringLiteralArg(c.getArg(0), ctor->getParamDecl(0)->getType()))
          if (c.getNumArgs() == 1 || isa<CXXDefaultArgExpr>(c.getArg(1))) return stringLiteral(*spec, *lit);
      return fail("constructor of " + recordName(*ctor->getParent()));
    }
    if (ctor->isCopyOrMoveConstructor() && (ctor->isTrivial() || !ctor->isUserProvided()) &&
        c.getNumArgs() == 1) {
      if (userMove(c.getType()))  // SLV-76: den implicita flytten kör en egen
        return fail("implicit copy or move of " + c.getType().getAsString() +
                    ", which runs a user-provided move constructor (not translated yet)");
      return movedValue(c.getArg(0));
    }
    // SLV-39: egen konstruktor -> en temporär som konstruktorn fyller i
    // (SLV-76: också en egen flyttkonstruktor; källan skickas som pekare).
    if (ctor->isUserProvided() && (!ctor->isCopyOrMoveConstructor() || ctor->isMoveConstructor()) &&
        !sm_.isInSystemHeader(ctor->getLocation())) {
      TRY(ct, cType(c.getType()));
      std::string tmp = "pork_c" + std::to_string(++loops_);
      TRY(call, constructorCall(*ctor, c, "&" + tmp));
      // Godtyckligt värde före konstruktorn, aldrig oinitierat (cbmc 6.11.0).
      return "({ " + ct + " " + tmp + " = " + nondet(ct) + "; " + call + "; " + tmp + "; })";
    }
    // SLV-87: värdeinitiering nollställer och kör sedan den implicita
    // konstruktorn (standardinitierarna): nollor bara när den är trivial.
    if (c.getNumArgs() == 0 && c.requiresZeroInitialization())
      return ctor->isTrivial() ? zero(c.getType()) : valueInit(c.getType());
    // STN-17: `P p;` med trivial standardkonstruktor är obestämd; Stone
    // har krävt att varje fält skrivs innan det läses. Godtyckligt värde, aldrig
    // ett oinitierat objekt i C (cbmc: falska motexempel vid unionkopior).
    if (ctor->isDefaultConstructor() && ctor->isTrivial() && !ctor->getParent()->field_empty() &&
        !sm_.isInSystemHeader(ctor->getLocation())) {
      TRY(ct, cType(ctx_.getCanonicalTagType(ctor->getParent())));
      return nondet(ct);
    }
    if (ctor->isDefaultConstructor() && !ctor->isUserProvided() && !sm_.isInSystemHeader(ctor->getLocation()))
      return defaultValue(*ctor->getParent());
    return fail("constructor of " + recordName(*ctor->getParent()));
  }

  // T x; med implicit standardkonstruktor: fältinitierarna (Stone har krävt
  // att varje fält har en, är en sådan klass, eller en betrodd typ som
  // optional/vector, vars standardvärde är tomt).
  Text defaultValue(const CXXRecordDecl& rd) {
    if (auto p = baseConstructorProblem(rd)) return fail(*p);
    TRY(ct, cType(ctx_.getCanonicalTagType(&rd)));
    // SLV-87: designerat, i structens ordning (basernas fält först).
    std::string parts;
    for (const FieldDecl* f : allFields(rd)) {
      std::string v;
      if (f->hasInClassInitializer()) {
        TRY(x, fieldInit(*f, f->getInClassInitializer()));
        v = x;
      } else if (optionalSpec(f->getType()) || sequenceSpec(f->getType())) {
        TRY(z, zero(f->getType()));
        v = z;
      } else if (const auto* spec = variantSpec(f->getType())) {
        TRY(x, variantDefault(*spec));
        v = x;
      } else if (const CXXRecordDecl* sub = f->getType()->getAsCXXRecordDecl(); sub != nullptr && sub->hasDefinition()) {
        TRY(x, defaultValue(*sub->getDefinition()));
        v = x;
      } else {
        return fail("field '" + f->getNameAsString() + "' of " + recordName(rd) + " has no initializer");
      }
      parts += (parts.empty() ? "." : ", .") + f->getNameAsString() + " = " + v;
    }
    if (parts.empty()) return "(" + ct + "){0}";
    return "(" + ct + "){" + parts + "}";
  }

  Text initList(const InitListExpr& il) {
    if (il.isTransparent()) return expr(il.getInit(0));
    std::vector<const Expr*> inits(il.inits().begin(), il.inits().end());
    return aggregateInit(il.getType(), inits, il.hasArrayFiller() ? il.getArrayFiller() : nullptr);
  }

  // SLV-102: `Label("tag")`, `int a[3](1, 2)` ([dcl.init.general]/16.6.2.2):
  // samma fält som `Label{"tag"}`. Clang fyller i de utelämnade fälten
  // (standardinitierare eller värdeinitiering) som i listan. Skillnaderna
  // (narrowing tillåts, en temporär får inte längre livstid) syns inte i C:
  // konverteringarna står i trädet, och referensfält avböjs som för listan.
  Text parenListInit(const CXXParenListInitExpr& pl) {
    QualType t = pl.getType();
    if (t->isUnionType())
      return fail("aggregate initialisation with parentheses of a union " + quotedSource(pl.getSourceRange()) + " at " +
                  where(pl.getBeginLoc()) + " (not translated yet)");
    std::vector<const Expr*> inits(pl.getInitExprs().begin(), pl.getInitExprs().end());
    return aggregateInit(t, inits, pl.getArrayFiller());
  }

  // Ett aggregat av typen t från dess initierare (InitListExpr eller
  // CXXParenListInitExpr): för en array elementen och fyllnaden, för en
  // klass alla fält i ordning.
  Text aggregateInit(QualType t, const std::vector<const Expr*>& inits, const Expr* filler) {
    unsigned count = static_cast<unsigned>(inits.size());
    // std::array<T, N>{...}: listan för det enda fältet (T[N]) är structen.
    if (stdArraySpec(t) != nullptr && ownedArray(t) != nullptr) {
      // SLV-79: std::array<T, 0>{}: fältet är en tom struct i libstdc++ (inga element att initiera).
      if (count == 0 || ownedArray(t)->getSize() == 0) return zero(t);
      if (count != 1) return fail("initializer list of " + t.getAsString());
      return expr(inits[0]);
    }
    if (const ConstantArrayType* at = ctx_.getAsConstantArrayType(t)) {
      // SLV-44: `{1, 2}` för int[3]. Saknade element är fyllnaden; är den
      // värdeinitiering räcker C:s egen nollfyllnad.
      TRY(ct, cType(t));
      std::uint64_t n = at->getSize().getZExtValue();
      bool zeroFill = filler == nullptr || isa<ImplicitValueInitExpr>(filler);
      std::string parts;
      for (std::uint64_t k = 0; k < n; ++k) {
        if (k >= count && zeroFill) break;
        if (k >= 4096) return fail("array initializer with more than 4096 elements");
        TRY(x, expr(k < count ? inits[k] : filler));
        parts += (parts.empty() ? "" : ", ") + x;
      }
      if (parts.empty()) return "(" + ct + "){0}";
      return "(" + ct + "){{" + parts + "}}";
    }
    if (t.getCanonicalType()->getAsCXXRecordDecl() == nullptr) {
      if (count == 0) return zero(t);
      return expr(inits[0]);
    }
    TRY(ct, cType(t));
    if (count == 0) return "(" + ct + "){0}";
    // Den platta C-structen (allFields) har basens fält först, men listan har
    // basen som ett eget element: positionerna skulle inte stämma (SLV-2).
    if (t.getCanonicalType()->getAsCXXRecordDecl()->getNumBases() != 0)
      return fail("initializer list of a class with base classes (not translated yet)");
    // STN-158: ett referensfält är en pekare i C-structen, och listan binder
    // det till ett objekt (inte ett värde). Inte översatt än.
    for (const FieldDecl* f : t.getCanonicalType()->getAsCXXRecordDecl()->fields()) {
      if (f->getType()->isReferenceType())
        return fail("initializer list of a class with a reference field (not translated yet)");
    }
    std::string parts;
    std::vector<const FieldDecl*> fs(t.getCanonicalType()->getAsCXXRecordDecl()->field_begin(),
                                     t.getCanonicalType()->getAsCXXRecordDecl()->field_end());
    for (std::size_t k = 0; k < inits.size(); ++k) {
      if (k < fs.size() && unusedPointer(fs[k])) {  // SLV-117: only null
        TRY(x, fieldInit(*fs[k], inits[k]));
        parts += (parts.empty() ? "" : ", ") + x;
        continue;
      }
      TRY(x, expr(inits[k]));
      parts += (parts.empty() ? "" : ", ") + x;
    }
    return "(" + ct + "){" + parts + "}";
  }

  // --- Satser ---------------------------------------------------------------

  // Meddelanden (SLV-106): källtexten inom '' på en
  // rad, förkortad till 40 tecken, och platsen som "fil:rad" (filnamnet utan
  // katalog, som bevisarens platser).
  std::string quotedSource(SourceRange range) {
    CharSourceRange r = clang::Lexer::makeFileCharRange(CharSourceRange::getTokenRange(range), sm_, ctx_.getLangOpts());
    std::string text = clang::Lexer::getSourceText(r, sm_, ctx_.getLangOpts()).str();
    std::string flat;
    for (char ch : text) {
      bool space = ch == ' ' || ch == '\n' || ch == '\t' || ch == '\r';
      if (space && (flat.empty() || flat.back() == ' ')) continue;
      flat += space ? ' ' : ch;
    }
    while (!flat.empty() && flat.back() == ' ') flat.pop_back();
    if (flat.size() > 40) flat = flat.substr(0, 37) + "...";
    return "'" + flat + "'";
  }

  std::string where(SourceLocation loc) {
    PresumedLoc p = sm_.getPresumedLoc(sm_.getExpansionLoc(loc));
    if (p.isInvalid()) return "an unknown place";
    return llvm::sys::path::filename(p.getFilename()).str() + ":" + std::to_string(p.getLine());
  }

  // Uttryckets text i källan (för meddelanden), också inne i ett makroargument.
  std::string sourceText(const Expr& e) {
    CharSourceRange r = clang::Lexer::makeFileCharRange(CharSourceRange::getTokenRange(e.getSourceRange()), sm_,
                                                        ctx_.getLangOpts());
    return clang::Lexer::getSourceText(r, sm_, ctx_.getLangOpts()).str();
  }

  std::string lineOf(SourceLocation loc) {
    PresumedLoc p = sm_.getPresumedLoc(sm_.getExpansionLoc(loc));
    if (p.isInvalid()) return "";
    return "#line " + std::to_string(p.getLine()) + " " + quoted(p.getFilename()) + "\n";
  }

  // Självtestet att varje sats nås inom modellens gränser
  // (--vector-bound). En markör före satsen, bara i självtestets program
  // (PORK_REACH_<namn>): en markör som inte nås fäller Silver. Inte före
  // block, etiketter, assert eller throw (beviset ska visa att de senare
  // inte nås).
  static bool unreachableCall(const Expr* e) {
    const auto* c = dyn_cast<CallExpr>(e->IgnoreParenImpCasts());
    const FunctionDecl* f = c != nullptr ? c->getDirectCallee() : nullptr;
    return f != nullptr && f->getQualifiedNameAsString() == "std::unreachable";
  }

  std::string reached(const Stmt* s) {
    s = withoutHints(s);
    if (s == nullptr || isa<CompoundStmt, NullStmt, SwitchCase>(s)) return "";
    // SLV-43, STN-175: like a throw, a handler is what the proof may show is
    // never entered; when it is entered its statements are checked as usual.
    if (handlerDepth_ > 0) return "";
    if (assertMacro(s, sm_, ctx_.getLangOpts())) return "";
    if (const auto* e = dyn_cast<Expr>(s)) {
      const Expr* inner = e;
      if (const auto* fe = dyn_cast<FullExpr>(inner)) inner = fe->getSubExpr();
      if (isa<CXXThrowExpr>(inner->IgnoreParens()) || unreachableCall(inner)) return "";
    }
    PresumedLoc p = sm_.getPresumedLoc(sm_.getExpansionLoc(s->getBeginLoc()));
    if (p.isInvalid()) return "";
    auto [it, fresh] = reachIds_.try_emplace(s, static_cast<unsigned>(out_.reach.size()));
    unsigned id = it->second;
    if (fresh) out_.reach.push_back({p.getLine(), p.getColumn(), harmless(s)});
    return "#ifdef " + reachMacro(out_.name) + "\n" + lineOf(s->getBeginLoc()) + "__CPROVER_assert(0, " +
           quoted(std::string(kReachMarker) + " " + out_.name + " " + std::to_string(id)) + ");\n#endif\n";
  }

  // SLV-70: en sats som inte kan ge ett körtidsfel: `return;` eller `return`
  // av en konstant utan sidoeffekter, vars värde ryms i returtypen.
  bool harmless(const Stmt* s) const {
    const auto* r = dyn_cast<ReturnStmt>(s);
    if (r == nullptr) return false;
    const Expr* v = r->getRetValue();
    if (v == nullptr) return true;
    if (v->HasSideEffects(ctx_)) return false;
    Expr::EvalResult outer;
    if (!v->EvaluateAsRValue(outer, ctx_) || outer.HasSideEffects || outer.HasUndefinedBehavior) return false;
    if (!outer.Val.isInt()) return outer.Val.isFloat();
    Expr::EvalResult inner;
    if (!v->IgnoreParenImpCasts()->EvaluateAsRValue(inner, ctx_) || !inner.Val.isInt()) return false;
    return llvm::APSInt::isSameValue(inner.Val.getInt(), outer.Val.getInt());
  }

  // En gren eller loopkropp: en ensam sats får block, så att markören hör till grenen.
  Text branch(const Stmt* s) {
    if (s == nullptr) return std::string();
    TRY(b, stmt(s));
    std::string mark = reached(s);
    return mark.empty() ? b : "{\n" + mark + b + "}\n";
  }

  // STN-170 (Silver): en utskriftssats har inget eget körtidsfel. Det som
  // skrivs är ingenting i programmets data; argumenten utvärderas och bevisas
  // som andra uttryck (SLV-108: `({ int d = (w * h); ... })`). Att skrivningen lyckas och inte
  // kastar (std::println: std::system_error) ingår i antagandet `output ...`
  // och i betron på std::println. Inte en std::ostream&-parameter eller en
  // egen inserterare än. nullopt: ingen utskriftssats.
  std::optional<Text> outputStatement(const Expr* e) {
    e = e->IgnoreParenImpCasts();
    std::vector<const Expr*> values;
    if (insertionStep(e) != nullptr) {
      std::string stream = insertionStream(e);
      if (stream.empty()) return std::nullopt;
      if (stream == "std::ostream&")
        return Text(fail("output to a std::ostream& parameter is not translated yet (STN-170)"));
      if (stream == "std::iostream&")
        return Text(fail("output to a std::iostream& parameter is not translated yet (STN-171)"));
      if (stream == "std::ofstream" || stream == "std::ostringstream" || stream == "std::stringstream" ||
          stream == "std::fstream")
        return Text(fail("output to a local " + stream + " is not translated yet (STN-170)"));
      for (const Expr* x = e; const CXXOperatorCallExpr* oc = insertionStep(x->IgnoreParenImpCasts());
           x = oc->getArg(0)) {
        const FunctionDecl* fd = oc->getDirectCallee();
        if (!sm_.isInSystemHeader(fd->getLocation()))
          return Text(fail("a user inserter '" + displayName(*fd) + "' is not translated yet (STN-170)"));
        values.push_back(oc->getArg(1));
      }
      std::reverse(values.begin(), values.end());
    } else if (const auto* call = dyn_cast<CallExpr>(e)) {
      const FunctionDecl* fd = call->getDirectCallee();
      if (fd == nullptr || !sm_.isInSystemHeader(fd->getLocation())) return std::nullopt;
      std::string n = fd->getQualifiedNameAsString();
      if (n != "std::print" && n != "std::println" && n != "fmt::print" && n != "fmt::println") return std::nullopt;
      if (call->getNumArgs() > 0 && !streamParameter(call->getArg(0)).empty())
        return Text(fail("output to a std::ostream& parameter is not translated yet (STN-170)"));
      for (const Expr* a : call->arguments()) {
        // std::println(std::cout, ...): strömmen är ingenting i programmets data.
        if (standardFile(a) || !standardStream(a).empty() || formatStringFromLiteral(withoutConversions(a))) continue;
        values.push_back(a);
      }
    } else {
      return std::nullopt;
    }
    std::string out;
    for (const Expr* v : values) {
      const Expr* x = v->IgnoreParenImpCasts();
      if (const auto* dr = dyn_cast<DeclRefExpr>(x); dr != nullptr && isa<FunctionDecl>(dr->getDecl())) continue;
      if (isa<StringLiteral, CharacterLiteral>(x)) continue;
      if (const auto* m = dyn_cast<CallExpr>(v->IgnoreImplicit()); m != nullptr && m->getNumArgs() == 1)
        if (const FunctionDecl* fd = m->getDirectCallee(); fd != nullptr && sm_.isInSystemHeader(fd->getLocation())) {
          std::string mn = fd->getQualifiedNameAsString();
          if (mn == "std::setw" || mn == "std::setfill" || mn == "std::setprecision") x = m->getArg(0);
        }
      TRY(t, expr(x));
      out += discarded(x, t) + ";\n";  // SLV-108
    }
    return Text(out.empty() ? std::string(";\n") : out);
  }

  Text stmt(const Stmt* s) {
    s = withoutHints(s);
    if (s == nullptr) return std::string();
    // SLV-74: break och continue lämnar omfången innanför loopen/switchen.
    bool loop = isa<WhileStmt, DoStmt, ForStmt, CXXForRangeStmt>(s), sw = isa<SwitchStmt>(s);
    struct Depths {
      std::vector<std::size_t>* b = nullptr;
      std::vector<std::size_t>* c = nullptr;
      ~Depths() {
        if (b != nullptr) b->pop_back();
        if (c != nullptr) c->pop_back();
      }
    } depths;
    if (loop || sw) {
      breakDepth_.push_back(scopes_.size());
      depths.b = &breakDepth_;
    }
    if (loop) {
      continueDepth_.push_back(scopes_.size());
      depths.c = &continueDepth_;
    }
    std::string at = lineOf(s->getBeginLoc());
    if (auto a = assertMacro(s, sm_, ctx_.getLangOpts())) {  // som SPARK:s pragma Assert
      TRY(c, expr(a->condition));
      return at + "__CPROVER_assert(" + c + ", " + quoted("assertion '" + a->text + "'") + ");\n";
    }
    if (const auto* e = dyn_cast<Expr>(s)) {
      // SLV-43: ett kast (STN-83) är ett körtidsfel i Silver: beviset ska visa
      // att satsen inte nås under förvillkoren (som raise i SPARK). Vägen
      // slutar där.
      const Expr* inner = e;
      if (const auto* fe = dyn_cast<FullExpr>(inner)) inner = fe->getSubExpr();
      if (const auto* te = dyn_cast<CXXThrowExpr>(inner->IgnoreParens())) {
        std::string type = "an exception";
        if (const Expr* op = te->getSubExpr())
          if (const CXXRecordDecl* rd = op->getType()->getAsCXXRecordDecl()) type = rd->getQualifiedNameAsString();
        // STN-175: in a try block with a handler for it, a jump to the
        // handler. The exception object is not translated: its arguments
        // shall be literals (nothing in them can fail).
        const CXXRecordDecl* thrownClass = te->getSubExpr() ? te->getSubExpr()->getType()->getAsCXXRecordDecl() : nullptr;
        if (te->getSubExpr() != nullptr && thrownClass != nullptr && literalArguments(te->getSubExpr()) &&
            quietConstruction(te->getSubExpr()))
          if (std::optional<std::string> jump = catchJump(thrownClass->getQualifiedNameAsString(), thrownClass))
            return "{\n" + at + *jump + "\n}\n";
        // Ett block: som ensam gren i en if gäller antagandet bara där.
        return "{\n" + at + "__CPROVER_assert(0, " + quoted("throw " + type + " is reachable") + ");\n__CPROVER_assume(0);\n}\n";
      }
      // [utility.unreachable]: reaching std::unreachable() is
      // undefined; the proof shows it is not reached, as for a throw.
      if (unreachableCall(inner))
        return "{\n" + at + "__CPROVER_assert(0, " + quoted("std::unreachable may be reached") + ");\n__CPROVER_assume(0);\n}\n";
      if (auto out = outputStatement(inner)) {
        if (!*out) return *out;
        return at + **out;
      }
      TRY(x, expr(e));
      return at + (keepsItself(e) ? x : discarded(e, x)) + ";\n";  // SLV-108
    }
    if (const auto* cs = dyn_cast<CompoundStmt>(s)) {
      std::string out = "{\n";
      scopes_.emplace_back();
      struct Leave {
        std::vector<std::vector<std::string>>& s;
        ~Leave() { s.pop_back(); }
      } leave{scopes_};
      for (const Stmt* child : cs->body()) {
        directChild_ = withoutHints(child);
        TRY(c, stmt(child));
        out += reached(child) + c;
      }
      return out + destroyFrom(scopes_.size() - 1) + "}\n";  // SLV-74: blockets slut
    }
    if (isa<NullStmt>(s)) return at + ";\n";
    if (isa<BreakStmt>(s)) {
      std::string d = breakDepth_.empty() ? "" : destroyFrom(breakDepth_.back());
      return d.empty() ? at + "break;\n" : "{\n" + d + at + "break;\n}\n";
    }
    if (isa<ContinueStmt>(s)) {
      std::string d = continueDepth_.empty() ? "" : destroyFrom(continueDepth_.back());
      return d.empty() ? at + "continue;\n" : "{\n" + d + at + "continue;\n}\n";
    }
    // SLV-76: med NRVO kan kompilatorn hoppa över flyttkonstruktorn eller köra den.
    if (const auto* r = dyn_cast<ReturnStmt>(s);
        r != nullptr && r->getNRVOCandidate() != nullptr && userMove(r->getNRVOCandidate()->getType()))
      return fail("return of a local whose type has a user-provided move constructor (elision is optional)");
    if (const auto* r = dyn_cast<ReturnStmt>(s); r != nullptr && !destroyFrom(0).empty()) {
      // SLV-74: värdet räknas ut, sedan förstörs lokalerna, sedan eftervillkoret.
      // En lokal med egen destruktor som returneras kan vara elided (NRVO) eller
      // kopierad och förstörd: översätts inte.
      if (const Expr* v = r->getRetValue()) {
        const Expr* e = v->IgnoreImplicit();
        if (const auto* ce = dyn_cast<CXXConstructExpr>(e); ce != nullptr && ce->getNumArgs() == 1)
          e = ce->getArg(0)->IgnoreImplicit();  // kopia eller flytt av en lokal
        const auto* dr = dyn_cast<DeclRefExpr>(e);
        const VarDecl* nrvo = r->getNRVOCandidate();
        if ((nrvo != nullptr && destroys(nrvo->getType())) ||
            (dr != nullptr && isa<VarDecl>(dr->getDecl()) && destroys(dr->getType())))
          return fail("return of a local whose destruction runs a user-provided destructor (not translated yet)");
      }
      std::string d = destroyFrom(0);
      if (r->getRetValue() == nullptr) return "{\n" + d + at + postCheck_ + "\nreturn;\n}\n";
      TRY(rt, returnCType());
      TRY(x, returnValue(r->getRetValue()));
      return "{\n" + at + rt + " pork_result = " + x + ";\n" + d + at + postCheck_ + "\nreturn pork_result;\n}\n";
    }
    if (const auto* r = dyn_cast<ReturnStmt>(s)) {
      if (postCheck_.empty()) {
        if (r->getRetValue() == nullptr) return at + "return;\n";
        TRY(x, returnValue(r->getRetValue()));
        return at + "return " + x + ";\n";
      }
      if (r->getRetValue() == nullptr) return "{\n" + at + postCheck_ + "\nreturn;\n}\n";
      TRY(rt, returnCType());
      TRY(x, returnValue(r->getRetValue()));
      return "{\n" + at + rt + " pork_result = " + x + ";\n" + at + postCheck_ + "\nreturn pork_result;\n}\n";
    }
    if (const auto* d = dyn_cast<DeclStmt>(s)) {
      std::string out;
      for (const Decl* decl : d->decls()) {
        if (isa<StaticAssertDecl>(decl)) continue;  // STN-64
        if (isa<UsingDecl, UsingDirectiveDecl>(decl)) continue;  // STN-81: bara namnuppslagning
        if (localDataStruct(*decl)) continue;  // STN-14: typen skrivs av cType som andra structar
        // SLV-102: `using T = ...;`, `typedef ... T;`: ingen C-kod, cType ser
        // igenom aliaset där det används. (En variabel längd har Stone avböjt.)
        if (isa<TypedefNameDecl>(decl)) continue;
        const auto* vd = dyn_cast<VarDecl>(decl);
        if (vd == nullptr)
          return fail("local declaration of " + std::string(decl->getDeclKindName()) + " " +
                      (isa<NamedDecl>(decl) ? "'" + cast<NamedDecl>(decl)->getNameAsString() + "' " : "") + "at " +
                      where(decl->getLocation()) + " is not supported; move it out of the function");
        TRY(v, local(*vd));
        out += at + v;
        // SLV-74: en lokal med egen destruktor förstörs vid blockets slut.
        if (!vd->getType()->isReferenceType() && destroys(vd->getType())) {
          std::string n = varName(*vd);
          const CXXDestructorDecl* dd = directDestructor(vd->getType());
          const auto* uspec = uniqueSpec(vd->getType());
          if (dd == nullptr && uspec == nullptr)
            return fail("local '" + n + "' whose destruction runs a user-provided destructor of a member or base (not translated yet)");
          if (vd->isStaticLocal() || scopes_.empty() || s != directChild_)
            return fail("local '" + n + "' with a user-provided destructor outside a block (not translated yet)");
          if (dd != nullptr) {
            scopes_.back().push_back(destructorCall(*dd, "&" + n));
          } else {  // SLV-77: en unique_ptr förstör det den äger
            TRY(destroy, ownedDestruction(uspec->getTemplateArgs()[0].getAsType(), n));
            scopes_.back().push_back(destroy + ";\n");
          }
        }
      }
      return out;
    }
    if (const auto* i = dyn_cast<IfStmt>(s)) {
      // SLV-61: vid körning tas else-grenen i `if consteval` och then-grenen i
      // `if !consteval` ([stmt.if]); bara den översätts och bevisas.
      if (i->isConsteval()) {
        const Stmt* run = i->isNegatedConsteval() ? i->getThen() : i->getElse();
        if (run == nullptr) return std::string();
        TRY(b, branch(run));
        return at + "{\n" + b + "}\n";
      }
      // SLV-63: i `if constexpr` finns bara den valda grenen ([stmt.if]); den
      // bortvalda är ingen kod vid körning och räknas inte som död (SLV-52).
      // Init-satsen och villkorsvariabeln körs ändå.
      if (std::optional<const Stmt*> kept = i->getNondiscardedCase(ctx_);
          kept && i->getConditionVariableDeclStmt() == nullptr) {
        std::string out;
        if (i->getInit() != nullptr) {
          TRY(x, stmt(i->getInit()));
          out += x;
        }
        if (*kept != nullptr) {
          TRY(b, branch(*kept));
          out += b;
        }
        return at + "{\n" + out + "}\n";
      }
      std::string init;
      if (i->getInit() != nullptr) {
        TRY(x, stmt(i->getInit()));
        init = x;
      }
      if (i->getConditionVariableDeclStmt() != nullptr) {
        TRY(x, stmt(i->getConditionVariableDeclStmt()));
        init += x;
      }
      TRY(c, expr(i->getCond()));
      TRY(t, branch(i->getThen()));
      TRY(e, branch(i->getElse()));
      std::string out = at + "if (" + c + ")\n" + t + (i->getElse() ? "else\n" + e : "");
      return init.empty() ? out : "{\n" + init + out + "}\n";
    }
    if (const auto* w = dyn_cast<WhileStmt>(s)) {
      if (w->getConditionVariable() != nullptr) return fail("while with a condition variable");
      if (!unrolling_)
        if (std::optional<Induction> ind = induction(*w)) {  // SLV-125
          TRY(proof, inductionLoop(*ind, at));
          return orUnrolled(proof, *w);
        }
      TRY(c, loopCondition(w->getCond()));
      TRY(b, branch(w->getBody()));
      LoopCounter n = loopCounter(at, false, std::nullopt, {}, iteratorCondition(w->getCond()));
      return "{\n" + n.decl + at + "while (" + c + ")\n" + loopBody(n.check + b) + "}\n";
    }
    if (const auto* d = dyn_cast<DoStmt>(s)) {
      TRY(b, branch(d->getBody()));
      TRY(c, expr(d->getCond()));
      std::string condAt = lineOf(d->getCond()->getBeginLoc());  // villkoret står efter kroppen
      LoopCounter n = loopCounter(condAt, true);
      return "{\n" + n.decl + at + "do\n" + loopBody(n.check + b) + condAt + "while (" + c + ");\n}\n";
    }
    if (const auto* f = dyn_cast<ForStmt>(s)) {
      if (f->getConditionVariable() != nullptr) return fail("for with a condition variable");
      if (auto loop = array_positions::permittedLoop(*f, ctx_)) return positionLoop(*f, *loop, at);  // STN-191
      if (!unrolling_) {
        if (std::optional<Induction> ind = induction(*f)) {  // SLV-125
          TRY(proof, inductionLoop(*ind, at));
          return orUnrolled(proof, *f);
        }
        if (std::optional<SearchFor> sf = searchFor(*f)) {  // SLV-127
          TRY(proof, searchLoop(*f, *sf, at));
          return orUnrolled(proof, *f, true);
        }
      }
      TRY(init, stmt(f->getInit()));
      std::string c, inc;
      if (f->getCond()) {
        TRY(x, loopCondition(f->getCond()));
        c = x;
      }
      if (f->getInc()) {
        TRY(x, expr(f->getInc()));
        inc = x;
      }
      TRY(b, branch(f->getBody()));
      std::optional<std::uint64_t> trips = fixedTrips(*f);
      LoopCounter n = loopCounter(at, false, trips, f->getBeginLoc(), f->getCond() != nullptr && iteratorCondition(f->getCond()));
      std::string hint = constantTrips(*f) ? unrollHint(*constantTrips(*f)) : std::string();
      return "{\n" + init + n.decl + hint + at + "for (; " + c + "; " + inc + ")\n" + loopBody(n.check + b) + "}\n";
    }
    if (const auto* sw = dyn_cast<SwitchStmt>(s)) {
      if (sw->getConditionVariable() != nullptr) return fail("switch with a condition variable");
      TRY(init, stmt(sw->getInit()));
      TRY(c, expr(sw->getCond()));
      TRY(b, stmt(sw->getBody()));
      std::string out = at + "switch (" + c + ")\n" + b;
      return init.empty() ? out : "{\n" + init + out + "}\n";
    }
    if (const auto* c = dyn_cast<CaseStmt>(s)) {
      if (c->caseStmtIsGNURange()) return fail("case range");
      Expr::EvalResult r;
      if (!c->getLHS()->EvaluateAsInt(r, ctx_)) return fail("non-constant case label");
      TRY(k, intLiteral(r.Val.getInt(), c->getLHS()->getType()));
      TRY(b, stmt(c->getSubStmt()));
      return at + "case " + k + ":\n" + reached(c->getSubStmt()) + b;
    }
    if (const auto* d = dyn_cast<DefaultStmt>(s)) {
      TRY(b, stmt(d->getSubStmt()));
      return at + "default:\n" + reached(d->getSubStmt()) + b;
    }
    if (const auto* rf = dyn_cast<CXXForRangeStmt>(s)) return rangeFor(*rf, at);
    // SLV-43, STN-175: a try block (tryStmt).
    if (const auto* ts = dyn_cast<CXXTryStmt>(s)) return tryStmt(*ts, at);
    return fail("statement " + quotedSource(s->getSourceRange()) + " at " + where(s->getBeginLoc()) +
                " is not supported (" + s->getStmtClassName() + ")");
  }

  // SLV-43, STN-175: the exception object of a handler (`e`), which Stone
  // lets a handler use only as `e.what()`. Its text is the implementation's
  // ([exception]/what: an implementation-defined NTBS), so it is a valid,
  // non-null pointer to a char with an unknown value, made when the handler
  // is entered; nothing in Stone reaches past that char (no pointer
  // arithmetic, STN-39). Any other use is not translated.
  const VarDecl* caughtWhat(const Expr* e) const {
    const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParens());
    if (mc == nullptr || mc->getNumArgs() != 0) return nullptr;
    const CXXMethodDecl* md = mc->getMethodDecl();
    const auto* dr = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts());
    const auto* vd = dr == nullptr ? nullptr : dyn_cast<VarDecl>(dr->getDecl());
    if (vd == nullptr || !caught_.contains(vd) || md == nullptr || md->getNameAsString() != "what") return nullptr;
    return vd;
  }

  std::optional<Text> caughtObject(const Expr* e) {
    const Expr* x = e->IgnoreParens();
    if (const VarDecl* vd = caughtWhat(x)) return Text("((const char*)&" + caught_.at(vd) + ")");
    if (const auto* dr = dyn_cast<DeclRefExpr>(x))
      if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && caught_.contains(vd))
        return Text(fail("the exception object '" + vd->getNameAsString() +
                         "' of a handler is translated only in e.what()"));
    return std::nullopt;
  }

  // Does a class of the program override std::exception::what on the way
  // from `c` up to std? Then the handler would run its code.
  bool ownWhat(const CXXRecordDecl* c) const {
    if (c == nullptr || !c->hasDefinition()) return false;
    c = c->getDefinition();
    if (sm_.isInSystemHeader(c->getLocation())) return false;
    for (const CXXMethodDecl* m : c->methods())
      if (m->getNameAsString() == "what" && m->getNumParams() == 0 && !m->isImplicit()) return true;
    for (const CXXBaseSpecifier& b : c->bases())
      if (ownWhat(b.getType()->getAsCXXRecordDecl())) return true;
    return false;
  }

  // SLV-43, STN-175: a try block is its body, and each handler that a check
  // in the body can jump to (check(), catchJump()) is a block behind a
  // label after it. A throw statement in the body, a std call that throws
  // (cyl_bessel_j, at) and nothing else jumps; a throw in a called function
  // stays an assertion. A handler that nothing jumps to is not translated:
  // it is never entered. The exception object is translated only in
  // e.what() (caughtObject), and not when a class that overrides what() may
  // reach the handler; a temporary with a destructor of the program in the
  // body is not supported (the jump would skip it).
  Text tryStmt(const CXXTryStmt& ts, const std::string& at) {
    // The operand of a throw is not translated (a check, or a jump), so its
    // temporaries do not count.
    std::function<bool(const Stmt*)> userTemporary = [&](const Stmt* x) {
      if (x == nullptr || isa<CXXThrowExpr, LambdaExpr>(x)) return false;
      if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(x); b != nullptr && destroys(b->getType())) return true;
      for (const Stmt* c : x->children())
        if (userTemporary(c)) return true;
      return false;
    };
    if (userTemporary(ts.getTryBlock())) return fail("a temporary with a destructor of the program in a try block");
    unsigned id = ++tryCount_;
    tries_.push_back({id, &ts, scopes_.size(), std::vector<bool>(ts.getNumHandlers(), false),
                      std::vector<bool>(ts.getNumHandlers(), false)});
    Text body = stmt(ts.getTryBlock());
    std::vector<bool> used = tries_.back().used;
    std::vector<bool> ownWhatAt = tries_.back().ownWhat;
    tries_.pop_back();
    if (!body) return body;
    std::string out = "{\n" + at + *body;
    std::string end = "pork_try_end_" + std::to_string(id);
    bool any = std::ranges::find(used, true) != used.end();
    if (!any) return out + "}\n";
    out += "goto " + end + ";\n";
    for (unsigned k = 0; k < ts.getNumHandlers(); ++k) {
      if (!used[k]) continue;
      const CXXCatchStmt* h = ts.getHandler(k);
      std::string enter;
      const VarDecl* e = h->getExceptionDecl();
      bool named = e != nullptr && e->isUsed();
      if (named) {
        if (ownWhatAt[k])
          return fail("the exception object '" + e->getNameAsString() +
                      "' of a handler may be of a class that overrides what() (not translated yet)");
        std::string w = "pork_what_" + std::to_string(id) + "_" + std::to_string(k);
        enter = "char " + w + " = " + nondet("char") + ";\n";
        caught_[e] = w;
      }
      ++handlerDepth_;
      Text hb = stmt(h->getHandlerBlock());
      --handlerDepth_;
      if (named) caught_.erase(e);
      if (!hb) return hb;
      out += "pork_catch_" + std::to_string(id) + "_" + std::to_string(k) + ":;\n{\n" + enter + *hb + "}\n" +
             "goto " + end + ";\n";
    }
    return out + end + ":;\n}\n";
  }

  // The operand of a throw whose construction cannot fail: a construction
  // (through conversions and temporaries) whose arguments are literals.
  // STN-83: the construction of a thrown object that is not
  // translated cannot fail: a std exception class, or a class of the
  // program whose constructor inherits a std constructor, or has an empty
  // body and only passes its parameters (or literals) unchanged to a std
  // base and to fields of the same type.
  bool quietConstruction(const Expr* e) const {
    for (;;) {
      e = e->IgnoreParenImpCasts();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
      else if (const auto* f = dyn_cast<CXXFunctionalCastExpr>(e)) e = f->getSubExpr();
      else break;
    }
    const auto* ce = dyn_cast<CXXConstructExpr>(e);
    if (ce == nullptr) return false;
    const CXXConstructorDecl* ctor = ce->getConstructor();
    if (sm_.isInSystemHeader(sm_.getExpansionLoc(ctor->getLocation()))) return true;
    if (ctor->isInheritingConstructor()) {
      const CXXConstructorDecl* from = ctor->getInheritedConstructor().getConstructor();
      return from != nullptr && sm_.isInSystemHeader(sm_.getExpansionLoc(from->getLocation()));
    }
    const auto* body = dyn_cast_or_null<CompoundStmt>(ctor->getBody());
    if (body == nullptr || !body->body_empty()) return false;
    auto plain = [&](const Expr* x, QualType to) {
      x = x->IgnoreParens();
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(x)) {
        if (ic->getCastKind() != CK_LValueToRValue && ic->getCastKind() != CK_NoOp) return false;
        x = ic->getSubExpr()->IgnoreParens();
      }
      if (!ctx_.hasSameUnqualifiedType(x->getType().getNonReferenceType(), to.getNonReferenceType())) return false;
      if (isa<IntegerLiteral, FloatingLiteral, CXXBoolLiteralExpr, CharacterLiteral>(x)) return true;
      const auto* dr = dyn_cast<DeclRefExpr>(x);
      return dr != nullptr && isa<ParmVarDecl>(dr->getDecl());
    };
    for (const CXXCtorInitializer* init : ctor->inits()) {
      const Expr* x = init->getInit();
      if (const auto* ew = dyn_cast<ExprWithCleanups>(x)) x = ew->getSubExpr();
      if (init->isBaseInitializer()) {
        const auto* bc = dyn_cast<CXXConstructExpr>(x->IgnoreImplicit());
        if (bc == nullptr || !sm_.isInSystemHeader(sm_.getExpansionLoc(bc->getConstructor()->getLocation())))
          return false;
        for (unsigned i = 0; i < bc->getNumArgs(); ++i)
          if (!isa<CXXDefaultArgExpr>(bc->getArg(i)) && !plain(bc->getArg(i), bc->getConstructor()->getParamDecl(i)->getType()))
            return false;
      } else if (const FieldDecl* fd = init->getMember()) {
        if (!fd->getType()->isScalarType() || !plain(x, fd->getType())) return false;
      } else {
        return false;
      }
    }
    return true;
  }

  static bool literalArguments(const Expr* e) {
    for (;;) {
      e = e->IgnoreParenImpCasts();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
      else if (const auto* f = dyn_cast<CXXFunctionalCastExpr>(e)) e = f->getSubExpr();
      else break;
    }
    const auto* ce = dyn_cast<CXXConstructExpr>(e);
    if (ce == nullptr) return false;
    for (const Expr* a : ce->arguments()) {
      const Expr* x = a->IgnoreParenImpCasts();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(x)) x = m->getSubExpr()->IgnoreParenImpCasts();
      if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(x)) x = b->getSubExpr()->IgnoreParenImpCasts();
      if (const auto* inner = dyn_cast<CXXConstructExpr>(x); inner != nullptr && inner->getNumArgs() >= 1 &&
          std::all_of(inner->arg_begin() + 1, inner->arg_end(), [](const Expr* d) { return isa<CXXDefaultArgExpr>(d); }))
        x = inner->getArg(0)->IgnoreParenImpCasts();
      if (!quietArgument(x)) return false;
    }
    return true;
  }

  // an argument of a thrown object's constructor whose evaluation
  // cannot fail (only std::bad_alloc, assumed as everywhere): a literal, a
  // variable, std::to_string of one, or + of std::strings and literals.
  static bool quietArgument(const Expr* x) {
    x = x->IgnoreParenImpCasts();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(x)) x = m->getSubExpr()->IgnoreParenImpCasts();
    if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(x)) x = b->getSubExpr()->IgnoreParenImpCasts();
    if (const auto* inner = dyn_cast<CXXConstructExpr>(x); inner != nullptr && inner->getNumArgs() >= 1 &&
        std::all_of(inner->arg_begin() + 1, inner->arg_end(), [](const Expr* d) { return isa<CXXDefaultArgExpr>(d); }))
      x = inner->getArg(0)->IgnoreParenImpCasts();
    if (isa<StringLiteral, IntegerLiteral, FloatingLiteral, CXXBoolLiteralExpr, CharacterLiteral, CXXDefaultArgExpr>(x))
      return true;
    if (const auto* dr = dyn_cast<DeclRefExpr>(x)) {
      const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
      return vd != nullptr && !vd->getType()->isPointerType();
    }
    const auto* call = dyn_cast<CallExpr>(x);
    const FunctionDecl* fn = call != nullptr ? call->getDirectCallee() : nullptr;
    if (fn == nullptr || !fn->isInStdNamespace()) return false;
    std::string name = fn->getNameAsString();
    bool plus = fn->getOverloadedOperator() == OO_Plus;
    if (name != "to_string" && !plus) return false;
    if (plus && !call->getType()->isRecordType()) return false;
    for (const Expr* a : call->arguments())
      if (!quietArgument(a)) return false;
    return true;
  }

  // SLV-81: varvräknare i while, do, for och range-for: kroppen får köras lika
  // många gånger som cbmc tillåter med --unwinding-assertions (K - 1 varv för
  // while/for, K för do). Kontrollen står först
  // i kroppen, på loopens rad (#line; för do villkorets rad, där bevisarnas
  // unwinding assertion står), med cbmc:s text för samma fynd. Bevisarens egen
  // unwinding assertion kan ge samma fynd en gång till; reasonFor räknar dem
  // som ett. Mätt på korpus 163 med ESBMC: kontrollen i villkoret
  // (`c && ({...})`) gjorde räknaren symbolisk vid varje sammanslagning
  // (2,4 gånger minnet), och ett assume efter kontrollen kostade 1,7 gånger
  // (ESBMC lägger det i vakten för allt som följer); utan assume samma som före.
  // Räknaren gör gränsen till en vanlig kontroll som varje bevisare ser: en
  // analysator som inte visar terminering (Frama-C Eva) får därmed med SLV-16.
  // Porks egna loopar (testramen, jämförelser, fill) har ingen räknare:
  // gränsen står i villkoret och indexet rörs inte. När antalet varv är känt
  // får Frama-C en anvisning att rulla ut loopen (`loop unroll`). Den påverkar
  // bara Evas precision och tid, inte vad som kontrolleras (räknaren gör
  // det), och syns inte för cbmc/ESBMC. Bara under --unwind: annars är
  // loopen ett fynd ändå.
  std::string unrollHint(std::uint64_t trips) const {
    if (trips == 0 || trips >= options_.unwind) return std::string();
    return "#ifdef __FRAMAC__\n/*@ loop unroll " + std::to_string(trips) + "; */\n#endif\n";
  }

  // for (v = C1; v < C2 / v <= C2; ++v / v++) med heltalskonstanter: antalet
  // varv om kroppen inte skriver v. Används bara för unrollHint, så en kropp
  // som skriver v gör bara anvisningen fel, inte beviset.
  std::optional<std::uint64_t> constantTrips(const ForStmt& f) const {
    const VarDecl* v = nullptr;
    llvm::APSInt from;
    if (const auto* ds = dyn_cast_or_null<DeclStmt>(f.getInit()); ds != nullptr && ds->isSingleDecl()) {
      v = dyn_cast<VarDecl>(ds->getSingleDecl());
      if (v == nullptr || v->getInit() == nullptr) return std::nullopt;
      auto c = v->getInit()->getIntegerConstantExpr(ctx_);
      if (!c) return std::nullopt;
      from = *c;
    } else {
      return std::nullopt;
    }
    const auto* cond = dyn_cast_or_null<BinaryOperator>(f.getCond() != nullptr ? f.getCond()->IgnoreParenImpCasts() : nullptr);
    if (cond == nullptr || (cond->getOpcode() != BO_LT && cond->getOpcode() != BO_LE)) return std::nullopt;
    const auto* lhs = dyn_cast<DeclRefExpr>(cond->getLHS()->IgnoreParenImpCasts());
    if (lhs == nullptr || lhs->getDecl() != v) return std::nullopt;
    auto to = cond->getRHS()->getIntegerConstantExpr(ctx_);
    if (!to) return std::nullopt;
    const auto* inc = dyn_cast_or_null<UnaryOperator>(f.getInc());
    if (inc == nullptr || !inc->isIncrementOp()) return std::nullopt;
    const auto* iv = dyn_cast<DeclRefExpr>(inc->getSubExpr()->IgnoreParenImpCasts());
    if (iv == nullptr || iv->getDecl() != v) return std::nullopt;
    Int128 a = from.isSigned() ? Int128(from.getExtValue()) : Int128(from.getZExtValue());
    Int128 b = to->isSigned() ? Int128(to->getExtValue()) : Int128(to->getZExtValue());
    Int128 n = b - a + (cond->getOpcode() == BO_LE ? 1 : 0);
    if (n <= 0 || n > 1'000'000) return std::nullopt;
    return static_cast<std::uint64_t>(n);
  }

  // SLV-81: `for (I i = c0; i < c1; ++i)` (också i++, <=, !=) med
  // heltalskonstanter, där c1 också får vara `a.size()` av en std::array
  // (översatt exakt, N ur typen), och kroppen bara läser i (ingen
  // skrivning, ingen adress, ingen referens). Antalet varv K = c1 - c0
  // (+ 1 för <=). Ett fel här ger ett onödigt fynd, aldrig ett bevis:
  // räknaren står kvar.
  std::optional<std::uint64_t> fixedTrips(const ForStmt& f) const {
    const auto* ds = dyn_cast_or_null<DeclStmt>(f.getInit());
    if (ds == nullptr || !ds->isSingleDecl()) return std::nullopt;
    const auto* v = dyn_cast<VarDecl>(ds->getSingleDecl());
    if (v == nullptr || v->getInit() == nullptr || !v->getType()->isIntegerType() || v->getType().isVolatileQualified())
      return std::nullopt;
    auto from = v->getInit()->getIntegerConstantExpr(ctx_);
    if (!from) return std::nullopt;
    const auto* cond =
        dyn_cast_or_null<BinaryOperator>(f.getCond() != nullptr ? f.getCond()->IgnoreParenImpCasts() : nullptr);
    if (cond == nullptr || (cond->getOpcode() != BO_LT && cond->getOpcode() != BO_LE && cond->getOpcode() != BO_NE))
      return std::nullopt;
    const auto* lhs = dyn_cast<DeclRefExpr>(cond->getLHS()->IgnoreParenImpCasts());
    if (lhs == nullptr || lhs->getDecl() != v) return std::nullopt;
    std::optional<llvm::APSInt> to = constantBound(cond->getRHS()->IgnoreParenImpCasts());
    if (!to) return std::nullopt;
    const auto* inc = dyn_cast_or_null<UnaryOperator>(f.getInc());
    if (inc == nullptr || !inc->isIncrementOp()) return std::nullopt;
    const auto* iv = dyn_cast<DeclRefExpr>(inc->getSubExpr()->IgnoreParenImpCasts());
    if (iv == nullptr || iv->getDecl() != v) return std::nullopt;
    Int128 a = from->isSigned() ? Int128(from->getExtValue()) : Int128(from->getZExtValue());
    Int128 b = to->isSigned() ? Int128(to->getExtValue()) : Int128(to->getZExtValue());
    Int128 n = b - a + (cond->getOpcode() == BO_LE ? 1 : 0);
    if (n <= 0 || n > 1'000'000'000) return std::nullopt;
    if (!onlyRead(*v, f.getBody())) return std::nullopt;
    return static_cast<std::uint64_t>(n);
  }

  // SLV-125: a loop proven by induction over the contract of its step:
  //   for (std::size_t k = K0; k + M <= data.size(); k += M)     (or k < data.size())
  //     <round>
  // where the round is one of
  //   st = step(args);   step(args);   if (!step(args)) return e;   (or break,
  //   or without the !). step is a free function of this TU with PORK_POST.
  // Its arguments are k, the state st, variables passed to T& parameters (the
  // state the round writes), other variables and constants read as values or
  // const&, and at most one part `data.subspan(k).first<M>()` or
  // `data.subspan(k, M)` of a std::span parameter. step's precondition is the
  // loop invariant.
  struct Induction {
    const VarDecl* counter = nullptr;
    const VarDecl* data = nullptr;           // the container of the condition
    const CXXMemberCallExpr* size = nullptr;  // data.size()
    bool fits = false;                        // k + M <= size() (else k < size())
    const VarDecl* state = nullptr;           // st in `st = step(...)`, or null
    const Expr* stateRef = nullptr;
    std::vector<const DeclRefExpr*> written;  // arguments to T& parameters
    const FunctionDecl* step = nullptr;
    const CallExpr* call = nullptr;
    uint64_t width = 0;
    const DeclRefExpr* partData = nullptr;  // data in the part, or null
    const VarDecl* element = nullptr;        // x of a range-for (counter is null)
    // A counted loop: its parts (init null for a while loop; incStmt is the
    // step of k as the last statement of a while loop's body).
    const Stmt* init = nullptr;
    const Expr* cond = nullptr;
    const Expr* inc = nullptr;
    const Stmt* round = nullptr;
    const Stmt* incStmt = nullptr;
    const ParmVarDecl* stateParam = nullptr;          // step's parameter for st
    std::vector<const ParmVarDecl*> writtenParams;    // step's parameters for written
    bool dataWritten = false;                         // data among written (keepsSize)
    bool partWritten = false;                         // the part is a std::span<T>
  };

  // A counting field: an integer field f of the state (or the state itself,
  // field null) that step's postcondition moves by a constant C each round
  // (`r.f == st.f + C`, `w.f == PORK_OLD(w.f) + C`). The loop invariant gets
  // f == f0 + C * rounds, f0 its value before the loop.
  struct Counting {
    const Expr* target;       // the state or the written variable
    const FieldDecl* field;   // null: the integer state itself
    std::int64_t step;
  };

  // Without implicit nodes, temporaries, copies and conversions between spans.
  const Expr* stripped(const Expr* e) const {
    for (;;) {
      e = e->IgnoreImplicit()->IgnoreParens();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) {
        e = m->getSubExpr();
      } else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) {
        e = b->getSubExpr();
      } else if (const auto* c = dyn_cast<CXXConstructExpr>(e);
                 c != nullptr && c->getNumArgs() == 1 && !isa<CXXTemporaryObjectExpr>(c) &&
                 (c->getConstructor()->isCopyOrMoveConstructor() ||
                  (silverSpanSpec(c->getType()) != nullptr && silverSpanSpec(c->getArg(0)->getType()) != nullptr))) {
        e = c->getArg(0);
      } else {
        return e;
      }
    }
  }

  const DeclRefExpr* refTo(const Expr* e, const ValueDecl* v) const {
    const auto* d = dyn_cast<DeclRefExpr>(stripped(e));
    return d != nullptr && d->getDecl() == v ? d : nullptr;
  }

  // PORK_POST among the leading statements of the body.
  bool hasPost(const FunctionDecl& fn) const {
    const auto* body = dyn_cast_or_null<CompoundStmt>(fn.getBody());
    if (body == nullptr) return false;
    for (const Stmt* s : body->body()) {
      if (postCondition(s) != nullptr) return true;
      if (preCondition(s) == nullptr && !assertMacro(s, sm_, ctx_.getLangOpts()) &&
          !disabledAssert(s, sm_, ctx_.getLangOpts()) && unchangedValue(s) == nullptr && flowRequirement(s) == nullptr)
        return false;
    }
    return false;
  }

  // The part `data.subspan(k).first<M>()` or `data.subspan(k, M)`: data in it.
  const DeclRefExpr* inductionPart(const Expr* e, const VarDecl& k, uint64_t m) const {
    auto args = [](const CXXMemberCallExpr& c) {
      std::vector<const Expr*> out;
      for (const Expr* a : c.arguments())
        if (!isa<CXXDefaultArgExpr>(a)) out.push_back(a);
      return out;
    };
    auto named = [](const CXXMemberCallExpr* c, llvm::StringRef n) {
      return c != nullptr && c->getMethodDecl() != nullptr && c->getMethodDecl()->getDeclName().isIdentifier() &&
             c->getMethodDecl()->getName() == n && silverSpanSpec(c->getObjectType()) != nullptr;
    };
    auto isM = [&](const Expr* a) {
      auto v = a->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
      return v && !v->isNegative() && v->getZExtValue() == m;
    };
    const auto* call = dyn_cast<CXXMemberCallExpr>(stripped(e));
    const CXXMemberCallExpr* sub = nullptr;
    if (named(call, "first") && args(*call).empty()) {
      const TemplateArgumentList* ta = call->getMethodDecl()->getTemplateSpecializationArgs();
      if (ta == nullptr || ta->size() != 1 || ta->get(0).getKind() != TemplateArgument::Integral ||
          ta->get(0).getAsIntegral().getZExtValue() != m)
        return nullptr;
      sub = dyn_cast<CXXMemberCallExpr>(stripped(call->getImplicitObjectArgument()));
      if (!named(sub, "subspan") || args(*sub).size() != 1) return nullptr;
    } else if (named(call, "subspan") && args(*call).size() == 2 && isM(args(*call)[1])) {
      sub = call;
    } else {
      return nullptr;
    }
    if (sub->getMethodDecl()->getTemplateSpecializationArgs() != nullptr || refTo(args(*sub)[0], &k) == nullptr)
      return nullptr;
    const auto* d = dyn_cast<DeclRefExpr>(sub->getImplicitObjectArgument()->IgnoreParenImpCasts());
    return d != nullptr && silverSpanParam(d) != nullptr ? d : nullptr;
  }

  // A container whose size() a loop may run up to.
  bool sizedContainer(QualType t) const {
    t = t.getNonReferenceType().getCanonicalType();
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    return rd != nullptr && (silverSpanSpec(t) != nullptr || viewSpec(t) != nullptr || stdArraySpec(t) != nullptr ||
                             vectorSpec(rd) != nullptr || stringSpec(rd) != nullptr || dequeSpec(rd) != nullptr);
  }

  // The counter declared with a constant: `std::size_t k = K0;`.
  const VarDecl* counterDecl(const Stmt* s) const {
    const auto* ds = dyn_cast_or_null<DeclStmt>(s);
    if (ds == nullptr || !ds->isSingleDecl()) return nullptr;
    const auto* k = dyn_cast<VarDecl>(ds->getSingleDecl());
    if (k == nullptr || k->getInit() == nullptr || k->getType().isVolatileQualified() ||
        k->getType()->isReferenceType() || !k->getInit()->getIntegerConstantExpr(ctx_))
      return nullptr;
    return k;
  }

  // The step of the counter: `k += M`, `k = k + M`, `++k` or `k++` (M = 1).
  std::optional<std::uint64_t> counterStep(const Expr* inc, const VarDecl& k) const {
    if (inc == nullptr) return std::nullopt;
    inc = inc->IgnoreParens();
    if (const auto* u = dyn_cast<UnaryOperator>(inc))
      return u->isIncrementOp() && refTo(u->getSubExpr(), &k) != nullptr ? std::optional<std::uint64_t>(1)
                                                                          : std::nullopt;
    const Expr* m = nullptr;
    if (const auto* ca = dyn_cast<CompoundAssignOperator>(inc); ca != nullptr && ca->getOpcode() == BO_AddAssign &&
                                                                refTo(ca->getLHS(), &k) != nullptr) {
      m = ca->getRHS();
    } else if (const auto* a = dyn_cast<BinaryOperator>(inc); a != nullptr && a->getOpcode() == BO_Assign &&
                                                              refTo(a->getLHS(), &k) != nullptr) {
      const auto* sum = dyn_cast<BinaryOperator>(a->getRHS()->IgnoreParenImpCasts());
      if (sum == nullptr || sum->getOpcode() != BO_Add || refTo(sum->getLHS(), &k) == nullptr) return std::nullopt;
      m = sum->getRHS();
    }
    if (m == nullptr) return std::nullopt;
    auto v = m->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
    if (!v || v->isNegative() || v->isZero()) return std::nullopt;
    return v->getZExtValue();
  }

  std::optional<Induction> induction(const ForStmt& f) const {
    const VarDecl* k = counterDecl(f.getInit());
    if (k == nullptr) return std::nullopt;
    Induction ind;
    ind.init = f.getInit();
    ind.round = f.getBody();
    if (!counted(ind, *k, f.getCond(), f.getInc())) return std::nullopt;
    return ind;
  }

  // SLV-125: `std::size_t k = K0; while (<condition>) { <round> <step of k> }`,
  // the declaration right before the loop, the condition and the step as in a
  // for loop. k lives on after the loop, with the value it ends with.
  std::optional<Induction> induction(const WhileStmt& w) const {
    if (w.getConditionVariable() != nullptr) return std::nullopt;
    const auto* body = dyn_cast<CompoundStmt>(w.getBody());
    if (body == nullptr || body->size() != 2) return std::nullopt;
    DynTypedNodeList ps = ctx_.getParentMapContext().getParents(w);
    const auto* outer = ps.size() == 1 ? ps[0].get<CompoundStmt>() : nullptr;
    if (outer == nullptr) return std::nullopt;
    const Stmt* before = nullptr;
    for (const Stmt* c : outer->body()) {
      if (c == &w) break;
      before = c;
    }
    const VarDecl* k = counterDecl(before);
    if (k == nullptr) return std::nullopt;
    const auto* inc = dyn_cast<Expr>(body->body_back());
    Induction ind;
    ind.round = body->body_front();
    ind.incStmt = body->body_back();
    if (inc == nullptr || !counted(ind, *k, w.getCond(), inc)) return std::nullopt;
    return ind;
  }

  // The condition, the step of k and the round of a counted loop.
  bool counted(Induction& ind, const VarDecl& kd, const Expr* condition, const Expr* increment) const {
    const VarDecl* k = &kd;
    ind.counter = k;
    ind.cond = condition;
    ind.inc = increment;
    // k + M <= data.size() or k < data.size(), with k of the type of size().
    const auto* cond = dyn_cast_or_null<BinaryOperator>(condition ? condition->IgnoreParenImpCasts() : nullptr);
    if (cond == nullptr) return false;
    if (cond->getOpcode() == BO_LE) {
      const auto* sum = dyn_cast<BinaryOperator>(cond->getLHS()->IgnoreParenImpCasts());
      if (sum == nullptr || sum->getOpcode() != BO_Add || refTo(sum->getLHS(), k) == nullptr) return false;
      auto m = sum->getRHS()->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
      if (!m || m->isNegative() || m->isZero()) return false;
      ind.width = m->getZExtValue();
      ind.fits = true;
    } else if (cond->getOpcode() != BO_LT || refTo(cond->getLHS(), k) == nullptr) {
      return false;
    }
    ind.size = dyn_cast<CXXMemberCallExpr>(cond->getRHS()->IgnoreParenImpCasts());
    if (ind.size == nullptr || ind.size->getNumArgs() != 0 || ind.size->getMethodDecl() == nullptr ||
        memberName(*ind.size->getMethodDecl()) != "size" || !sizedContainer(ind.size->getObjectType()))
      return false;
    const auto* dataRef = dyn_cast<DeclRefExpr>(ind.size->getImplicitObjectArgument()->IgnoreParenImpCasts());
    ind.data = dataRef != nullptr ? dyn_cast<VarDecl>(dataRef->getDecl()) : nullptr;
    if (ind.data == nullptr || !ind.data->hasLocalStorage() ||
        !ctx_.hasSameUnqualifiedType(k->getType(), ind.size->getType()))
      return false;
    std::optional<std::uint64_t> step = counterStep(increment, *k);
    if (!step || (ind.fits && *step != ind.width)) return false;
    ind.width = *step;
    return inductionRound(ind.round, ind);
  }

  // SLV-125: `for (T x : data) <round>` or `for (const T& x : data) <round>`
  // over a local variable or parameter: a sequence, span, view or owned
  // array. The round passes x to step as a value; there is no counter, so
  // step's precondition shall leave the state alone.
  std::optional<Induction> induction(const CXXForRangeStmt& rf) const {
    Induction ind;
    const VarDecl* x = rf.getLoopVariable();
    if (x == nullptr || x->getType().isVolatileQualified() ||
        (x->getType()->isReferenceType() && !x->getType().getNonReferenceType().isConstQualified()))
      return std::nullopt;
    ind.element = x;
    const auto* dataRef = dyn_cast<DeclRefExpr>(rf.getRangeInit()->IgnoreParenImpCasts());
    ind.data = dataRef != nullptr ? dyn_cast<VarDecl>(dataRef->getDecl()) : nullptr;
    if (ind.data == nullptr || !ind.data->hasLocalStorage()) return std::nullopt;
    QualType t = ind.data->getType().getNonReferenceType();
    if (ownedArray(t) == nullptr && sequenceSpec(t) == nullptr && silverSpanSpec(t) == nullptr && viewSpec(t) == nullptr)
      return std::nullopt;
    if (!inductionRound(rf.getBody(), ind)) return std::nullopt;
    return ind;
  }

  // The round of an induction loop: one call of step, its result assigned to
  // the state or tested to leave the loop.
  bool inductionRound(const Stmt* body, Induction& ind) const {
    const VarDecl* k = ind.counter;
    if (const auto* cs = dyn_cast_or_null<CompoundStmt>(body)) body = cs->size() == 1 ? cs->body_front() : nullptr;
    if (body == nullptr) return false;
    const Expr* round = nullptr;
    if (const auto* is = dyn_cast<IfStmt>(body)) {
      // if (!step(...)) return e;  or break
      if (is->getElse() != nullptr || is->getInit() != nullptr || is->getConditionVariable() != nullptr ||
          is->isConstexpr() || is->isConsteval())
        return false;
      const Stmt* then = is->getThen();
      if (const auto* cs = dyn_cast<CompoundStmt>(then)) then = cs->size() == 1 ? cs->body_front() : nullptr;
      if (!isa_and_nonnull<ReturnStmt, BreakStmt>(then)) return false;
      const Expr* c = is->getCond()->IgnoreParenImpCasts();
      if (const auto* u = dyn_cast<UnaryOperator>(c); u != nullptr && u->getOpcode() == UO_LNot)
        c = u->getSubExpr()->IgnoreParenImpCasts();
      round = c;
    } else if (const auto* e = dyn_cast<Expr>(body)) {
      round = e->IgnoreImplicit()->IgnoreParens();
    } else {
      return false;
    }
    const Expr *lhs = nullptr, *rhs = round;
    if (const auto* bo = dyn_cast<BinaryOperator>(round); bo != nullptr && bo->getOpcode() == BO_Assign) {
      lhs = bo->getLHS();
      rhs = bo->getRHS();
    } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(round);
               oc != nullptr && oc->getOperator() == OO_Equal && oc->getNumArgs() == 2) {
      lhs = oc->getArg(0);
      rhs = oc->getArg(1);
    }
    if (lhs != nullptr) {
      if (isa<IfStmt>(body)) return false;
      const auto* sd = dyn_cast<DeclRefExpr>(lhs->IgnoreParenImpCasts());
      ind.state = sd != nullptr ? dyn_cast<VarDecl>(sd->getDecl()) : nullptr;
      if (ind.state == nullptr || !ind.state->hasLocalStorage() || ind.state->getType()->isReferenceType() ||
          ind.state == k || ind.state == ind.data || ind.state == ind.element)
        return false;
      ind.stateRef = sd;
    }
    ind.call = dyn_cast<CallExpr>(stripped(rhs));
    if (ind.call == nullptr || isa<CXXMemberCallExpr, CXXOperatorCallExpr>(ind.call)) return false;
    ind.step = ind.call->getDirectCallee();
    if (ind.step == nullptr || isa<CXXMethodDecl>(ind.step) || ind.step->isVariadic() || !ind.step->isDefined() ||
        isTrustedCallee(*ind.step, sm_) || !hasPost(*ind.step) || ind.call->getNumArgs() != ind.step->getNumParams() ||
        (ind.state != nullptr && !ctx_.hasSameUnqualifiedType(ind.step->getReturnType(), ind.state->getType())))
      return false;
    if (isa<IfStmt>(body) && !ind.step->getReturnType()->isBooleanType()) return false;
    // The arguments. Variables read by value or const& are not written by
    // the round, so none of them may also be passed to a T& parameter.
    unsigned states = 0, counters = 0, parts = 0;
    std::vector<const ParmVarDecl*> stateParams;
    std::set<const ValueDecl*> read, written;
    for (unsigned i = 0; i < ind.call->getNumArgs(); ++i) {
      const ParmVarDecl* param = ind.step->getParamDecl(i);
      QualType pt = param->getType();
      const Expr* a = ind.call->getArg(i);
      if (pt->isPointerType() || pt->isRValueReferenceType()) return false;
      // a std::span<T> argument only as the part of data: the round
      // writes the elements of the part.
      const auto* writablePart = silverSpanSpec(pt.getNonReferenceType());
      if (writablePart != nullptr && !writableSpan(*writablePart)) writablePart = nullptr;
      if (writablePart != nullptr && (k == nullptr || inductionPart(a, *k, ind.width) == nullptr)) return false;
      if (pt->isLValueReferenceType() && !pt->getPointeeType().isConstQualified()) {
        const auto* d = dyn_cast<DeclRefExpr>(a->IgnoreParenImpCasts());
        const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
        // data itself only in a counted loop whose step keeps its size: the
        // round writes elements, the condition stays the same. A std::array
        // keeps its size by its type, with no contract.
        const bool data = v != nullptr && v == ind.data;
        const bool sizeKept = data && (stdArraySpec(pt.getNonReferenceType()) != nullptr || keepsSize(*ind.step, *param));
        if (v == nullptr || !v->hasLocalStorage() || v == k || (data && (k == nullptr || !sizeKept)) ||
            v == ind.state || v == ind.element || !written.insert(v).second)
          return false;
        if (data) ind.dataWritten = true;
        ind.written.push_back(d);
        ind.writtenParams.push_back(param);
        stateParams.push_back(param);
        continue;
      }
      if (ind.state != nullptr && refTo(a, ind.state) != nullptr &&
          ctx_.hasSameUnqualifiedType(pt.getNonReferenceType(), ind.state->getType())) {
        stateParams.push_back(param);
        ind.stateParam = param;
        ++states;
      } else if (k != nullptr && refTo(a, k) != nullptr && pt->isIntegerType()) {
        ++counters;
      } else if (const DeclRefExpr* d = k != nullptr ? inductionPart(a, *k, ind.width) : nullptr;
                 d != nullptr && ind.fits && d->getDecl() == ind.data && silverSpanSpec(pt.getNonReferenceType()) != nullptr) {
        ind.partData = d;
        ind.partWritten = writablePart != nullptr;
        ++parts;
      } else if (const auto* d = dyn_cast<DeclRefExpr>(stripped(a)); d != nullptr && isa<VarDecl>(d->getDecl())) {
        read.insert(d->getDecl());
      } else if (const auto* view = dyn_cast<CXXConstructExpr>(stripped(a));
                 view != nullptr && ind.element != nullptr && view->getNumArgs() == 1 &&
                 silverSpanSpec(view->getType()) != nullptr && refTo(view->getArg(0), ind.element) != nullptr) {
        // the element (an array) as a span: read
      } else if (a->IgnoreParenImpCasts()->isIntegerConstantExpr(ctx_)) {
        // a constant
      } else {
        return false;
      }
    }
    if ((ind.state != nullptr && states != 1) || parts > 1 || counters > 1) return false;
    if (ind.dataWritten && parts > 0) return false;
    for (const ValueDecl* v : read)
      if (written.contains(v) || v == ind.state) return false;
    // Without k the invariant cannot follow the position: a precondition on
    // the state (`st.k <= ...`, a count kept in the state) would not be
    // inductive. Silver then falls back on the loop unrolled, except over a
    // part of a span of any size (sizeOnly), which unrolling cannot cover:
    // there only a precondition that leaves the state alone (xor, a flag)
    // goes by induction.
    if (counters == 0 && parts > 0)
      for (const ParmVarDecl* sp : stateParams)
        if (preconditionUses(*ind.step, *sp)) return false;
    return true;
  }

  std::vector<Counting> countingFields(const Induction& ind) const {
    std::vector<Counting> out;
    const auto* body = dyn_cast_or_null<CompoundStmt>(ind.step->getBody());
    if (body == nullptr) return out;
    // `base.f` or `base` with base a reference to v (through PORK_OLD when old).
    auto path = [&](const Expr* e, const ValueDecl* v, bool old) -> std::optional<const FieldDecl*> {
      e = e->IgnoreParenImpCasts();
      if (old) {
        if (const Expr* o = oldValue(e)) return [&]() -> std::optional<const FieldDecl*> {
            const Expr* x = o->IgnoreParenImpCasts();
            if (const auto* m = dyn_cast<MemberExpr>(x); m != nullptr && !m->isArrow() && refTo(m->getBase(), v) != nullptr)
              return dyn_cast<FieldDecl>(m->getMemberDecl());
            if (refTo(x, v) != nullptr) return static_cast<const FieldDecl*>(nullptr);
            return std::nullopt;
          }();
        if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && !m->isArrow())
          if (const Expr* o = oldValue(m->getBase()); o != nullptr && refTo(o, v) != nullptr)
            return dyn_cast<FieldDecl>(m->getMemberDecl());
        return std::nullopt;
      }
      if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && !m->isArrow() && refTo(m->getBase(), v) != nullptr)
        return dyn_cast<FieldDecl>(m->getMemberDecl());
      if (refTo(e, v) != nullptr) return static_cast<const FieldDecl*>(nullptr);
      return std::nullopt;
    };
    auto integer = [](const FieldDecl* f, QualType whole) {
      QualType t = f != nullptr ? f->getType() : whole;
      return t->isIntegerType() && !t->isBooleanType() && !t->isEnumeralType() && (f == nullptr || !f->isBitField());
    };
    auto add = [&](const Expr* target, const FieldDecl* f, std::int64_t c) {
      for (const Counting& k : out)
        if (k.target == target && k.field == f) return;
      out.push_back({target, f, c});
    };
    // new == old + C (or C + old, old - C), for one state.
    auto match = [&](const Expr* lhs, const Expr* rhs, const ValueDecl* now, const ValueDecl* before, bool old,
                     const Expr* target, QualType whole) {
      std::optional<const FieldDecl*> f = path(lhs, now, false);
      if (!f || !integer(*f, whole)) return;
      const auto* sum = dyn_cast<BinaryOperator>(rhs->IgnoreParenImpCasts());
      if (sum == nullptr || (sum->getOpcode() != BO_Add && sum->getOpcode() != BO_Sub)) return;
      for (int side = 0; side < (sum->getOpcode() == BO_Add ? 2 : 1); ++side) {
        const Expr* x = side == 0 ? sum->getLHS() : sum->getRHS();
        const Expr* c = side == 0 ? sum->getRHS() : sum->getLHS();
        auto v = c->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx_);
        if (!v || v->isZero() || v->getSignificantBits() > 32) continue;
        std::optional<const FieldDecl*> g = path(x, before, old);
        if (!g || *g != *f) continue;
        std::int64_t n = v->getExtValue();
        add(target, *f, sum->getOpcode() == BO_Sub ? -n : n);
        return;
      }
    };
    std::function<void(const Expr*, const LambdaExpr&)> conjuncts = [&](const Expr* e, const LambdaExpr& post) {
      e = e->IgnoreParenImpCasts();
      if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->getOpcode() == BO_LAnd) {
        conjuncts(b->getLHS(), post);
        conjuncts(b->getRHS(), post);
        return;
      }
      const auto* eq = dyn_cast<BinaryOperator>(e);
      if (eq == nullptr || eq->getOpcode() != BO_EQ) return;
      const CXXMethodDecl* call = post.getCallOperator();
      const ParmVarDecl* result = call->getNumParams() == 1 ? call->getParamDecl(0) : nullptr;
      for (int flip = 0; flip < 2; ++flip) {
        const Expr* l = flip == 0 ? eq->getLHS() : eq->getRHS();
        const Expr* r = flip == 0 ? eq->getRHS() : eq->getLHS();
        if (ind.state != nullptr && ind.stateParam != nullptr && result != nullptr)
          match(l, r, result, ind.stateParam, false, ind.stateRef, ind.state->getType());
        for (std::size_t j = 0; j < ind.written.size(); ++j)
          match(l, r, ind.writtenParams[j], ind.writtenParams[j], true, ind.written[j],
                ind.written[j]->getType().getNonReferenceType());
      }
    };
    for (const Stmt* st : body->body()) {
      const LambdaExpr* post = postCondition(st);
      if (post == nullptr) continue;
      const auto* lb = dyn_cast_or_null<CompoundStmt>(post->getBody());
      const auto* ret = lb != nullptr && lb->size() == 1 ? dyn_cast<ReturnStmt>(lb->body_front()) : nullptr;
      if (ret != nullptr && ret->getRetValue() != nullptr) conjuncts(ret->getRetValue(), *post);
    }
    return out;
  }

  // The counting fields in C: their start values before the loop, and the
  // relation to the rounds done (`rounds`, an expression of the index).
  struct CountingText {
    std::string start;
    std::vector<std::string> relations;  // each with "%R" for the rounds
    std::vector<std::string> names;      // the field, for the finding
    // Assumed at a jump, checked when the loop goes on (it follows from the
    // postcondition; the check keeps the proof from relying on the reading).
    std::string assume(const std::string& rounds) const {
      std::string out;
      for (const std::string& r : relations) out += "  __CPROVER_assume(" + with(r, rounds) + ");\n";
      return out;
    }
    std::string check(const std::string& at, const std::string& rounds) const {
      std::string out;
      for (std::size_t j = 0; j < relations.size(); ++j)
        out += at + "__CPROVER_assert(" + with(relations[j], rounds) + ", " +
               quoted("loop invariant: '" + names[j] + "' counts the rounds") + ");\n";
      return out;
    }
    static std::string with(std::string r, const std::string& rounds) {
      std::size_t p = r.find("%R");
      return r.replace(p, 2, rounds);
    }
  };
  std::expected<CountingText, std::string> countingText(const Induction& ind) {
    CountingText out;
    for (const Counting& c : countingFields(ind)) {
      TRY(base, expr(c.target));
      std::string value = c.field != nullptr ? "(" + base + ")." + c.field->getNameAsString() : "(" + base + ")";
      std::string f0 = "pork_f0_" + std::to_string(++loops_);
      out.start += "unsigned long " + f0 + " = (unsigned long)" + value + ";\n";
      // Modulo 2^64: exact for fields up to 32 bits, and the same relation
      // where it is assumed and where it is checked.
      out.names.push_back(c.field != nullptr ? c.field->getNameAsString() : cast<DeclRefExpr>(c.target)->getDecl()->getNameAsString());
      out.relations.push_back("(unsigned long)" + value + " - " + f0 + " == (unsigned long)(" +
                              std::to_string(c.step) + "ll) * (%R)");
    }
    return out;
  }

  bool preconditionUses(const FunctionDecl& fn, const ParmVarDecl& p) const {
    const auto* body = dyn_cast_or_null<CompoundStmt>(fn.getBody());
    if (body == nullptr) return true;
    std::function<bool(const Stmt*)> uses = [&](const Stmt* s) {
      if (s == nullptr) return false;
      if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == &p) return true;
      for (const Stmt* c : s->children())
        if (uses(c)) return true;
      return false;
    };
    for (const Stmt* s : body->body()) {
      if (const Expr* c = preCondition(s)) {
        if (uses(c)) return true;
      } else if (auto a = assertMacro(s, sm_, ctx_.getLangOpts())) {
        if (uses(a->condition)) return true;
      } else if (postCondition(s) == nullptr && !disabledAssert(s, sm_, ctx_.getLangOpts()) &&
                 unchangedValue(s) == nullptr && flowRequirement(s) == nullptr) {
        break;
      }
    }
    return false;
  }

  // SLV-125: whether fn's contract keeps p.size(): PORK_UNCHANGED(p.size())
  // or a conjunct p.size() == PORK_OLD(p.size()) of PORK_POST. A round may
  // then write the container of the loop's condition: its elements change,
  // the condition does not, and k still runs up to the same size.
  bool keepsSize(const FunctionDecl& fn, const ParmVarDecl& p) const {
    const auto* body = dyn_cast_or_null<CompoundStmt>(fn.getBody());
    if (body == nullptr) return false;
    auto isSize = [&](const Expr* e) {
      const auto* mc = e != nullptr ? dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts()) : nullptr;
      return mc != nullptr && mc->getNumArgs() == 0 && mc->getMethodDecl() != nullptr &&
             memberName(*mc->getMethodDecl()) == "size" && refTo(mc->getImplicitObjectArgument(), &p) != nullptr;
    };
    std::function<bool(const Expr*)> conjunct = [&](const Expr* e) {
      e = e->IgnoreParenImpCasts();
      if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->getOpcode() == BO_LAnd)
        return conjunct(b->getLHS()) || conjunct(b->getRHS());
      const auto* eq = dyn_cast<BinaryOperator>(e);
      if (eq == nullptr || eq->getOpcode() != BO_EQ) return false;
      return (isSize(eq->getLHS()) && isSize(oldValue(eq->getRHS()))) ||
             (isSize(eq->getRHS()) && isSize(oldValue(eq->getLHS())));
    };
    for (const Stmt* s : body->body()) {
      if (const Expr* u = unchangedValue(s)) {
        if (isSize(u)) return true;
      } else if (const LambdaExpr* post = postCondition(s)) {
        const auto* lb = dyn_cast_or_null<CompoundStmt>(post->getBody());
        const auto* ret = lb != nullptr && lb->size() == 1 ? dyn_cast<ReturnStmt>(lb->body_front()) : nullptr;
        if (ret != nullptr && ret->getRetValue() != nullptr && conjunct(ret->getRetValue())) return true;
      } else if (preCondition(s) == nullptr && !assertMacro(s, sm_, ctx_.getLangOpts()) &&
                 !disabledAssert(s, sm_, ctx_.getLangOpts()) && flowRequirement(s) == nullptr) {
        break;
      }
    }
    return false;
  }

  // SLV-125: a span parameter of dynamic extent that the body uses only
  // through size() and as the data of induction loops: its elements are never
  // read, so its size needs no bound.
  bool sizeOnly(const ParmVarDecl& p) const {
    if (fd_.getBody() == nullptr) return false;
    std::set<const DeclRefExpr*> fine;
    std::vector<const DeclRefExpr*> refs;
    bool loop = false;
    std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
      if (s == nullptr) return;
      std::optional<Induction> ind;
      if (const auto* f = dyn_cast<ForStmt>(s)) ind = induction(*f);
      if (const auto* w = dyn_cast<WhileStmt>(s)) ind = induction(*w);
      if (ind && ind->data == &p && ind->partData != nullptr) {
        fine.insert(ind->partData);
        loop = true;
      }
      if (const auto* mc = dyn_cast<CXXMemberCallExpr>(s);
          mc != nullptr && mc->getNumArgs() == 0 && mc->getMethodDecl() != nullptr &&
          memberName(*mc->getMethodDecl()) == "size")
        if (const auto* d = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts());
            d != nullptr && d->getDecl() == &p)
          fine.insert(d);
      if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == &p) refs.push_back(d);
      for (const Stmt* c : s->children()) walk(c);
    };
    walk(fd_.getBody());
    if (!loop) return false;
    for (const DeclRefExpr* d : refs)
      if (!fine.contains(d)) return false;
    return true;
  }

  // SLV-125: the induction loop, and with PORK_UNROLL the loop unrolled as
  // without SLV-125. Silver proves the unrolled program when the proof by
  // induction fails: induction knows only the last round's postcondition
  // after the loop, unrolling within the model's bounds knows more. If the
  // loop cannot be translated unrolled, there is only the induction loop.
  //
  // SLV-127: a search loop (rootOnly) is a model of the loop that is not a
  // function of its inputs: two calls may take different rounds. That is
  // sound for the proof of the function itself, but a function called in
  // another's proof, a type invariant above all (assumed on entry, checked on
  // exit), shall give the same result for the same state. So the search loop
  // is used only when the function is the root of the proof (PORK_ROOT_<name>,
  // defined by Silver); called, the loop is unrolled, and its assumptions
  // count (CFunction::searchAssumptions).
  Text orUnrolled(const std::string& proof, const Stmt& loop, bool rootOnly = false) {
    bool was = unrolling_;
    unrolling_ = true;
    std::set<std::string> before = out_.assumptions;
    Text plain = stmt(&loop);
    unrolling_ = was;
    for (const std::string& a : out_.assumptions)
      if (!before.contains(a)) (rootOnly ? out_.searchAssumptions : out_.unrolledAssumptions).insert(a);
    out_.assumptions = std::move(before);
    if (!plain) return proof;
    out_.unrolled = true;
    if (!rootOnly) out_.unrolledInCallers = true;
    else out_.searchLoops = true;
    // SLV-125: with PORK_CALLEES_UNROLLED only the root keeps its induction loops.
    std::string root = "defined(" + rootMacro(out_.name) + ")";
    std::string use = rootOnly ? "#if !defined(PORK_UNROLL) && " + root + "\n"
                               : "#if !defined(PORK_UNROLL) && (!defined(PORK_CALLEES_UNROLLED) || " + root + ")\n";
    return use + proof + "#else\n" + *plain + "#endif\n";
  }

  // The state of a round: st and what step writes.
  Text inductionHavoc(const Induction& ind) {
    std::string havoc;
    if (ind.state != nullptr) {
      TRY(st, expr(ind.stateRef));
      TRY(h, havocInto(ind.state->getType(), st, true));
      havoc += h;
    }
    for (const DeclRefExpr* w : ind.written) {
      TRY(target, expr(w));
      TRY(h, havocInto(w->getType().getNonReferenceType(), target, true));
      havoc += h;
    }
    // earlier rounds wrote parts of data. A span of any size (sizeOnly)
    // needs nothing: the body never reads its elements, they are any values.
    if (ind.partWritten && !sizeOnly(*cast<ParmVarDecl>(ind.data))) {
      TRY(target, expr(ind.partData));
      TRY(h, havocSpan(*silverSpanSpec(ind.data->getType().getNonReferenceType()), target));
      havoc += h;
    }
    return havoc;
  }

  // The loop without unrolling it. A round starts either at K0 or, by a
  // jump, from any k and state where the condition and the invariant (the
  // precondition of step) hold. The round runs through step's contract, which
  // checks the invariant at its start (at K0 that is the base case). If the
  // loop goes on after it, the invariant shall hold again, and the path ends
  // there: every later round is a jump. Otherwise the loop is over with the
  // state of the last round. The rounds terminate: k grows by M and stays
  // below size().
  Text inductionLoop(const Induction& ind, const std::string& at) {
    TRY(init, stmt(ind.init));
    TRY(c, expr(ind.cond));
    TRY(incText, expr(ind.inc));
    TRY(b, branch(ind.round));
    std::string inc = (ind.incStmt != nullptr ? reached(ind.incStmt) : std::string()) + incText;
    TRY(call, expr(ind.call));
    std::string fn = cFunctionName(*ind.step);
    if (call.rfind(fn + "(", 0) != 0) return fail("loop over the contract of '" + displayName(*ind.step) + "'");
    std::string holds = fn + "__holds(" + call.substr(fn.size() + 1);
    TRY(kt, cType(ind.counter->getType()));
    TRY(size, expr(ind.size));
    std::string k = varName(*ind.counter);
    llvm::APSInt k0 = *ind.counter->getInit()->getIntegerConstantExpr(ctx_);
    std::string from = llvm::toString(k0, 10) + "ul", m = std::to_string(ind.width) + "ul";
    TRY(havoc, inductionHavoc(ind));
    auto countingResult = countingText(ind);
    if (!countingResult) return std::unexpected(countingResult.error());
    const CountingText& counting = *countingResult;
    std::string rounds = "((" + k + " - " + from + ") / " + m + ")";
    std::string out = "{\n" + init + counting.start + "do {\n";
    out += "  if (" + nondet("_Bool") + ") {\n";  // a later round
    out += "  " + k + " = " + nondet(kt) + ";\n" + havoc;
    out += "  __CPROVER_assume(" + k + " >= " + from + " && (" + k + " - " + from + ") % " + m + " == 0);\n";
    // In a round k + M <= size() holds without wrapping (the part checks it).
    if (ind.fits) out += "  __CPROVER_assume(" + m + " <= " + size + " && " + k + " <= " + size + " - " + m + ");\n";
    out += counting.assume(rounds);
    out += "  __CPROVER_assume(" + c + ");\n  __CPROVER_assume(" + holds + ");\n  }\n";
    out += at + "if (!(" + c + ")) break;\n";
    // k < size() <= the largest size: k + M does not wrap. Checked anyway.
    if (!ind.fits)
      out += at + "__CPROVER_assert(" + k + " <= 18446744073709551615ul - " + m + ", " +
             quoted("loop counter wraps around") + ");\n";
    out += b + "  " + inc + ";\n";
    out += at + "if (" + c + ") {\n" + counting.check(at, rounds) + at + "__CPROVER_assert(" + holds + ", " +
           quoted("loop invariant: the postcondition of '" + displayName(*ind.step) + "' keeps its precondition") +
           ");\n  __CPROVER_assume(0);\n  }\n";
    out += "} while (0);\n}\n";
    return out;
  }

  // SLV-125: a range-for by induction, as inductionLoop with the hidden
  // index i of the element x. A round starts at i = 0 or, by a jump, at any
  // i < n with any state where the invariant holds for x = data[i]. After the
  // round the invariant shall hold for the next element.
  Text inductionRange(const CXXForRangeStmt& rf, const Induction& ind, const std::string& at, const std::string& i,
                      const std::string& decl, const std::string& n) {
    TRY(b, branch(rf.getBody()));
    TRY(call, expr(ind.call));
    std::string fn = cFunctionName(*ind.step);
    if (call.rfind(fn + "(", 0) != 0) return fail("loop over the contract of '" + displayName(*ind.step) + "'");
    std::string holds = fn + "__holds(" + call.substr(fn.size() + 1);
    TRY(havoc, inductionHavoc(ind));
    auto countingResult = countingText(ind);
    if (!countingResult) return std::unexpected(countingResult.error());
    const CountingText& counting = *countingResult;
    std::string jump = i + "__jump";
    std::string out = "{\n" + at + "unsigned long " + i + " = 0;\n_Bool " + jump + " = " + nondet("_Bool") + ";\n" +
                      counting.start;
    out += "do {\n  if (" + jump + ") {\n  " + i + " = " + nondet("unsigned long") + ";\n" + havoc +
           counting.assume(i) + "  __CPROVER_assume(" + i + " < " + n + ");\n  }\n";
    out += at + "if (!(" + i + " < " + n + ")) break;\n";
    out += "{\n" + decl + at + "__CPROVER_assume(!" + jump + " || " + holds + ");\n" + b + "}\n";
    out += "  " + i + " = " + i + " + 1ul;\n";
    out += at + "if (" + i + " < " + n + ") {\n" + counting.check(at, i) + decl + at + "__CPROVER_assert(" + holds + ", " +
           quoted("loop invariant: the postcondition of '" + displayName(*ind.step) + "' keeps its precondition") +
           ");\n  __CPROVER_assume(0);\n  }\n";
    out += "} while (0);\n}\n";
    return out;
  }

  // SLV-127: a search loop. Its rounds carry nothing from one round to the
  // next: a round that goes on (to the end of its body or by continue) writes
  // nothing declared outside the round. Only a round that leaves the loop
  // (return, break, throw) may write such variables, and only in a block that
  // ends with the leaving statement. Every round therefore starts from the
  // state before the loop, and the loop is one round at any position, or no
  // round that leaves.
  //
  // The check is on the source, conservative: a write is an assignment, ++,
  // --, a non-const reference, rvalue reference or pointer to non-const
  // argument, or a non-const member function, and its target is the
  // variable the expression starts from (through fields, [], *, at, front,
  // back, value). That variable shall be declared in the round, and a
  // variable declared in the round shall not be able to point outside it: a
  // reference or pointer only to const, a span only of const elements, no
  // iterator or other type that may hold an address.
  enum class Root { local, outer };

  Root writeRoot(const Expr* e, const std::set<const VarDecl*>& local) const {
    // A temporary is the round's own, unless it can reach something else
    // (`this`, a pointer, a span over outer data).
    auto temporary = [&](const Expr* t) {
      return t->isPRValue() && !t->getType()->isPointerType() && roundLocalType(t->getType()) ? Root::local
                                                                                                : Root::outer;
    };
    for (;;) {
      e = e->IgnoreParenImpCasts();
      if (isa<CXXThisExpr>(e)) return Root::outer;
      if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
        const auto* v = dyn_cast<VarDecl>(d->getDecl());
        return v != nullptr && local.contains(v) ? Root::local : Root::outer;
      }
      if (const auto* m = dyn_cast<MemberExpr>(e)) {
        if (m->isArrow()) return Root::outer;
        e = m->getBase();
        continue;
      }
      if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
        if (!a->getBase()->IgnoreParenImpCasts()->getType()->isArrayType() &&
            !isa<ImplicitCastExpr>(a->getBase()->IgnoreParens()))
          return Root::outer;
        const auto* decay = dyn_cast<ImplicitCastExpr>(a->getBase()->IgnoreParens());
        if (decay == nullptr || decay->getCastKind() != CK_ArrayToPointerDecay) return Root::outer;
        e = decay->getSubExpr();
        continue;
      }
      if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e)) {
        OverloadedOperatorKind k = oc->getOperator();
        if ((k == OO_Subscript || k == OO_Star || k == OO_Arrow) && oc->getNumArgs() >= 1) {
          e = oc->getArg(0);
          continue;
        }
        return temporary(e);
      }
      if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
        const CXXMethodDecl* md = mc->getMethodDecl();
        if (md != nullptr && md->getParent()->isInStdNamespace() && accessorName(memberName(*md))) {
          e = mc->getImplicitObjectArgument();
          continue;
        }
        return temporary(e);
      }
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return temporary(m->getSubExpr()->IgnoreImplicit());
      return temporary(e);
    }
  }

  static bool accessorName(const std::string& name) {
    return name == "operator[]" || name == "at" || name == "front" || name == "back" || name == "value" ||
           name == "operator*" || name == "operator->";
  }

  // A type a variable of the round may have: it cannot reach anything outside
  // the round that it could write.
  bool roundLocalType(QualType t, unsigned depth = 0) const {
    if (depth > 8) return false;
    if (t->isReferenceType() || t->isPointerType())
      return t->getPointeeType().isConstQualified() && roundLocalType(t->getPointeeType().getUnqualifiedType(), depth + 1);
    t = t.getCanonicalType();
    if (t->isScalarType()) return true;
    if (const auto* at = dyn_cast<ConstantArrayType>(t.getTypePtr())) return roundLocalType(at->getElementType(), depth + 1);
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return false;
    if (rd->isInStdNamespace()) {
      const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
      if (viewSpec(t) != nullptr) return true;
      if (silverSpanSpec(t) != nullptr)
        return spec != nullptr && spec->getTemplateArgs().size() >= 1 &&
               spec->getTemplateArgs()[0].getKind() == TemplateArgument::Type &&
               spec->getTemplateArgs()[0].getAsType().isConstQualified();
      if (spec == nullptr) return false;
      static const std::set<std::string> owning = {"optional", "vector", "basic_string", "array", "pair",
                                                   "tuple",    "variant", "deque",       "list",  "forward_list"};
      if (!owning.contains(spec->getName().str())) return false;
      for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
        if (a.getKind() == TemplateArgument::Pack) {
          for (const TemplateArgument& p : a.pack_elements())
            if (p.getKind() == TemplateArgument::Type && !roundLocalType(p.getAsType(), depth + 1)) return false;
          continue;
        }
        if (a.getKind() != TemplateArgument::Type) continue;
        QualType at = a.getAsType();
        // the allocator of a container
        if (const CXXRecordDecl* ad = at->getAsCXXRecordDecl(); ad != nullptr && ad->isInStdNamespace() &&
                                                                 (ad->getName() == "allocator" || ad->getName() == "char_traits"))
          continue;
        if (!roundLocalType(at, depth + 1)) return false;
      }
      return true;
    }
    for (const CXXBaseSpecifier& b : rd->bases())
      if (!roundLocalType(b.getType(), depth + 1)) return false;
    for (const FieldDecl* f : rd->fields())
      if (f->isMutable() || !roundLocalType(f->getType(), depth + 1)) return false;
    return true;
  }

  // The round (the body) of a search loop; element: the variable of a
  // range-for, declared anew in every round.
  bool searchRound(const Stmt* body, const VarDecl* element) const {
    std::set<const VarDecl*> local;
    if (element != nullptr) local.insert(element);
    bool ok = true;
    // A write of the argument a to a parameter of type pt (or as the object
    // of a member function).
    auto argumentWrite = [&](QualType pt, const Expr* a) {
      // Nothing reached through the argument may be written: a callee could
      // write through a pointer held in a const object.
      if (!roundLocalType(a->getType().getNonReferenceType().getUnqualifiedType())) {
        ok = false;
        return;
      }
      if (pt->isPointerType()) {
        if (pt->getPointeeType().isConstQualified()) return;
        const Expr* x = a->IgnoreParenImpCasts();
        if (isa<CXXNullPtrLiteralExpr, GNUNullExpr>(x) || x->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNull))
          return;
        const auto* addr = dyn_cast<UnaryOperator>(x);
        if (addr == nullptr || addr->getOpcode() != UO_AddrOf || writeRoot(addr->getSubExpr(), local) != Root::local)
          ok = false;
        return;
      }
      if (pt->isRValueReferenceType() || (pt->isLValueReferenceType() && !pt->getPointeeType().isConstQualified()))
        if (writeRoot(a, local) != Root::local) ok = false;
    };
    // depth: loops and switches inside the round (a break there does not
    // leave this loop); loops: the loops alone (for continue).
    std::function<void(const Stmt*, unsigned, unsigned, bool)> walk;
    // Does s (outside nested loops) continue this loop?
    std::function<bool(const Stmt*, unsigned)> continues = [&](const Stmt* s, unsigned loops) -> bool {
      if (s == nullptr) return false;
      if (isa<ContinueStmt>(s)) return loops == 0;
      bool inner = isa<ForStmt, WhileStmt, DoStmt, CXXForRangeStmt>(s);
      for (const Stmt* c : s->children())
        if (continues(c, loops + (inner ? 1 : 0))) return true;
      return false;
    };
    auto leaves = [&](const Stmt* last, unsigned depth) {
      if (last == nullptr) return false;
      if (isa<ReturnStmt>(last)) return true;
      if (isa<BreakStmt>(last)) return depth == 0;
      if (const auto* e = dyn_cast<Expr>(last)) {
        const Expr* inner = e;
        if (const auto* fe = dyn_cast<FullExpr>(inner)) inner = fe->getSubExpr();
        return isa<CXXThrowExpr>(inner->IgnoreParens());
      }
      return false;
    };
    walk = [&](const Stmt* s, unsigned depth, unsigned loops, bool leaving) {
      if (s == nullptr || !ok) return;
      if (isa<LambdaExpr, GotoStmt, IndirectGotoStmt, LabelStmt, AsmStmt, CoreturnStmt, CoroutineBodyStmt,
              CoawaitExpr, CoyieldExpr, CXXTryStmt, StmtExpr, CXXNewExpr, CXXDeleteExpr, CXXConstCastExpr>(s)) {
        ok = false;
        return;
      }
      if (const auto* ds = dyn_cast<DeclStmt>(s)) {
        for (const Decl* d : ds->decls()) {
          const auto* v = dyn_cast<VarDecl>(d);
          if (v == nullptr) continue;
          if (!v->hasLocalStorage() || !roundLocalType(v->getType())) {
            ok = false;
            return;
          }
          local.insert(v);
        }
        for (const Stmt* c : s->children()) walk(c, depth, loops, leaving);
        return;
      }
      if (const auto* cs = dyn_cast<CompoundStmt>(s)) {
        bool here = leaving || (cs->size() > 0 && leaves(cs->body_back(), depth) && !continues(cs, 0));
        for (const Stmt* c : cs->body()) walk(c, depth, loops, here);
        return;
      }
      if (const auto* r = dyn_cast<ReturnStmt>(s)) {
        walk(r->getRetValue(), depth, loops, true);
        return;
      }
      if (isa<ForStmt, WhileStmt, DoStmt, CXXForRangeStmt>(s)) {
        for (const Stmt* c : s->children()) walk(c, depth + 1, loops + 1, leaving);
        return;
      }
      if (isa<SwitchStmt>(s)) {
        for (const Stmt* c : s->children()) walk(c, depth + 1, loops, leaving);
        return;
      }
      if (const auto* is = dyn_cast<IfStmt>(s)) {
        // `if (c) return e;` without a block: the branch leaves.
        walk(is->getInit(), depth, loops, leaving);
        walk(is->getConditionVariableDeclStmt(), depth, loops, leaving);
        walk(is->getCond(), depth, loops, leaving);
        walk(is->getThen(), depth, loops, leaving || leaves(is->getThen(), depth));
        walk(is->getElse(), depth, loops, leaving || leaves(is->getElse(), depth));
        return;
      }
      if (!leaving) {
        if (const auto* u = dyn_cast<UnaryOperator>(s)) {
          if (u->isIncrementDecrementOp() && writeRoot(u->getSubExpr(), local) != Root::local) ok = false;
          if (u->getOpcode() == UO_AddrOf && !u->getType()->getPointeeType().isConstQualified() &&
              writeRoot(u->getSubExpr(), local) != Root::local)
            ok = false;
        }
        if (const auto* b = dyn_cast<BinaryOperator>(s); b != nullptr && b->isAssignmentOp() &&
                                                         writeRoot(b->getLHS(), local) != Root::local)
          ok = false;
        if (const auto* c = dyn_cast<CallExpr>(s)) {
          const FunctionDecl* fd = c->getDirectCallee();
          if (fd == nullptr) {
            ok = false;
            return;
          }
          unsigned first = 0;
          const auto* md = dyn_cast<CXXMethodDecl>(fd);
          if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) {
            const Expr* object = mc->getImplicitObjectArgument();
            QualType ot = object->getType();
            if (ot->isPointerType()) ot = ot->getPointeeType();
            if (!roundLocalType(ot.getNonReferenceType().getUnqualifiedType())) ok = false;
            if (md != nullptr && !md->isConst() && !md->isStatic() &&
                !(md->getParent()->isInStdNamespace() && accessorName(memberName(*md))) &&
                (object->getType()->isPointerType() || writeRoot(object, local) != Root::local))
              ok = false;
          } else if (md != nullptr && isa<CXXOperatorCallExpr>(c) && md->isInstance()) {
            // a member operator: the object is the first argument
            first = 1;
            if (!md->isConst() && !(md->getParent()->isInStdNamespace() && accessorName(memberName(*md))) &&
                c->getNumArgs() > 0 && writeRoot(c->getArg(0), local) != Root::local)
              ok = false;
          }
          for (unsigned i = first; i < c->getNumArgs(); ++i) {
            unsigned p = i - first;
            if (p < fd->getNumParams()) {
              argumentWrite(fd->getParamDecl(p)->getType(), c->getArg(i));
            } else {
              QualType at = c->getArg(i)->getType();
              if (at->isPointerType() && !at->getPointeeType().isConstQualified()) ok = false;
            }
          }
        }
        if (const auto* ce = dyn_cast<CXXConstructExpr>(s)) {
          const CXXConstructorDecl* cd = ce->getConstructor();
          for (unsigned i = 0; i < ce->getNumArgs() && cd != nullptr; ++i)
            if (i < cd->getNumParams()) argumentWrite(cd->getParamDecl(i)->getType(), ce->getArg(i));
        }
      }
      for (const Stmt* c : s->children()) walk(c, depth, loops, leaving);
    };
    walk(body, 0, 0, false);
    return ok;
  }

  // SLV-127: a range-for search loop: the round at any element i < n, or
  // every round went on. A round that goes on is the end of that path (the
  // pass counter is 1 after it); one that leaves by break goes on after the
  // loop, with pass 0.
  Text searchRange(const CXXForRangeStmt& rf, const std::string& at, const std::string& i, const std::string& decl,
                   const std::string& n) {
    TRY(b, branch(rf.getBody()));
    std::string pass = i + "__pass";
    std::string out = "{\n" + at + "unsigned long " + i + ";\nunsigned long " + pass + ";\n";
    out += "if (" + nondet("_Bool") + ") {\n" + i + " = " + nondet("unsigned long") + ";\n";
    out += at + "__CPROVER_assume(" + i + " < " + n + ");\n";
    out += "for (" + pass + " = 0ul; " + pass + " < 1ul; " + pass + "++)\n{\n" + decl + b + "}\n";
    out += "__CPROVER_assume(" + pass + " == 0ul);\n}\n}\n";
    return out;
  }

  // SLV-127: `for (T k = K0; k < E; ++k) <round>` (or k++, k += 1,
  // k = k + 1), k an integer of the type of E, E a constant, a variable
  // or x.size() of a path, and the round a search round in which k is
  // read only (it is declared outside the round).
  struct SearchFor {
    const VarDecl* counter = nullptr;
  };
  std::optional<SearchFor> searchFor(const ForStmt& f) const {
    const auto* ds = dyn_cast_or_null<DeclStmt>(f.getInit());
    if (ds == nullptr || !ds->isSingleDecl()) return std::nullopt;
    const auto* k = dyn_cast<VarDecl>(ds->getSingleDecl());
    if (k == nullptr || k->getInit() == nullptr || k->getType().isVolatileQualified() ||
        k->getType()->isReferenceType() || !k->getType()->isIntegerType() || k->getType()->isBooleanType())
      return std::nullopt;
    const auto* cond = dyn_cast_or_null<BinaryOperator>(f.getCond() ? f.getCond()->IgnoreParenImpCasts() : nullptr);
    if (cond == nullptr || cond->getOpcode() != BO_LT || refTo(cond->getLHS(), k) == nullptr) return std::nullopt;
    const Expr* limit = cond->getRHS()->IgnoreParenImpCasts();
    if (!ctx_.hasSameUnqualifiedType(k->getType(), limit->getType())) return std::nullopt;
    bool plain = limit->isIntegerConstantExpr(ctx_);
    if (const auto* d = dyn_cast<DeclRefExpr>(limit); d != nullptr && isa<VarDecl>(d->getDecl()) && d->getDecl() != k)
      plain = true;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(limit);
        mc != nullptr && mc->getNumArgs() == 0 && mc->getMethodDecl() != nullptr &&
        memberName(*mc->getMethodDecl()) == "size" && mc->getMethodDecl()->isConst() &&
        isPath(mc->getImplicitObjectArgument()))
      plain = true;
    if (!plain) return std::nullopt;
    std::optional<std::uint64_t> step = counterStep(f.getInc(), *k);
    if (!step || *step != 1) return std::nullopt;
    if (!searchRound(f.getBody(), nullptr)) return std::nullopt;
    return SearchFor{k};
  }

  // The round at any k in [K0, E), or every round went on (k is gone after
  // the loop: it is declared in it).
  Text searchLoop(const ForStmt& f, const SearchFor& s, const std::string& at) {
    TRY(init, stmt(f.getInit()));
    TRY(c, expr(f.getCond()));
    TRY(b, branch(f.getBody()));
    TRY(kt, cType(s.counter->getType()));
    std::string k = varName(*s.counter);
    std::string k0 = k + "__0", pass = k + "__pass";
    std::string out = "{\n" + init + kt + " " + k0 + " = " + k + ";\nunsigned long " + pass + ";\n";
    out += "if (" + nondet("_Bool") + ") {\n" + k + " = " + nondet(kt) + ";\n";
    out += at + "__CPROVER_assume(" + k + " >= " + k0 + " && (" + c + "));\n";
    out += "for (" + pass + " = 0ul; " + pass + " < 1ul; " + pass + "++)\n" + b;
    out += "__CPROVER_assume(" + pass + " == 0ul);\n}\n}\n";
    return out;
  }

  // En heltalskonstant eller `a.size()` av en std::array. Inte std::size(a):
  // Silver modellerar inte dess resultat exakt.
  std::optional<llvm::APSInt> constantBound(const Expr* e) const {
    if (auto c = e->getIntegerConstantExpr(ctx_)) return c;
    const Expr* of = nullptr;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e); mc != nullptr && mc->getNumArgs() == 0 &&
                                                          mc->getMethodDecl()->getName() == "size" &&
                                                          stdArraySpec(mc->getImplicitObjectArgument()->getType()) != nullptr)
      of = mc->getImplicitObjectArgument();
    if (of == nullptr) return std::nullopt;
    const ConstantArrayType* arr = ownedArray(of->getType());
    if (arr == nullptr) return std::nullopt;
    return llvm::APSInt(arr->getSize(), true);
  }

  // Varje förekomst av v i kroppen läses bara (en lvalue-till-rvalue-omvandling).
  static bool onlyRead(const VarDecl& v, const Stmt* body) {
    if (body == nullptr) return true;
    ParentMap pm(const_cast<Stmt*>(body));
    std::function<bool(const Stmt*)> ok = [&](const Stmt* s) {
      if (s == nullptr) return true;
      if (const auto* le = dyn_cast<LambdaExpr>(s))  // en fångst med referens kan skriva
        for (const LambdaCapture& c : le->captures())
          if (c.capturesVariable() && c.getCapturedVar() == &v && c.getCaptureKind() == LCK_ByRef) return false;
      if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && dr->getDecl() == &v) {
        const auto* ic = dyn_cast_or_null<ImplicitCastExpr>(pm.getParentIgnoreParens(const_cast<DeclRefExpr*>(dr)));
        if (ic == nullptr || ic->getCastKind() != CK_LValueToRValue) return false;
      }
      return std::ranges::all_of(s->children(), ok);
    };
    return ok(body);
  }

  // Does the condition use an iterator of a sequence or an associative
  // container (`it != v.end()`)?
  static bool iteratorCondition(const Stmt* s) {
    if (s == nullptr) return false;
    if (const auto* e = dyn_cast<Expr>(s); e != nullptr && iterSpec(e->getType()) != nullptr) return true;
    for (const Stmt* k : s->children())
      if (iteratorCondition(k)) return true;
    return false;
  }

  struct LoopCounter {
    std::string decl;
    std::string check;
  };
  // `check` står först i kroppen (continue hoppar inte över den), med
  // loopens #line. Gränsen är kroppens antal varv hos cbmc: --unwind - 1
  // för while, for och range-for, --unwind för do.
  //
  // En loop vars antal varv K står i koden (fixedTrips, range-for över
  // en ägd array) får gränsen K i stället för --unwind - 1, upp till
  // --max-array-unwind. Räknaren finns kvar: räknar pork fel och loopen går
  // fler varv blir det fyndet, aldrig ett bevis. Bevisaren behöver K + 1 varv
  // (markören, programRounds).
  //
  // A loop over a container (container: a range-for over a sequence or an
  // associative container, or a for or while whose condition uses an
  // iterator of one) gets the limit N + G + 1 (PORK_CAP + 1, so it follows
  // the second proof's bound, SLV-119) when that is below --unwind - 1,
  // with an assumption after the check: the prover stops there instead of
  // unwinding to --unwind. The check stays, so a loop that needs more is a
  // finding of the model, never a proof.
  LoopCounter loopCounter(const std::string& at, bool doLoop, std::optional<std::uint64_t> trips = std::nullopt,
                          SourceLocation loc = {}, bool container = false) {
    std::string n = "pork_ln" + std::to_string(++loops_);
    unsigned k = options_.unwind;
    std::uint64_t body = doLoop ? k : (k == 0 ? 0 : k - 1);
    if (container && !trips && !doLoop && capacity() + 1 < body) {
      std::string cond = n + " < " + bound() + " + 1ul";
      std::string msg = std::string(kLoopBoundFailure) + std::to_string(capacity() + 1) +
                        " iterations (a loop over a container; raise --vector-growth)";
      return {"unsigned long " + n + " = 0;\n", at + "__CPROVER_assert(" + cond + ", " + quoted(msg) +
                                                   "); __CPROVER_assume(" + cond + "); " + n + " = " + n + " + 1;\n"};
    }
    std::string msg = loopBoundFailure(options_.unwind);
    std::string marker;
    if (trips && *trips > body) {
      if (*trips <= options_.maxArrayUnwind) {
        body = *trips;
        msg = loopBoundFailure(static_cast<unsigned>(*trips));
        marker = std::string(kRoundsMarker) + std::to_string(*trips + 1) + " */\n";
        unsigned line = loc.isValid() ? sm_.getPresumedLineNumber(sm_.getExpansionLoc(loc)) : 0;
        out_.assumptions.insert("loop at line " + std::to_string(line) + ": " + std::to_string(*trips) + " iterations");
      } else {
        msg = std::string(kLoopBoundFailure) + std::to_string(options_.unwind) +
              " iterations (raise --unwind or --max-array-unwind)";
      }
    }
    std::string limit = std::to_string(body) + "ul";
    std::string cond = n + " < " + limit;
    return {marker + "unsigned long " + n + " = 0;\n",
            at + "__CPROVER_assert(" + cond + ", " + quoted(msg) + "); " + n + " = " + n + " + 1;\n"};
  }

  // SLV-16: cbmc och ESBMC gör en loop utan satser (`while (k != 0) {}`) till
  // ett antagande (cbmc: self-loops-to-assumptions), så att en loop som aldrig
  // slutar blev Silver. En deklaration i kroppen gör den till en vanlig loop.
  static std::string loopBody(const std::string& body) {
    return "{\n_Bool pork_loop = 1;\n(void)pork_loop;\n" + body + "}\n";
  }

  // for (T& x : v) -> indexloop till v.size. Stone garanterar att v är en väg
  // som inte ändras i loopen; x är en pekare till elementet eller en kopia.
  // STN-191: `for (T* p = s; p != e; ++p)` over an array or data(), as Stone
  // permits it: an index loop from s to e with p the address of the element,
  // an observing pointer (the body uses only `*p` and `p->m`). For data()
  // the end is the size (bounded by PORK_CAP, as in a range-for).
  Text positionLoop(const ForStmt& f, const array_positions::Loop& loop, const std::string& at) {
    const VarDecl& p = *loop.pointer;
    std::string x = varName(p);
    std::string i = x + "__i";
    TRY(element, positionElement(loop.start, i));
    QualType pointee = p.getType()->getPointeeType();
    TRY(ct, cType(pointee.getUnqualifiedType()));
    std::string decl = std::string(pointee.isConstQualified() ? "const " : "") + ct + " *" + x + " = &" + element + ";\n";
    observing_.insert(&p);
    std::string from = loop.start.sized ? std::string("0ul") : std::to_string(loop.start.at) + "ul";
    std::string to;
    std::optional<std::uint64_t> trips;
    if (loop.start.sized) {
      TRY(a, expr(loop.start.array));
      to = loop.end.at == 0 ? std::string("0ul") : a + ".size";
    } else {
      to = std::to_string(loop.end.at) + "ul";
      trips = loop.end.at - loop.start.at;
    }
    std::string cond = i + " < " + to + (loop.start.sized ? " && " + i + " < " + bound() : std::string());
    TRY(b, branch(f.getBody()));
    LoopCounter c = loopCounter(at, false, trips, f.getBeginLoc(), loop.start.sized);
    std::string hint = trips ? unrollHint(*trips) : std::string();
    return "{\n" + at + "unsigned long " + i + ";\n" + c.decl + hint + at + "for (" + i + " = " + from + "; " + cond +
           "; " + i + "++)\n{\n" + c.check + decl + b + "}\n}\n";
  }

  Text rangeFor(const CXXForRangeStmt& rf, const std::string& at) {
    const Expr* range = rf.getRangeInit();
    if (QualType lt = rf.getLoopVariable()->getType(); !lt->isReferenceType() && destroys(lt))  // SLV-74
      return fail("range-for variable whose destruction runs a user-provided destructor (not translated yet)");
    // SLV-44: en ägd array (variabel, parameter, fält, konstant tabell, rad i
    // en nästlad array). Antalet varv är N ur typen.
    if (const ConstantArrayType* arr = ownedArray(range->getType())) {
      if (!isPath(range)) return fail("range-for over this expression");
      TRY(v, expr(range));
      const VarDecl& var = *rf.getLoopVariable();
      std::string x = varName(var);
      std::string i = x + "__i";
      std::string element = v + ".v[" + i + "]";
      std::string decl;
      if (const auto* ref = var.getType()->getAs<ReferenceType>()) {
        TRY(ct, cType(ref->getPointeeType()));
        decl = std::string(ref->getPointeeType().isConstant(ctx_) ? "const " : "") + ct + " *" + x + " = &" + element +
               ";\n";
        pointers_.insert(&var);
      } else {
        TRY(ct, cType(var.getType()));
        decl = ct + " " + x + " = " + element + ";\n";
      }
      std::string n = llvm::toString(arr->getSize(), 10, false) + "ul";
      if (!unrolling_) {
        if (std::optional<Induction> ind = induction(rf)) {  // SLV-125
          TRY(proof, inductionRange(rf, *ind, at, i, decl, n));
          return orUnrolled(proof, rf);
        }
        if (roundLocalType(var.getType()) && searchRound(rf.getBody(), &var)) {  // SLV-127
          TRY(proof, searchRange(rf, at, i, decl, n));
          return orUnrolled(proof, rf, true);
        }
      }
      TRY(b, branch(rf.getBody()));
      LoopCounter c = loopCounter(at, false, arr->getSize().getZExtValue(), rf.getBeginLoc());
      return "{\n" + at + "unsigned long " + i + ";\n" + c.decl + unrollHint(arr->getSize().getZExtValue()) + at +
             "for (" + i + " = 0; " + i + " < " + n + "; " + i + "++)\n{\n" + c.check + decl + b + "}\n}\n";
    }
    if (const auto* as = assocSpec(range->getType())) {  // SLV-58: i nyckelordning
      if (!assocOrdered(*as)) return fail("range-for over " + assocName(*as) + " (its order is unspecified; not translated yet)");
      if (!stablePath(range)) return fail("range-for over this expression");
      TRY(v, expr(range));
      TRY(name, cType(range->getType().getNonReferenceType().getUnqualifiedType()));
      std::string h = optionalHelper(name);
      const VarDecl& var = *rf.getLoopVariable();
      std::string x = varName(var);
      std::string i = x + "__i";
      std::string element = v + ".data[" + i + "]";
      std::string decl;
      if (const auto* ref = var.getType()->getAs<ReferenceType>()) {
        TRY(ct, cType(ref->getPointeeType()));
        decl = std::string(ref->getPointeeType().isConstant(ctx_) ? "const " : "") + ct + " *" + x + " = &" +
               element + ";\n";
        pointers_.insert(&var);
      } else {
        TRY(ct, cType(var.getType()));
        decl = ct + " " + x + " = " + element + ";\n";
      }
      TRY(b, branch(rf.getBody()));
      // Varvräknaren ändrar inget (nycklarna växer strikt, högst size <= N
      // varv) men låter cbmc se gränsen.
      std::string cnt = x + "__n";
      LoopCounter c = loopCounter(at, false, std::nullopt, {}, true);
      return "{\n" + at + "unsigned long " + i + ", " + cnt + ";\n" + c.decl + at + "for (" + i + " = " + h + "__after(" + v +
             ", " + bound() + "), " + cnt + " = 0; " + i + " < " + bound() + " && " + cnt + " < " + bound() + "; " + i +
             " = " + h + "__after(" + v + ", " + i + "), ++" + cnt + ")\n{\n" + c.check + decl + b + "}\n}\n";
    }
    if ((!sequenceSpec(range->getType()) || !isPath(range)) && silverSpanParam(range) == nullptr &&
        silverSpanLocal(range) == nullptr &&
        (viewSpec(range->getType()) == nullptr || !isPath(range)))
      return fail("range-for over this expression");
    TRY(v, expr(range));
    const VarDecl& var = *rf.getLoopVariable();
    std::string x = varName(var);
    std::string i = x + "__i";
    std::string element = v + ".data[" + i + "]";
    std::string decl;
    if (const auto* ref = var.getType()->getAs<ReferenceType>()) {
      TRY(ct, cType(ref->getPointeeType()));
      decl = std::string(ref->getPointeeType().isConstant(ctx_) ? "const " : "") + ct + " *" + x + " = &" + element + ";\n";
      pointers_.insert(&var);
    } else {
      TRY(ct, cType(var.getType()));
      decl = ct + " " + x + " = " + element + ";\n";
    }
    if (!unrolling_) {
      if (std::optional<Induction> ind = induction(rf)) {  // SLV-125
        TRY(proof, inductionRange(rf, *ind, at, i, decl, v + ".size"));
        return orUnrolled(proof, rf);
      }
      if (roundLocalType(var.getType()) && searchRound(rf.getBody(), &var)) {  // SLV-127
        TRY(proof, searchRange(rf, at, i, decl, v + ".size"));
        return orUnrolled(proof, rf, true);
      }
    }
    TRY(b, branch(rf.getBody()));
    LoopCounter c = loopCounter(at, false, std::nullopt, {}, sequenceSpec(range->getType()) != nullptr);
    return "{\n" + at + "unsigned long " + i + ";\n" + c.decl + at + "for (" + i + " = 0; " + i + " < " + v + ".size && " + i +
           " < " + bound() + "; " + i + "++)\n{\n" + c.check + decl + b + "}\n}\n";
  }

  // Loopvillkor. `i < v.size()` (i size_t) får tillägget `&& i < N`
  // (N = --vector-bound). Det följer av v.size <= N och ändrar inget, men
  // när i är känt i varje varv ser cbmc att loopen slutar efter N varv.
  // Annars rullas den ut till --unwind, eftersom storleken är okänd.
  Text loopCondition(const Expr* cond) {
    TRY(c, expr(cond));
    const auto* b = dyn_cast<BinaryOperator>(cond->IgnoreParens());
    if (b == nullptr || (b->getOpcode() != BO_LT && b->getOpcode() != BO_GT)) return c;
    const Expr* counter = b->getOpcode() == BO_LT ? b->getLHS() : b->getRHS();
    const Expr* limit = b->getOpcode() == BO_LT ? b->getRHS() : b->getLHS();
    if (!isa<DeclRefExpr>(counter->IgnoreParenImpCasts()) || !isVectorSize(limit->IgnoreParenImpCasts())) return c;
    auto unsignedLong = [&](const Expr* e) {
      return e->getType().getCanonicalType().getUnqualifiedType() == ctx_.UnsignedLongTy;
    };
    if (!unsignedLong(counter) || !unsignedLong(limit)) return c;
    TRY(i, expr(counter));
    return "(" + c + ") && (" + i + ") < " + bound();
  }

  bool isVectorSize(const Expr* e) const {
    const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
    if (mc == nullptr || mc->getNumArgs() != 0) return false;
    const CXXMethodDecl* md = mc->getMethodDecl();
    QualType t = mc->getImplicitObjectArgument()->getType();
    return md != nullptr && md->getName() == "size" &&
           (vectorSpec(t) || dequeSpec(t) || silverSpanSpec(t) || viewSpec(t));
  }

  // Referens till ett element: (kontrollsats, adress). v[i], v.at(i), front,
  // back i en std::vector, *o / o.value() i en std::optional. Objektet är en
  // väg (Stones lån), så adressen är stabil så länge referensen lever.
  std::expected<std::pair<std::string, std::string>, std::string> elementAddress(const Expr* e) {
    // SLV-44: `int& r = a[i]` i en ägd array; kontrollen sitter i indexet.
    if (const auto* sub = dyn_cast<ArraySubscriptExpr>(e)) {
      const auto* decay = dyn_cast<ImplicitCastExpr>(sub->getBase()->IgnoreParens());
      if (decay == nullptr || !isPath(decay->getSubExpr())) return fail("local reference into a temporary");
      TRY(x, subscript(*sub));
      return std::pair{std::string(), "&" + x};
    }
    const auto* c = dyn_cast<CallExpr>(e);
    const auto* md = c ? dyn_cast_or_null<CXXMethodDecl>(c->getDirectCallee()) : nullptr;
    if (md == nullptr || !md->isInstance()) return fail("local reference to this expression is not supported");
    const Expr* object = nullptr;
    unsigned first = 0;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) {
      object = mc->getImplicitObjectArgument();
    } else {
      object = c->getArg(0);
      first = 1;
    }
    if (!isPath(object)) return fail("local reference into a temporary");
    TRY(o, expr(object));
    std::string member = memberName(*md);
    unsigned nargs = c->getNumArgs() - first;
    if (optionalSpec(md->getParent()) && (member == "operator*" || member == "value") && nargs == 0)
      return std::pair{"__CPROVER_assert(" + o + ".has, " +
                           quoted("precondition of 'std::optional::" + member + "': has_value()") + "); ",
                       "&" + o + ".v"};
    // SLV-113: a reference to the value or the error of a std::expected.
    if (const auto* xs = expectedSpec(ctx_.getCanonicalTagType(md->getParent())); xs != nullptr && nargs == 0) {
      bool hasValue = !expectedValue(*xs)->isVoidType();
      if (hasValue && member == "operator*")
        return std::pair{check(o + ".has", "precondition of 'std::expected::operator*': has_value()") + "; ",
                         "&" + o + ".v"};
      if (hasValue && member == "value")
        return std::pair{check(o + ".has", "std::expected::value throws std::bad_expected_access: !has_value()",
                               "std::bad_expected_access") +
                             "; ",
                         "&" + o + ".v"};
      if (member == "error")
        return std::pair{check("!" + o + ".has", "precondition of 'std::expected::error': !has_value()") + "; ",
                         "&" + o + ".e"};
    }
    if (stdArraySpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr &&
        (member == "operator[]" || member == "at" || member == "front" || member == "back")) {
      TRY(x, arrayCall(*c, *md, object, first));
      return std::pair{std::string(), "&" + x};
    }
    // SLV-58: m[k], m.at(k): platsen flyttas aldrig, så adressen är stabil.
    if (const auto* as = assocSpec(ctx_.getCanonicalTagType(md->getParent()));
        as != nullptr && (member == "operator[]" || member == "at") && nargs == 1) {
      TRY(x, assocCall(*c, *md, object, first, *as));
      return std::pair{std::string(), "&" + x};
    }
    if (const auto* seqSpec = sequenceSpec(md->getParent())) {
      const std::string seq = sequenceName(*seqSpec);
      if ((member == "front" || member == "back") && nargs == 0)
        return std::pair{"__CPROVER_assert(" + o + ".size > 0, " + quoted(vectorMessage(seq, member)) + "); ",
                         "&" + o + ".data[" + (member == "front" ? "0" : o + ".size - 1") + "]"};
      if ((member == "operator[]" || member == "at") && nargs == 1) {
        TRY(i, expr(c->getArg(first)));
        return std::pair{check("(" + i + ") < " + o + ".size", vectorMessage(seq, member),
                               member == "at" ? "std::out_of_range" : "") + "; ",
                         "&" + o + ".data[" + i + "]"};
      }
    }
    return fail("local reference to " + displayName(*md) + " is not supported");
  }

  // SLV-42: kan det `ref` (bunden till `call`) refererar ändras mellan
  // bindningen och en senare användning av `ref`? Konservativt, i källordning:
  // en skrivning (tilldelning, ++/--, icke-const metod, icke-const
  // referens- eller pekarargument, lambda som fångar med referens) av en rot
  // i anropets objekt eller referensargument; ett anrop av en lambda; och,
  // när en rot ligger utanför funktionen (parameter, *this, referens), varje
  // anrop av användarkod (en port eller kontextreferens kan nå den). En
  // skrivning i en loop som inte innehåller bindningen räknas om ref används
  // någonstans i loopen. Svar: orsaken, eller inget om kopian är samma sak.
  // `const Base& b = d;` som en kopia av basdelen: samma fråga, med d
  // som enda rot.
  std::optional<std::string> copyChangesMeaning(const VarDecl& ref, const Expr& object) {
    return copyChangesMeaning(ref, nullptr, &object);
  }
  std::optional<std::string> copyChangesMeaning(const VarDecl& ref, const CallExpr& call) {
    return copyChangesMeaning(ref, &call, nullptr);
  }
  std::optional<std::string> copyChangesMeaning(const VarDecl& ref, const CallExpr* callp, const Expr* object) {
    struct Root {
      const Decl* decl;  // nullptr: *this
      bool outside;
    };
    auto rootOf = [](const Expr* e) -> std::optional<Root> {
      for (;;) {
        e = e->IgnoreParenImpCasts();
        if (const auto* m = dyn_cast<MemberExpr>(e)) {
          e = m->getBase();
          continue;
        }
        if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e); oc != nullptr && oc->getNumArgs() > 0 &&
                                                                (oc->getOperator() == OO_Subscript || oc->getOperator() == OO_Star ||
                                                                 oc->getOperator() == OO_Arrow)) {
          e = oc->getArg(0);
          continue;
        }
        if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_Deref) {
          e = u->getSubExpr();
          continue;
        }
        if (isa<CXXThisExpr>(e)) return Root{nullptr, true};
        if (const auto* dr = dyn_cast<DeclRefExpr>(e))
          if (const auto* v = dyn_cast<VarDecl>(dr->getDecl()); v != nullptr && v->hasLocalStorage())
            return Root{v, v->getType()->isReferenceType() || v->getType()->isPointerType()};
        return std::nullopt;
      }
    };
    std::vector<Root> roots;
    auto addRoot = [&](const Expr* e) -> bool {
      auto r = rootOf(e);
      if (!r) return false;
      roots.push_back(*r);
      return true;
    };
    if (object != nullptr && !addRoot(object)) return "and it is not a variable or *this";
    const FunctionDecl* callee = callp != nullptr ? callp->getDirectCallee() : nullptr;
    if (const auto* mc = dyn_cast_or_null<CXXMemberCallExpr>(callp)) {
      if (!addRoot(mc->getImplicitObjectArgument())) return "and its object is not a variable or *this";
    }
    for (unsigned i = 0; callp != nullptr && i < callp->getNumArgs() && callee != nullptr; ++i) {
      const CallExpr& call = *callp;
      unsigned pi = isa<CXXOperatorCallExpr>(call) && isa<CXXMethodDecl>(callee) ? i - 1 : i;
      if (isa<CXXOperatorCallExpr>(call) && isa<CXXMethodDecl>(callee) && i == 0) {
        if (!addRoot(call.getArg(0))) return "and its object is not a variable or *this";
        continue;
      }
      if (pi < callee->getNumParams() && callee->getParamDecl(pi)->getType()->isReferenceType() &&
          !isa<MaterializeTemporaryExpr>(call.getArg(i)->IgnoreParenImpCasts()) && !addRoot(call.getArg(i)))
        return "and an argument is not a variable";
    }
    bool anyOutside = std::ranges::any_of(roots, [](const Root& r) { return r.outside; });
    auto hits = [&](const Expr* e) {
      auto r = rootOf(e);
      if (!r) return true;  // okänt mål: försiktigt
      return std::ranges::any_of(roots, [&](const Root& x) { return x.decl == r->decl || (x.outside && r->outside); });
    };
    struct Event {
      const Stmt* at;
      std::vector<const Stmt*> loops;
      std::string what;
    };
    std::vector<Event> writes;
    std::vector<std::pair<const Stmt*, std::vector<const Stmt*>>> uses;
    std::vector<const Stmt*> loops;
    std::vector<const Stmt*> declLoops;
    bool afterDecl = false;
    auto userCode = [&](const FunctionDecl* f) { return f == nullptr || !isTrustedCallee(*f, sm_); };
    std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
      if (st == nullptr) return;
      if (const auto* ds = dyn_cast<DeclStmt>(st))
        for (const Decl* d : ds->decls())
          if (d == &ref) {
            afterDecl = true;
            declLoops = loops;
          }
      bool loop = isa<ForStmt, WhileStmt, DoStmt, CXXForRangeStmt>(st);
      if (loop) loops.push_back(st);
      for (const Stmt* c : st->children()) walk(c);
      if (loop) loops.pop_back();
      auto write = [&](std::string what) { writes.push_back({st, loops, std::move(what)}); };
      if (const auto* dr = dyn_cast<DeclRefExpr>(st); dr != nullptr && dr->getDecl() == &ref) uses.push_back({st, loops});
      if (const auto* b = dyn_cast<BinaryOperator>(st); b != nullptr && b->isAssignmentOp() && hits(b->getLHS()))
        write("and an assignment may change what it refers to");
      if (const auto* u = dyn_cast<UnaryOperator>(st); u != nullptr && u->isIncrementDecrementOp() && hits(u->getSubExpr()))
        write("and an increment may change what it refers to");
      if (const auto* le = dyn_cast<LambdaExpr>(st))
        for (const LambdaCapture& c : le->captures())
          if (c.capturesThis() || (c.capturesVariable() && c.getCaptureKind() == LCK_ByRef))
            write("and a lambda captures what it refers to");
      const FunctionDecl* f = nullptr;
      if (const auto* c = dyn_cast<CallExpr>(st)) {
        f = c->getDirectCallee();
        if (const auto* md = dyn_cast_or_null<CXXMethodDecl>(f); md != nullptr && md->getParent()->isLambda())
          write("and a lambda call may change what it refers to");
        if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c))
          if (const auto* md = mc->getMethodDecl(); md != nullptr && !md->isConst() && hits(mc->getImplicitObjectArgument()))
            write("and '" + md->getNameAsString() + "' may change what it refers to");
        if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c))
          if (const auto* md = dyn_cast_or_null<CXXMethodDecl>(f);
              md != nullptr && md->isInstance() && !md->isConst() && oc->getNumArgs() > 0 && hits(oc->getArg(0)))
            write("and '" + md->getNameAsString() + "' may change what it refers to");
        for (unsigned i = 0; i < c->getNumArgs() && f != nullptr; ++i) {
          unsigned pi = isa<CXXOperatorCallExpr>(c) && isa<CXXMethodDecl>(f) ? i - 1 : i;
          if (isa<CXXOperatorCallExpr>(c) && isa<CXXMethodDecl>(f) && i == 0) continue;
          if (pi >= f->getNumParams()) continue;
          QualType pt = f->getParamDecl(pi)->getType();
          bool mut = (pt->isReferenceType() || pt->isPointerType()) && !pt->getPointeeType().isConstant(ctx_);
          if (mut && hits(c->getArg(i))) write("and a call may change what it refers to");
        }
        if (anyOutside && userCode(f) && c != callp) write("and a call to user code may change what it refers to");
      }
      if (const auto* ce = dyn_cast<CXXConstructExpr>(st); ce != nullptr && anyOutside && userCode(ce->getConstructor()))
        write("and a constructor may change what it refers to");
    };
    walk(fd_.getBody());
    SourceLocation declAt = ref.getBeginLoc();
    auto before = [&](const Stmt* a, const Stmt* b) {
      return sm_.isBeforeInTranslationUnit(a->getBeginLoc(), b->getBeginLoc());
    };
    auto atOrAfterDecl = [&](const Stmt* a) { return !sm_.isBeforeInTranslationUnit(a->getBeginLoc(), declAt); };
    for (const Event& w : writes) {
      bool afterBinding = atOrAfterDecl(w.at);
      for (const auto& [u, uloops] : uses) {
        if (afterBinding && before(w.at, u)) return w.what + " while it is used later";
        // En loop som innehåller skrivningen och en användning men inte
        // bindningen: nästa varv använder referensen efter skrivningen.
        for (const Stmt* l : w.loops)
          if (std::ranges::find(declLoops, l) == declLoops.end() && std::ranges::find(uloops, l) != uloops.end())
            return w.what + " in a loop that uses it";
      }
    }
    return std::nullopt;
  }

  Text local(const VarDecl& vd) {
    std::string name = varName(vd);
    const Expr* init = vd.getInit();
    // En statisk lokal konstant (STN-75) läses genom sitt värde (constantVar).
    if (vd.isStaticLocal()) {
      if (vd.getType().isConstant(ctx_) && vd.evaluateValue() != nullptr) return std::string();
      return fail("static local '" + name + "'");
    }
    if (init == nullptr) {
      // Skalär utan initierare: Stone har visat att den tilldelas före varje
      // läsning (clangs analys), så värdet i C (godtyckligt för cbmc) läses aldrig.
      QualType t = vd.getType();
      // SLV-97: en array av skalärer som Stone har visat skrivs helt
      // före varje läsning (en loop som fyller den, en utparameter) börjar med
      // ett godtyckligt värde, aldrig ett oinitierat C-objekt.
      if (const auto* at = ctx_.getAsConstantArrayType(t);
          at != nullptr && (at->getElementType()->isIntegralOrEnumerationType() || at->getElementType()->isRealFloatingType())) {
        TRY(ct, cType(t));
        return ct + " " + name + " = " + nondet(ct) + ";\n";
      }
      if (t->isReferenceType() || t->isPointerType() || !(t->isIntegralOrEnumerationType() || t->isRealFloatingType()))
        return fail("uninitialized local '" + name + "'");
      TRY(ct, cType(t));
      return ct + " " + name + ";\n";
    }
    if (const CXXRecordDecl* rd = vd.getType()->getAsCXXRecordDecl(); rd != nullptr && rd->isLambda()) {
      const auto* le = dyn_cast<LambdaExpr>(init->IgnoreImplicit());
      if (le == nullptr) return fail("lambda variable '" + name + "'");
      lambdaVars_[&vd] = le;
      std::string out;  // kopiorna tas nu
      for (const LambdaCapture& cap : le->captures()) {
        if (cap.getCaptureKind() == LCK_ByRef) continue;
        const auto* cv = llvm::cast<VarDecl>(cap.getCapturedVar());
        TRY(ct, cType(cv->getType().getNonReferenceType()));
        std::string n = varName(*cv);
        out += ct + " " + name + "__" + n + " = " + (pointers_.contains(cv) ? "(*" + n + ")" : n) + ";\n";
      }
      return out;
    }
    if (vd.getType()->isPointerType()) return getIf(vd);
    if (iterSpec(vd.getType()) != nullptr) {  // SLV-48: ett index
      auto it = iterOf(init);
      if (!it) return std::unexpected(it.error());
      iters_[&vd] = it->container;
      return "unsigned long " + name + " = " + it->index + ";\n";
    }
    if (const auto* ref = vd.getType()->getAs<ReferenceType>()) {
      QualType t = ref->getPointeeType();
      TRY(ct, cType(t));
      const Expr* target = strip(init);
      if (isa<MaterializeTemporaryExpr>(target)) {  // livslängden förlängs: ett värde
        TRY(x, expr(target));
        return ct + " " + name + " = " + x + ";\n";
      }
      std::string decl = std::string(t.isConstant(ctx_) ? "const " : "") + ct + " *" + name + " = ";
      // Egen funktion som returnerar const T&: C-funktionen ger värdet, så
      // referensen blir en kopia. Det är samma program bara om det den
      // refererar inte kan ändras mellan bindningen och en senare användning
      // (SLV-42; Stone kräver det inte, lånemodellen ser bara döda lån).
      if (const auto* call = dyn_cast<CallExpr>(target)) {
        const FunctionDecl* callee = call->getDirectCallee();
        if (callee != nullptr && t.isConstant(ctx_) && callee->getReturnType()->isLValueReferenceType() &&
            !isTrustedCallee(*callee, sm_)) {
          if (auto why = copyChangesMeaning(vd, *call))
            return fail("const reference '" + vd.getNameAsString() + "' to the result of '" +
                        callee->getNameAsString() + "' would be a copy in C, " + *why);
          TRY(x, expr(target));
          return "const " + ct + " " + name + " = " + x + ";\n";
        }
      }
      // `const Base& b = d;` med d av en härledd klass: en kopia av
      // basdelen (SLV-46, som ett const Base&-argument). Det är samma program
      // bara om inget kan ändra d medan b används; lånemodellen kräver det
      // inte (`d.n = 3; return b.n;` är Stone), så som för SLV-42.
      if (const auto* bc = dyn_cast<ImplicitCastExpr>(target);
          bc != nullptr && t.isConstant(ctx_) &&
          (bc->getCastKind() == CK_UncheckedDerivedToBase || bc->getCastKind() == CK_DerivedToBase)) {
        if (auto why = copyChangesMeaning(vd, *bc->getSubExpr()))
          return fail("const reference '" + vd.getNameAsString() + "' to a base would be a copy in C, " + *why);
        TRY(x, baseCopy(*bc, *bc->getSubExpr(), true));
        return "const " + ct + " " + name + " = " + x + ";\n";
      }
      if (!isa<DeclRefExpr, MemberExpr, UnaryOperator>(target)) {
        auto e = elementAddress(target);
        if (!e) return std::unexpected(e.error());
        pointers_.insert(&vd);
        return e->first + decl + e->second + ";\n";
      }
      TRY(a, address(target));
      pointers_.insert(&vd);
      return decl + a + ";\n";
    }
    TRY(ct, cType(vd.getType()));
    TRY(x, expr(init));
    return ct + " " + name + " = " + x + ";\n";
  }

  // T* x = std::get_if<A>(&v) -> T *x = v.index == k ? &v.u.ak : 0;
  // Returtypen i C: `const T&` som värde, `const T*` som nullableStruct.
  // Nya godtyckliga (giltiga) värden för det ett anrop kan ändra i `target`
  // (ett C-lvalue av typen t). `writable`: värdena själva; kontextreferensernas
  // mål alltid (utom const T&), pekarna i structen aldrig.
  // Ett godtyckligt värde av C-typen ct: ett anrop av en funktion utan kropp
  // med prefixet __VERIFIER_nondet_. cbmc och ESBMC ger ett eget godtyckligt
  // värde per anrop, fast mellan läsningar av variabeln, utan varningen
  // "no body". Indata är aldrig oinitierade variabler: att läsa en sådan är
  // odefinierat beteende i C.
  std::string nondet(const std::string& ct) {
    std::string type = ct;
    for (std::string::size_type at; (at = type.find("const ")) != std::string::npos;) type.erase(at, 6);
    std::string fn = "__VERIFIER_nondet_pork_" + mangled(type);
    out_.decls.emplace_back(fn, type + " " + fn + "(void);\n");
    return fn + "()";
  }

  static std::string mangled(const std::string& ct) {
    std::string out;
    for (char c : ct) out += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    return out;
  }

  // Har en egen klass ett referensfält, direkt eller i ett fält som är en egen
  // klass? En referens byter aldrig mål: ett nytt värde för hela objektet
  // (och assumeValid, som pekar referensen på ett eget objekt i blocket)
  // vore fel och dinglar efter blocket.
  bool hasRefFields(const CXXRecordDecl* rd, int depth = 0) {
    if (rd == nullptr || !rd->hasDefinition() || depth > 16 || sequenceSpec(rd) || optionalSpec(rd) || variantSpec(rd))
      return false;
    // Ett fält av std-typ: dess C-struct är porks modell, inte fälten i libstdc++.
    if (depth > 0 && sm_.isInSystemHeader(rd->getDefinition()->getLocation())) return false;
    for (const FieldDecl* f : allFields(*rd->getDefinition()))
      if (f->getType()->isReferenceType() ||
          hasRefFields(f->getType().getCanonicalType()->getAsCXXRecordDecl(), depth + 1))
        return true;
    return false;
  }

  // new values for the elements of a std::span<T> (at most the model's
  // capacity of them: a span has at most that many, SLV-67).
  Text havocSpan(const ClassTemplateSpecializationDecl& spec, const std::string& target) {
    QualType et = spanElement(spec);
    TRY(ect, cType(et));
    std::string k = "pork_hk" + std::to_string(++loops_), h = "pork_h" + std::to_string(loops_);
    std::string check;
    if (!spanExtent(spec))
      check = "__CPROVER_assert(" + target + ".size <= " + bound() + ", " +
              quoted("a std::span<T> whose elements get new values has at most --vector-bound + --vector-growth elements") +
              ");\n";
    return check + "for (unsigned long " + k + " = 0; " + k + " < " + target + ".size && " + k + " < " + bound() + "; ++" + k +
           ") {\n  " + ect + " " + h + " = " + nondet(ect) + ";\n" + assumeValid(et, h) + "  " + target + ".data[" + k +
           "] = " + h + ";\n}\n";
  }

  Text havocInto(QualType t, const std::string& target, bool writable) {
    t = t.getCanonicalType().getUnqualifiedType();
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    bool hasRefs = hasRefFields(rd);
    if (!hasRefs) {
      if (!writable) return std::string();
      TRY(ct, cType(t));
      std::string h = "pork_h" + std::to_string(++loops_);
      return "{\n  " + ct + " " + h + " = " + nondet(ct) + ";\n" + assumeValid(t, h) + "  " + target + " = " + h + ";\n}\n";
    }
    std::string out;
    for (const FieldDecl* f : allFields(*rd->getDefinition())) {
      std::string field = target + "." + f->getNameAsString();
      if (const auto* ref = f->getType()->getAs<LValueReferenceType>()) {
        QualType pt = ref->getPointeeType();
        const CXXRecordDecl* prd = pt->getAsCXXRecordDecl();
        if (prd != nullptr && prd->hasDefinition() && prd->getDefinition()->isPolymorphic()) continue;  // port
        TRY(h, havocInto(pt, "(*" + field + ")", !pt.isConstant(ctx_)));
        out += h;
      } else if (writable) {
        TRY(h, havocInto(f->getType(), field, true));
        out += h;
      }
    }
    return out;
  }

  // Ett dispatchande anrop (SLV-34): gränssnittskontraktets kontraktsversion
  // (förvillkoret kontrolleras, eftervillkoret antas, T&-argument får nya
  // värden), sedan nya värden för allt utanför funktionen som implementationen
  // kan nå (STN-54): *this, kontexten och referensparametrarna. Saknas
  // kontraktet: "no contract for 'I::f (interface contract)'".
  Text dispatchCall(const CallExpr& c, const CXXMethodDecl& md, unsigned first) {
    std::string name = interfaceContractName(md);
    out_.contracts.emplace(name, displayName(md) + " (interface contract)");
    out_.externals.emplace(name, std::string());
    TRY(it, cType(ctx_.getCanonicalTagType(md.getParent())));
    std::string ret = "void";
    if (!md.getReturnType()->isVoidType()) {
      if (md.getReturnType()->isPointerType()) return fail("dispatching call returning a pointer");
      TRY(r, cType(md.getReturnType().getNonReferenceType()));
      ret = r;
    }
    std::string plist = md.isConst() ? it : it + "*";
    for (const ParmVarDecl* p : md.parameters()) {
      QualType t = p->getType();
      // the implementation may write through a std::span<T>; the havoc
      // below covers references only.
      if (const auto* ss = silverSpanSpec(t.getNonReferenceType()); ss != nullptr && writableSpan(*ss))
        return fail("dispatching call with a std::span<T> parameter (not translated yet)");
      bool pointer = viaPointer(t, &md);
      if (const auto* ref = t->getAs<LValueReferenceType>()) t = ref->getPointeeType();
      TRY(ct, cType(t));
      plist += ", " + ct + (pointer ? "*" : "");
    }
    out_.decls.emplace_back("proto:" + name, ret + " " + name + "(" + plist + ");\n");

    std::string k = std::to_string(++loops_);
    std::string selfArg = md.isConst() ? "((" + it + "){0})" : "&pork_if" + k;
    std::string args = selfArg;
    for (unsigned i = first; i < c.getNumArgs(); ++i) {
      unsigned pi = i - first;
      if (pi >= md.getNumParams()) return fail("variadic call");
      QualType pt = md.getParamDecl(pi)->getType();
      if (const StringLiteral* lit = stringLiteralArg(c.getArg(i), pt)) {
        args += ", " + cStringLiteral(*lit);
      } else if (viaPointer(pt, &md)) {
        TRY(a, pointerArgument(pt, c.getArg(i)));
        args += ", " + a;
      } else {
        TRY(a, expr(c.getArg(i)));
        args += ", " + a;
      }
    }
    std::string havoc;
    if (self_ == Self::constPointer) {  // som const std::string& nedan (SLV-59)
      QualType st = ctx_.getCanonicalTagType(llvm::cast<CXXMethodDecl>(fd_).getParent());
      TRY(ct, cType(st));
      shadows_.emplace("pork_sh_self", "  " + ct + " pork_sh_self = *self;\n");
      TRY(h, havocInto(st, "pork_sh_self", true));
      havoc += h + "  self = &pork_sh_self;\n";
    } else if (self_ != Self::none) {
      TRY(h, havocInto(ctx_.getCanonicalTagType(llvm::cast<CXXMethodDecl>(fd_).getParent()),
                       self_ == Self::pointer ? "(*self)" : "self", true));
      havoc += h;
    }
    for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
      const ParmVarDecl* p = fd_.getParamDecl(i);
      if (!p->getType()->isReferenceType()) continue;
      bool pointer = pointers_.contains(p);
      QualType pt = p->getType().getNonReferenceType();
      if (pointer && pt.isConstant(ctx_)) {
        // const std::string& (SLV-59): anroparens objekt ändras inte, som när
        // parametern var en kopia; parametern pekar efteråt på en egen
        // godtycklig kopia. Ingen vy in i den lever över anropet (Stone, STN-54).
        std::string n = varName(*p, i), sh = "pork_sh_" + n;
        TRY(ct, cType(pt.getUnqualifiedType()));
        shadows_.emplace(sh, "  " + ct + " " + sh + " = *" + n + ";\n");
        TRY(h, havocInto(pt, sh, true));
        havoc += h + "  " + n + " = &" + sh + ";\n";
        continue;
      }
      TRY(h, havocInto(pt, pointer ? "(*" + varName(*p, i) + ")" : varName(*p, i), true));
      havoc += h;
    }
    std::string pre = md.isConst() ? "" : it + " pork_if" + k + " = {0}; ";
    std::string call = name + "(" + args + ")";
    // På en rad, så att resten av uttrycket (`s.scale(x) + 1`) behåller
    // sin #line (havoc har inga #line-rader).
    std::ranges::replace(havoc, '\n', ' ');
    if (ret == "void") return "({ " + pre + call + "; " + havoc + " })";
    return "({ " + pre + ret + " pork_dr" + k + " = " + call + "; " + havoc + " pork_dr" + k + "; })";
  }

  static bool returnsOwnClass(const FunctionDecl& fd) {
    const auto* md = dyn_cast<CXXMethodDecl>(&fd);
    if (md == nullptr) return false;
    const ASTContext& ctx = md->getASTContext();
    return ctx.hasSameType(md->getReturnType().getNonReferenceType().getUnqualifiedType().getCanonicalType(),
                           ctx.getCanonicalTagType(md->getParent()));
  }

  // SLV-50: C-typen för en observerande pekare, "const struct T *".
  Text pointerCType(QualType t) {
    QualType pointee = t->getPointeeType();
    TRY(ct, cType(pointee.getUnqualifiedType()));
    return std::string(pointee.isConstQualified() ? "const " : "") + ct + " *";
  }

  Text returnCType() {
    QualType rt = returnOf_->getReturnType();
    if (rt->isPointerType()) return nullableStruct(rt->getPointeeType());
    // SLV-41: T& in i *this (STN-76) är en väg som anroparen skriver genom;
    // ett returnerat värde vore inte samma program. (`return *this` som C&,
    // STN-73, översätts redan.)
    if (const auto* ref = rt->getAs<LValueReferenceType>(); ref != nullptr && !ref->getPointeeType().isConstant(ctx_) &&
        !returnsOwnClass(*returnOf_))
      return fail("return type " + rt.getAsString() + " (a non-const reference, not translated yet)");
    return cType(rt.getNonReferenceType());
  }

  // `const T*` som returvärde (Stone: null eller ett lån in i *this/en
  // const&-parameter): `struct { _Bool has; T v; }`. En const&-parameter är
  // en kopia i C, så en C-pekare in i den skulle hänga; värdet är detsamma
  // eftersom lånet hindrar ändringar medan anroparen använder pekaren.
  Text nullableStruct(QualType pointee) {
    TRY(vt, cType(pointee));
    std::string name = "struct np_" + ident(vt) + "_" + hash8(pointee.getCanonicalType().getUnqualifiedType().getAsString());
    if (types_.insert(name).second) out_.decls.emplace_back(name, name + " {\n  _Bool has;\n  " + vt + " v;\n};\n");
    return name;
  }

  Text returnValue(const Expr* e) {
    QualType rt = returnOf_->getReturnType();
    if (!rt->isPointerType()) return expr(e);
    if (returnOf_ != &fd_) return fail("pointer returned from a lambda (not translated yet)");
    TRY(st, nullableStruct(rt->getPointeeType()));
    std::string none = "((" + st + "){0})";
    if (e->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull) != Expr::NPCK_NotNull) return none;
    const Expr* x = e->IgnoreParenImpCasts();
    if (const auto* w = dyn_cast<ExprWithCleanups>(x)) x = w->getSubExpr()->IgnoreParenImpCasts();
    if (const auto* dr = dyn_cast<DeclRefExpr>(x)) {
      const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
      if (vd == nullptr || (!nullables_.contains(vd) && !observing_.contains(vd)))
        return fail("returned pointer is not a get_if pointer");
      std::string n = varName(*vd);
      return "(" + n + " ? ((" + st + "){1, *" + n + "}) : " + none + ")";
    }
    if (const auto* c = dyn_cast<CallExpr>(x); c != nullptr && c->getDirectCallee() != nullptr) {
      if (c->getDirectCallee()->getQualifiedNameAsString() == "std::get_if") {
        auto slot = getIfSlot(*c, rt->getPointeeType());
        if (!slot) return std::unexpected(slot.error());
        return "(" + slot->first + " ? ((" + st + "){1, " + slot->second + "}) : " + none + ")";
      }
      return expr(c);  // en annan funktion som returnerar samma struct
    }
    return fail("returned pointer");
  }

  // std::get_if<A>(&v): (villkor, alternativets lvalue).
  std::expected<std::pair<std::string, std::string>, std::string> getIfSlot(const CallExpr& c, QualType pointee) {
    const auto* u = c.getNumArgs() == 1 ? dyn_cast<UnaryOperator>(c.getArg(0)->IgnoreParenImpCasts()) : nullptr;
    if (u == nullptr || u->getOpcode() != UO_AddrOf) return fail("std::get_if without &");
    const Expr* object = u->getSubExpr();
    const auto* spec = variantSpec(object->getType());
    if (spec == nullptr || !isPath(object)) return fail("std::get_if on this expression");
    auto k = altIndex(*spec, pointee);
    if (!k) return std::unexpected(k.error());
    TRY(v, expr(object));
    std::string slot = std::to_string(*k);
    return std::pair{v + ".index == " + slot + "ul", v + ".u.a" + slot};
  }

  Text getIf(const VarDecl& vd) {
    // `const T* x = f(...)`, f returnerar const T* (nullableStruct): värdet i
    // en dold lokal, x pekar in i den (eller är null), som en get_if-pekare.
    // STN-175: `const char* w = e.what();` is an observing pointer.
    if (!caught_.empty() && caughtWhat(vd.getInit()->IgnoreParenImpCasts()) != nullptr) {
      TRY(pt, pointerCType(vd.getType()));
      TRY(x, expr(vd.getInit()));
      observing_.insert(&vd);
      return pt + varName(vd) + " = " + x + ";\n";
    }
    const auto* uget = dyn_cast<CXXMemberCallExpr>(vd.getInit()->IgnoreParenImpCasts());
    if (uget != nullptr && uget->getMethodDecl() != nullptr &&
        uniqueSpec(ctx_.getCanonicalTagType(uget->getMethodDecl()->getParent())) != nullptr) {
      // SLV-57: p.get() är en observerande pekare in i p (eller null).
      TRY(pt, pointerCType(vd.getType()));
      TRY(x, expr(vd.getInit()));
      observing_.insert(&vd);
      return pt + varName(vd) + " = " + x + ";\n";
    }
    if (const auto* call = dyn_cast<CallExpr>(vd.getInit()->IgnoreParenImpCasts());
        call != nullptr && call->getDirectCallee() != nullptr &&
        call->getDirectCallee()->getQualifiedNameAsString() != "std::get_if") {
      QualType pointee = vd.getType()->getPointeeType();
      TRY(st, nullableStruct(pointee));
      TRY(ct, cType(pointee));
      TRY(x, expr(call));
      std::string n = varName(vd), hidden = "pork_np_" + n;
      nullables_.insert(&vd);
      return st + " " + hidden + " = " + x + ";\nconst " + ct + " *" + n + " = " + hidden + ".has ? &" + hidden +
             ".v : 0;\n";
    }
    const auto* c = dyn_cast<CallExpr>(vd.getInit()->IgnoreImplicit());
    // SLV-50: en observerande lokal pekare (&x, nullptr, en annan pekare, ?:).
    if (c == nullptr) {
      TRY(pt, pointerCType(vd.getType()));
      TRY(x, expr(vd.getInit()));
      observing_.insert(&vd);
      return pt + varName(vd) + " = " + x + ";\n";
    }
    const auto* u = c && c->getNumArgs() == 1 ? dyn_cast<UnaryOperator>(c->getArg(0)->IgnoreParenImpCasts()) : nullptr;
    if (u == nullptr || u->getOpcode() != UO_AddrOf) return fail("pointer variable '" + varName(vd) + "'");
    const Expr* object = u->getSubExpr();
    const auto* spec = variantSpec(object->getType());
    if (spec == nullptr || !isPath(object)) return fail("std::get_if on this expression");
    QualType pointee = vd.getType()->getPointeeType();
    auto k = altIndex(*spec, pointee);
    if (!k) return std::unexpected(k.error());
    TRY(ct, cType(pointee));
    TRY(v, expr(object));
    nullables_.insert(&vd);
    std::string slot = std::to_string(*k);
    return std::string(pointee.isConstant(ctx_) ? "const " : "") + ct + " *" + varName(vd) + " = " + v +
           ".index == " + slot + "ul ? &" + v + ".u.a" + slot + " : 0;\n";
  }

  const FunctionDecl& fd_;
  // SLV-94: funktionen vars return översätts just nu: fd_, eller operator()
  // i en lambda (lambdaFunction).
  const FunctionDecl* returnOf_ = &fd_;
  const CXXMethodDecl* contractOf_ = nullptr;  // fd_ är gränssnittskontraktet för den här metoden
  ASTContext& ctx_;
  const SourceManager& sm_;
  TranslateOptions options_;
  // Under testramens antaganden, fälten som programmet kan läsa (annars nullptr: allt).
  const std::set<const FieldDecl*>* reads_ = nullptr;
  unsigned sideEffectMarks_ = 0;           // STN-20: markörer för inre sidoeffekter
  std::vector<std::string> issuedMarks_;
  CFunction out_;
  Self self_ = Self::none;
  std::set<const VarDecl*> pointers_;  // T&-parametrar och lokala referenser: pekare i C
  std::map<std::string, std::string> shadows_;  // pork_sh_<param>: kopior efter gränssnittsanrop (SLV-59)
  std::set<const VarDecl*> nullables_;  // get_if-pekare: pekare i C, används som pekare
  std::set<const VarDecl*> observing_;  // SLV-50: pekarparametrar och lokala pekare, pekare i C
  std::set<unsigned> nonNullParams_;    // STN-112: pekarparametrar som inte är null
  std::map<const CallExpr*, std::string> olds_;  // SLV-51: PORK_OLD -> kopian från ingången
  std::map<const VarDecl*, const LambdaExpr*> lambdaVars_;
  std::map<const VarDecl*, const Expr*> iters_;  // SLV-48: iteratorvariabel -> behållaren
  std::map<const CXXMethodDecl*, std::string> lambdaNames_;
  std::string lambdaDefs_;  // lambdornas C-funktioner, före definitionen
  std::map<const ValueDecl*, std::string> overrides_;  // namn som ersätts (PORK_POST)
  std::string postCheck_;   // assert av eftervillkoret vid return (tomt = inget)
  bool inContract_ = false;  // översätter PRE/POST: anrop noteras i contractCallees
  std::set<std::string> types_;        // deklarerade structar och hjälpfunktioner
  OwningFields owning_;                // SLV-75: ägande pekarfält (STN-106)
  // SLV-74: destruktoranrop för lokaler med egen destruktor, ett omfång per
  // block; break/continue förstör omfången innanför loopen/switchen.
  std::vector<std::vector<std::string>> scopes_;
  // SLV-43, STN-175: the try blocks the statement being translated is in.
  struct TryFrame {
    unsigned id;
    const CXXTryStmt* ts;
    std::size_t depth;        // scopes_.size() at the try block
    std::vector<bool> used;   // a check jumps to handler k
    std::vector<bool> ownWhat;  // ... with a class that overrides what()
  };
  // The exception objects of the handlers being translated, with the C
  // name of the char that e.what() points to (caughtObject).
  std::map<const VarDecl*, std::string> caught_;
  std::vector<TryFrame> tries_;
  unsigned tryCount_ = 0;
  unsigned handlerDepth_ = 0;  // > 0 inside a handler (SLV-52)
  std::vector<std::size_t> breakDepth_, continueDepth_;
  const Stmt* directChild_ = nullptr;  // satsen som står direkt i det innersta blocket
  std::set<std::string> recordsInProgress_;  // record() på väg ner (rekursiva typer, STN-63)
  unsigned loops_ = 0;                 // unika loopvariabler i harnessen
  // SLV-125: translating the unrolled variant of an induction loop.
  bool unrolling_ = false;
  // A statement's reach marker, kept when the statement is translated again.
  std::map<const Stmt*, unsigned> reachIds_;
  std::map<const CXXRecordDecl*, bool> holdsShared_;  // SLV-118
  bool allowUnusedPointer_ = false;  // SLV-117: unusedPointerId reads the field
  unsigned inputBounds_ = 0;           // användningar av inputBound()
  bool otherBound_ = false;            // SLV-130: a bound that model B keeps
};

#undef TRY

}  // namespace

std::expected<CFunction, std::string> translateToC(const FunctionDecl& fd, const TranslateOptions& options,
                                                   const std::set<unsigned>& nonNullParams) {
  return Translator(fd, options, nonNullParams).run();
}

}  // namespace pork
