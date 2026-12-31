// The translation to C: ordering, extrema, heaps and permutations.
#include "Translator.hpp"
#include "Comparators.hpp"
#include "LibraryOrigin.hpp"

using namespace clang;

namespace pork::ctranslate {

// std::fill, std::reverse, std::sort (operator<), std::ranges::sort(c),
// std::accumulate(first, last, init).
// SLV-167: `std::less<>{}`, `std::greater<int>()` and the like: true for
// std::greater, false for std::less, nothing for another comparator.
std::optional<bool> Translator::orderObject(const Expr* e) const {
  const CXXRecordDecl* rd = e->getType().getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || pork::library::projectDeclaration(*rd)) return std::nullopt;
  std::string q = rd->getQualifiedNameAsString();
  // [range.cmp]: std::ranges::greater and std::ranges::less compare as
  // std::greater<> and std::less<> do (SLV-167).
  if (q == "std::greater" || q == "std::ranges::greater") return true;
  if (q == "std::less" || q == "std::ranges::less") return false;
  return std::nullopt;
}

std::string Translator::checkSorted(const AlgoRange& r, const std::string& n, const std::string& which) const {
  std::string i = r.f + "_sorted", data = r.o + r.data;
  return "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) + "; ++" + i +
         ") { if (" + i + " != " + r.f + ") __CPROVER_assert(" + data + "[" + i + " - 1] <= " +
         data + "[" + i + "], " + quoted("precondition of '" + n + "': " + which + " range is sorted") + "); } ";
}

// SLV-95: validate both ranges, even when either is empty.
Text Translator::compareRanges(const CallExpr& c, const std::string& n) {
  const bool three = n == "std::lexicographical_compare_three_way";
  const bool ranges = n == "std::ranges::lexicographical_compare";
  // The range overload has two ranges, a comparator and two projections.
  // The iterator overload has four positions instead of the two ranges.
  const unsigned offset = ranges ? 1 : 0;
  const bool whole = ranges && c.getNumArgs() == 6;
  const unsigned ci = offset + (whole ? 2 : 4);
  if (ranges ? (c.getNumArgs() != ci + 3 || !isa<CXXDefaultArgExpr>(c.getArg(ci + 1)) ||
                !isa<CXXDefaultArgExpr>(c.getArg(ci + 2)))
             : (c.getNumArgs() != 4 && c.getNumArgs() != 5))
    return fail(n + " with these arguments (not translated yet)");
  const Expr* comp = c.getNumArgs() > ci && !isa<CXXDefaultArgExpr>(c.getArg(ci)) ? c.getArg(ci) : nullptr;

  auto range = [&](unsigned pos) -> std::expected<AlgoRange, std::string> {
    const Expr* x = c.getArg(pos);
    return inputRange(n, x, whole ? nullptr : c.getArg(pos + 1));
  };
  auto left = range(offset);
  if (!left) return std::unexpected(left.error());
  auto right = range(offset + (whole ? 1 : 2));
  if (!right) return std::unexpected(right.error());
  const AlgoRange& a = *left;
  const AlgoRange& b = *right;
  QualType et = elementOf(a).getCanonicalType().getUnqualifiedType();
  if (!et->isIntegerType() || et->isBooleanType() || !ctx_.hasSameUnqualifiedType(et, elementOf(b)))
    return fail(n + " requires ranges of the same non-bool integer type (not translated yet)");
  std::string k = std::to_string(loops_), i = "pork_ai" + k, j = "pork_aj" + k;
  auto at = [](const AlgoRange& r, const std::string& index) { return r.o + r.data + "[" + index + "]"; };
  std::string head = "({ " + rangeHead(a, n) + rangeHead(b, n);
  std::string init = "unsigned long " + i + " = " + a.f + ", " + j + " = " + b.f + "; ";
  std::string both = inRange(a, i) + " && " + inRange(b, j);
  std::string x = at(a, i), y = at(b, j);
  // With a common prefix, the shorter range comes first even under greater.
  std::string advance = "++" + i + "; ++" + j + "; ";
  if (three) {
    if (!isOrdering(c.getType())) return fail(n + " with this comparison category (not translated yet)");
    std::string result = "pork_cmp" + k;
    std::string step = result + " = (" + x + " > " + y + ") - (" + x + " < " + y + "); ";
    if (comp) {
      const auto* rd = comp->getType()->getAsCXXRecordDecl();
      if (!rd || !library::systemDeclaration(*rd) || rd->getQualifiedNameAsString() != "std::compare_three_way") {
        auto call = binaryCall(n, comp, et, x, et, y);
        if (!call) return std::unexpected(call.error());
        if (!isOrdering(call->result)) return fail(n + " with this comparator (not translated yet)");
        step = call->bind + result + " = " + call->call + "; ";
      }
    }
    return head + init + "signed char " + result + " = 0; while (" + both + ") { " + step +
           "if (" + result + " != 0) break; " + advance + "} " + result + " != 0 ? " + result +
           " : (" + i + " < " + a.l + ") - (" + j + " < " + b.l + "); })";
  }
  bool greater = false;
  if (comp) {
    auto order = orderObject(comp);
    if (!order) {
      auto po = programOrder(a, n, comp, nullptr, false, nullptr, &b);
      if (!po) return std::unexpected(po.error());
      const std::string lr = "pork_lr" + k, rl = "pork_rl" + k, answer = "pork_cmp" + k;
      TRY(forward, po->less(lr, x, y));
      TRY(backward, po->less(rl, y, x));
      return head + po->bind + po->check + init + "_Bool " + answer + " = 0; while (" + both + ") { " +
             forward + "if (" + lr + ") { " + answer + " = 1; break; } " + backward + "if (" + rl +
             ") break; " + advance + "} " + answer + " || (" + i + " == " + a.l + " && " + j + " < " + b.l + "); })";
    }
    // less<unsigned> on int, for example, converts the operands first.
    if (const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(comp->getType()->getAsCXXRecordDecl())) {
      QualType target = optionalValue(*spec);
      if (!target->isVoidType() && !ctx_.hasSameUnqualifiedType(et, target))
        return fail(n + " with a converting comparator (not translated yet)");
    }
    greater = *order;
  }
  return head + init + "while (" + both + " && " + x + " == " + y + ") { " + advance +
         "} " + j + " < " + b.l + " && (" + i + " == " + a.l + " || (" + both + " && " + x +
         (greater ? " > " : " < ") + y + ")); })";
}

