// The translation to C: the engines and three distributions of <random>
// (SLV-238). An engine is opaque state: each call gives any value in
// [min(), max()]. A distribution holds its parameters, whose
// preconditions are checked when it is constructed, and gives any value
// within them.
#include "LibraryOrigin.hpp"
#include "Translator.hpp"

using namespace clang;

namespace pork::ctranslate {

namespace {

const ClassTemplateSpecializationDecl* randomSpec(QualType t, std::initializer_list<llvm::StringRef> names) {
  if (t.isNull()) return nullptr;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getIdentifier() == nullptr || !library::inStdNamespace(*spec)) return nullptr;
  for (llvm::StringRef n : names)
    if (spec->getName() == n) return spec;
  return nullptr;
}

std::optional<std::uint64_t> integralArg(const ClassTemplateSpecializationDecl& spec, unsigned i) {
  const TemplateArgumentList& args = spec.getTemplateArgs();
  if (i >= args.size() || args[i].getKind() != TemplateArgument::Integral) return std::nullopt;
  const llvm::APSInt& v = args[i].getAsIntegral();
  if (v.getActiveBits() > 64) return std::nullopt;
  return v.getZExtValue();
}

}  // namespace

const ClassTemplateSpecializationDecl* Translator::randomEngineSpec(QualType t) {
  return randomSpec(t, {"mersenne_twister_engine", "linear_congruential_engine", "subtract_with_carry_engine",
                        "discard_block_engine", "independent_bits_engine", "shuffle_order_engine"});
}

// uniform_int_distribution, uniform_real_distribution, or nullptr.
const ClassTemplateSpecializationDecl* Translator::uniformSpec(QualType t) {
  return randomSpec(t, {"uniform_int_distribution", "uniform_real_distribution"});
}

bool Translator::bernoulliType(QualType t) {
  if (t.isNull()) return false;
  const auto* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  return rd != nullptr && rd->getIdentifier() != nullptr && rd->getName() == "bernoulli_distribution" &&
         library::inStdNamespace(*rd);
}

// The struct of an engine, a uniform distribution or bernoulli_distribution.
Text Translator::randomStruct(QualType t) {
  std::string name, body;
  if (randomEngineSpec(t) != nullptr) {
    name = "struct pork_rng";
    body = "  int state;\n";
  } else if (const auto* spec = uniformSpec(t)) {
    TRY(et, cType(spec->getTemplateArgs()[0].getAsType()));
    name = "struct pork_uni_" + ident(et);
    body = "  " + et + " a;\n  " + et + " b;\n";
  } else if (bernoulliType(t)) {
    name = "struct pork_bern";
    body = "  double p;\n";
  } else {
    return fail("type of <random> (not translated yet)");
  }
  if (types_.contains(name)) return name;
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n" + body + "};\n");
  return name;
}

// The largest value of an integer or floating type, as a C expression.
std::string Translator::largestValue(QualType t) {
  t = t.getCanonicalType().getUnqualifiedType();
  if (t->isRealFloatingType()) {
    if (t->isSpecificBuiltinType(BuiltinType::Float)) return "__FLT_MAX__";
    if (t->isSpecificBuiltinType(BuiltinType::LongDouble)) return "__LDBL_MAX__";
    return "__DBL_MAX__";
  }
  const auto bits = ctx_.getTypeSize(t);
  std::string ct = cType(t).value_or("unsigned long long");
  if (t->isUnsignedIntegerType()) return "((" + ct + ")-1)";
  return "((" + ct + ")((1ull << " + std::to_string(bits - 1) + ") - 1ull))";
}

