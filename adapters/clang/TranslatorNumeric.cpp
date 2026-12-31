// The translation to C: numeric algorithms and folds.
#include "Translator.hpp"
#include "MutableLambda.hpp"
#include "LibraryOrigin.hpp"

using namespace clang;

namespace pork::ctranslate {

bool Translator::prefixSum(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || policyFirst(c)) return false;
  std::string n = fd->getQualifiedNameAsString();
  const unsigned size = c.getNumArgs();
  return ((n == "std::partial_sum" || n == "std::adjacent_difference") && (size == 3 || size == 4)) ||
         (n == "std::inclusive_scan" && size >= 3 && size <= 5) ||
         (n == "std::exclusive_scan" && (size == 4 || size == 5));
}

// SLV-171: std::transform_reduce(first, last, init, std::plus<T>{}, f)
// ([transform.reduce] p8-p10): GENERALIZED_SUM of init and f(*i) for every
// i of [first, last). The terms may be grouped and ordered in any way
// ([numerics.defns]), so every sum of some of them is a partial sum of a
// grouping the standard allows. With T a signed integer type of at least
// the rank of int, those sums lie between the sum of the negative terms and
// the sum of the positive ones, which are partial sums themselves: neither
// may overflow. Then no grouping overflows and every one gives the exact
// sum. f is a lambda without captures whose result has type T, over scalar
// elements; std::plus is std::plus<T> or std::plus<>.
std::optional<Text> Translator::transformReduceCall(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXOperatorCallExpr>(c)) return std::nullopt;
  const std::string n = fd->getQualifiedNameAsString();
  // SLV-171: std::reduce(first, last[, init[, std::plus]]) ([reduce]) is the
  // same GENERALIZED_SUM with f the identity; without init it is T().
  const bool plain = n == "std::reduce";
  const bool inner = n == "std::inner_product";
  if (n != "std::transform_reduce" && !plain && !inner) return std::nullopt;
  if (inner && c.getNumArgs() != 4 && c.getNumArgs() != 6) return Text(fail(n + " with these arguments"));
  // [transform.reduce] p1-p7: the forms with two ranges, (first1, last1,
  // first2, init) with the products as terms, and (first1, last1, first2,
  // init, reduce_op, transform_op).
  const unsigned na = c.getNumArgs();
  // SLV-171: std::reduce with an execution policy first (STN-204): the same
  // GENERALIZED_SUM, every grouping and order of the terms, as without it.
  const unsigned a0 = plain && policyFirst(c) ? 1 : 0;
  const bool two = !plain && (na == 4 || na == 6) && fd->getNumParams() == na;
  if (plain ? na < a0 + 2 || na > a0 + 4
            : policyFirst(c) || (na != 5 && !two) || fd->getNumParams() != na ||
                  fd->getParamDecl(0)->getType().getCanonicalType() != fd->getParamDecl(1)->getType().getCanonicalType())
    return Text(fail(n + " with these arguments (not translated yet)"));
  const unsigned initArg = two ? 3 : 2;
  QualType rt = c.getType().getCanonicalType();
  if (!rt->isSignedIntegerType() || rt->isEnumeralType() || rt->isAnyCharacterType() ||
      ctx_.getTypeSize(rt) < ctx_.getTypeSize(ctx_.IntTy))
    return Text(fail(n + " with a result that is not a signed integer of at least the rank of int (not translated yet)"));
  // binary_op: std::plus<T> or std::plus<>, else a lambda (redOp).
  const LambdaExpr* redLe = nullptr;
  const VarDecl* redVar = nullptr;
  const CXXMethodDecl* redOp = nullptr;
  const Expr* otherOp = nullptr;
  if ((!plain && na != 4) || (plain && na == a0 + 4)) {
    const CXXRecordDecl* rd = c.getArg(a0 + (two ? 4 : 3))->getType().getNonReferenceType()->getAsCXXRecordDecl();
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
    bool plus = spec != nullptr && pork::library::systemDeclaration(*spec) &&
                spec->getQualifiedNameAsString() == "std::plus" && spec->getTemplateArgs().size() == 1 &&
                spec->getTemplateArgs()[0].getKind() == TemplateArgument::Type;
    if (plus) {
      QualType a = spec->getTemplateArgs()[0].getAsType().getCanonicalType();
      plus = a->isVoidType() || a == rt;
    }
    const Expr* candidate = c.getArg(a0 + (two ? 4 : 3));
    if (inner || (!plus && !isa<LambdaExpr>(operationArgument(candidate)) &&
                  !(rd && rd->isLambda()))) {
      otherOp = candidate;
    } else if (!plus) {
      // Another operation: a lambda without captures, not mutable, with two
      // parameters of type T (or const T&) and a result of type T.
      const Expr* q = c.getArg(a0 + (two ? 4 : 3));
      for (;;) {
        q = q->IgnoreImplicit();
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(q)) q = m->getSubExpr();
        else if (const auto* ce = dyn_cast<CXXConstructExpr>(q); ce != nullptr && ce->getNumArgs() == 1) q = ce->getArg(0);
        else break;
      }
      redLe = dyn_cast<LambdaExpr>(q);
      if (redLe == nullptr) {
        const auto* dr = dyn_cast<DeclRefExpr>(q->IgnoreParenImpCasts());
        redVar = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
        if (redVar != nullptr && lambdaVars_.contains(redVar)) redLe = lambdaVars_.at(redVar);
      }
      if (redLe != nullptr && redLe->capture_begin() == redLe->capture_end() && !mutableLambda(*redLe))
        redOp = callOperatorFor(*redLe, rt);
      auto isT = [&](QualType t) {
        return (!t->isReferenceType() || t.getNonReferenceType().isConstQualified()) &&
               t.getNonReferenceType().getUnqualifiedType().getCanonicalType() == rt;
      };
      if (redOp == nullptr || redOp->getNumParams() != 2 || !isT(redOp->getParamDecl(0)->getType()) ||
          !isT(redOp->getParamDecl(1)->getType()) || redOp->getReturnType().getCanonicalType() != rt)
        return Text(fail(n + " with an operation other than std::plus or a lambda over its type (not translated yet)"));
      // SLV-214: a lambda whose whole body is `return a + b;` over its two
      // parameters computes what std::plus<T> does, the same expression on
      // the same type ([arithmetic.operations.plus]): it is std::plus, and
      // gets the bounds of its sum instead of the laws for all values.
      if (const auto* body = dyn_cast_or_null<CompoundStmt>(redOp->getBody()); body != nullptr && body->size() == 1)
        if (const auto* ret = dyn_cast<ReturnStmt>(body->body_front()); ret != nullptr && ret->getRetValue() != nullptr)
          if (const auto* add = dyn_cast<BinaryOperator>(ret->getRetValue()->IgnoreParens());
              add != nullptr && add->getOpcode() == BO_Add && add->getType().getCanonicalType() == rt) {
            auto param = [&](const Expr* e) -> const ParmVarDecl* {
              const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
              return dr != nullptr ? dyn_cast<ParmVarDecl>(dr->getDecl()) : nullptr;
            };
            const ParmVarDecl* x = param(add->getLHS());
            const ParmVarDecl* y = param(add->getRHS());
            if (x != nullptr && y != nullptr && x != y &&
                (x == redOp->getParamDecl(0) || x == redOp->getParamDecl(1)) &&
                (y == redOp->getParamDecl(0) || y == redOp->getParamDecl(1)))
              redOp = nullptr;
          }
    }
  }
  AlgoRange r;
  if (auto pr = positionRange(n, c.getArg(a0), c.getArg(a0 + 1), false)) {
    if (!*pr) return Text(std::unexpected(pr->error()));
    r = **pr;
  } else {
    auto ar = algoRange(n, c.getArg(a0), c.getArg(a0 + 1), false);
    if (!ar) return Text(std::unexpected(ar.error()));
    r = *ar;
  }
  QualType et = elementOf(r).getCanonicalType();
  if (!et->isScalarType()) return Text(fail(n + " with a non-scalar element type (not translated yet)"));
  // The loop: with std::plus that of reduceLoop; with another operation
  // (redOp) the operation is first checked, for any values a, b, c of T, to
  // be defined, commutative and associative: then every grouping and order
  // the standard allows ([numerics.defns], GENERALIZED_SUM) gives the result
  // of adding from the left, which the loop computes.
  auto finish = [&](const std::string& ct, const std::string& init, const std::string& term, const std::string& k,
                    const std::string& before) -> Text {
    if (inner || otherOp) {
      const std::string i = "pork_ai" + k, acc = "pork_acc" + k;
      std::string code = "({ " + rangeHead(r, n) + before;
      std::string loop = "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) + "; ++" + i + ") ";
      if (inner) {
        std::string step = acc + " = " + acc + " + (" + term + ");";
        if (otherOp) {
          TRY(apply, accumulateStep(n, otherOp, rt, rt, acc, term));
          step = apply;
        }
        return code + ct + " " + acc + " = " + init + "; " + loop + "{ " + step + " } " + acc + "; })";
      }
      // GENERALIZED_SUM: merge any two different live terms in either
      // order. The second slot is filled from the end of the live set.
      std::string len = acc + "_n", a = acc + "_a", b = acc + "_b";
      std::string cap = "(" + (r.size.empty() ? bound() : r.size) + " + 1)";
      TRY(step, accumulateStep(n, otherOp, rt, rt, acc + "[" + a + "]", acc + "[" + b + "]"));
      code += ct + " " + acc + "[" + cap + "]; " + acc + "[0] = " + init + "; unsigned long " + len + " = 1; " +
              loop + acc + "[" + len + "++] = " + term + "; while (" + len + " > 1) { unsigned long " + a + " = " +
              nondet("unsigned long") + " % " + len + ", " + b + " = " + nondet("unsigned long") + " % (" + len +
              " - 1); if (" + b + " >= " + a + ") ++" + b + "; " + step + " --" + len + "; " + acc + "[" + b +
              "] = " + acc + "[" + len + "]; } " + acc + "[0]; })";
      return code;
    }
    if (redOp == nullptr) return reduceLoop(r, n, rt, ct, init, term, k, before);
    std::string i = "pork_ai" + k, t = "pork_at" + k, v = "pork_av" + k, q = "pork_aq" + k;
    auto call = [&](const std::string& x, const std::string& y) -> Text {
      std::vector<std::string> args{viaPointer(redOp->getParamDecl(0)->getType(), redOp) ? "&" + x : x,
                                    viaPointer(redOp->getParamDecl(1)->getType(), redOp) ? "&" + y : y};
      return lambdaCall(*redOp, *redLe, redVar, args);
    };
    const std::string a = q + "a", b = q + "b", cc = q + "c", ab = q + "ab", ba = q + "ba", abc = q + "abc",
                      bc = q + "bc", abc2 = q + "abc2";
    TRY(fab, call(a, b));
    TRY(fba, call(b, a));
    TRY(fabc, call(ab, cc));
    TRY(fbc, call(b, cc));
    TRY(fabc2, call(a, bc));
    TRY(fold, call(t, v));
    const std::string msg = quoted("the operation of '" + n + "' is not shown commutative and associative for all values: "
                                   "the groupings and orders the standard allows ([numerics.defns]) may give other results");
    return "({ " + rangeHead(r, n) + before + ct + " " + t + " = " + init + "; { " + ct + " " + a + " = " + nondet(ct) +
           "; " + ct + " " + b + " = " + nondet(ct) + "; " + ct + " " + cc + " = " + nondet(ct) + "; " + ct + " " + ab +
           " = " + fab + "; " + ct + " " + ba + " = " + fba + "; " + ct + " " + abc + " = " + fabc + "; " + ct + " " + bc +
           " = " + fbc + "; " + ct + " " + abc2 + " = " + fabc2 + "; __CPROVER_assert(" + ab + " == " + ba + " && " + abc +
           " == " + abc2 + ", " + msg + "); } for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) + "; ++" + i +
           ") { " + ct + " " + v + " = " + term + "; " + t + " = " + fold + "; } " + t + "; })";
  };
  // std::reduce: the terms are the elements, of type T itself: with another
  // element type two of them may be added in it, in a grouping the
  // standard allows.
  if (plain) {
    if (et.getUnqualifiedType() != rt)
      return Text(fail(n + " over elements of another type than init (not translated yet)"));
    TRY(ct, cType(rt));
    std::string init = "0";
    if (c.getNumArgs() >= a0 + 3) {
      TRY(x, expr(c.getArg(a0 + 2)));
      init = x;
    }
    std::string k = std::to_string(loops_);
    return finish(ct, init, r.o + r.data + "[pork_ai" + k + "]", k, "");
  }
  // The second range: first2 holds last1 - first1 elements.
  std::string second, sobj, sdata, ssize, at2;
  QualType et2;
  if (two) {
    std::string sindex;
    const Expr* s2 = c.getArg(2);
    if (auto ap = arrayPosition(s2)) {
      if (!*ap) return Text(std::unexpected(ap->error()));
      TRY(o, expr((*ap)->array));
      sobj = o;
      sdata = ".v";
      sindex = "(unsigned long)(" + (*ap)->index + ")";
      ssize = std::to_string((*ap)->n) + "ul";
      et2 = ownedArray((*ap)->array->getType())->getElementType();
    } else {
      auto it = iterOf(s2);
      if (!it) return Text(std::unexpected(n + ": " + it.error()));
      const auto* sspec = sequenceSpec(it->container->getType());
      if (sspec == nullptr) return Text(fail(n + " with a second range in this container (not translated yet)"));
      TRY(o, expr(it->container));
      sobj = o;
      sdata = ".data";
      sindex = it->index;
      ssize = sobj + ".size";
      et2 = optionalValue(*sspec);
    }
    et2 = et2.getCanonicalType().getUnqualifiedType();
    if (!et2->isScalarType()) return Text(fail(n + " with a non-scalar element type (not translated yet)"));
    at2 = "pork_as" + std::to_string(++loops_);
    second = "unsigned long " + at2 + " = " + sindex + "; __CPROVER_assert(" + at2 + " <= " + ssize + " && " + r.l +
             " - " + r.f + " <= " + ssize + " - " + at2 + ", " +
             quoted("precondition of '" + n + "': [first2, first2 + (last1 - first1)) is a valid range") + "); ";
  }
  // The element of the second range for the loop index i.
  auto e2of = [&](const std::string& i) {
    return sobj + sdata + "[" + at2 + " + (" + i + " - " + r.f + ") < " + ssize + " ? " + at2 + " + (" + i + " - " +
           r.f + ") : 0]";
  };
  // (first1, last1, first2, init): the terms are *i * *(first2 + ...), with
  // std::multiplies<>, in the type of their product, which shall be T: a
  // grouping may add two terms in it.
  if (two && na == 4) {
    QualType et1 = et.getUnqualifiedType();
    if (!et1->isIntegerType() || !et2->isIntegerType() || arithmeticCommon(et1, et2) != rt)
      return Text(fail(n + " over elements whose product does not have the type of init (not translated yet)"));
    TRY(ct, cType(rt));
    TRY(init, expr(c.getArg(initArg)));
    std::string k = std::to_string(loops_);
    std::string e1 = r.o + r.data + "[pork_ai" + k + "]";
    return finish(ct, init, "((" + ct + ")" + e1 + " * (" + ct + ")" + e2of("pork_ai" + k) + ")", k, second);
  }
  if (two && ctx_.hasSameUnqualifiedType(et, rt) && ctx_.hasSameUnqualifiedType(et2, rt)) {
    const auto* rd = c.getArg(5)->getType()->getAsCXXRecordDecl();
    if (!rd || !rd->isLambda()) {
      TRY(ct, cType(rt));
      TRY(init, expr(c.getArg(initArg)));
      std::string k = std::to_string(++loops_), i = "pork_ai" + k, val = "pork_product" + k;
      TRY(step, accumulateStep(n, c.getArg(5), rt, rt, val, e2of(i)));
      return finish(ct, init, "({ " + ct + " " + val + " = " + r.o + r.data + "[" + i + "]; " + step +
                    " " + val + "; })", k, second);
    }
  }
  const Expr* p = c.getArg(two ? 5 : 4);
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
    if (var == nullptr || !lambdaVars_.contains(var)) return Text(fail(n + " without a lambda (not translated yet)"));
    le = lambdaVars_.at(var);
  }
  // The calls of f may come in any order: without captures they share nothing.
  if (le->capture_begin() != le->capture_end())
    return Text(fail(n + " with a lambda that captures (not translated yet)"));
  const CXXMethodDecl* op = callOperatorFor(*le, et);
  if (two && op != nullptr && le->getCallOperator()->getDescribedFunctionTemplate() != nullptr) {
    // A generic lambda: the instance for both element types.
    op = nullptr;
    for (const FunctionDecl* sp : le->getCallOperator()->getDescribedFunctionTemplate()->specializations()) {
      auto same = [&](unsigned k, QualType t) {
        return ctx_.hasSameUnqualifiedType(sp->getParamDecl(k)->getType().getNonReferenceType().getUnqualifiedType(),
                                           t.getUnqualifiedType());
      };
      if (sp->getNumParams() == 2 && same(0, et) && same(1, et2)) op = cast<CXXMethodDecl>(sp);
    }
  }
  if (op == nullptr || op->getNumParams() != (two ? 2u : 1u))
    return Text(fail("no lambda call operator for " + et.getAsString()));
  if (op->getReturnType().getCanonicalType() != rt)
    return Text(fail(n + " with a lambda whose result type is not the type of init (not translated yet)"));
  TRY(ct, cType(rt));
  TRY(init, expr(c.getArg(initArg)));
  std::string k = std::to_string(loops_);
  std::string i = "pork_ai" + k;
  std::string elem = r.o + r.data + "[" + i + "]";
  std::vector<std::string> args{viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + elem : elem};
  if (two) {
    std::string e2 = e2of(i);
    args.push_back(viaPointer(op->getParamDecl(1)->getType(), op) ? "&" + e2 : e2);
  }
  TRY(call, lambdaCall(*op, *le, var, args));
  return finish(ct, init, call, k, second);
}

