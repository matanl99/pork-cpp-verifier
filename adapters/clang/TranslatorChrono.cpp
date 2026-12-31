// The translation to C: std::chrono::duration and std::chrono::time_point
// (SLV-232). A duration is its count, a time_point the count of its
// duration since the clock's epoch, each in a struct of its own type.
#include "LibraryOrigin.hpp"
#include "Translator.hpp"

#include <cstdint>
#include <numeric>

using namespace clang;

namespace pork::ctranslate {

namespace {
const ClassTemplateSpecializationDecl* chronoSpec(QualType t, const char* name) {
  t = t.getNonReferenceType().getCanonicalType();
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  if (spec == nullptr || !pork::library::systemDeclaration(*spec)) return nullptr;
  return spec->getSpecializedTemplate()->getQualifiedNameAsString() == name ? spec : nullptr;
}

// std::ratio<N, D> as a reduced fraction with D > 0.
std::optional<ChronoRatio> ratioOf(QualType r) {
  const auto* spec = chronoSpec(r, "std::ratio");
  if (spec == nullptr || spec->getTemplateArgs().size() != 2) return std::nullopt;
  const TemplateArgument& n = spec->getTemplateArgs()[0];
  const TemplateArgument& d = spec->getTemplateArgs()[1];
  if (n.getKind() != TemplateArgument::Integral || d.getKind() != TemplateArgument::Integral) return std::nullopt;
  std::int64_t num = n.getAsIntegral().getSExtValue(), den = d.getAsIntegral().getSExtValue();
  if (den == 0 || num == 0) return std::nullopt;
  if (den < 0) {
    num = -num;
    den = -den;
  }
  std::int64_t g = std::gcd(num, den);
  return ChronoRatio{num / g, den / g};
}
}  // namespace

const ClassTemplateSpecializationDecl* Translator::durationSpec(QualType t) {
  return chronoSpec(t, "std::chrono::duration");
}

const ClassTemplateSpecializationDecl* Translator::timePointSpec(QualType t) {
  return chronoSpec(t, "std::chrono::time_point");
}

// The count's type and the period of a duration, or of a time_point's
// duration.
std::optional<ChronoInfo> Translator::chronoInfo(QualType t) {
  if (const auto* tp = timePointSpec(t)) {
    if (tp->getTemplateArgs().size() != 2 || tp->getTemplateArgs()[1].getKind() != TemplateArgument::Type)
      return std::nullopt;
    return chronoInfo(tp->getTemplateArgs()[1].getAsType());
  }
  const auto* d = durationSpec(t);
  if (d == nullptr || d->getTemplateArgs().size() != 2) return std::nullopt;
  QualType rep = d->getTemplateArgs()[0].getAsType().getCanonicalType();
  std::optional<ChronoRatio> p = ratioOf(d->getTemplateArgs()[1].getAsType());
  if (!p || !rep->isArithmeticType() || rep->isBooleanType()) return std::nullopt;
  return ChronoInfo{rep, *p};
}

// `struct dur_<name>_<hash> { Rep r; }`, the same for a time_point.
Text Translator::chronoStruct(const ClassTemplateSpecializationDecl& spec) {
  QualType t = ctx_.getCanonicalTagType(&spec);
  std::optional<ChronoInfo> info = chronoInfo(t);
  if (!info)
    return fail("type " + recordName(spec) + " with a count that is no number or a period that is no std::ratio "
                "(not translated yet)");
  std::string name = std::string(timePointSpec(t) != nullptr ? "struct tp_" : "struct dur_") +
                     ident(recordName(spec)) + "_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  TRY(rt, cType(info->rep));
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n  " + rt + " r;\n};\n");
  return name;
}

// A count x of type `from` as `to`, as static_cast does it: an integer
// wraps, a floating-point value out of range is undefined (checked).
Text Translator::chronoCast(QualType from, QualType to, const std::string& x) {
  if (from->isIntegerType() && to->isIntegerType()) {
    TRY(t, cType(to));
    return "((" + t + ")" + x + ")";
  }
  return convertedValue(from, to, x);
}