// An engine's [min(), max()] ([rand.eng]): exact for the three base
// engines, the whole result type for the adaptors.
std::pair<std::string, std::string> Translator::engineRange(const ClassTemplateSpecializationDecl& spec,
                                                            QualType rt) {
  std::string ct = cType(rt).value_or("unsigned long long");
  std::string lo = "(" + ct + ")0", hi = largestValue(rt);
  const llvm::StringRef n = spec.getName();
  if (n == "mersenne_twister_engine" || n == "subtract_with_carry_engine")
    if (std::optional<std::uint64_t> w = integralArg(spec, 1); w && *w < 64)
      hi = "(" + ct + ")((1ull << " + std::to_string(*w) + ") - 1ull)";
  if (n == "linear_congruential_engine") {
    std::optional<std::uint64_t> c = integralArg(spec, 2), m = integralArg(spec, 3);
    if (c && *c == 0) lo = "(" + ct + ")1";
    if (m && *m != 0) hi = "(" + ct + ")" + std::to_string(*m - 1) + "ull";
  }
  return {lo, hi};
}

// Constructing an engine (from a seed or not: the seed is evaluated, the
// state is not in the model), a uniform distribution or a
// bernoulli_distribution, with their preconditions ([rand.dist.uni.int],
// [rand.dist.uni.real], [rand.dist.bern.bernoulli]).
std::optional<Text> Translator::randomConstruct(const CXXConstructExpr& c) {
  QualType t = c.getType();
  bool engine = randomEngineSpec(t) != nullptr;
  const ClassTemplateSpecializationDecl* uni = uniformSpec(t);
  bool bern = bernoulliType(t);
  if (!engine && uni == nullptr && !bern) return std::nullopt;
  TRY(st, randomStruct(t));
  if (c.getConstructor()->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
  std::string k = std::to_string(++loops_);
  std::string decls;
  std::vector<std::string> args;
  for (unsigned i = 0; i < c.getNumArgs(); ++i) {
    const Expr* a = c.getArg(i);
    if (isa<CXXDefaultArgExpr>(a)) break;
    QualType at = a->getType().getNonReferenceType().getUnqualifiedType();
    if (!at->isArithmeticType()) return Text(fail("constructor of a <random> type from a " + at.getAsString() +
                                                  " (not translated yet)"));
    TRY(ct, cType(at));
    TRY(v, expr(a));
    std::string n = "pork_rn" + k + "_" + std::to_string(i);
    decls += ct + " " + n + " = " + v + "; ";
    args.push_back(n);
  }
  if (engine) {
    std::string used;
    for (const std::string& a : args) used += "(void)" + a + "; ";
    return Text("({ " + decls + used + "(" + st + "){ 0 }; })");
  }
  if (bern) {
    if (args.size() > 1) return Text(fail("std::bernoulli_distribution constructor (not translated yet)"));
    std::string p = args.empty() ? "0.5" : "(double)" + args[0];
    std::string pre = args.empty() ? "" :
        "__CPROVER_assert(0.0 <= " + p + " && " + p + " <= 1.0, " +
        quoted("precondition of 'std::bernoulli_distribution': 0 <= p && p <= 1") + "); ";
    return Text("({ " + decls + pre + "(" + st + "){ " + p + " }; })");
  }
  QualType et = uni->getTemplateArgs()[0].getAsType();
  TRY(ect, cType(et));
  const bool real = et->isRealFloatingType();
  const std::string name = real ? "std::uniform_real_distribution" : "std::uniform_int_distribution";
  if (args.size() > 2) return Text(fail(name + " constructor (not translated yet)"));
  std::string a = args.size() >= 1 ? "(" + ect + ")" + args[0] : "(" + ect + ")0";
  std::string b = args.size() == 2 ? "(" + ect + ")" + args[1] : real ? "(" + ect + ")1" : largestValue(et);
  std::string pre = "__CPROVER_assert(" + a + " <= " + b + ", " + quoted("precondition of '" + name + "': a <= b") +
                    "); ";
  if (real)
    pre += "__CPROVER_assert(" + b + " - " + a + " <= " + largestValue(et) + ", " +
           quoted("precondition of '" + name + "': b - a <= numeric_limits<RealType>::max()") + "); ";
  return Text("({ " + decls + pre + "(" + st + "){ " + a + ", " + b + " }; })");
}

// g() of an engine, d(g) of a distribution, and their observers.
std::optional<Text> Translator::randomCall(const CallExpr& c, const FunctionDecl& callee) {
  const auto* md = dyn_cast<CXXMethodDecl>(&callee);
  if (md == nullptr) return std::nullopt;
  QualType owner = ctx_.getCanonicalTagType(md->getParent());
  const ClassTemplateSpecializationDecl* engine = randomEngineSpec(owner);
  const ClassTemplateSpecializationDecl* uni = uniformSpec(owner);
  const bool bern = bernoulliType(owner);
  if (engine == nullptr && uni == nullptr && !bern) return std::nullopt;
  const Expr* object = nullptr;
  unsigned first = 0;
  if (!md->isStatic()) {
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c)) object = mc->getImplicitObjectArgument();
    else if (isa<CXXOperatorCallExpr>(c) && c.getNumArgs() >= 1) {
      object = c.getArg(0);
      first = 1;
    }
    if (object == nullptr) return std::nullopt;
  }
  const std::string m = memberName(*md);
  const unsigned nargs = c.getNumArgs() - first;
  QualType rt = c.getType().getNonReferenceType().getUnqualifiedType();
  std::string k = std::to_string(++loops_);
  const std::string kind = engine != nullptr ? "engine of <random>" : bern ? "std::bernoulli_distribution"
                           : uni->getName() == "uniform_int_distribution" ? "std::uniform_int_distribution"
                                                                          : "std::uniform_real_distribution";
  auto any = [&](const std::string& lo, const std::string& hi, const std::string& pre) -> Text {
    TRY(ct, cType(rt));
    std::string r = "pork_rv" + k;
    return Text("({ " + pre + ct + " " + r + " = " + nondet(ct) + "; __CPROVER_assume(" + lo + " <= " + r + " && " +
                r + " <= " + hi + "); " + r + "; })");
  };
  if (engine != nullptr) {
    auto [lo, hi] = engineRange(*engine, md->getReturnType());
    if ((m == "min" || m == "max") && nargs == 0) return Text(m == "min" ? lo : hi);
    if (m == "operator()" && nargs == 0) {
      TRY(o, objectExpr(object));
      return any(lo, hi, "(void)&(" + o + "); ");
    }
    if ((m == "seed" || m == "discard") && nargs <= 1) {
      TRY(o, objectExpr(object));
      std::string used = "(void)&(" + o + "); ";
      if (nargs == 1) {
        const Expr* a = c.getArg(first);
        if (!a->getType()->isArithmeticType()) return Text(fail("engine of <random>: " + m + " from a seed sequence (not translated yet)"));
        TRY(v, expr(a));
        used += "(void)(" + v + "); ";
      }
      return Text("({ " + used + "})");
    }
    return Text(fail(kind + "::" + m + " (not translated yet)"));
  }
  TRY(o, objectExpr(object));
  if (bern) {
    if (m == "p" && nargs == 0) return Text("(" + o + ").p");
    if (m == "operator()" && nargs == 1 && randomEngineSpec(c.getArg(first)->getType()) != nullptr) {
      TRY(g, expr(c.getArg(first)));
      return Text("({ (void)&(" + g + "); " + nondet("_Bool") + "; })");
    }
    return Text(fail(kind + "::" + m + " (not translated yet)"));
  }
  if ((m == "a" || m == "min") && nargs == 0) return Text("(" + o + ").a");
  if ((m == "b" || m == "max") && nargs == 0) return Text("(" + o + ").b");
  if (m == "operator()" && nargs == 1 && randomEngineSpec(c.getArg(first)->getType()) != nullptr) {
    TRY(g, expr(c.getArg(first)));
    std::string d = "pork_rd" + k;
    TRY(st, randomStruct(owner));
    // [rand.dist.uni.real] says [a, b): rounding may still give b, so the
    // model takes [a, b].
    return any(d + ".a", d + ".b", st + " " + d + " = " + o + "; (void)&(" + g + "); ");
  }
  return Text(fail(kind + "::" + m + " (not translated yet)"));
}

}  // namespace pork::ctranslate