// The loop of SLV-171: the sum of init and every term, with the sum of the
// positive terms and the sum of the negative ones checked not to overflow.
std::string Translator::reduceLoop(const AlgoRange& r, const std::string& n, QualType rt, const std::string& ct,
                                   const std::string& init, const std::string& call, const std::string& k,
                                   const std::string& before) {
  std::string i = "pork_ai" + k, t = "pork_at" + k, v = "pork_av" + k, pos = "pork_ap" + k, neg = "pork_ag" + k;
  const unsigned width = static_cast<unsigned>(ctx_.getTypeSize(rt));
  const std::string suffix = width > ctx_.getTypeSize(ctx_.IntTy) ? (rt->isSpecificBuiltinType(BuiltinType::LongLong) ? "LL" : "L") : "";
  const std::string max = "((" + ct + ")" + llvm::toString(llvm::APInt::getSignedMaxValue(width), 10, true) + suffix + ")";
  const std::string min = "(-" + max + " - 1)";
  const std::string msg =
      quoted("arithmetic overflow in '" + n + "': a grouping of the terms the standard allows ([numerics.defns]) overflows");
  return std::string("({ " + rangeHead(r, n) + before + ct + " " + t + " = " + init + "; " + ct + " " + pos + " = " + t + " > 0 ? " + t +
              " : 0; " + ct + " " + neg + " = " + t + " < 0 ? " + t + " : 0; for (unsigned long " + i + " = " + r.f +
              "; " + inRange(r, i) + "; ++" + i + ") { " + ct + " " + v + " = " + call + "; if (" + v + " > 0) { " +
              "__CPROVER_assert(" + pos + " <= " + max + " - " + v + ", " + msg + "); " + pos + " = " + pos + " <= " + max + " - " + v +
              " ? " + pos + " + " + v + " : " + max + "; } else { __CPROVER_assert(" + neg + " >= " + min + " - " + v +
              ", " + msg + "); " + neg + " = " + neg + " >= " + min + " - " + v + " ? " + neg + " + " + v + " : " + min +
              "; } " + t + " = " + t + " + " + v + "; } " + t + "; })");
}

