// The translation to C: std::complex of a floating-point type (SLV-236).
#include "LibraryOrigin.hpp"
#include "Translator.hpp"

using namespace clang;

namespace pork::ctranslate {

// SLV-236: std::complex<T>, T float, double or long double, as a struct of
// its real and imaginary parts ([complex]).
Text Translator::complexStruct(const ClassTemplateSpecializationDecl& spec) {
  TRY(et, cType(spec.getTemplateArgs()[0].getAsType()));
  std::string name = "struct pork_cx_" + ident(et);
  if (types_.contains(name)) return name;
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n  " + et + " re;\n  " + et + " im;\n};\n");
  return name;
}

// A value of complex type t from its two parts.
Text Translator::complexValue(QualType t, const std::string& re, const std::string& im) {
  TRY(ct, cType(t.getNonReferenceType().getUnqualifiedType()));
  return "((" + ct + "){ " + re + ", " + im + " })";
}

// complex(), complex(re), complex(re, im) and the copy constructor. The
// converting constructors from another complex type are not translated.
Text Translator::complexConstruct(const CXXConstructExpr& c) {
  QualType t = c.getType();
  const CXXConstructorDecl* ctor = c.getConstructor();
  if (ctor->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
  if (c.getNumArgs() == 1 && complexSpec(c.getArg(0)->getType()) != nullptr)
    return fail("std::complex converting constructor (not translated yet)");
  if (c.getNumArgs() > 2) return fail("std::complex constructor (not translated yet)");
  std::string re = "0", im = "0";
  if (c.getNumArgs() >= 1) {
    TRY(x, expr(c.getArg(0)));
    re = x;
  }
  if (c.getNumArgs() == 2) {
    TRY(y, expr(c.getArg(1)));
    im = y;
  }
  return complexValue(t, re, im);
}

// The operators and functions of std::complex that are only additions,
// subtractions and products of the parts ([complex.ops], [complex.value.ops],
// [complex.member.ops]), written as libstdc++ computes them. The provers'
// checks on floating-point arithmetic (SLV-9, SLV-10) then apply to each
// part. Division, abs, arg and the other functions are not translated yet.
std::optional<Text> Translator::complexFunction(const CallExpr& c, const FunctionDecl& callee) {
  const auto* md = dyn_cast<CXXMethodDecl>(&callee);
  const bool member = md != nullptr && !md->isStatic();
  const Expr* object = nullptr;
  unsigned first = 0;
  if (member) {
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c)) object = mc->getImplicitObjectArgument();
    else if (isa<CXXOperatorCallExpr>(c) && c.getNumArgs() >= 1) {
      object = c.getArg(0);
      first = 1;
    }
    if (object == nullptr || complexSpec(objectType(object)) == nullptr) return std::nullopt;
  } else {
    bool any = complexSpec(c.getType()) != nullptr;
    for (const Expr* a : c.arguments()) any = any || complexSpec(a->getType()) != nullptr;
    if (!any) return std::nullopt;
  }
  const OverloadedOperatorKind op = callee.getOverloadedOperator();
  const std::string fname = op != OO_None ? "operator" + std::string(getOperatorSpelling(op))
                            : callee.getIdentifier() != nullptr ? callee.getName().str()
                                                                : std::string("this function");
  const unsigned nargs = c.getNumArgs() - first;
  auto notYet = [&]() { return Text(fail("std::complex " + fname + " (not translated yet)")); };
  std::string k = std::to_string(++loops_);
  // Binds an operand to a local of the statement expression, so that it is
  // evaluated once: its name, and the declaration in `decls`.
  std::string decls;
  auto bind = [&](const Expr* e, const std::string& tag) -> Text {
    QualType t = e->getType().getNonReferenceType().getUnqualifiedType();
    TRY(ct, cType(t));
    TRY(v, expr(e));
    std::string n = "pork_cx" + k + tag;
    decls += ct + " " + n + " = " + v + "; ";
    return n;
  };
  auto isComplex = [&](const Expr* e) { return complexSpec(e->getType()) != nullptr; };
  QualType rt = c.getType().getNonReferenceType().getUnqualifiedType();
  // The parts of x op y, with x or y a complex or a scalar.
  auto combine = [&](OverloadedOperatorKind o, const std::string& x, bool xc, const std::string& y,
                     bool yc) -> std::optional<std::pair<std::string, std::string>> {
    std::string xr = xc ? x + ".re" : x, xi = xc ? x + ".im" : "0";
    std::string yr = yc ? y + ".re" : y, yi = yc ? y + ".im" : "0";
    if (o == OO_Plus || o == OO_PlusEqual)
      return std::pair{"(" + xr + " + " + yr + ")", yc ? (xc ? "(" + xi + " + " + yi + ")" : yi) : xi};
    if (o == OO_Minus || o == OO_MinusEqual)
      return std::pair{"(" + xr + " - " + yr + ")", yc ? (xc ? "(" + xi + " - " + yi + ")" : "(-" + yi + ")") : xi};
    if (o == OO_Star || o == OO_StarEqual) {
      if (xc && yc)
        return std::pair{"(" + xr + " * " + yr + " - " + xi + " * " + yi + ")",
                         "(" + xr + " * " + yi + " + " + xi + " * " + yr + ")"};
      if (xc) return std::pair{"(" + xr + " * " + y + ")", "(" + xi + " * " + y + ")"};
      return std::pair{"(" + x + " * " + yr + ")", "(" + x + " * " + yi + ")"};
    }
    return std::nullopt;
  };
  if (member) {
    std::string m = memberName(*md);
    if ((m == "real" || m == "imag") && nargs == 0) {
      TRY(o, objectExpr(object));
      return Text("(" + o + ")." + (m == "real" ? "re" : "im"));
    }
    bool setter = (m == "real" || m == "imag") && nargs == 1;
    bool compound = op == OO_PlusEqual || op == OO_MinusEqual || op == OO_StarEqual;
    bool assign = op == OO_Equal && nargs == 1;
    if (!setter && !compound && !assign) return notYet();
    if (!isPath(object)) return Text(fail("std::complex " + fname + " on a temporary"));
    TRY(o, objectExpr(object));
    const Expr* a = c.getArg(first);
    if (assign && isComplex(a) &&
        !ctx_.hasSameUnqualifiedType(a->getType().getNonReferenceType(), objectType(object)))
      return Text(fail("std::complex assignment from another complex type (not translated yet)"));
    TRY(y, bind(a, "y"));
    if (setter) return Text("({ " + decls + "(" + o + ")." + (m == "real" ? "re" : "im") + " = " + y + "; })");
    if (assign) {
      if (isComplex(a)) return Text("({ " + decls + "(" + o + ") = " + y + "; (" + o + "); })");
      return Text("({ " + decls + "(" + o + ").re = " + y + "; (" + o + ").im = 0; (" + o + "); })");
    }
    if (isComplex(a) && !ctx_.hasSameUnqualifiedType(a->getType().getNonReferenceType(), objectType(object)))
      return notYet();
    std::string p = "pork_cx" + k + "p";
    TRY(ot, cType(objectType(object)));
    decls += ot + " *" + p + " = &(" + o + "); ";
    auto parts = combine(op, "(*" + p + ")", true, y, isComplex(a));
    if (!parts) return notYet();
    TRY(et, cType(complexSpec(objectType(object))->getTemplateArgs()[0].getAsType()));
    return Text("({ " + decls + et + " " + p + "r = " + parts->first + "; " + et + " " + p + "i = " + parts->second +
                "; " + p + "->re = " + p + "r; " + p + "->im = " + p + "i; (*" + p + "); })");
  }
  if ((fname == "real" || fname == "imag" || fname == "conj" || fname == "norm") && nargs == 1 &&
      isComplex(c.getArg(0)) && library::inStdNamespace(callee)) {
    TRY(x, bind(c.getArg(0), "x"));
    if (fname == "real" || fname == "imag")
      return Text("({ " + decls + x + "." + (fname == "real" ? "re" : "im") + "; })");
    if (fname == "norm")
      return Text("({ " + decls + "(" + x + ".re * " + x + ".re + " + x + ".im * " + x + ".im); })");
    TRY(v, complexValue(rt, x + ".re", "(-" + x + ".im)"));
    return Text("({ " + decls + v + "; })");
  }
  if ((op == OO_Plus || op == OO_Minus) && nargs == 1 && isComplex(c.getArg(0))) {
    TRY(x, bind(c.getArg(0), "x"));
    if (op == OO_Plus) return Text("({ " + decls + x + "; })");
    TRY(v, complexValue(rt, "(-" + x + ".re)", "(-" + x + ".im)"));
    return Text("({ " + decls + v + "; })");
  }
  if (nargs == 2 && (op == OO_Plus || op == OO_Minus || op == OO_Star || op == OO_EqualEqual ||
                     op == OO_ExclaimEqual)) {
    const Expr* a = c.getArg(0);
    const Expr* b = c.getArg(1);
    bool ac = isComplex(a), bc = isComplex(b);
    TRY(x, bind(a, "x"));
    TRY(y, bind(b, "y"));
    if (op == OO_EqualEqual || op == OO_ExclaimEqual) {
      std::string xr = ac ? x + ".re" : x, xi = ac ? x + ".im" : "0";
      std::string yr = bc ? y + ".re" : y, yi = bc ? y + ".im" : "0";
      std::string eq = "(" + xr + " == " + yr + " && " + xi + " == " + yi + ")";
      return Text("({ " + decls + (op == OO_EqualEqual ? eq : "!" + eq) + "; })");
    }
    auto parts = combine(op, x, ac, y, bc);
    if (!parts) return notYet();
    TRY(v, complexValue(rt, parts->first, parts->second));
    return Text("({ " + decls + v + "; })");
  }
  return notYet();
}

}  // namespace pork::ctranslate
