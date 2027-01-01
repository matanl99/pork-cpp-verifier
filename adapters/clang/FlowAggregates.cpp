#include "FlowAggregates.hpp"
#include "AggregateFields.hpp"
#include "FieldId.hpp"
#include "LibraryOrigin.hpp"
#include <clang/AST/ExprCXX.h>
#include <clang/Basic/SourceManager.h>

using namespace clang;

namespace pork::aggregates {
namespace {
// Wide flat records retain their precision. Only nested expansion is capped.
auto copyLeaves(QualType type) {
  return aggregateFields(type, [](QualType t, std::size_t depth, std::size_t count) {
    if (depth > 4 || (depth > 1 && count >= 64) || t.isVolatileQualified()) return FieldVisit::reject;
    if (t->isArithmeticType()) return FieldVisit::leaf;
    const auto* rd = t->getAsCXXRecordDecl();
    if (!rd || !rd->isAggregate() || !rd->isTriviallyCopyable() ||
        pork::library::systemDeclaration(*rd)) return FieldVisit::reject;
    // STN-268: a union is one place, its members share it.
    if (rd->isUnion()) return FieldVisit::leaf;
    return FieldVisit::descend;
  });
}

std::string flowSuffix(const FieldPath& path) {
  std::string suffix;
  for (const auto* field : path) suffix += "." + flowFieldId(*field);
  return suffix;
}

struct ParameterChoice {
  std::string condition, yes, no;
  FlowValues read(const std::string& suffix) const {
    return {FlowValue::read(condition), FlowValue::read(yes + suffix), FlowValue::read(no + suffix)};
  }
};

// Only direct parameters: no conversion, call, index or reference
// binding whose evaluation could add further dependencies.
std::optional<ParameterChoice> parameterChoice(const FunctionDecl& fd, Place place,
                                               const ConditionalOperator& choice) {
  auto direct = [&](const Expr* arg, QualType type) -> std::optional<std::string> {
    const auto* ref = dyn_cast<DeclRefExpr>(arg->IgnoreParenImpCasts());
    const auto* p = ref ? dyn_cast<ParmVarDecl>(ref->getDecl()) : nullptr;
    if (!p || p->getDeclContext() != &fd || ref->getType().isVolatileQualified() ||
        !fd.getASTContext().hasSameUnqualifiedType(ref->getType(), type)) return std::nullopt;
    return place(ref);
  };
  auto condition = direct(choice.getCond(), fd.getASTContext().BoolTy);
  auto yes = direct(choice.getTrueExpr(), choice.getType());
  auto no = direct(choice.getFalseExpr(), choice.getType());
  if (!condition || !yes || !no) return std::nullopt;
  return ParameterChoice{*condition, *yes, *no};
}

// Listan, om init är en klammerlista som initierar ett aggregat (inte en
// kopia genom en genomskinlig lista, `S s{t}`).
const InitListExpr* recordList(const Expr* init) {
  if (init == nullptr) return nullptr;
  const Expr* e = init;
  while (true) {
    e = e->IgnoreParenImpCasts();
    if (const auto* fe = dyn_cast<FullExpr>(e)) e = fe->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* f = dyn_cast<CXXFunctionalCastExpr>(e)) e = f->getSubExpr();
    else break;
  }
  const auto* list = dyn_cast<InitListExpr>(e);
  if (list == nullptr || list->isTransparent() || list->getType()->getAsRecordDecl() == nullptr) return nullptr;
  return list;
}

// Baserna (icke-virtuella, i ordning) och de namngivna fälten, ett element
// var, och varje del går att skriva för sig: inte en union, inga
// referensfält, inga namnlösa medlemmar, ingen standardinitierare som läser
// objektet (`int y = x + 1;`, STN-104). Nästlade listor av samma slag.
bool readsThis(const Stmt* s) {
  if (s == nullptr) return false;
  if (isa<CXXThisExpr>(s)) return true;
  for (const Stmt* c : s->children())
    if (readsThis(c)) return true;
  return false;
}

bool listFields(const InitListExpr& list) {
  const auto* rd = dyn_cast_or_null<CXXRecordDecl>(list.getType()->getAsRecordDecl());
  if (rd == nullptr || rd->isUnion() || !rd->isAggregate()) return false;
  // En std-typ (`std::array<int, 2>{a, s}`): fälten är interna (`_M_elems`)
  // och läses genom sina metoder (`arr[1]`, platsen `arr[*]`), inte som
  // fält. Listan är ett värde, som förut.
  if (pork::library::systemDeclaration(*rd)) return false;
  std::vector<const FieldDecl*> fields;
  for (const FieldDecl* f : rd->fields()) {
    if (f->isUnnamedBitField()) continue;
    if (f->isAnonymousStructOrUnion() || f->getName().empty() || f->getType()->isReferenceType()) return false;
    fields.push_back(f);
  }
  if (list.getNumInits() != rd->getNumBases() + fields.size()) return false;
  unsigned i = 0;
  for (const CXXBaseSpecifier& b : rd->bases()) {
    const InitListExpr* sub = b.isVirtual() ? nullptr : recordList(list.getInit(i++));
    if (sub == nullptr || !listFields(*sub)) return false;
  }
  for (std::size_t k = 0; k < fields.size(); ++k, ++i) {
    const Expr* e = list.getInit(i);
    if (const auto* d = dyn_cast<CXXDefaultInitExpr>(e); d != nullptr && readsThis(d->getExpr())) return false;
    // STN-268: a union field's list is one value, the union one place.
    if (const InitListExpr* sub = recordList(e); sub != nullptr && !sub->getType()->isUnionType() && !listFields(*sub))
      return false;
  }
  return true;
}

void collectFields(const std::string& target, const InitListExpr& list, Plan& out) {
  const auto* rd = cast<CXXRecordDecl>(list.getType()->getAsRecordDecl());
  unsigned i = 0;
  for ([[maybe_unused]] const CXXBaseSpecifier& b : rd->bases())
    collectFields(target, *recordList(list.getInit(i++)), out);
  for (const FieldDecl* f : rd->fields()) {
    if (f->isUnnamedBitField()) continue;
    const Expr* e = list.getInit(i++);
    std::string place = target + "." + flowFieldId(*f);
    if (const InitListExpr* sub = recordList(e); sub != nullptr && !sub->getType()->isUnionType()) {
      out.push_back({place, nullptr, f});
      collectFields(place, *sub, out);
      continue;
    }
    out.push_back({place, e, f});
  }
}

}  // namespace