// [alg.min.max]: evaluate the arguments once. Keep indices so that
// equal keys with different payloads remain distinguishable.
std::optional<Text> Translator::extremaCall(const CallExpr& c, const VarDecl* local) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || !library::systemDeclaration(*fd)) return std::nullopt;
  std::string n = trustName(*fd);
  const bool ranges = n.starts_with("std::ranges::");
  const unsigned first = ranges ? 1 : 0;
  if (n != "std::min" && n != "std::max" && n != "std::minmax" && n != "std::clamp" &&
      n != "std::ranges::min" && n != "std::ranges::max" && n != "std::ranges::minmax" &&
      n != "std::ranges::clamp")
    return std::nullopt;
  const bool both = n.ends_with("minmax"), clamp = n.ends_with("clamp");
  if (local && !both) return std::nullopt;
  if (both && !local) return Text(fail(n + " without a local result"));
  if (c.getNumArgs() <= first) return Text(fail(n + " without arguments"));
  const Expr* x = c.getArg(first);
  QualType t = x->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
  unsigned end = c.getNumArgs();
  if (ranges) {
    if (!isa<CXXDefaultArgExpr>(c.getArg(end - 1))) return Text(fail(n + " with a projection"));
    --end;
  }
  // initListSpec is for stored lists of arithmetic elements. Here the
  // braced list can also contain records and only lives for the call.
  const auto* ls = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  const bool list = ls && ls->getSpecializedTemplate()->getQualifiedNameAsString() == "std::initializer_list" &&
                    ls->getTemplateArgs().size() == 1 && ls->getTemplateArgs()[0].getKind() == TemplateArgument::Type;
  const bool range = ranges && !list && !clamp && end == first + 2;
  const unsigned count = range || list ? 1 : clamp ? 3 : 2;
  unsigned ci = first + count;
  if (end < ci || end > ci + 1) return Text(fail(n + " with these arguments"));
  const Expr* cmp = end > ci && !isa<CXXDefaultArgExpr>(c.getArg(ci)) ? c.getArg(ci) : nullptr;
  // Leave the existing scalar contracts and their diagnostics intact.
  if (!ranges && !list && !both && !cmp && !t->isRecordType()) return std::nullopt;

  std::string k = std::to_string(++loops_);
  std::string data = "pork_ex" + k, len, head;
  std::vector<const Expr*> values;
  std::vector<std::string> refs;
  if (range) {
    auto r = wholeRange(n, x);
    if (!r) return Text(std::unexpected(r.error()));
    t = elementOf(*r).getUnqualifiedType().getCanonicalType();
    data = r->o + r->data;
    len = sizeOf(*r);
  } else if (list) {
    const auto* sl = dyn_cast<CXXStdInitializerListExpr>(x->IgnoreImplicit());
    const auto* il = sl ? dyn_cast<InitListExpr>(sl->getSubExpr()->IgnoreImplicit()) : nullptr;
    if (!il) return Text(fail(n + " with a stored initializer list"));
    t = ls->getTemplateArgs()[0].getAsType().getUnqualifiedType().getCanonicalType();
    for (const Expr* v : il->inits()) values.push_back(v);
  } else {
    for (unsigned j = first; j < ci; ++j) values.push_back(c.getArg(j));
  }
  const auto* rd = t->getAsCXXRecordDecl();
  if (!t->isArithmeticType() && !t->isEnumeralType() &&
      (!rd || !rd->isTriviallyCopyable() || rd->getNumBases() || library::systemDeclaration(*rd)))
    return Text(fail(n + " with these elements"));
  TRY(ct, cType(t));
  if (!range) {
    len = std::to_string(values.size()) + "ul";
    head = ct + " " + data + "[" + std::to_string(std::max<std::size_t>(1, values.size())) + "]; ";
    unsigned j = 0;
    for (const Expr* v : values) {
      TRY(arg, expr(v));
      if (both && !list) {
        if (!isa<DeclRefExpr>(v->IgnoreParenImpCasts())) return Text(fail(n + " with indirect reference operands"));
        refs.push_back("&(" + arg + ")");
      }
      head += data + "[" + std::to_string(j++) + "] = " + arg + "; ";
    }
  }
  if (range || list) {
    head += "__CPROVER_assert(" + len + " > 0, " + quoted("precondition of '" + n + "': nonempty range") +
            "); __CPROVER_assume(" + len + " > 0); ";
  }
  bool greater = false;
  if (cmp) {
    if (auto ord = orderObject(cmp)) {
      if (const auto* cls = dyn_cast_or_null<ClassTemplateSpecializationDecl>(cmp->getType()->getAsCXXRecordDecl());
          cls && cls->getTemplateArgs().size() == 1) {
        QualType arg = cls->getTemplateArgs()[0].getAsType();
        if (!arg->isVoidType() && !ctx_.hasSameUnqualifiedType(t, arg)) return Text(fail(n + " with converting order"));
      }
      if (cmp->HasSideEffects(ctx_)) return Text(fail(n + " with comparator side effects"));
      greater = *ord;
      cmp = nullptr;
    }
  }
  // Treat direct arguments, a braced list or an existing range as
  // one range of candidates for the shared strict weak ordering check.
  std::optional<ProgramOrder> order;
  auto at = [&](const std::string& index) { return data + "[" + index + "]"; };
  std::string i = "pork_ei" + k;
  if (cmp || rd) {
    AlgoRange candidates{{x, "0ul"}, {x, len}, data, "0ul", len, ct, nullptr};
    candidates.data.clear();
    candidates.element = t;
    candidates.size = len;
    auto po = programOrder(candidates, n, cmp, nullptr, greater);
    if (!po) return Text(std::unexpected(po.error()));
    head += po->bind + po->check;
    order = std::move(*po);
  } else if (t->isRealFloatingType()) {
    head += "for (unsigned long " + i + " = 0; " + i + " < " + len + "; ++" + i + ") __CPROVER_assert(" +
            at(i) + " == " + at(i) + ", " + quoted("precondition of '" + n + "': no NaN") + "); ";
  }
  auto less = [&](const std::string& name, const std::string& a, const std::string& b) -> Text {
    if (order) return order->less(name, a, b);
    return "_Bool " + name + " = " + a + (greater ? " > " : " < ") + b + "; ";
  };
  std::string lo = "pork_elo" + k, hi = "pork_ehi" + k, before = "pork_eb" + k, after = "pork_ea" + k;
  if (clamp) {
    TRY(bad, less("pork_bad" + k, at("2"), at("1")));
    TRY(low, less(before, at("0"), at("1")));
    TRY(high, less(after, at("2"), at("0")));
    return Text("({ " + head + bad + "__CPROVER_assert(!pork_bad" + k + ", " +
                quoted("precondition of '" + n + "': hi does not precede lo") + "); " + low + high +
                at(before + " ? 1 : " + after + " ? 2 : 0") + "; })");
  }
  // min and max keep the first equivalent value. Only minmax replaces
  // its maximum on equivalence, including in the two-argument overload.
  head += "unsigned long " + lo + " = 0, " + hi + " = 0; for (unsigned long " + i + " = 1; " + i + " < " + len +
          "; ++" + i + ") { ";
  if (both || n.ends_with("min")) {
    TRY(low, less(before, at(i), at(lo)));
    head += low + "if (" + before + ") " + lo + " = " + i + "; ";
  }
  if (both || n.ends_with("max")) {
    TRY(high, less(after, both ? at(i) : at(hi), both ? at(hi) : at(i)));
    head += high + "if (" + (both ? "!" : "") + after + ") " + hi + " = " + i + "; ";
  }
  head += "} ";
  if (!both) return Text("({ " + head + at(n.ends_with("min") ? lo : hi) + "; })");
  extremaResults_.insert(local);
  std::string name = varName(*local);
  // minmax(a, b) binds references. Select once, then observe later
  // assignments to the original objects through the selected pointers.
  if (!refs.empty()) {
    auto selected = [&](const std::string& index) { return index + " == 0 ? " + refs[0] + " : " + refs[1]; };
    return Text(ct + " *" + name + "__min, *" + name + "__max; { " + head + name + "__min = " + selected(lo) +
                "; " + name + "__max = " + selected(hi) + "; }\n");
  }
  return Text(ct + " " + name + "__min, " + name + "__max; { " + head + name + "__min = " + at(lo) + "; " +
              name + "__max = " + at(hi) + "; }\n");
}

