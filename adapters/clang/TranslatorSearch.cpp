// The translation to C: searches, scans and equality.
#include "Translator.hpp"
#include "TranslatorAlgorithmDetail.hpp"
#include "LibraryOrigin.hpp"

using namespace clang;

namespace pork::ctranslate {

// SLV-209: std::lower_bound and std::upper_bound(first, last, value) over
// a sequence of numbers, without a comparator. [alg.binary.search] asks
// only that [first, last) be partitioned with respect to e < value (lower)
// or !(value < e) (upper), not sorted: checked on every element. The
// result is the first position where e < value fails (lower) or value < e
// holds (upper), last if there is none.
std::optional<std::expected<Translator::Iter, std::string>> Translator::boundLoop(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXOperatorCallExpr>(c)) return std::nullopt;
  std::string n = fd->getQualifiedNameAsString();
  if (n != "std::lower_bound" && n != "std::upper_bound") return std::nullopt;
  if (c.getNumArgs() != 3) return fail(n + " with a comparator (not translated yet)");
  auto p = iterPair(c.getArg(0), c.getArg(1));
  if (!p) return std::unexpected(n + ": " + p.error());
  const auto* spec = sequenceSpec(p->first.container->getType());
  if (spec == nullptr) return fail(n + " over this container (not translated yet)");
  QualType et = optionalValue(*spec).getCanonicalType();
  QualType vt = c.getArg(2)->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
  if (!et->isArithmeticType() || !vt->isArithmeticType() || et->isEnumeralType() || vt->isEnumeralType())
    return fail(n + " over non-arithmetic elements or value (not translated yet)");
  TRY(o, expr(p->first.container));
  TRY(vct, cType(vt));
  TRY(v, expr(c.getArg(2)));
  std::string k = std::to_string(++loops_);
  std::string f = "pork_bf" + k, l = "pork_bl" + k, i = "pork_bi" + k, t = "pork_bt" + k, r = "pork_br" + k,
              seen = "pork_bs" + k, h = "pork_bh" + k;
  const bool lower = n == "std::lower_bound";
  std::string e = o + ".data[" + i + "]";
  std::string hit = lower ? "!(" + e + " < " + t + ")" : "(" + t + " < " + e + ")";
  auto order = searchOrder(n, et, e, vt, t);
  std::string what = lower ? "e < value" : "!(value < e)";
  return Iter{p->first.container,
              "({ unsigned long " + f + " = " + p->first.index + "; unsigned long " + l + " = " + p->second.index +
                  "; __CPROVER_assert(" + f + " <= " + l + " && " + l + " <= " + o + ".size, " +
                  quoted("precondition of '" + n + "': [first, last) is a valid range") + "); " + vct + " " + t +
                  " = " + v + "; unsigned long " + r + " = " + l + "; _Bool " + seen + " = 0; " + order.setup + "for (unsigned long " +
                  i + " = " + f + "; " + i + " < " + l + " && " + i + " < " + o + ".size; ++" + i + ") { " +
                  order.update + "_Bool " + h + " = " + hit + "; __CPROVER_assert(" + h + " || !" + seen + ", " +
                  quoted("precondition of '" + n + "': [first, last) is partitioned with respect to " + what) +
                  "); if (" + h + " && !" + seen + ") " + r + " = " + i + "; if (" + h + ") " + seen + " = 1; } " + order.limit + r +
                  "; })"};
}

namespace {
// SLV-48: a copy of t holds values only, nothing that refers to other
// objects: arithmetic and enum types, std::vector, std::basic_string,
// std::array and std::optional of such, and classes of the program whose
// bases and fields are such. A pointer, a reference, a view (std::span,
// std::string_view) or any other class may reach state outside the copy.
bool valuesOnly(QualType t, int depth = 0) {
  t = t.getCanonicalType().getNonReferenceType();
  if (depth > 8) return false;
  if (t->isArithmeticType() || t->isEnumeralType()) return true;
  if (const auto* at = dyn_cast<ConstantArrayType>(t.getTypePtr())) return valuesOnly(at->getElementType(), depth + 1);
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd); spec != nullptr && library::inStdNamespace(*spec)) {
    const std::string name = spec->getName().str();
    if (name != "vector" && name != "basic_string" && name != "array" && name != "optional") return false;
    const TemplateArgumentList& args = spec->getTemplateArgs();
    return args.size() >= 1 && args[0].getKind() == TemplateArgument::Type && valuesOnly(args[0].getAsType(), depth + 1);
  }
  if (library::systemDeclaration(*rd)) return false;
  for (const CXXBaseSpecifier& b : rd->getDefinition()->bases())
    if (!valuesOnly(b.getType(), depth + 1)) return false;
  for (const FieldDecl* f : rd->getDefinition()->fields())
    if (f->isMutable() || !valuesOnly(f->getType(), depth + 1)) return false;
  return true;
}
}  // namespace

