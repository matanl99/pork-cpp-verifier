// The translation to C: list operations and sequence edits.
#include "Translator.hpp"

using namespace clang;

namespace pork::ctranslate {

// std::list's own operations ([list.ops]) on the model: sort() and
// reverse() as std::sort and std::reverse over the whole list; remove(x)
// and unique() pack the elements that stay towards the front and give the
// number removed; splice(pos, other) inserts all of other at pos and
// empties it; merge(other) requires both lists sorted, merges them
// stably (equal elements of *this first) and empties other. Every one
// moves elements, so listMoves applies to the list and to other. The
// comparisons are those of numbers and enumerations; other element types,
// comparators and predicates are not translated yet.
Text Translator::listOperation(const CallExpr& c, const Expr* object, unsigned first, const ClassTemplateSpecializationDecl& spec,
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
  if (member == "sort" && nargs == 1) {
    auto order = orderObject(c.getArg(first));
    if (!order) return comparatorSort(AlgoRange{{object, "0ul"}, {object, o + ".size"}, o, i + "_lo", i + "_hi", ct, &spec},
                                      seq + "::sort", c.getArg(first), nullptr, true,
                                      "unsigned long " + i + "_lo = 0, " + i + "_hi = " + o + ".size; ");
    const auto* cls = dyn_cast_or_null<ClassTemplateSpecializationDecl>(c.getArg(first)->getType()->getAsCXXRecordDecl());
    if (cls && cls->getTemplateArgs().size() == 1) {
      QualType a = cls->getTemplateArgs()[0].getAsType();
      if (!a->isVoidType() && !ctx_.hasSameUnqualifiedType(a, et)) return fail(seq + "::sort with a converting order");
    }
  }
  if (member == "sort" && nargs <= 1)
    // Insertion sort: stable, as list::sort ([list.ops]/28).
    return "({ " + noNaN(o) + "for (unsigned long " + i + " = 1; " + i + " < " + o + ".size; ++" + i + ") { " + ct +
           " " + t + " = " + o + ".data[" + i + "]; unsigned long " + j + " = " + i + "; while (" + j + " > 0 && " +
           t + (nargs && *orderObject(c.getArg(first)) ? " > " : " < ") + o + ".data[" + j + " - 1]) { " + o + ".data[" + j + "] = " + o + ".data[" + j + " - 1]; " + j +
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
    std::string grow = "PORK_LIMIT(" + o + ".size + " + ot + ".size <= " + bound() + ", " +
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
std::optional<std::string> Translator::listMoves(const Expr* object, const Expr* call, const std::string& seq,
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

// SLV-55: v.erase(pos), v.erase(first, last), v.insert(pos, x) på en
// std::vector/std::string som är en stabil väg ([sequence.reqmts]). Resultatet
// är iteratorn som standarden ger: index för elementet efter de borttagna,
// eller för det insatta. Elementen flyttas i en loop som stannar vid N.
std::expected<Translator::Iter, std::string> Translator::seqEdit(const CXXMemberCallExpr& mc, const CXXMethodDecl& md, const Expr* object) {
  std::string member = memberName(md);
  // forward_list's insert_after(p, ...) is insert at p + 1, and
  // erase_after(p) erase at p + 1; erase_after(p, last) erases (p, last).
  // p must not be end(): p + 1 <= size() (insert) or < size() (erase).
  const bool after = member == "insert_after" || member == "erase_after" || member == "emplace_after";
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
  if (after) member = member == "insert_after" ? "insert" : member == "emplace_after" ? "emplace" : "erase";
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
  // SLV-178: emplace(pos) and emplace_after(pos) with no argument insert a
  // value-initialized element, with one argument of the element type, or
  // an arithmetic argument to an arithmetic (not enumeration) element
  // (converted as in SLV-71), that value, as insert(pos, x) does.
  const bool emplace = member == "emplace";
  if (emplace && (nargs == 1 || nargs == 2)) {
    QualType et = optionalValue(*spec);
    if (nargs == 2) {
      QualType at = mc.getArg(1)->getType().getNonReferenceType().getUnqualifiedType();
      if (!ctx_.hasSameType(at.getCanonicalType(), et.getCanonicalType()) &&
          !(et->isArithmeticType() && at->isArithmeticType() && !et->isEnumeralType()))
        return fail(seq + "::" + memberName(md) + " with an argument of type " + mc.getArg(1)->getType().getAsString() +
                    " (not translated yet)");
    }
  } else if (emplace) {
    return fail(seq + "::" + memberName(md) + " with more than one argument (not translated yet)");
  }
  if ((member == "insert" && nargs == 2 && iterSpec(mc.getArg(1)->getType()) == nullptr &&
       md.getNumParams() == 2 && !md.getParamDecl(1)->getType()->isIntegerType() && !isList(mc.getArg(1))) ||
      emplace) {
    QualType et = optionalValue(*spec);
    const Expr* arg = nargs == 2 ? mc.getArg(1) : nullptr;
    if (!emplace) {
      QualType at = arg->getType().getNonReferenceType().getUnqualifiedType();
      if (!ctx_.hasSameType(at.getCanonicalType(), et.getCanonicalType()) &&
          !isa<StringLiteral>(arg->IgnoreParenImpCasts()) && !(et->isArithmeticType() && at->isArithmeticType()))
        return fail(seq + "::insert of a " + arg->getType().getAsString() + " (not translated yet)");
    }
    auto ax = atPos(mc.getArg(0));
    if (!ax) return std::unexpected(ax.error());
    const Iter& a = *ax;
    TRY(ct, cType(et));
    std::string v;
    if (arg != nullptr) {
      TRY(pv, optionalPayload(arg, et));
      v = pv;
    } else {
      TRY(pv, valueInit(et));
      v = pv;
    }
    std::string cond = f + " <= " + o + ".size";
    // Värdet först: x kan vara ett element i behållaren ([sequence.reqmts]).
    return Iter{object, "({ " + ct + " " + x + " = " + v + "; unsigned long " + f + " = " + a.index +
                            "; __CPROVER_assert(" + cond + ", " +
                            quoted("precondition of '" + seq + "::" + (emplace ? memberName(md) : std::string("insert")) + "': pos in [begin(), end()]") + "); " +
                            inplaceGrow(*spec, o + ".size < ", member) + "PORK_LIMIT(" + o + ".size < " +
                            bound() + ", " +
                            quoted(vectorGrowMessage(seq)) + "); if (" + cond + " && " + o + ".size < " + bound() +
                            ") { for (unsigned long " + i + " = " + bound() + " - 1; " + i + " > 0; --" + i + ") if (" + i +
                            " > " + f + " && " + i + " <= " + o + ".size) " + o + ".data[" + i + "] = " + o + ".data[" +
                            i + " - 1]; " + o + ".data[" + f +
                            "] = " + x + "; " + o + ".size = " + o + ".size + 1; } " + f + "; })"};
  }
  // Copy the argument before shifting elements. It can name an
  // element of the destination, also when the count is zero.
  if (!after && member == "insert" && nargs == 3 && mc.getArg(1)->getType()->isIntegerType() &&
      !inplaceCapacity(*spec) && optionalValue(*spec)->isArithmeticType()) {
    auto pos = inThis(mc.getArg(0));
    if (!pos) return std::unexpected(pos.error());
    TRY(count, expr(mc.getArg(1)));
    TRY(ct, cType(optionalValue(*spec)));
    TRY(value, optionalPayload(mc.getArg(2), optionalValue(*spec)));
    std::string room = l + " <= " + bound() + " - " + o + ".size";
    return Iter{object, "({ unsigned long " + f + " = " + pos->index + ", " + l + " = " + count + "; " +
                        ct + " " + x + " = " + value + "; __CPROVER_assert(" + f + " <= " + o + ".size, " +
                        quoted("precondition of '" + seq + "::insert': pos in [begin(), end()]") + "); PORK_LIMIT(" +
                        room + ", " + quoted(vectorGrowMessage(seq)) + "); if (" + room + " && " + f + " <= " + o +
                        ".size) { for (unsigned long " + i + " = " + o + ".size; " + i + " > " + f + "; --" + i +
                        ") " + o + ".data[" + i + " - 1 + " + l + "] = " + o + ".data[" + i + " - 1]; "
                        "for (unsigned long " + i + " = 0; " + i + " < " + l + "; ++" + i + ") " + o + ".data[" +
                        f + " + " + i + "] = " + x + "; " + o + ".size += " + l + "; } " + f + "; })"};
  }
  // SLV-84: insert(pos, i, j) och insert(pos, {a, b}) ([sequence.reqmts]).
  if (member == "insert" && (nargs == 3 || nargs == 2)) {
    auto px = atPos(mc.getArg(0));
    if (!px) return std::unexpected(px.error());
    TRY(text, rangeInsert(o, *spec, seq, member, px->index, mc.getArg(1), nargs == 3 ? mc.getArg(2) : nullptr));
    return Iter{object, text};
  }
  // SLV-183, [sequence.reqmts]: insert_range(pos, rg) inserts rg's
  // elements before pos and gives the position of the first of them.
  if (member == "insert_range" && nargs == 2) {
    auto px = atPos(mc.getArg(0));
    if (!px) return std::unexpected(px.error());
    TRY(text, rangeInsert(o, *spec, seq, member, px->index, mc.getArg(1), nullptr));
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
std::expected<std::string, std::string> Translator::rangeInsert(const std::string& o, const ClassTemplateSpecializationDecl& spec,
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
  } else if (!isList(first) && (isPath(first->IgnoreImplicit()) || member.ends_with("_range"))) {
    // SLV-183: a whole range rg (insert_range, append_range,
    // prepend_range, assign_range, push_range): a sequence, a std::array or
    // a span, another object than o ([sequence.reqmts]: rg shall not
    // overlap the container).
    const Expr* rg = first->IgnoreImplicit();
    QualType rt = rg->getType().getNonReferenceType().getUnqualifiedType();
    const bool temporary = !isPath(rg);
    if (temporary) {
      const auto* call = dyn_cast<CXXMemberCallExpr>(rg->IgnoreParens());
      const auto* md = call != nullptr ? call->getMethodDecl() : nullptr;
      const std::string part = md != nullptr ? memberName(*md) : "";
      const Expr* base = call != nullptr ? call->getImplicitObjectArgument() : nullptr;
      if (silverSpanSpec(rt) == nullptr || base == nullptr || silverSpanSpec(base->getType()) == nullptr ||
          (part != "first" && part != "last" && part != "subspan"))
        return fail(seq + "::" + member + " of a temporary (name the range in a local first)");
    }
    TRY(cr, expr(rg));
    if (cr == o) return fail(seq + "::" + member + " of the container itself");
    TRY(st, cType(rt));
    // Evaluate the slice once, including its bounds checks, before changing
    // the destination. Only the span descriptor is copied.
    if (temporary) {
      decl = "const " + st + " pork_esv" + k + " = " + cr + "; ";
      cr = "pork_esv" + k;
    }
    decl += "const " + st + " *" + src + " = &" + cr + "; ";
    from = "0ul";
    if (const auto* rs = sequenceSpec(rt)) {
      if (!convertible(optionalValue(*rs), optionalValue(spec))) return fail(seq + "::" + member + " from another element type");
      to = src + "->size";
    } else if (const ConstantArrayType* at = ownedArray(rt)) {
      if (!convertible(at->getElementType(), optionalValue(spec))) return fail(seq + "::" + member + " from another element type");
      to = std::to_string(at->getSize().getZExtValue()) + "ul";
      data = src + "->v";
      size = to;
    } else if (const auto* sp = silverSpanSpec(rt)) {
      if (!convertible(spanElement(*sp), optionalValue(spec))) return fail(seq + "::" + member + " from another element type");
      to = src + "->size";
    } else {
      return fail(seq + "::" + member + " from this range (not translated yet)");
    }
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
  if (member == "assign_range") decl += o + ".size = 0; ";
  TRY(et, cType(optionalValue(spec)));
  std::string n = "(" + x + " - " + l + ")";
  std::string ok = f + " <= " + o + ".size && " + l + " <= " + x + " && " + x + " <= " + size + " && " + o +
                   ".size + " + n + " <= " + bound();
  return std::string("({ " + decl + "unsigned long " + f + " = " + pos + "; unsigned long " + l +
                          " = " + from + "; unsigned long " + x + " = " + to + "; __CPROVER_assert(" + f + " <= " + o +
                          ".size, " + quoted("precondition of '" + seq + "::insert': pos in [begin(), end()]") +
                          "); " + range + inplaceGrow(spec, l + " > " + x + " || " + o + ".size + " + n + " <= ", member) +
                          "PORK_LIMIT(" + l + " > " + x + " || " + o + ".size + " + n + " <= " +
                          bound() + ", " + quoted(vectorGrowMessage(seq)) + "); if (" + ok + ") { for (unsigned long " +
                          i + " = " + o + ".size; " + i + " > " + f + "; --" + i + ") " + o + ".data[" + i + " - 1 + " +
                          n + "] = " + o + ".data[" + i + " - 1]; for (unsigned long " + i + " = 0; " + i + " < " + n +
                          "; ++" + i + ") " + o + ".data[" + f + " + " + i + "] = (" + et + ")" + data + "[" + l + " + " + i +
                          "]; " + o + ".size = " + o + ".size + " + n + "; } " + f + "; })");
}

// SLV-147: for a std::inplace_vector, the check `cond N` (cond ends in a
// comparison with its capacity N) that the insertion fits: past N it throws
// std::bad_alloc, and the path ends there. Empty for other sequences.
std::string Translator::inplaceGrow(const ClassTemplateSpecializationDecl& spec, const std::string& cond,
                                    const std::string& member) {
  auto cap = inplaceCapacity(spec);
  if (!cap) return "";
  const std::string c = cond + std::to_string(*cap) + "ul";
  return "__CPROVER_assert(" + c + ", " +
         quoted("std::inplace_vector::" + member + " throws std::bad_alloc: more than capacity() elements") +
         "); __CPROVER_assume(" + c + "); ";
}

// STN-85 as a statement: `v.erase(std::remove(v.begin(), v.end(), x),
// v.end())` or with std::remove_if, v a sequence on a stable path, every
// begin() and end() on v itself, and the erase's result unused. Gives v and
// "erase" or "erase_if"; nullopt when it is not the form.
std::optional<std::expected<std::pair<const Expr*, std::string>, std::string>> Translator::eraseRemove(
    const CallExpr& c) {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(&c);
  const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
  if (md == nullptr || md->getNameAsString() != "erase" || mc->getNumArgs() != 2 ||
      pork::library::projectDeclaration(*md))
    return std::nullopt;
  const auto* alg = dyn_cast<CallExpr>(throughIterConversions(mc->getArg(0)));
  const FunctionDecl* af = alg != nullptr ? alg->getDirectCallee() : nullptr;
  if (af == nullptr || isa<CXXMethodDecl>(af) || alg->getNumArgs() != 3) return std::nullopt;
  std::string an = af->getQualifiedNameAsString();
  if (an != "std::remove" && an != "std::remove_if") return std::nullopt;
  const Expr* object = mc->getImplicitObjectArgument();
  if (sequenceSpec(object->getType()) == nullptr) return std::nullopt;
  auto on = [&](const Expr* e, const char* name) -> std::optional<std::string> {
    const auto* call = dyn_cast<CXXMemberCallExpr>(throughIterConversions(e));
    if (call == nullptr || call->getNumArgs() != 0 || call->getMethodDecl()->getNameAsString() != name) return std::nullopt;
    const auto* m = dyn_cast<MemberExpr>(call->getCallee()->IgnoreParens());
    if (m == nullptr || m->isArrow()) return std::nullopt;
    auto t = expr(call->getImplicitObjectArgument());
    if (!t) return std::nullopt;
    return *t;
  };
  auto self = expr(object);
  if (!self) return std::nullopt;
  auto b = on(alg->getArg(0), "begin");
  auto e1 = on(alg->getArg(1), "end");
  auto e2 = on(mc->getArg(1), "end");
  if (!b || !e1 || !e2 || *b != *self || *e1 != *self || *e2 != *self) return std::nullopt;
  if (!stablePath(object)) return std::expected<std::pair<const Expr*, std::string>, std::string>(
      std::unexpected("erase-remove on a container that is not a variable or field"));
  // Only as a statement: the result is an iterator, not the count.
  const Stmt* at = &c;
  for (;;) {
    auto ps = ctx_.getParents(*at);
    if (ps.size() != 1) return std::nullopt;
    const Stmt* up = ps[0].get<Stmt>();
    if (up == nullptr) return std::nullopt;
    if (isa<ExprWithCleanups>(up)) {
      at = up;
      continue;
    }
    if (isa<Expr>(up)) return std::nullopt;
    break;
  }
  return std::pair<const Expr*, std::string>{object, an == "std::remove" ? "erase" : "erase_if"};
}

}  // namespace pork::ctranslate