// SLV-203: sort with a comparator of the program, comp, called as the
// program's function (on the projected field with a projection). Its
// precondition ([alg.sorting]): comp induces a strict weak ordering on the
// values, checked on three arbitrary elements of the input range or
// both inputs of a lexicographical comparison: irreflexive, transitive, and with
// incomparability transitive (asymmetry follows from the first two).
// The insertion sort calls comp(t, prev); unless the sort is stable an
// insertion may also pass an element equivalent to t (neither comp(t,
// prev) nor comp(prev, t)), by a free choice.
std::expected<Translator::ProgramOrder, std::string> Translator::programOrder(const AlgoRange& r,
                                                                             const std::string& n, const Expr* comp,
                                                                             const FieldDecl* key, bool descending,
                                                                             const LambdaExpr* projection,
                                                                             const AlgoRange* second) {
  std::string k = std::to_string(loops_);
  QualType vt = key != nullptr ? key->getType() : elementOf(r);
  // A function object of the program: its value once, as the copy the
  // algorithm takes ([alg.sorting] takes comp by value).
  std::string fobj = "pork_afo" + k, bindObject;
  bool hasObject = false;
  // [alg.sorting]: the projection runs on each element before comparison.
  const CXXMethodDecl* project = nullptr;
  if (projection != nullptr) {
    project = callOperatorFor(*projection, vt.getCanonicalType().getUnqualifiedType());
    if (projection->capture_size() || project == nullptr || !project->isConst() || project->getNumParams() != 1 ||
        !readsKey(project->getParamDecl(0)->getType(), vt) || !project->getReturnType()->isIntegralOrEnumerationType())
      return fail(n + " with this projection (not translated yet)");
    vt = project->getReturnType().getCanonicalType().getUnqualifiedType();
  }
  const FunctionDecl* own = nullptr;
  const Expr* op = comp ? operationArgument(comp) : nullptr;
  if (!op && !project) {
    const auto* rd = vt->getAsCXXRecordDecl();
    if (!rd || !rd->isTriviallyCopyable() || rd->getNumBases()) return fail(n + " without a supported class comparison");
    auto ops = userOrdering(rd, descending);
    if (ops.size() != 1) return fail(n + " with ambiguous or implicit ordering");
    own = ops.front();
    for (const ParmVarDecl* p : own->parameters())
      if (!readsKey(p->getType(), vt)) return fail(n + " with converting comparison");
    if (own->getOverloadedOperator() == OO_Spaceship ? !isOrdering(own->getReturnType())
                                                     : !own->getReturnType()->isBooleanType())
      return fail(n + " with this comparison result");
    out_.orderChecked.insert(usrOf(*own));
  } else if (auto f = op ? functionObjectOperator(op->getType(), n, true) : std::nullopt) {
    if (!*f) return std::unexpected(f->error());
    TRY(ft, cType(op->getType().getCanonicalType().getNonReferenceType().getUnqualifiedType()));
    TRY(fv, expr(op));
    bindObject = ft + " " + fobj + " = " + fv + "; ";
    hasObject = true;
  }
  // `_Bool name = comp(x, y);`
  auto less = [this, n, comp, vt, key, fobj, hasObject, own, descending, project, projection](
                  const std::string& name, const std::string& x, const std::string& y) -> Text {
    auto at = [&](const std::string& e) { return key != nullptr ? "(" + e + ")." + key->getNameAsString() : e; };
    if (own) {
      TRY(test, isa<CXXMethodDecl>(own) ? keyMethodCall(*own, x, {y}) : keyMethodCall(*own, "", {x, y}));
      std::string relation = own->getOverloadedOperator() == OO_Spaceship ? (descending ? " > 0" : " < 0") : "";
      return "_Bool " + name + " = (" + test + ")" + relation + "; ";
    }
    std::string left = at(x), right = at(y);
    if (project != nullptr) {
      const bool pointer = viaPointer(project->getParamDecl(0)->getType(), project);
      TRY(px, lambdaCall(*project, *projection, nullptr, {pointer ? "&" + x : x}));
      TRY(py, lambdaCall(*project, *projection, nullptr, {pointer ? "&" + y : y}));
      left = px;
      right = py;
      if (comp == nullptr)
        return "_Bool " + name + " = (" + left + (descending ? ") > (" : ") < (") + right + "); ";
    }
    auto bc = binaryCall(n, comp, vt, left, vt, right, hasObject ? &fobj : nullptr);
    if (!bc) return std::unexpected(bc.error());
    // SLV-110 needs no proof of the order of what compares here: the
    // check below is its precondition on these elements. A generic
    // lambda: Stone names each of its call operators.
    out_.orderChecked.insert(usrOf(*bc->op));
    const FunctionTemplateDecl* tpl = bc->op->getPrimaryTemplate();
    if (const auto* m = dyn_cast<CXXMethodDecl>(bc->op); m != nullptr && m->getParent()->isLambda())
      tpl = m->getParent()->getLambdaCallOperator()->getDescribedFunctionTemplate();
    if (tpl != nullptr)
      for (const FunctionDecl* sp : tpl->specializations()) out_.orderChecked.insert(usrOf(*sp));
    return bc->bind + "_Bool " + name + " = (" + bc->call + ") != 0; ";
  };
  auto order = [&](const std::string& what) {
    return quoted("precondition of '" + n + "': the comparator is a strict weak ordering ([alg.sorting]): " + what);
  };
  std::string x = "pork_ax" + k, y = "pork_ay" + k, z = "pork_az" + k;
  auto el = [&](const std::string& index) { return r.o + r.data + "[" + index + "]"; };
  std::string pick;
  std::string nonempty = r.f + " < " + r.l;
  // For a comparison, the order must hold across both inputs. Choose
  // each value independently, never indexing the empty side.
  auto sample = [&](const AlgoRange& a) {
    return a.o + a.data + "[" + a.f + " + " + nondet("unsigned long") + " % (" + a.l + " - " + a.f + ")]";
  };
  if (second) {
    const AlgoRange& b = *second;
    std::string choose = r.f + " < " + r.l + " && (" + b.f + " == " + b.l + " || " + freeOrder() + ")";
    nonempty += " || " + b.f + " < " + b.l;
    for (const std::string& v : {x, y, z})
      pick += r.et + " " + v + " = " + choose + " ? " + sample(r) + " : " + sample(b) + "; ";
  } else {
    for (const std::string& v : {x, y, z})
      pick += "unsigned long " + v + " = " + r.f + " + " + nondet("unsigned long") + " % (" + r.l + " - " + r.f + "); ";
  }
  std::string calls;
  const std::string pairs[7][3] = {{"xx", x, x}, {"xy", x, y}, {"yx", y, x}, {"yz", y, z},
                                   {"zy", z, y}, {"xz", x, z}, {"zx", z, x}};
  for (const auto& pr : pairs) {
    TRY(one, less("pork_c" + pr[0] + k, second ? pr[1] : el(pr[1]), second ? pr[2] : el(pr[2])));
    calls += one;
  }
  auto cv = [&](const std::string& p) { return "pork_c" + p + k; };
  auto eq = [&](const std::string& a, const std::string& b) { return "(!" + cv(a + b) + " && !" + cv(b + a) + ")"; };
  std::string check = "if (" + nonempty + ") { " + pick + calls + "__CPROVER_assert(!" + cv("xx") + ", " +
                      order("comp(x, x) is false") + "); __CPROVER_assert(!(" + cv("xy") + " && " + cv("yz") + ") || " +
                      cv("xz") + ", " + order("comp(x, y) and comp(y, z) give comp(x, z)") +
                      "); __CPROVER_assert(!(" + eq("x", "y") + " && " + eq("y", "z") + ") || " + eq("x", "z") + ", " +
                      order("incomparability is transitive") + "); } ";
  return ProgramOrder{bindObject, check, less};
}