// [time.duration.cast]: the count x of a duration `from` as the count of a
// duration `to`, computed as libstdc++ does in the common type of both
// counts and intmax_t. Overflow there is undefined, and checked.
Text Translator::chronoConvert(const std::string& x, const ChronoInfo& from, const ChronoInfo& to) {
  // ratio_divide<from, to>, reduced as libstdc++ reduces it.
  std::int64_t g1 = std::gcd(from.period.num, to.period.num), g2 = std::gcd(from.period.den, to.period.den);
  std::int64_t n = 0, d = 0;
  if (__builtin_mul_overflow(from.period.num / g1, to.period.den / g2, &n) ||
      __builtin_mul_overflow(from.period.den / g2, to.period.num / g1, &d))
    return fail("conversion between std::chrono::duration periods whose ratio does not fit in intmax_t");
  if (d < 0) {
    n = -n;
    d = -d;
  }
  if (n == 1 && d == 1) return chronoCast(from.rep, to.rep, x);
  QualType cr = arithmeticCommon(arithmeticCommon(to.rep, from.rep), ctx_.getIntMaxType());
  TRY(crt, cType(cr));
  TRY(v, chronoCast(from.rep, cr, x));
  std::string num = "((" + crt + ")" + std::to_string(n) + "LL)";
  std::string den = "((" + crt + ")" + std::to_string(d) + "LL)";
  std::string out = n == 1 ? "(" + v + " / " + den + ")"
                    : d == 1 ? "(" + v + " * " + num + ")"
                             : "(" + v + " * " + num + " / " + den + ")";
  return chronoCast(cr, to.rep, out);
}

// The common duration of two ([time.duration.common]): the common count
// type, and the period with the gcd of the numerators over the lcm of the
// denominators.
ChronoInfo Translator::chronoCommon(const ChronoInfo& a, const ChronoInfo& b) const {
  std::int64_t n = std::gcd(a.period.num, b.period.num);
  std::int64_t d = std::lcm(a.period.den, b.period.den);
  return ChronoInfo{arithmeticCommon(a.rep, b.rep), ChronoRatio{n, d}};
}

// A duration or time_point value as C text of its struct.
Text Translator::chronoValue(QualType t, const std::string& count) {
  TRY(ct, cType(t.getNonReferenceType().getUnqualifiedType()));
  return "((" + ct + "){" + count + "})";
}

// The count of a duration or time_point expression, converted to the
// count of `to`.
Text Translator::chronoCountAs(const Expr* e, const ChronoInfo& to) {
  std::optional<ChronoInfo> from = chronoInfo(e->getType());
  if (!from) return fail("std::chrono operand of type " + e->getType().getAsString() + " (not translated yet)");
  TRY(x, expr(e));
  return chronoConvert("(" + x + ").r", *from, to);
}

// A constant duration or time_point: std::chrono::seconds(3), 3s,
// milliseconds::zero().
std::optional<Text> Translator::chronoConstant(const Expr& e) {
  if (e.isValueDependent()) return std::nullopt;  // a call counts as an effect: ask the evaluation
  Expr::EvalResult r;
  if (!e.EvaluateAsRValue(r, ctx_) || r.HasSideEffects || r.HasUndefinedBehavior) return std::nullopt;
  return constant(r.Val, e.getType().getNonReferenceType().getUnqualifiedType());
}

Text Translator::chronoConstantValue(const APValue& v, QualType t) {
  std::optional<ChronoInfo> info = chronoInfo(t);
  if (!info || !v.isStruct() || v.getStructNumFields() != 1)
    return fail("constant of type " + t.getAsString() + " is not supported");
  const APValue* f = &v.getStructField(0);
  if (timePointSpec(t) != nullptr) {  // its duration
    if (!f->isStruct() || f->getStructNumFields() != 1)
      return fail("constant of type " + t.getAsString() + " is not supported");
    f = &f->getStructField(0);
  }
  TRY(x, constant(*f, info->rep));
  return chronoValue(t, x);
}

// SLV-232: a duration or time_point built by a constructor.
Text Translator::chronoConstruct(const CXXConstructExpr& c) {
  QualType t = c.getType();
  std::optional<ChronoInfo> info = chronoInfo(t);
  std::string name = timePointSpec(t) != nullptr ? "std::chrono::time_point" : "std::chrono::duration";
  if (!info) return fail("type " + t.getAsString() + " (not translated yet)");
  if (std::optional<Text> k = chronoConstant(c)) return *k;
  const CXXConstructorDecl* ctor = c.getConstructor();
  if (c.getNumArgs() == 0) {
    // duration() = default leaves the count uninitialized; {} gives 0.
    // time_point() is the epoch ([time.point.cons]).
    if (timePointSpec(t) == nullptr && !c.requiresZeroInitialization())
      return fail("default-initialized " + name + " (its count is indeterminate)");
    return chronoValue(t, "0");
  }
  if (c.getNumArgs() != 1) return fail(name + " constructor with " + std::to_string(c.getNumArgs()) + " arguments");
  const Expr* a = c.getArg(0);
  if (ctor->isCopyOrMoveConstructor()) return expr(a);
  QualType at = a->getType().getNonReferenceType().getCanonicalType();
  if (chronoInfo(at)) {  // from another duration, or another time_point of the clock
    TRY(x, chronoCountAs(a, *info));
    return chronoValue(t, x);
  }
  if (timePointSpec(t) != nullptr) return fail("std::chrono::time_point from " + at.getAsString());
  if (!at->isArithmeticType()) return fail("std::chrono::duration from " + at.getAsString() + " (not translated yet)");
  TRY(x, expr(a));
  TRY(v, chronoCast(at, info->rep, x));
  return chronoValue(t, v);
}