// SLV-112: one step of std::accumulate with op, a lambda that is not
// mutable and captures nothing by reference: `acc = op(acc, elem)`. The
// arguments are converted to op's parameter types and its result to the
// accumulator's type, each as an initialization or assignment (SLV-71).
std::expected<std::string, std::string> Translator::accumulateStep(const std::string& n, const Expr* opArg, QualType accType,
                                                                    QualType elemType, const std::string& acc,
                                                                    const std::string& elem) {
  const Expr* p = operationArgument(opArg);
  // Typed or transparent plus, minus and multiplies ([arithmetic.operations]),
  // in T or in the common type of the operands. Only types of int's rank
  // or above, whose + is the one of C without promotion.
  if (const CXXRecordDecl* rd = p->getType().getNonReferenceType()->getAsCXXRecordDecl();
      rd != nullptr && pork::library::systemDeclaration(*rd) &&
      (rd->getQualifiedNameAsString() == "std::plus" || rd->getQualifiedNameAsString() == "std::minus" ||
       rd->getQualifiedNameAsString() == "std::multiplies")) {
    std::string op = rd->getQualifiedNameAsString() == "std::plus" ? " + " :
                     rd->getQualifiedNameAsString() == "std::minus" ? " - " : " * ";
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    if (spec == nullptr || spec->getTemplateArgs().size() != 1) return fail(n + " with this arithmetic operation (not translated yet)");
    QualType pt = spec->getTemplateArgs()[0].getAsType().getCanonicalType();
    QualType at = accType.getCanonicalType().getUnqualifiedType(), et = elemType.getCanonicalType().getUnqualifiedType();
    auto wide = [&](QualType t) {
      return t->isRealFloatingType() || (t->isIntegerType() && !t->isBooleanType() && !t->isAnyCharacterType() &&
                                         ctx_.getTypeSize(t) >= ctx_.getTypeSize(ctx_.IntTy));
    };
    QualType st = pt->isVoidType() ? arithmeticCommon(at, et) : pt;
    if (n != "std::accumulate" && n != "std::partial_sum" && n != "std::adjacent_difference" && st != at)
      return fail(n + " with intermediate results of another type");
    if (!wide(st) || !wide(at) || !wide(et)) return fail(n + " with this arithmetic operation over these types (not translated yet)");
    TRY(sct, cType(st));
    TRY(x, convertedValue(at, st, acc));
    TRY(y, convertedValue(et, st, elem));
    std::string r = "pork_ar" + std::to_string(++loops_);
    TRY(back, convertedValue(st, accType, r));
    return sct + " " + r + " = (" + sct + ")(" + x + ")" + op + "(" + sct + ")(" + y + "); " + acc + " = " + back + ";";
  }
  auto bc = binaryCall(n, p, accType, acc, elemType, elem);
  if (!bc) return std::unexpected(bc.error());
  if (n != "std::accumulate" && n != "std::partial_sum" && n != "std::adjacent_difference" &&
      !ctx_.hasSameUnqualifiedType(bc->result, accType))
    return fail(n + " with intermediate results of another type");
  QualType ort = bc->result;
  std::string r = "pork_ar" + std::to_string(loops_);
  TRY(orct, cType(ort));
  TRY(back, convertedValue(ort, accType, r));
  return bc->bind + orct + " " + r + " = " + bc->call + "; " + acc + " = " + back + ";";
}

