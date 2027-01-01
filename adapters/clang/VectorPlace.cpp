#include "VectorPlace.hpp"

#include "ArrayData.hpp"
#include "CStdTypes.hpp"
#include "LibraryOrigin.hpp"
#include "Span.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/ExprCXX.h>

using namespace clang;

namespace pork {

bool vectorElement(QualType t) {
  if (t.isVolatileQualified()) return false;
  t = t.getCanonicalType().getUnqualifiedType();
  if (const auto* e = t->getAsEnumDecl()) return e->getName() == "byte" && library::inStdNamespace(*e);
  if (t->isBooleanType()) return false;
  if (t->isIntegerType()) return true;
  return t->isSpecificBuiltinType(BuiltinType::Float) || t->isSpecificBuiltinType(BuiltinType::Double);
}

namespace {

constexpr const char* forms =
    "is not a position in a buffer named directly: b.data() + k, b.data() or &b[k] for a std::span, std::array or "
    "std::vector b, also b + k or b for an array, where b is a local, a parameter or a field of one or of *this (a "
    "pointer parameter is no buffer: take a std::span)";

// The buffer b a position names: base is `b.data()` or an array b, or,
// under a subscript `&b[k]`, b itself.
std::expected<VectorPlace, std::string> buffer(const Expr* base, const ASTContext& ctx, bool subscript) {
  const Expr* object = base->IgnoreParenImpCasts();
  bool data = false;
  if (!subscript)
    if (auto mc = library::noArgumentCall(object, "data")) {
      object = mc->object->IgnoreParenImpCasts();
      data = true;
    }
  // A field of b through `.`, at any depth, or of *this in a member
  // function (`this->f`, also implicit): not a reference, not a member of
  // a union (reading another member than the last one written is no
  // value).
  const Expr* root = object;
  while (const auto* m = dyn_cast<MemberExpr>(root)) {
    const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
    if (f == nullptr || f->getType()->isReferenceType() || f->getParent()->isUnion())
      return std::unexpected(std::string(forms));
    root = m->getBase()->IgnoreParenImpCasts();
    if (m->isArrow() && !isa<CXXThisExpr>(root)) return std::unexpected(std::string(forms));
  }
  // The root: a local or a parameter, or *this under a field (as `m.f` for
  // a parameter m).
  if (!(isa<CXXThisExpr>(root) && root != object)) {
    const auto* dr = dyn_cast<DeclRefExpr>(root);
    const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (v == nullptr || !(v->hasLocalStorage() || isa<ParmVarDecl>(v))) return std::unexpected(std::string(forms));
  }
  // The type of the expression: const from a const reference or a const
  // object above the field.
  QualType t = object->getType().getNonReferenceType();
  VectorPlace p;
  p.buffer = object;
  if (const auto* spec = silverSpanSpec(t); spec != nullptr && (data || subscript)) {
    QualType arg = spec->getTemplateArgs()[0].getAsType();
    p.sized = true;
    p.span = true;
    p.element = arg;
    p.constElements = arg.isConstQualified();
    return p;
  }
  if (const auto* spec = ctranslate::vectorSpec(t); spec != nullptr && (data || subscript)) {
    p.sized = true;
    p.element = spec->getTemplateArgs()[0].getAsType();
    p.constElements = t.isConstQualified();
    return p;
  }
  if (const auto* spec = ctranslate::stdArraySpec(t); spec != nullptr && (data || subscript) && spec->getTemplateArgs().size() == 2 &&
                                          spec->getTemplateArgs()[1].getKind() == TemplateArgument::Integral) {
    p.element = spec->getTemplateArgs()[0].getAsType();
    p.length = spec->getTemplateArgs()[1].getAsIntegral().getZExtValue();
    p.constElements = t.isConstQualified() || p.element.isConstQualified();
    return p;
  }
  if (const auto* a = ctx.getAsConstantArrayType(t); a != nullptr && !data) {
    p.element = a->getElementType();
    p.length = a->getSize().getZExtValue();
    p.constElements = t.isConstQualified() || p.element.isConstQualified();
    return p;
  }
  return std::unexpected(std::string(forms));
}

}  // namespace

std::expected<VectorPlace, std::string> vectorPlace(const Expr* argument, const ASTContext& ctx) {
  // The implicit conversions (to void*, to const) and one cast to the
  // intrinsic's pointer type belong to the argument.
  const Expr* e = argument->IgnoreParenImpCasts();
  QualType target = e->getType();
  if (const auto* c = dyn_cast<ExplicitCastExpr>(e)) {
    if (!isa<CStyleCastExpr>(c) && !isa<CXXReinterpretCastExpr>(c) && !isa<CXXStaticCastExpr>(c))
      return std::unexpected(std::string(forms));
    target = c->getType();
    e = c->getSubExpr()->IgnoreParenImpCasts();
  }
  VectorPlace p;
  p.position = e;
  const Expr* base = e;
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->getOpcode() == BO_Add) {
    if (!b->getRHS()->getType()->isIntegerType()) return std::unexpected(std::string(forms));
    p.offset = b->getRHS();
    base = b->getLHS();
  } else if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_AddrOf) {
    const Expr* s = u->getSubExpr()->IgnoreParens();
    if (const auto* as = dyn_cast<ArraySubscriptExpr>(s)) {
      p.offset = as->getIdx();
      base = as->getBase();
    } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(s);
               oc != nullptr && oc->getOperator() == OO_Subscript && oc->getNumArgs() == 2) {
      p.offset = oc->getArg(1);
      base = oc->getArg(0);
    } else {
      return std::unexpected(std::string(forms));
    }
  }
  auto b = buffer(base, ctx, isa<UnaryOperator>(e));
  if (!b) return b;
  p.buffer = b->buffer;
  p.sized = b->sized;
  p.span = b->span;
  p.length = b->length;
  p.constElements = b->constElements;
  QualType element = b->element;
  QualType shown = element;  // const is the buffer's, not the type's
  shown.removeLocalConst();
  if (!vectorElement(element))
    return std::unexpected("is in a buffer of " + shown.getAsString() +
                           " (the elements shall be an integer type other than bool, std::byte, float or double, "
                           "not volatile)");
  p.element = element.getUnqualifiedType();
  // A cast shall not drop const from the elements, nor add volatile.
  if (target->isPointerType()) {
    QualType to = target->getPointeeType();
    if (p.constElements && !to.isConstQualified())
      return std::unexpected(std::string("has a cast that drops const from the elements"));
    if (to.isVolatileQualified()) return std::unexpected(std::string("has a cast to a volatile pointer"));
  }
  return p;
}

}  // namespace pork