// SLV-232: a function of std::chrono over durations and time points:
// their members, operators, duration_cast and time_point_cast, and a
// clock's now(). none for any other function.
std::optional<Text> Translator::chronoFunction(const CallExpr& c, const FunctionDecl& callee) {
  const DeclContext* dc = callee.getDeclContext();
  const auto* md = dyn_cast<CXXMethodDecl>(&callee);
  bool member = md != nullptr && md->isInstance();
  QualType rt = c.getType().getNonReferenceType().getUnqualifiedType();
  // A clock's now() ([time.clock]): any time point of the clock.
  if (md != nullptr && !member && md->getIdentifier() != nullptr && md->getName() == "now" && c.getNumArgs() == 0) {
    const std::string clock = md->getParent()->getQualifiedNameAsString();
    if (clock != "std::chrono::system_clock" && clock != "std::chrono::steady_clock" &&
        clock != "std::chrono::_V2::system_clock" && clock != "std::chrono::_V2::steady_clock")
      return std::nullopt;
    std::optional<ChronoInfo> info = chronoInfo(rt);
    if (!info) return std::nullopt;
    TRY(rct, cType(info->rep));
    return Text(chronoValue(rt, nondet(rct)));
  }
  bool inChrono = false;
  for (const DeclContext* d = member ? md->getParent()->getDeclContext() : dc; d != nullptr; d = d->getParent())
    if (const auto* ns = dyn_cast<NamespaceDecl>(d);
        ns != nullptr && (ns->getName() == "chrono" || ns->getName() == "chrono_literals"))
      inChrono = true;
  if (!inChrono) return std::nullopt;
  if (!member && md == nullptr && c.getNumArgs() == 0 && chronoInfo(rt)) {  // a literal: 3s
    if (std::optional<Text> k = chronoConstant(c)) return *k;
    return std::nullopt;
  }
  const Expr* object = nullptr;
  unsigned first = 0;
  if (member) {
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c)) object = mc->getImplicitObjectArgument();
    else if (isa<CXXOperatorCallExpr>(c) && c.getNumArgs() >= 1) {
      object = c.getArg(0);
      first = 1;
    }
    if (object == nullptr || !chronoInfo(object->getType())) return std::nullopt;
  }
  bool anyChrono = object != nullptr || chronoInfo(rt).has_value();
  for (const Expr* a : c.arguments()) anyChrono = anyChrono || chronoInfo(a->getType()).has_value();
  if (!anyChrono) return std::nullopt;
  if (chronoInfo(rt)) {
    if (std::optional<Text> k = chronoConstant(c)) return *k;
  }
  std::string fname = callee.getNameAsString();
  unsigned nargs = c.getNumArgs() - first;
  if (member) return chronoMember(c, *md, object, first);
  // duration_cast<To>(d) and time_point_cast<To>(t) ([time.duration.cast],
  // [time.point.cast]).
  if ((fname == "duration_cast" || fname == "time_point_cast") && nargs == 1) {
    std::optional<ChronoInfo> to = chronoInfo(rt);
    if (!to) return std::nullopt;
    TRY(x, chronoCountAs(c.getArg(0), *to));
    return Text(chronoValue(rt, x));
  }
  OverloadedOperatorKind op = callee.getOverloadedOperator();
  if (op == OO_None || nargs != 2) return Text(fail("std::chrono::" + fname + " (not translated yet)"));
  const Expr* l = c.getArg(0);
  const Expr* r = c.getArg(1);
  std::optional<ChronoInfo> li = chronoInfo(l->getType()), ri = chronoInfo(r->getType());
  // Comparisons in the common duration ([time.duration.comparisons],
  // [time.point.comparisons]).
  if (li && ri &&
      (op == OO_EqualEqual || op == OO_ExclaimEqual || op == OO_Less || op == OO_LessEqual || op == OO_Greater ||
       op == OO_GreaterEqual)) {
    ChronoInfo cd = chronoCommon(*li, *ri);
    TRY(a, chronoCountAs(l, cd));
    TRY(b, chronoCountAs(r, cd));
    return Text("(" + a + " " + getOperatorSpelling(op) + " " + b + ")");
  }
  // a <=> b of integer counts: std::strong_ordering, -1, 0 or 1 (SLV-60).
  // A floating-point count gives std::partial_ordering, whose unordered
  // value the model does not follow.
  if (li && ri && op == OO_Spaceship) {
    ChronoInfo cd = chronoCommon(*li, *ri);
    if (!cd.rep->isIntegerType())
      return Text(fail("operator<=> of std::chrono types with a floating-point count (not translated yet)"));
    TRY(ct, cType(cd.rep));
    TRY(a, chronoCountAs(l, cd));
    TRY(b, chronoCountAs(r, cd));
    std::string k = std::to_string(++loops_), x = "pork_cx" + k, y = "pork_cy" + k;
    return Text("({ " + ct + " " + x + " = " + a + "; " + ct + " " + y + " = " + b + "; (signed char)((" + x +
                " > " + y + ") - (" + x + " < " + y + ")); })");
  }
  std::optional<ChronoInfo> ri2 = chronoInfo(rt);
  // d1 + d2, d1 - d2, t + d, d + t, t - d, t1 - t2: both counts in the
  // result's duration. d1 / d2 and d1 % d2 in the common duration.
  if (li && ri && (op == OO_Plus || op == OO_Minus || op == OO_Percent) && ri2) {
    TRY(a, chronoCountAs(l, *ri2));
    TRY(b, chronoCountAs(r, *ri2));
    return Text(chronoValue(rt, "(" + a + " " + getOperatorSpelling(op) + " " + b + ")"));
  }
  if (li && ri && op == OO_Slash && rt->isArithmeticType()) {
    ChronoInfo cd = chronoCommon(*li, *ri);
    TRY(a, chronoCountAs(l, cd));
    TRY(b, chronoCountAs(r, cd));
    return Text("(" + a + " / " + b + ")");
  }
  // d * s, s * d, d / s, d % s: the count in the result's count type.
  if (ri2 && (li.has_value() != ri.has_value()) &&
      (op == OO_Star || (li && (op == OO_Slash || op == OO_Percent)))) {
    const Expr* d = li ? l : r;
    const Expr* s = li ? r : l;
    TRY(a, chronoCountAs(d, *ri2));
    TRY(sx, expr(s));
    TRY(b, convertedValue(s->getType(), ri2->rep, sx));
    std::string v = li ? "(" + a + " " + getOperatorSpelling(op) + " " + b + ")" : "(" + b + " * " + a + ")";
    return Text(chronoValue(rt, v));
  }
  return Text(fail("std::chrono operator" + std::string(getOperatorSpelling(op)) + " (not translated yet)"));
}