// The operation argument of an algorithm, without the copy or conversion
// that passes it.
const Expr* Translator::operationArgument(const Expr* opArg) {
  const Expr* p = opArg;
  for (;;) {
    p = p->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(p)) p = m->getSubExpr();
    else if (const auto* ce = dyn_cast<CXXConstructExpr>(p); ce != nullptr && ce->getNumArgs() == 1) p = ce->getArg(0);
    else break;
  }
  return p;
}

// SLV-112, SLV-203: op(x0, x1), op a lambda that is not mutable and
// captures nothing by reference, or a function of the program by its name
// (its preconditions are checked at each call). A scalar argument is
// converted to the parameter's type as by an initialization (SLV-71); an
// argument of class type is passed to a parameter of that class (by value
// or by const reference) as it is.
std::expected<Translator::BinaryCall, std::string> Translator::binaryCall(const std::string& n, const Expr* opArg,
                                                                          QualType t0, const std::string& x0,
                                                                          QualType t1, const std::string& x1,
                                                                          const std::string* object) {
  const Expr* p = operationArgument(opArg);
  QualType accType = t0, elemType = t1;
  const LambdaExpr* le = dyn_cast<LambdaExpr>(p);
  const VarDecl* var = nullptr;
  // A function of the program by its name: its preconditions are checked
  // at each call.
  const FunctionDecl* named = nullptr;
  // SLV-203: a function object of the program (functionObjectOperator),
  // in `object`.
  const CXXMethodDecl* fop = nullptr;
  if (le == nullptr && object != nullptr) {
    if (auto f = functionObjectOperator(p->getType(), n, true); f && !*f) return std::unexpected(f->error());
    else if (f) fop = **f;
  }
  if (le == nullptr && fop == nullptr) {
    const auto* dr = dyn_cast<DeclRefExpr>(p->IgnoreParenImpCasts());
    var = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    named = dr != nullptr ? dyn_cast<FunctionDecl>(dr->getDecl()) : nullptr;
    if (named != nullptr) {
      if (isa<CXXMethodDecl>(named) || pork::library::systemDeclaration(*named) || !named->isDefined() ||
          isTrustedCallee(*named))
        return fail(n + " with the function '" + named->getNameAsString() + "' (not translated yet)");
      var = nullptr;
    } else if (var == nullptr || !lambdaVars_.contains(var)) {
      return fail(n + " with this operation (not translated yet)");
    } else {
      le = lambdaVars_.at(var);
    }
  }
  if (le != nullptr && mutableLambda(*le)) return fail(n + " with a mutable lambda (not translated yet)");
  if (le != nullptr)
    for (const LambdaCapture& cap : le->captures())
      if (cap.capturesThis() || cap.getCaptureKind() == LCK_ByRef)
        return fail(n + " with a lambda that captures by reference (not translated yet)");
  const FunctionDecl* op = named != nullptr ? named
                           : fop != nullptr ? fop
                                            : callOperatorFor(*le, accType.getCanonicalType().getUnqualifiedType());
  // A generic lambda, or a function object's template call operator: the
  // instance for the two argument types.
  const FunctionTemplateDecl* tpl = le != nullptr  ? le->getCallOperator()->getDescribedFunctionTemplate()
                                    : fop != nullptr ? fop->getDescribedFunctionTemplate()
                                                     : nullptr;
  if (tpl != nullptr) {
    op = nullptr;
    for (const FunctionDecl* sp : tpl->specializations()) {
      auto same = [&](unsigned k, QualType t) {
        return ctx_.hasSameUnqualifiedType(sp->getParamDecl(k)->getType().getNonReferenceType().getUnqualifiedType(),
                                           t.getCanonicalType().getUnqualifiedType());
      };
      if (sp->getNumParams() == 2 && same(0, accType) && same(1, elemType)) op = cast<CXXMethodDecl>(sp);
    }
  }
  if (op == nullptr || op->getNumParams() != 2) return fail("no call operator with two parameters for " + n);
  QualType ort = op->getReturnType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
  if (!ort->isIntegralOrEnumerationType() && !ort->isRealFloatingType() &&
      !(n == "std::lexicographical_compare_three_way" && isOrdering(ort)))
    return fail(n + " with a lambda that returns a non-scalar (not translated yet)");
  std::string k = std::to_string(++loops_);
  std::string out;
  std::vector<std::string> args;
  const std::pair<QualType, std::string> given[2] = {{t0, x0}, {t1, x1}};
  for (unsigned a = 0; a < 2; ++a) {
    QualType pt = op->getParamDecl(a)->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
    bool sameClass = pt->isRecordType() &&
                     ctx_.hasSameUnqualifiedType(pt, given[a].first.getCanonicalType().getNonReferenceType());
    if (!pt->isIntegralOrEnumerationType() && !pt->isRealFloatingType() && !sameClass)
      return fail(n + " with a lambda whose parameter is not a scalar (not translated yet)");
    if (op->getParamDecl(a)->getType()->isReferenceType() && !op->getParamDecl(a)->getType().getNonReferenceType().isConstQualified())
      return fail(n + " with a lambda that takes a non-const reference (not translated yet)");
    TRY(pct, cType(pt));
    std::string conv = given[a].second;
    if (!sameClass) {
      TRY(cv, convertedValue(given[a].first, pt, given[a].second));
      conv = cv;
    }
    std::string name = "pork_aa" + std::to_string(a) + "_" + k;
    out += pct + " " + name + " = " + conv + "; ";
    args.push_back(viaPointer(op->getParamDecl(a)->getType(), op) ? "&" + name : name);
  }
  std::string call;
  if (named != nullptr) {
    call = cFunctionName(*named) + "(";
    for (std::size_t a = 0; a < args.size(); ++a) call += (a == 0 ? "" : ", ") + args[a];
    call += ")";
  } else if (fop != nullptr) {
    const auto& m = *cast<CXXMethodDecl>(op);
    call = cFunctionName(m) + "(" + (constSelfPointer(m) ? "&" + *object : *object);
    for (const std::string& a : args) call += ", " + a;
    call += ")";
  } else {
    TRY(lc, lambdaCall(*cast<CXXMethodDecl>(op), *le, var, args));
    call = lc;
  }
  return BinaryCall{out, call, ort, op};
}