std::optional<std::expected<Translator::Scan, std::string>> Translator::scan(const CallExpr& c) {
  static const std::set<std::string> algos{"find", "find_if", "find_if_not", "any_of",
                                           "all_of", "none_of", "count", "count_if"};
  const FunctionDecl* f = c.getDirectCallee();
  if (f == nullptr) return std::nullopt;
  Scan out;
  const Expr* projection = nullptr;
  const Expr* what = nullptr;
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c); oc != nullptr && oc->getOperator() == OO_Call) {
    const auto* md = dyn_cast<CXXMethodDecl>(f);
    std::string n = md != nullptr ? md->getParent()->getQualifiedNameAsString() : "";
    if (!n.starts_with("std::ranges::__") || !n.ends_with("_fn")) return std::nullopt;
    out.algo = n.substr(15, n.size() - 18);
    if (!algos.contains(out.algo) && out.algo != "contains" && out.algo != "find_last" &&
        out.algo != "find_last_if" && out.algo != "find_last_if_not") return std::nullopt;
    std::string full = "std::ranges::" + out.algo;
    const bool pair = c.getNumArgs() == 5;
    if (!pair && c.getNumArgs() != 4) return fail(full + " with these arguments");
    const Expr* range = c.getArg(1);
    what = c.getArg(pair ? 3 : 2);
    if (!isa<CXXDefaultArgExpr>(c.getArg(c.getNumArgs() - 1)))
      projection = operationArgument(c.getArg(c.getNumArgs() - 1));
    out.container = range;
    if (pair) {
      auto read = [&]() -> std::expected<AlgoRange, std::string> {
        const Expr* last = c.getArg(2);
        if (auto pos = positionRange(full, range, last, true, true)) return *pos;
        if (const Expr* span = wholeSpan(range, last)) return spanRange(full, span, true, true);
        return algoRange(full, range, last, true, true);
      };
      auto r = read();
      if (!r) return std::unexpected(r.error());
      out.container = r->first.container;
      out.element = elementOf(*r);
      out.o = r->o + r->data;
      out.size = sizeOf(*r);
      out.start = r->first.index;
      out.end = r->last.index;
      out.pre = "__CPROVER_assert(pork_fs <= pork_fe && pork_fe <= " + out.size + ", " +
                quoted("precondition of '" + full + "': [first, last) is a valid range") + "); ";
    } else {
      if (!stablePath(range)) return fail(full + " over an unstable range");
      TRY(o, expr(range));
      out.start = "0ul";
      QualType t = range->getType().getNonReferenceType();
      if (auto length = fixedArrayLength(t)) {
        out.element = t->isArrayType() ? QualType(t->getArrayElementTypeNoTypeQual(), 0) : stdArrayElement(t);
        out.o = o + ".v";
        out.size = out.end = std::to_string(*length) + "ul";
      } else {
        out.end = "(" + o + ").size";
        if (const auto* span = silverSpanSpec(t)) {
          out.element = spanElement(*span);
          out.o = o + ".data";
        } else if (!sequenceSpec(t)) return fail(full + " over a non-sequence");
      }
    }
  } else if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c); mc && mc->getMethodDecl() &&
             memberName(*mc->getMethodDecl()) == "remove_if" && c.getNumArgs() == 1 &&
             listSpec(ctx_.getCanonicalTagType(mc->getMethodDecl()->getParent()))) {
    out.container = mc->getImplicitObjectArgument();
    if (!stablePath(out.container)) return fail("list::remove_if on an unstable path");
    if (auto why = listMoves(out.container, &c, "std::list", "remove_if")) return fail(*why);
    out.algo = "erase_if";
    what = c.getArg(0);
    TRY(o, expr(out.container));
    out.start = "0ul";
    out.end = "(" + o + ").size";
  } else if (auto er = eraseRemove(c)) {
    // SLV-55, STN-85: `v.erase(std::remove(v.begin(), v.end(), x), v.end());`
    // as a statement is std::erase(v, x), and with std::remove_if
    // std::erase_if(v, pred) ([vector.erasure], [string.erasure] define those
    // as this form).
    if (!*er) return std::unexpected(er->error());
    out.algo = (*er)->second;
    out.container = (*er)->first;
    what = cast<CallExpr>(throughIterConversions(cast<CXXMemberCallExpr>(c).getArg(0)))->getArg(2);
    auto o = expr(out.container);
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
    // SLV-157: count and count_if with an execution policy (STN-204) read
    // each element once, in its own call: proved as without it.
    const unsigned a0 = policyFirst(c) ? 1 : 0;
    if (a0 == 1 && out.algo != "count" && out.algo != "count_if")
      return fail(n + " with an execution policy (not translated yet)");
    if (c.getNumArgs() != a0 + 3) return fail(n + " with these arguments (not translated yet)");
    what = c.getArg(a0 + 2);
    // STN-191: positions in an array or a std::array (`a.begin()` on a
    // std::array is a pointer): count and count_if, which give a number, and
    // all_of, any_of and none_of, which give a bool. Not the find
    // algorithms, whose result is a position.
    const bool test = out.algo == "all_of" || out.algo == "any_of" || out.algo == "none_of";
    if (out.algo == "count" || out.algo == "count_if" || test) {
      const Expr* first = c.getArg(a0);
      const Expr* last = c.getArg(a0 + 1);
      auto pr = positionRange(n, first, last, false);
      // SLV-48: the same whole span as in the ranges iterator overload.
      if (!pr && test)
        if (const Expr* span = wholeSpan(first, last)) pr = spanRange(n, span, true, true);
      if (pr) {
        if (!*pr) return std::unexpected(pr->error());
        const AlgoRange& r = **pr;
        out.container = nullptr;
        out.element = elementOf(r);
        out.o = r.o + r.data;
        out.size = sizeOf(r);
        out.start = r.first.index;
        out.end = r.last.index;
        out.pre = "__CPROVER_assert(pork_fs <= pork_fe && pork_fe <= " + out.size + ", " +
                  quoted("precondition of '" + n + "': [first, last) is a valid range") + "); ";
      }
    }
    if (out.element.isNull()) {
      auto p = iterPair(c.getArg(a0), c.getArg(a0 + 1));
      if (!p) return std::unexpected(n + ": " + p.error());
      out.container = p->first.container;
      out.start = p->first.index;
      out.end = p->second.index;
      out.pre = "__CPROVER_assert(pork_fs <= pork_fe, " +
                quoted("precondition of '" + n + "': [first, last) is a valid range") + "); ";
    }
  }
  QualType et = out.element;
  std::string elem = out.o + "[pork_fs]";
  if (et.isNull()) {
    const ClassTemplateSpecializationDecl* spec = sequenceSpec(out.container->getType());
    if (spec == nullptr) return fail("std::" + out.algo + " over this container (not translated yet)");
    et = optionalValue(*spec);
    auto o = expr(out.container);
    if (!o) return std::unexpected(o.error());
    elem = *o + ".data[pork_fs]";
  }
  if (projection) {
    if (const FieldDecl* key = projectedField(projection); key && projectable(et, key)) {
      elem = "(" + elem + ")." + key->getNameAsString();
      et = key->getType();
    } else if (const auto* le = dyn_cast<LambdaExpr>(projection)) {
      const auto* op = callOperatorFor(*le, et.getCanonicalType().getUnqualifiedType());
      if (!op || le->capture_size() || op->getNumParams() != 1 || !op->isConst() ||
          !readsKey(op->getParamDecl(0)->getType(), et) || !op->getReturnType()->isIntegralOrEnumerationType())
        return fail("unsupported search projection");
      TRY(value, lambdaCall(*op, *le, nullptr, {viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + elem : elem}));
      et = op->getReturnType();
      TRY(ct, cType(et));
      // A compound literal is an lvalue even for a const-reference predicate.
      elem = "((" + ct + "){ " + value + " })";
    } else return fail("unsupported search projection");
  }
  if (out.algo != "find" && out.algo != "find_last" && out.algo != "contains" &&
      out.algo != "count" && out.algo != "erase") {
    const Expr* target = operationArgument(what);
    const auto* d = dyn_cast<DeclRefExpr>(target->IgnoreParenImpCasts());
    const auto* fn = d ? dyn_cast<FunctionDecl>(d->getDecl()) : nullptr;
    auto functor = functionObjectOperator(target->getType(), out.algo, false);
    if (fn || functor) {
      if (functor && !*functor) return std::unexpected(functor->error());
      std::string self;
      if (functor) {
        fn = **functor;
        TRY(ct, cType(target->getType().getUnqualifiedType()));
        TRY(init, expr(target));
        self = "pork_pred" + std::to_string(++loops_);
        out.pre += ct + " " + self + " = " + init + "; ";
      }
      if (!fn || fn->getNumParams() != 1 || !readsKey(fn->getParamDecl(0)->getType(), et) ||
          !fn->getReturnType()->isBooleanType()) return fail("unsupported search predicate");
      TRY(value, keyMethodCall(*fn, self, {elem}));
      out.match = "(" + value + ")";
      return out;
    }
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
      if (var == nullptr || !lambdaVars_.contains(var)) return fail("std::" + out.algo + " without a lambda");
      le = lambdaVars_.at(var);
    }
    const CXXMethodDecl* op = callOperatorFor(*le, et);
    if (op == nullptr || op->getNumParams() != 1) return fail("no lambda call operator for " + et.getAsString());
    out.stateful = le->isMutable();
    for (const LambdaCapture& cap : le->captures())
      if (cap.capturesThis() || cap.getCaptureKind() != LCK_ByCopy || !cap.capturesVariable() ||
          !valuesOnly(cap.getCapturedVar()->getType()))
        out.stateful = true;
    // Som parametern i lambdaFunction (SLV-59: också const T& med en sträng).
    std::string arg = viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + elem : elem;
    auto call = lambdaCall(*op, *le, var, {arg});
    if (!call) return std::unexpected(call.error());
    out.match = "(" + *call + ")";
  } else if (QualType rt = et.getCanonicalType().getUnqualifiedType();
             rt->isRecordType() && keyEqualOperator(rt) != nullptr &&
             ctx_.hasSameUnqualifiedType(rt, what->getType().getCanonicalType())) {
    // SLV-211: class elements compared with the program's operator== (the
    // `*i == value` of [alg.find] and [alg.count]), as a key of SLV-139.
    auto x = expr(what);
    if (!x) return std::unexpected(x.error());
    auto t = cType(rt);
    if (!t) return std::unexpected(t.error());
    auto eq = keyEq(rt, elem, "pork_fx");
    if (!eq) return std::unexpected(eq.error());
    out.pre += *t + " pork_fx = " + *x + "; ";
    out.match = "(" + *eq + ")";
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
std::string Translator::scanText(const Scan& sc, const std::string& body) {
  std::string k = std::to_string(++loops_);
  std::string text = "({ unsigned long pork_fs = " + sc.start + "; unsigned long pork_fe = " + sc.end + "; " + sc.pre +
                     body + " })";
  for (const char* v : {"pork_fs", "pork_fe", "pork_fx", "pork_fn", "pork_fw", "pork_fb", "pork_fl", "pork_fo",
                        "pork_ft", "pork_fj"})
    for (std::string::size_type at = 0; (at = text.find(v, at)) != std::string::npos;) {
      text.insert(at + std::string(v).size(), k);
      at += std::string(v).size() + k.size();
    }
  return text;
}

// The index of the first element where `hit` holds, else last.
// SLV-48: with a predicate (`calls`: find_if, find_if_not, all_of, any_of,
// none_of) the standard promises the result and at most last - first
// applications ([alg.find], [alg.all.of], [alg.any.of], [alg.none.of]),
// neither which elements are tested nor in what order.
// - A predicate without state gives each element one answer, so only
//   which elements it is applied to can be seen: the scan in order, then
//   a nondet number of further calls, each on a nondet element, up to
//   last - first in all.
// - A predicate with state (Scan::stateful) can see the order too: a
//   nondet number of calls up to last - first, each on a nondet element,
//   and a result r that those calls justify: every element before r was
//   seen to give false, and r gave true (or r is the end). The scan in
//   order is one such run. What the calls saw is kept in two sets of
//   positions: bits of a 64-bit mask when the bound of the proof
//   (PORK_LIM, which the C tests, as each proof fixes it) or the array's
//   size is at most 64 (the same sets, which a prover handles more cheaply
//   than arrays read and written at chosen indexes), else arrays.
std::string Translator::scanFirst(const Scan& sc, const std::string& hit, bool calls) {
  // SLV-130: an array runs to its true size, not PORK_CAP.
  const std::string cap = sc.size.empty() ? bound() : sc.size;
  if (calls && sc.stateful) {
    // The calls, on element pork_fs each; `seen(v)` records that it gave v.
    auto callLoop = [&](const std::string& onTrue, const std::string& onFalse) {
      return "unsigned long pork_fn = 0; while (pork_fn < pork_fl - pork_fb && " + nondet("_Bool") +
             ") { pork_fs = " + nondet("unsigned long") +
             "; __CPROVER_assume(pork_fb <= pork_fs && pork_fs < pork_fl); if (" + hit + ") " + onTrue + "; else " +
             onFalse + "; pork_fn = pork_fn + 1; } pork_fs = " + nondet("unsigned long") +
             "; __CPROVER_assume(pork_fb <= pork_fs && pork_fs <= pork_fl); ";
    };
    // Up to 64 elements (cap is PORK_LIM, which each proof fixes, or an
    // array's size): bit j of pork_fo (pork_ft) is element pork_fb + j.
    const std::string bit = "(1ull << (pork_fs - pork_fb))";
    const std::string masks =
        "unsigned long long pork_fo = 0; unsigned long long pork_ft = 0; " +
        callLoop("pork_ft = pork_ft | " + bit, "pork_fo = pork_fo | " + bit) +
        "{ unsigned long long pork_fw = pork_fs - pork_fb == 64 ? ~0ull : (1ull << (pork_fs - pork_fb)) - 1ull; "
        "__CPROVER_assume((pork_fo & pork_fw) == pork_fw); } __CPROVER_assume(pork_fs == pork_fl || ((pork_ft >> "
        "(pork_fs - pork_fb)) & 1ull) != 0); ";
    const std::string arrays =
        "_Bool pork_fo[" + cap + "]; _Bool pork_ft[" + cap +
        "]; for (unsigned long pork_fj = pork_fb; pork_fj < pork_fl; pork_fj = pork_fj + 1) { pork_fo[pork_fj] = 0; "
        "pork_ft[pork_fj] = 0; } " +
        callLoop("pork_ft[pork_fs] = 1", "pork_fo[pork_fs] = 1") +
        "for (unsigned long pork_fj = pork_fb; pork_fj < pork_fs; pork_fj = pork_fj + 1) "
        "__CPROVER_assume(pork_fo[pork_fj]); __CPROVER_assume(pork_fs == pork_fl || pork_ft[pork_fs]); ";
    const std::string body = "unsigned long pork_fb = pork_fs; unsigned long pork_fl = pork_fe < " + cap +
                             " ? pork_fe : " + cap + "; if (pork_fl < pork_fb) pork_fl = pork_fb; if (" + cap +
                             " <= 64) { " + masks + "} else { " + arrays + "} ";
    return scanText(sc, body + "pork_fs;");
  }
  std::string body = "unsigned long pork_fb = pork_fs; while (pork_fs < pork_fe && pork_fs < " + cap + " && !" + hit +
                     ") pork_fs = pork_fs + 1; ";
  if (calls)
    body += "{ unsigned long pork_fw = pork_fs; unsigned long pork_fn = pork_fs - pork_fb + (pork_fs < pork_fe && "
            "pork_fs < " + cap + " ? 1ul : 0ul); while (pork_fn < pork_fe - pork_fb && " + nondet("_Bool") +
            ") { pork_fs = " + nondet("unsigned long") + "; __CPROVER_assume(pork_fb <= pork_fs && pork_fs < pork_fe "
            "&& pork_fs < " + cap + "); (void)" + hit + "; pork_fn = pork_fn + 1; } pork_fs = pork_fw; } ";
  return scanText(sc, body + "pork_fs;");
}

// SLV-213: std::adjacent_find(first, last[, pred]) over iterators of a
// sequence: the first i with *i == *(i + 1) (pred(*i, *(i + 1))), last if
// there is none ([alg.adjacent.find]).
std::optional<std::expected<Translator::Iter, std::string>> Translator::adjacentLoop(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXOperatorCallExpr>(c)) return std::nullopt;
  std::string n = fd->getQualifiedNameAsString();
  if (n != "std::adjacent_find") return std::nullopt;
  if (c.getNumArgs() != 2 && c.getNumArgs() != 3) return fail(n + " with these arguments (not translated yet)");
  auto range = algoRange(n, c.getArg(0), c.getArg(1), false, c.getNumArgs() == 3);
  if (!range) return std::unexpected(range.error());
  const AlgoRange& r = *range;
  std::string k = std::to_string(loops_);
  std::string b = "pork_jb" + k, i = "pork_ji" + k, h = "pork_jh" + k;
  auto el = [&](const std::string& index) { return r.o + r.data + "[" + index + "]"; };
  std::string test;
  if (c.getNumArgs() == 3) {
    auto bc = binaryCall(n, c.getArg(2), elementOf(r), el(i), elementOf(r), el(i + " + 1"));
    if (!bc) return std::unexpected(bc.error());
    test = bc->bind + "_Bool " + h + " = (" + bc->call + ") != 0; ";
  } else {
    QualType et = elementOf(r).getCanonicalType();
    if (!et->isIntegralOrEnumerationType() && !et->isRealFloatingType())
      return fail(n + " with a non-scalar element type (not translated yet)");
    test = "_Bool " + h + " = " + el(i) + " == " + el(i + " + 1") + "; ";
  }
  return Iter{r.first.container, "({ " + rangeHead(r, n) + "unsigned long " + b + " = " + r.l +
                                     "; for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i + " + 1") +
                                     "; ++" + i + ") { " + test + "if (" + h + ") { " + b + " = " + i +
                                     "; break; } } " + b + "; })"};
}