Text Translator::comparatorSort(const AlgoRange& r, const std::string& n, const Expr* comp, const FieldDecl* key,
                                bool stable, const std::string& head, const std::string& middle,
                                const LambdaExpr* projection, bool descending) {
  auto order = programOrder(r, n, comp, key, descending, projection);
  if (!order) return std::unexpected(order.error());
  const ProgramOrder& po = *order;
  const auto& less = po.less;
  std::string k = std::to_string(loops_);
  std::string i = "pork_ai" + k, j = "pork_aj" + k, t = "pork_at" + k;
  auto el = [&](const std::string& index) { return r.o + r.data + "[" + index + "]"; };
  std::string check = po.check;
  // SLV-205: inplace_merge's halves are sorted with respect to comp.
  if (!middle.empty()) {
    std::string s = "pork_cs" + k;
    TRY(sorted, less(s, el(i), el(i + " - 1")));
    check += "for (unsigned long " + i + " = " + r.f + " + 1; " + inRange(r, i) + "; ++" + i + ") if (" + i +
             " != " + middle + ") { " + sorted + "__CPROVER_assert(!" + s + ", " +
             quoted("precondition of '" + n + "': [first, middle) and [middle, last) are sorted") + "); } ";
  }
  std::string prev = el(j + " - 1");
  std::string b1 = "pork_cb" + k, b2 = "pork_cc" + k;
  TRY(first, less(b1, t, prev));
  std::string step = first, pass = b1;
  if (!stable) {
    TRY(second, less(b2, prev, t));
    step += second;
    pass = "(" + b1 + " || (!" + b2 + " && " + freeOrder() + "))";
  }
  return Text("({ " + head + po.bind + check + "for (unsigned long " + i + " = " + r.f + " + 1; " + inRange(r, i) + "; ++" + i +
              ") { " + r.et + " " + t + " = " + el(i) + "; unsigned long " + j + " = " + i + "; while (" + j + " > " +
              r.f + ") { " + step + "if (!" + pass + ") break; " + el(j) + " = " + prev + "; " + j + " = " + j +
              " - 1; } " + el(j) + " = " + t + "; } })");
}