// SLV-95: [alg.fold]. A seedless fold consumes one element before
// applying the operation. On an empty range it never reads an element.
std::optional<Text> Translator::foldCall(const CallExpr& c, const VarDecl* local) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || !isa<CXXOperatorCallExpr>(c) || !library::systemDeclaration(*fd)) return std::nullopt;
  std::string q = fd->getQualifiedNameAsString();
  if (!q.starts_with("std::ranges::__fold_") || !q.ends_with("_fn::operator()")) return std::nullopt;
  const std::string n = q.substr(0, q.size() - 15);
  const bool right = n.ends_with("fold_right") || n.ends_with("fold_right_last");
  const bool withIter = n.ends_with("_with_iter");
  const bool optional = n.ends_with("_first") || n.ends_with("_first_with_iter") || n.ends_with("_last");
  if (local != nullptr && !withIter) return std::nullopt;
  if (withIter && local == nullptr) return Text(fail(n + " without a local for its iterator result"));
  const unsigned end = c.getNumArgs();
  const unsigned count = optional ? 3 : 4;
  if (end != count && end != count + 1) return Text(fail(n + " with these arguments"));
  auto range = inputRange(n, c.getArg(1), end == count ? nullptr : c.getArg(2));
  if (!range) return Text(std::unexpected(range.error()));
  const AlgoRange& r = *range;
  QualType rt = c.getType();
  if (withIter) {
    const auto* result = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rt->getAsCXXRecordDecl());
    if (result == nullptr || result->getTemplateArgs().size() != 2 || !r.spec ||
        iterSpec(result->getTemplateArgs()[0].getAsType()) == nullptr)
      return Text(fail(n + " with this result iterator"));
    rt = result->getTemplateArgs()[1].getAsType();
  }
  if (optional && !optionalSpec(rt)) return Text(fail(n + " with this optional result"));
  QualType acc = (optional ? optionalValue(*optionalSpec(rt)) : rt).getCanonicalType().getUnqualifiedType();
  if (!acc->isArithmeticType() || !ctx_.hasSameUnqualifiedType(acc, elementOf(r)) ||
      (!optional && !ctx_.hasSameUnqualifiedType(acc, c.getArg(end - 2)->getType())))
    return Text(fail(n + " with differing accumulator and element types"));
  TRY(ct, cType(acc));
  TRY(resultType, cType(rt));
  std::string k = std::to_string(++loops_);
  std::string i = "pork_fi" + k, a = "pork_fa" + k, has = "pork_fh" + k;
  std::string elem = r.o + r.data + "[" + i + "]";
  const Expr* op = operationArgument(c.getArg(end - 1));
  std::string step;
  const auto* object = dyn_cast_or_null<ClassTemplateSpecializationDecl>(op->getType()->getAsCXXRecordDecl());
  if (object && library::systemDeclaration(*object) &&
      (object->getQualifiedNameAsString() == "std::plus" || object->getQualifiedNameAsString() == "std::minus" ||
       object->getQualifiedNameAsString() == "std::multiplies")) {
    QualType pt = object->getTemplateArgs()[0].getAsType();
    if ((!pt->isVoidType() && !ctx_.hasSameUnqualifiedType(pt, acc)) ||
        (acc->isIntegerType() && ctx_.getTypeSize(acc) < ctx_.getTypeSize(ctx_.IntTy)) || op->HasSideEffects(ctx_))
      return Text(fail(n + " with this arithmetic operation"));
    std::string symbol = object->getName() == "plus" ? " + " : object->getName() == "minus" ? " - " : " * ";
    step = a + " = " + (right ? elem + symbol + a : a + symbol + elem) + "; ";
  } else {
    auto call = binaryCall(n, op, acc, right ? elem : a, acc, right ? a : elem);
    if (!call) return Text(std::unexpected(call.error()));
    if (!ctx_.hasSameUnqualifiedType(call->result, acc)) return Text(fail(n + " with a converting operation"));
    step = call->bind + a + " = " + call->call + "; ";
  }
  std::string init = "0";
  if (!optional) {
    TRY(seed, expr(c.getArg(end - 2)));
    init = seed;
  }
  std::string code = rangeHead(r, n) + ct + " " + a + " = " + init + "; ";
  if (optional) {
    code += "_Bool " + has + " = 0; ";
    step = "if (" + has + ") { " + step + "} else { " + a + " = " + elem + "; " + has + " = 1; } ";
  }
  if (right)
    code += "for (unsigned long " + i + " = " + r.l + "; " + i + " > " + r.f + ";) { --" + i + "; " + step + "} ";
  else
    code += "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) + "; ++" + i + ") { " + step + "} ";
  std::string result = optional ? "(" + resultType + "){.has=" + has + ", .v=" + a + "}" : a;
  if (!withIter) return Text("({ " + code + result + "; })");
  foldResults_[local] = r.first.container;
  std::string name = varName(*local);
  return Text("unsigned long " + name + "__in; " + resultType + " " + name + "__value = ({ " + code +
              name + "__in = " + r.l + "; " + result + "; });\n");
}



}  // namespace pork::ctranslate