// SLV-213: std::equal(first1, last1, first2[, last2][, pred]) over
// iterators of sequences: equal lengths (the 3-iterator form reads
// last1 - first1 elements of the second range, which must have them) and
// *i == *j (pred(*i, *j)) for every pair ([alg.equal]). Over arrays of
// fixed size SLV-219 answers first.
std::optional<Text> Translator::equalCall(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXOperatorCallExpr>(c)) return std::nullopt;
  std::string n = fd->getQualifiedNameAsString();
  if (n != "std::equal") return std::nullopt;
  if (auto a = arrayPairCall(c, n)) return *a;
  const unsigned na = c.getNumArgs();
  if (na < 3 || na > 5 || policyFirst(c)) return Text(fail(n + " with these arguments (not translated yet)"));
  // 3: f1 l1 f2; 4: f1 l1 f2 l2, or f1 l1 f2 pred; 5: f1 l1 f2 l2 pred.
  const bool fourIters = na == 5 || (na == 4 && iterSpec(c.getArg(3)->getType()) != nullptr);
  const Expr* pred = na == 5 || (na == 4 && !fourIters) ? c.getArg(na - 1) : nullptr;
  auto left = algoRange(n, c.getArg(0), c.getArg(1), false, pred != nullptr);
  if (!left) return Text(std::unexpected(left.error()));
  const AlgoRange& r = *left;
  std::string k = std::to_string(loops_);
  std::string f2 = "pork_ef" + k, l2 = "pork_el" + k, i = "pork_ei" + k, ok = "pork_eo" + k, h = "pork_eh" + k;
  std::string o2, second, et2;
  QualType t2;
  if (fourIters) {
    auto right = algoRange(n, c.getArg(2), c.getArg(3), false, pred != nullptr);
    if (!right) return Text(std::unexpected(right.error()));
    o2 = right->o;
    t2 = elementOf(*right);
    second = "unsigned long " + f2 + " = " + right->first.index + "; unsigned long " + l2 + " = " +
             right->last.index + "; __CPROVER_assert(" + f2 + " <= " + l2 + " && " + l2 + " <= " + o2 + ".size, " +
             quoted("precondition of '" + n + "': [first2, last2) is a valid range") + "); ";
  } else {
    auto it = iterOf(c.getArg(2));
    if (!it) return Text(std::unexpected(n + ": " + it.error()));
    const auto* spec = sequenceSpec(it->container->getType());
    if (spec == nullptr) return Text(fail(n + " over this container (not translated yet)"));
    TRY(o, expr(it->container));
    o2 = o;
    t2 = optionalValue(*spec);
    second = "unsigned long " + f2 + " = " + it->index + "; unsigned long " + l2 + " = " + f2 + " + (" + r.l + " - " +
             r.f + "); __CPROVER_assert(" + f2 + " <= " + o2 + ".size && " + r.l + " - " + r.f + " <= " + o2 +
             ".size - " + f2 + ", " +
             quoted("precondition of '" + n + "': [first2, first2 + (last1 - first1)) is a valid range") + "); ";
  }
  std::string x = r.o + r.data + "[" + r.f + " + " + i + "]", y = o2 + ".data[" + f2 + " + " + i + "]";
  std::string test;
  if (pred != nullptr) {
    auto bc = binaryCall(n, pred, elementOf(r), x, t2, y);
    if (!bc) return Text(std::unexpected(bc.error()));
    test = bc->bind + "_Bool " + h + " = (" + bc->call + ") != 0; ";
  } else {
    QualType a = elementOf(r).getCanonicalType(), b = t2.getCanonicalType();
    if (!(a->isIntegralOrEnumerationType() || a->isRealFloatingType()) ||
        !(b->isIntegralOrEnumerationType() || b->isRealFloatingType()))
      return Text(fail(n + " with a non-scalar element type (not translated yet)"));
    test = "_Bool " + h + " = " + x + " == " + y + "; ";
  }
  return Text("({ " + rangeHead(r, n) + second + "_Bool " + ok + " = " + r.l + " - " + r.f + " == " + l2 + " - " +
              f2 + "; if (" + ok + ") for (unsigned long " + i + " = 0; " + i + " < " + r.l + " - " + r.f + " && " +
              r.f + " + " + i + " < " + sizeOf(r) + "; ++" + i + ") { " + test + "if (!" + h + ") { " + ok +
              " = 0; break; } } " + ok + "; })");
}