// SLV-206, SLV-243: [r.f, end) becomes an arbitrary permutation of
// itself, as an inside-out shuffle whose choices are free, so that any
// permutation can result. q, s and t name the loop index, the chosen
// position and the element held while two are exchanged.
std::string Translator::arbitraryPermutation(const AlgoRange& r, const std::string& end, const std::string& q,
                                             const std::string& s, const std::string& t) {
  auto el = [&](const std::string& index) { return r.o + r.data + "[" + index + "]"; };
  return "for (unsigned long " + q + " = " + r.f + " + 1; " + inRange(r, q) + " && " + q + " < " + end + "; ++" +
         q + ") { unsigned long " + s + " = " + r.f + " + " + nondet("unsigned long") + " % (" + q + " - " + r.f +
         " + 1); " + r.et + " " + t + " = " + el(q) + "; " + el(q) + " = " + el(s) + "; " + el(s) + " = " + t +
         "; } ";
}

// SLV-206: the heap operations ([alg.heap.operations]) over scalar
// elements, ordered by operator< (or std::greater: greater). A heap with
// respect to comp: no parent p and child x with comp(p, x). The layout the standard leaves open is not fixed: an
// operation that rearranges a range makes it an arbitrary permutation of
// its elements (an inside-out shuffle with free choices, which can give
// every one) and assumes the postcondition of that permutation: a heap
// (make_heap, push_heap, the rest of pop_heap) or sorted (sort_heap). Such
// a permutation exists whatever the elements, so the assumption cuts no
// path. The preconditions are checked first: no NaN (operator< is then a
// strict weak ordering), a heap before pop_heap and sort_heap, a heap
// before the last element for push_heap, and a nonempty range for
// push_heap and pop_heap. std::is_heap tells whether the range is a heap.
Text Translator::heapAlgorithm(const AlgoRange& r, const std::string& n, bool greater, const std::string& head,
                               const std::string& middle) {
  std::string k = std::to_string(loops_);
  std::string q = "pork_hq" + k, s = "pork_hs" + k, t = "pork_ht" + k;
  auto el = [&](const std::string& index) { return r.o + r.data + "[" + index + "]"; };
  auto lt = [&](const std::string& x, const std::string& y) { return greater ? y + " < " + x : x + " < " + y; };
  auto pre = [&](const std::string& what) { return quoted("precondition of '" + n + "': " + what); };
  // `_Bool name = [f, e) is a heap;` (e is r.l or r.l - 1)
  auto heap = [&](const std::string& name, const std::string& e) {
    return "_Bool " + name + " = 1; for (unsigned long " + q + " = " + r.f + " + 1; " + inRange(r, q) + " && " + q +
           " < " + e + "; ++" + q + ") if (" + lt(el(r.f + " + (" + q + " - " + r.f + " - 1) / 2"), el(q)) + ") " +
           name + " = 0; ";
  };
  // [f, e) becomes an arbitrary permutation of itself
  auto shuffle = [&](const std::string& e) { return arbitraryPermutation(r, e, q, s, t); };
  std::string nan;
  if (elementOf(r)->isRealFloatingType())
    nan = "for (unsigned long " + q + " = " + r.f + "; " + inRange(r, q) + "; ++" + q + ") __CPROVER_assert(" +
          el(q) + " == " + el(q) + ", " + pre("operator< is a strict weak ordering (no NaN)") + "); ";
  std::string h = "pork_hh" + k, last = r.l + " - 1";
  std::string out = "({ " + head + nan;
  if (n == "std::is_heap") return Text(out + heap(h, r.l) + h + "; })");
  // SLV-208: whether [f, e) is sorted, as `_Bool name`
  auto sorted = [&](const std::string& name, const std::string& e) {
    return "_Bool " + name + " = 1; for (unsigned long " + q + " = " + r.f + " + 1; " + inRange(r, q) + " && " + q +
           " < " + e + "; ++" + q + ") if (" + lt(el(q), el(q + " - 1")) + ") " + name + " = 0; ";
  };
  if (n == "std::is_sorted") return Text(out + sorted(h, r.l) + h + "; })");
  // partial_sort: [first, middle) sorted and holding the smallest elements,
  // [middle, last) in any order ([partial.sort]).
  if (n == "std::partial_sort")
    return Text(out + shuffle(r.l) + sorted(h, middle) + "if (" + r.f + " < " + middle + ") for (unsigned long " +
                q + " = " + middle + "; " + inRange(r, q) + "; ++" + q + ") if (" + lt(el(q), el(middle + " - 1")) +
                ") " + h + " = 0; __CPROVER_assume(" + h + "); })");
  // nth_element: unless nth == last, *nth is the element a sort would put
  // there; none before it is greater, none after it less ([alg.nth.element]).
  if (n == "std::nth_element")
    return Text(out + shuffle(r.l) + "_Bool " + h + " = 1; if (" + middle + " < " + r.l + ") for (unsigned long " +
                q + " = " + r.f + "; " + inRange(r, q) + "; ++" + q + ") if ((" + q + " < " + middle + " && " +
                lt(el(middle), el(q)) + ") || (" + q + " > " + middle + " && " + lt(el(q), el(middle)) + ")) " + h +
                " = 0; __CPROVER_assume(" + h + "); })");
  if (n == "std::make_heap")
    return Text(out + shuffle(r.l) + heap(h, r.l) + "__CPROVER_assume(" + h + "); })");
  if (n == "std::push_heap")
    return Text(out + "__CPROVER_assert(" + r.f + " < " + r.l + ", " + pre("[first, last) is not empty") + "); " +
                heap(h + "p", last) + "__CPROVER_assert(" + h + "p, " + pre("[first, last - 1) is a heap") + "); " +
                shuffle(r.l) + heap(h, r.l) + "__CPROVER_assume(" + h + "); })");
  if (n == "std::pop_heap")
    return Text(out + "__CPROVER_assert(" + r.f + " < " + r.l + ", " + pre("[first, last) is not empty") + "); " +
                heap(h + "p", r.l) + "__CPROVER_assert(" + h + "p, " + pre("[first, last) is a heap") + "); if (" +
                r.f + " < " + r.l + ") { " + r.et + " " + t + "m = " + el(r.f) + "; " + el(r.f) + " = " + el(last) +
                "; " + el(last) + " = " + t + "m; } " + shuffle(last) + heap(h, last) + "__CPROVER_assume(" + h +
                "); })");
  // sort_heap: sorted, equivalent elements in any order
  return Text(out + heap(h + "p", r.l) + "__CPROVER_assert(" + h + "p, " + pre("[first, last) is a heap") + "); " +
              shuffle(r.l) + "_Bool " + h + " = 1; for (unsigned long " + q + " = " + r.f + " + 1; " + inRange(r, q) +
              "; ++" + q + ") if (" + lt(el(q), el(q + " - 1")) + ") " + h + " = 0; __CPROVER_assume(" + h + "); })");
}