std::optional<FlowValues> choiceRead(const FunctionDecl& fd, Place place, const ConditionalOperator& c,
                                     const FieldDecl& field) {
  if (auto choice = parameterChoice(fd, place, c); choice && copyLeaves(c.getType()))
    return choice->read("." + flowFieldId(field));
  return std::nullopt;
}

bool parameterFields(const FunctionDecl& fd, Place place, const std::string& target, QualType type,
                     const Expr* rhs, std::vector<FlowStmt>& out) {
  const Expr* source = rhs->IgnoreParenImpCasts();
  if (!fd.getASTContext().hasSameUnqualifiedType(source->getType(), type)) return false;
  if (const auto* c = dyn_cast<ConditionalOperator>(source)) {
    auto choice = parameterChoice(fd, place, *c);
    if (!choice) return false;
    auto leaves = copyLeaves(type);
    if (!leaves) return false;
    for (const auto& leaf : *leaves) {
      const auto suffix = flowSuffix(leaf);
      out.push_back({FlowStmt::Kind::assign, target + suffix, choice->read(suffix), {}, {}, false, true});
    }
    return true;
  }
  const Expr* root = source;
  while (const auto* m = dyn_cast<MemberExpr>(root)) {
    const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
    if (!f || m->isArrow() || f->getType()->isReferenceType() || f->getParent()->isUnion()) return false;
    root = m->getBase()->IgnoreParenImpCasts();
  }
  const auto* ref = dyn_cast<DeclRefExpr>(root);
  const auto* src = ref ? dyn_cast<ParmVarDecl>(ref->getDecl()) : nullptr;
  if (!src || src->getDeclContext() != &fd) return false;
  auto from = place(source);
  if (!from) return false;
  auto leaves = copyLeaves(type);
  if (!leaves) return false;
  for (const auto& leaf : *leaves) {
    const auto suffix = flowSuffix(leaf);
    out.push_back({FlowStmt::Kind::assign, target + suffix,
                   {FlowValue::read(*from + suffix)}, {}, {}, false, true});
  }
  return true;
}

const InitListExpr* splittableList(const Expr* init) {
  const auto* list = recordList(init);
  return list && listFields(*list) ? list : nullptr;
}

std::optional<Plan> planList(const ASTContext& ctx, const std::string& target, const Expr* init, bool local) {
  Plan parts;
  if (const auto* list = splittableList(init)) {
    collectFields(target, *list, parts);
  } else {
    // Only local arrays have precise index places. Cap the number
    // of statements by explicit elements, never by declared size.
    if (!local) return std::nullopt;
    const auto* a = dyn_cast<InitListExpr>(init->IgnoreParenImpCasts());
    if (!a) return std::nullopt;
    if (const auto* rd = a->getType()->getAsCXXRecordDecl()) {
      // std::array with a single backing C array, not arbitrary records.
      if (a->getNumInits() != 1 || rd->getQualifiedNameAsString() != "std::array" ||
          pork::library::projectDeclaration(*rd)) return std::nullopt;
      a = dyn_cast_or_null<InitListExpr>(a->getInit(0));
    }
    if (!a || !a->getType()->isConstantArrayType() || a->getNumInits() > 32 || a->getNumInits() == 0)
      return std::nullopt;
    const auto* type = ctx.getAsConstantArrayType(a->getType());
    if (!type->getElementType()->isArithmeticType()) return std::nullopt;
    if (a->hasArrayFiller()) {
      if (!isa<ImplicitValueInitExpr>(a->getArrayFiller())) return std::nullopt;
    } else if (type->getSize() != a->getNumInits()) return std::nullopt;
    for (const Expr* e : a->inits())
      if (!e || !e->getType()->isArithmeticType()) return std::nullopt;
    for (unsigned i = 0; i < a->getNumInits(); ++i)
      parts.push_back({target + "[" + std::to_string(i) + "]", a->getInit(i), nullptr});
  }
  return parts;
}

}  // namespace pork::aggregates