std::optional<std::expected<Translator::Iter, std::string>> Translator::findLoop(const CallExpr& c) {
  auto sc = scan(c);
  if (!sc) return std::nullopt;
  if (!*sc) return std::unexpected((*sc).error());
  const std::string& a = (*sc)->algo;
  if (a != "find" && a != "find_if" && a != "find_if_not") return std::nullopt;
  return Iter{(*sc)->container,
              scanFirst(**sc, a == "find_if_not" ? "(!" + (*sc)->match + ")" : (*sc)->match, a != "find")};
}

// any_of, all_of, none_of (bool) och count, count_if (antal).
std::optional<Text> Translator::scanCall(const CallExpr& c) {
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
    return Text(scanText(s, "long pork_fn = 0; for (; pork_fs < pork_fe && pork_fs < " +
                                (s.size.empty() ? bound() : s.size) + "; pork_fs = pork_fs + 1) if " + s.match +
                                " pork_fn = pork_fn + 1; pork_fn;"));
  if (s.algo.starts_with("find_last")) return Text(fail("find_last without a local subrange"));
  std::string first = scanFirst(s, s.algo == "all_of" ? "(!" + s.match + ")" : s.match, true);
  std::string end = "pork_fe" + std::to_string(loops_);  // samma nummer som scanText gav
  // first slutar med `pork_fsK; })`: jämför i stället med slutet.
  std::string k = std::to_string(loops_);
  std::string tail = "pork_fs" + k + "; })";
  if (!first.ends_with(tail)) return Text(fail("internal: scan text"));
  first.resize(first.size() - tail.size());
  std::string cmp = s.algo == "any_of" || s.algo == "contains" ? " < " : " >= ";
  return Text(first + "pork_fs" + k + cmp + end + "; })");
}

}  // namespace pork::ctranslate