// SLV-205: the index of inplace_merge's middle in the range r of first:
// an iterator of the same sequence, a constant position in the same array,
// or an iterator of the same std::array.
std::expected<std::string, std::string> Translator::middleIndex(const AlgoRange& r, const std::string& n,
                                                                const Expr* first, const Expr* middle) {
  if (r.spec != nullptr) {
    auto mi = iterOf(middle);
    if (!mi) return std::unexpected(n + ": " + mi.error());
    TRY(mo, expr(mi->container));
    if (mo != r.o) return fail(n + ": middle is an iterator of another container");
    return mi->index;
  }
  auto f = array_positions::position(first, ctx_);
  auto p = array_positions::position(middle, ctx_);
  if (f && p && f->key == p->key && !p->runTimeLength()) return std::to_string(p->at) + "ul";
  // SLV-134: a std::array iterator, as arrayIterRange reads first and last
  if (auto am = arrayPosition(middle); am && *am) {
    TRY(mo, expr((*am)->array));
    if (mo != r.o) return fail(n + ": middle is an iterator of another array");
    return "(unsigned long)(" + (*am)->index + ")";
  } else if (am) {
    return std::unexpected(am->error());
  }
  return fail(n + " with this middle (not translated yet)");
}

// std::max_element / std::min_element(first, last) utan jämförare, för
// tal och enum: första största (minsta) elementet, last om intervallet är tomt.
std::optional<std::expected<Translator::Iter, std::string>> Translator::extremeLoop(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXOperatorCallExpr>(c)) return std::nullopt;
  std::string n = fd->getQualifiedNameAsString();
  if (n != "std::max_element" && n != "std::min_element") return std::nullopt;
  bool greater = false;
  if (c.getNumArgs() == 3) {
    if (auto g = orderObject(c.getArg(2))) greater = *g;  // SLV-167: std::less, std::greater
  }
  if (c.getNumArgs() == 3 && !orderObject(c.getArg(2))) {
    // SLV-210: with a comparator of the program (SLV-203): the first
    // element no other is less than (min), the first no other is greater
    // than (max) ([alg.min.max]); its order is checked on the elements.
    auto range = algoRange(n, c.getArg(0), c.getArg(1), false, true);
    if (!range) return std::unexpected(range.error());
    const AlgoRange& r = *range;
    auto order = programOrder(r, n, c.getArg(2), nullptr);
    if (!order) return std::unexpected(order.error());
    const ProgramOrder& po = *order;
    std::string k = std::to_string(loops_);
    std::string b = "pork_mb" + k, i = "pork_mi" + k, h = "pork_mh" + k;
    auto el = [&](const std::string& index) { return r.o + r.data + "[" + index + "]"; };
    TRY(better, n == "std::max_element" ? po.less(h, el(b), el(i)) : po.less(h, el(i), el(b)));
    return Iter{r.first.container, "({ " + rangeHead(r, n) + po.bind + po.check + "unsigned long " + b + " = " +
                                       r.f + "; for (unsigned long " + i + " = " + r.f + " + 1; " + inRange(r, i) +
                                       "; ++" + i + ") { " + better + "if (" + h + ") " + b + " = " + i + "; } " + b +
                                       "; })"};
  }
  if (c.getNumArgs() != 2 && c.getNumArgs() != 3) return fail(n + " with these arguments (not translated yet)");
  auto p = iterPair(c.getArg(0), c.getArg(1));
  if (!p) return std::unexpected(n + ": " + p.error());
  if (sequenceSpec(p->first.container->getType()) == nullptr) return fail(n + " over this container (not translated yet)");
  QualType et = optionalValue(*sequenceSpec(p->first.container->getType())).getCanonicalType();
  if (!et->isIntegralOrEnumerationType() && !et->isRealFloatingType())
    return fail(n + " with a non-scalar element type (not translated yet)");
  TRY(o, expr(p->first.container));
  std::string k = std::to_string(++loops_);
  std::string f = "pork_mf" + k, l = "pork_ml" + k, b = "pork_mb" + k, i = "pork_mi" + k;
  std::string better = (n == "std::max_element") != greater ? o + ".data[" + b + "] < " + o + ".data[" + i + "]"
                                                             : o + ".data[" + i + "] < " + o + ".data[" + b + "]";
  // The initial candidate is compared only implicitly. Check it too,
  // even when it is the only element. Never inspect a neighbouring range.
  std::string nan;
  if (et->isRealFloatingType()) {
    std::string e = o + ".data[" + i + "]";
    nan = "for (unsigned long " + i + " = " + f + "; " + i + " < " + l + " && " + i + " < " + o +
          ".size; ++" + i + ") __CPROVER_assert(" + e + " == " + e + ", " +
          quoted("precondition of '" + n + "': operator< is a strict weak ordering (no NaN)") + "); ";
  }
  return Iter{p->first.container,
              "({ unsigned long " + f + " = " + p->first.index + "; unsigned long " + l + " = " + p->second.index +
                  "; __CPROVER_assert(" + f + " <= " + l + ", " +
                  quoted("precondition of '" + n + "': [first, last) is a valid range") + "); " + nan + "unsigned long " + b +
                  " = " + f + " < " + l + " ? " + f + " : " + l + "; for (unsigned long " + i + " = " + f +
                  " + 1; " + i + " < " + l + " && " + i + " < " + o + ".size; ++" + i + ") if (" + better + ") " +
                  b + " = " + i + "; " + b + "; })"};
}