// The members of a duration or time_point: count(), time_since_epoch(),
// unary + and -, ++ and --, and the compound assignments.
Text Translator::chronoMember(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
  std::string member = memberName(md);
  unsigned nargs = c.getNumArgs() - first;
  QualType ot = objectType(object);
  std::optional<ChronoInfo> info = chronoInfo(ot);
  QualType rt = c.getType().getNonReferenceType().getUnqualifiedType();
  std::string kind = timePointSpec(ot) != nullptr ? "std::chrono::time_point::" : "std::chrono::duration::";
  if ((member == "count" || member == "time_since_epoch") && nargs == 0) {
    TRY(o, objectExpr(object));
    return member == "count" ? "(" + o + ").r" : chronoValue(rt, "(" + o + ").r");
  }
  if ((member == "operator+" || member == "operator-") && nargs == 0) {
    TRY(o, objectExpr(object));
    std::optional<ChronoInfo> ri = chronoInfo(rt);
    if (!ri) return fail(kind + member + " (not translated yet)");
    TRY(v, chronoConvert("(" + o + ").r", *info, *ri));
    return chronoValue(rt, member == "operator-" ? "(-" + v + ")" : v);
  }
  bool compound = member == "operator+=" || member == "operator-=" || member == "operator*=" ||
                  member == "operator/=" || member == "operator%=";
  bool step = member == "operator++" || member == "operator--";
  if (!compound && !step) return fail(kind + member + " (not translated yet)");
  if (!isPath(object)) return fail(kind + member + " on a temporary");
  TRY(o, objectExpr(object));
  TRY(ct, cType(ot));
  if (step) {
    std::string sign = member == "operator++" ? "+" : "-";
    if (nargs == 0) return "({ (" + o + ").r = (" + o + ").r " + sign + " 1; (" + o + "); })";
    std::string k = "pork_cs" + std::to_string(++loops_);
    return "({ " + ct + " " + k + " = (" + o + "); (" + o + ").r = (" + o + ").r " + sign + " 1; " + k + "; })";
  }
  if (nargs != 1) return fail(kind + member + " (not translated yet)");
  const Expr* a = c.getArg(first);
  std::string op = member.substr(8, 1);
  std::string v;
  if (chronoInfo(a->getType())) {
    TRY(x, chronoCountAs(a, *info));
    v = x;
  } else {
    TRY(x, expr(a));
    TRY(y, convertedValue(a->getType(), info->rep, x));
    v = y;
  }
  TRY(rv, chronoCast(arithmeticCommon(info->rep, info->rep), info->rep, "((" + o + ").r " + op + " " + v + ")"));
  return "({ (" + o + ").r = " + rv + "; (" + o + "); })";
}

}  // namespace pork::ctranslate