// SLV-215: std::next_permutation and std::prev_permutation(first, last),
// and std::is_permutation(first1, last1, first2[, last2]), over iterators
// of sequences of integers or enums, without a comparator or predicate:
// equal elements are then the same value, so the result is fixed
// ([alg.permutation.generators], [alg.is.permutation]).
std::optional<Text> Translator::permutationCall(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXOperatorCallExpr>(c)) return std::nullopt;
  std::string n = fd->getQualifiedNameAsString();
  const bool next = n == "std::next_permutation", prev = n == "std::prev_permutation";
  if (!next && !prev && n != "std::is_permutation") return std::nullopt;
  const unsigned na = c.getNumArgs();
  auto integral = [](QualType t) { return t.getCanonicalType()->isIntegralOrEnumerationType(); };
  if (next || prev) {
    if (na != 2) return Text(fail(n + " with a comparator (not translated yet)"));
    auto range = algoRange(n, c.getArg(0), c.getArg(1), true);
    if (!range) return Text(std::unexpected(range.error()));
    const AlgoRange& r = *range;
    if (!integral(elementOf(r))) return Text(fail(n + " over elements that are not integers (not translated yet)"));
    std::string k = std::to_string(loops_);
    std::string i = "pork_pi" + k, j = "pork_pj" + k, t = "pork_pt" + k, res = "pork_pr" + k, lo = "pork_pl" + k,
                hi = "pork_ph" + k;
    auto el = [&](const std::string& index) { return r.o + r.data + "[" + index + "]"; };
    // next: the longest non-increasing suffix [i, last); prev: non-decreasing.
    auto before = [&](const std::string& x, const std::string& y) { return next ? x + " < " + y : y + " < " + x; };
    return Text("({ " + rangeHead(r, n) + "_Bool " + res + " = 0; if (" + r.l + " - " + r.f + " >= 2) { unsigned long " +
                i + " = " + r.l + " - 1; while (" + i + " > " + r.f + " && !(" + before(el(i + " - 1"), el(i)) +
                ")) " + i + " = " + i + " - 1; if (" + i + " > " + r.f + ") { unsigned long " + j + " = " + r.l +
                " - 1; while (!(" + before(el(i + " - 1"), el(j)) + ")) " + j + " = " + j + " - 1; " + r.et + " " +
                t + " = " + el(i + " - 1") + "; " + el(i + " - 1") + " = " + el(j) + "; " + el(j) + " = " + t +
                "; " + res + " = 1; } unsigned long " + lo + " = " + i + "; unsigned long " + hi + " = " + r.l +
                "; while (" + lo + " + 1 < " + hi + ") { " + hi + " = " + hi + " - 1; " + r.et + " " + t + "s = " +
                el(lo) + "; " + el(lo) + " = " + el(hi) + "; " + el(hi) + " = " + t + "s; " + lo + " = " + lo +
                " + 1; } } " + res + "; })");
  }
  // is_permutation: 3 or 4 iterators.
  if (na != 3 && !(na == 4 && iterSpec(c.getArg(3)->getType()) != nullptr))
    return Text(fail(n + " with a predicate (not translated yet)"));
  auto left = algoRange(n, c.getArg(0), c.getArg(1), true);
  if (!left) return Text(std::unexpected(left.error()));
  const AlgoRange& r = *left;
  std::string k = std::to_string(loops_);
  std::string f2 = "pork_qf" + k, l2 = "pork_ql" + k, i = "pork_qi" + k, j = "pork_qj" + k, a = "pork_qa" + k,
              b = "pork_qb" + k, ok = "pork_qo" + k;
  std::string o2, second;
  QualType t2;
  if (na == 4) {
    auto right = algoRange(n, c.getArg(2), c.getArg(3), true);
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
  if (!integral(elementOf(r)) || !integral(t2) ||
      !ctx_.hasSameUnqualifiedType(elementOf(r).getCanonicalType(), t2.getCanonicalType()))
    return Text(fail(n + " over elements that are not integers of one type (not translated yet)"));
  // Equal lengths, and each element of the first range occurs as often in
  // both.
  std::string x = r.o + r.data + "[" + i + "]";
  return Text("({ " + rangeHead(r, n) + second + "_Bool " + ok + " = " + r.l + " - " + r.f + " == " + l2 + " - " + f2 +
              "; for (unsigned long " + i + " = " + r.f + "; " + ok + " && " + inRange(r, i) + "; ++" + i +
              ") { unsigned long " + a + " = 0; unsigned long " + b + " = 0; for (unsigned long " + j + " = " + r.f +
              "; " + inRange(r, j) + "; ++" + j + ") if (" + r.o + r.data + "[" + j + "] == " + x + ") " + a + " = " +
              a + " + 1; for (unsigned long " + j + " = " + f2 + "; " + j + " < " + l2 + " && " + j + " < " + o2 +
              ".size; ++" + j + ") if (" + o2 + ".data[" + j + "] == " + x + ") " + b + " = " + b + " + 1; if (" + a +
              " != " + b + ") " + ok + " = 0; } " + ok + "; })");
}

}  // namespace pork::ctranslate
