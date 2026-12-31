// The translation to C: list edits, iterators, std algorithms, scans, valid inputs.
#include "Translator.hpp"
#include "Comparators.hpp"
#include "CObservingArray.hpp"
#include "MutableLambda.hpp"
#include "TranslationHarness.hpp"
#include "LibraryOrigin.hpp"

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

// `a.begin(), a.end()` (or cbegin, cend) on the same std::array
// variable: the array, otherwise nullptr.
const Expr* Translator::wholeArray(const Expr* first, const Expr* last) const {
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

std::expected<Translator::Iter, std::string> Translator::iterOf(const Expr* e) {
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
  if (const auto* m = dyn_cast<MemberExpr>(e); m && m->getMemberDecl()->getNameAsString() == "in")
    if (const auto* d = dyn_cast<DeclRefExpr>(strip(m->getBase())))
      if (const auto* v = dyn_cast<VarDecl>(d->getDecl()); v && foldResults_.contains(v))
        return Iter{foldResults_.at(v), varName(*v) + "__in"};
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e); mc && mc->getMethodDecl() && !mc->getNumArgs()) {
    const auto* d = dyn_cast<DeclRefExpr>(strip(mc->getImplicitObjectArgument()));
    const auto* v = d ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    if (v && searchRanges_.contains(v)) {
      std::string method = memberName(*mc->getMethodDecl());
      if (method == "begin" || method == "end")
        return Iter{searchRanges_.at(v), varName(*v) + "__" + method};
    }
  }
  if (auto p = rangePairIter(e)) return *p;  // SLV-180
  if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
    const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
    if (vd != nullptr && iters_.contains(vd)) return Iter{iters_.at(vd), varName(*vd)};
    return fail("iterator '" + dr->getDecl()->getNameAsString() + "' from outside the function (not translated yet)");
  }
  auto endpoint = [&](const Expr* object, bool begin) -> std::expected<Iter, std::string> {
    if (!stablePath(object))
      return fail("iterator into a container that is not a variable or field (not translated yet)");
    if (begin) return Iter{object, "0ul"};
    TRY(o, expr(object));
    return Iter{object, "(" + o + ").size"};
  };
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
    const CXXMethodDecl* md = mc->getMethodDecl();
    const Expr* object = mc->getImplicitObjectArgument();
    if (md != nullptr && mc->getNumArgs() == 0 &&
        (sequenceSpec(md->getParent()) != nullptr || viewSpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr)) {
      std::string member = memberName(*md);
      bool begin = member == "begin" || member == "cbegin";
      if ((member == "before_begin" || member == "cbefore_begin") && forwardList(object->getType())) {
        if (!stablePath(object))
          return fail("iterator into a container that is not a variable or field (not translated yet)");
        return Iter{object, "(~0ul)"};
      }
      if (begin || member == "end" || member == "cend") return endpoint(object, begin);
    }
    if (md != nullptr)
      if (auto a = assocIter(*mc, *md, object)) return *a;
    if (md != nullptr && sequenceSpec(md->getParent()) != nullptr && mc->getNumArgs() >= 1 &&
        iterSpec(mc->getArg(0)->getType()) != nullptr) {
      std::string member = memberName(*md);
      if (member == "erase" || member == "insert" || member == "erase_after" || member == "insert_after" ||
          member == "emplace" || member == "emplace_after" || member == "insert_range")
        return seqEdit(*mc, *md, object);
    }
  }
  if (const auto* c = dyn_cast<CallExpr>(e)) {
    // SLV-48: [iterator.range] delegates to the sequence's member.
    // A program class may implement begin and end quite differently.
    if (const auto* f = c->getDirectCallee(); f && c->getNumArgs() == 1 && !isa<CXXMethodDecl>(f) &&
                                             f->getIdentifier() && library::inStdNamespace(*f) &&
                                             sequenceSpec(c->getArg(0)->getType()) != nullptr) {
      const auto name = f->getName();
      if (name == "begin" || name == "cbegin") return endpoint(c->getArg(0), true);
      if (name == "end" || name == "cend") return endpoint(c->getArg(0), false);
    }
    if (std::optional<std::expected<Iter, std::string>> f = extremeLoop(*c)) return *f;
    if (std::optional<std::expected<Iter, std::string>> f = findLoop(*c)) return *f;
    if (std::optional<std::expected<Iter, std::string>> f = boundLoop(*c)) return *f;
    if (std::optional<std::expected<Iter, std::string>> f = adjacentLoop(*c)) return *f;
    if (std::optional<std::expected<Iter, std::string>> f = copyLoop(*c)) return *f;
    if (std::optional<std::expected<Iter, std::string>> f = inPlaceResult(*c)) return *f;  // SLV-226
    if (std::optional<std::expected<Iter, std::string>> f = transformLoop(*c)) return *f;
    if (std::optional<std::expected<Iter, std::string>> st = iterStep(*c)) return *st;
  }
  return fail("iterator expression (not translated yet)");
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

bool Translator::rangeElement(QualType et, bool scalar, bool records) {
  if (records && et->isRecordType()) return true;
  return et->isScalarType() && (!scalar || et->isIntegralOrEnumerationType() || et->isRealFloatingType());
}

std::expected<Translator::AlgoRange, std::string> Translator::algoRange(const std::string& n, const Expr* x, const Expr* y,
                                                                        bool scalar, bool records) {
  auto p = iterPair(x, y);
  if (!p) return std::unexpected(n + ": " + p.error());
  const auto* spec = sequenceSpec(p->first.container->getType());
  if (spec == nullptr) return fail(n + " over this container (not translated yet)");
  QualType et = optionalValue(*spec).getCanonicalType();
  if (!rangeElement(et, scalar, records)) return fail(n + " with a non-scalar element type (not translated yet)");
  TRY(o, expr(p->first.container));
  TRY(ct, cType(et));
  std::string k = std::to_string(++loops_);
  return AlgoRange{p->first, p->second, o, "pork_af" + k, "pork_al" + k, ct, spec};
}

// STN-191: two positions of the same array or data() as Stone permits them:
// `std::sort(a, a + 4)`, `std::fill(v.data(), v.data() + v.size(), 0)`.
std::optional<std::expected<Translator::AlgoRange, std::string>> Translator::positionRange(const std::string& n, const Expr* x, const Expr* y,
                                                                    bool scalar, bool records) {
  auto first = array_positions::position(x, ctx_);
  auto last = array_positions::position(y, ctx_);
  if (!first || !last || first->key != last->key || first->place() > last->place())
    return arrayIterRange(n, x, y, scalar, records);
  QualType et = first->element;
  if (!rangeElement(et.getCanonicalType(), scalar, records))
    return std::expected<AlgoRange, std::string>(fail(n + " with a non-scalar element type (not translated yet)"));
  auto o = expr(first->array);
  if (!o) return std::expected<AlgoRange, std::string>(std::unexpected(o.error()));
  auto ct = cType(et);
  if (!ct) return std::expected<AlgoRange, std::string>(std::unexpected(ct.error()));
  std::string k = std::to_string(++loops_);
  AlgoRange r{{x, ""}, {y, ""}, *o, "pork_af" + k, "pork_al" + k, *ct, nullptr};
  r.element = et;
  if (first->runTimeLength()) {
    const std::string end = "(" + *o + ").size";
    r.first.index = first->atEnd() ? end : "0ul";
    r.last.index = last->atEnd() ? end : "0ul";
  } else {
    r.data = ".v";
    r.size = std::to_string(*first->length) + "ul";
    r.first.index = std::to_string(first->at) + "ul";
    r.last.index = std::to_string(last->at) + "ul";
  }
  return r;
}

std::string Translator::rangeHead(const AlgoRange& r, const std::string& n) const {
  return "unsigned long " + r.f + " = " + r.first.index + "; unsigned long " + r.l + " = " + r.last.index +
         "; __CPROVER_assert(" + r.f + " <= " + r.l + " && " + r.l + " <= " + sizeOf(r) + ", " +
         quoted("precondition of '" + n + "': [first, last) is a valid range") + "); ";
}

// Loopvillkoret: inom intervallet och modellens storlek.
// SLV-130: PORK_LIM limits a loop over a sequence of the model, whose size
// is at most PORK_CAP in model A. A std::array or C array has its true size
// (r.size, a constant): a loop over it runs to that size, else model A would
// stop it at PORK_CAP without a finding and leave the rest unwritten
// (std::for_each over std::array<int, 64>).
std::string Translator::rangeLimit(const AlgoRange& r, const std::string& i) const {
  return r.size.empty() ? " && " + i + " < " + bound() : std::string();
}

std::string Translator::inRange(const AlgoRange& r, const std::string& i) const {
  return i + " < " + r.l + " && " + i + " < " + sizeOf(r) + rangeLimit(r, i);
}

// SLV-95: the whole of a std::span, `s.begin(), s.end()` on one span
// variable (wholeSpan): its model has the elements in `.data` and the size
// in `.size`, as a sequence's.
std::expected<Translator::AlgoRange, std::string> Translator::spanRange(const std::string& n, const Expr* span,
                                                                      bool scalar, bool records) {
  const auto* spec = silverSpanSpec(span->getType().getNonReferenceType());
  if (spec == nullptr) return fail(n + " over this span (not translated yet)");
  QualType et = spanElement(*spec).getCanonicalType();
  if (!rangeElement(et, scalar, records))
    return fail(n + " with a non-scalar element type (not translated yet)");
  TRY(o, expr(span));
  TRY(ct, cType(et));
  std::string k = std::to_string(++loops_);
  AlgoRange r{{span, "0ul"}, {span, "(" + o + ").size"}, o, "pork_af" + k, "pork_al" + k, ct, nullptr};
  r.element = et;
  return r;
}

// The range of std::ranges::copy(r, out): a std::span or a sequence that is
// a variable or field, all of it.
std::expected<Translator::AlgoRange, std::string> Translator::wholeRange(const std::string& n, const Expr* whole) {
  const Expr* w = strip(whole);
  if (silverSpanSpec(w->getType().getNonReferenceType()) != nullptr && stablePath(w)) return spanRange(n, w, false);
  const auto* spec = sequenceSpec(w->getType());
  if (spec == nullptr || !stablePath(w)) return fail(n + " over this range (not translated yet)");
  QualType et = optionalValue(*spec).getCanonicalType();
  if (!et->isScalarType()) return fail(n + " with a non-scalar element type (not translated yet)");
  TRY(o, expr(w));
  TRY(ct, cType(et));
  std::string k = std::to_string(++loops_);
  return AlgoRange{{w, "0ul"}, {w, "(" + o + ").size"}, o, "pork_af" + k, "pork_al" + k, ct, spec};
}

// `s.begin()` on a std::span<T> (writable) that is a variable or field: the
// span, otherwise nullptr.
const Expr* Translator::spanBegin(const Expr* e) const {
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
      memberName(*mc->getMethodDecl()) != "begin")
    return nullptr;
  const Expr* object = mc->getImplicitObjectArgument();
  const auto* spec = silverSpanSpec(object->getType().getNonReferenceType());
  if (spec == nullptr || !writableSpan(*spec) || !stablePath(object)) return nullptr;
  return object;
}

// libstdc++'s iterator of a std::span: __normal_iterator<T*, span::__iter_tag>.
bool Translator::spanIterator(QualType t) const {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "__gnu_cxx::__normal_iterator" ||
      spec->getTemplateArgs().size() != 2 || spec->getTemplateArgs()[1].getKind() != TemplateArgument::Type)
    return false;
  const CXXRecordDecl* tag = spec->getTemplateArgs()[1].getAsType()->getAsCXXRecordDecl();
  const auto* parent = tag != nullptr ? dyn_cast<ClassTemplateSpecializationDecl>(tag->getParent()) : nullptr;
  return parent != nullptr && silverSpanSpec(ctx_.getCanonicalTagType(parent)) != nullptr;
}

// A call whose value is not used: an expression statement in a block.
bool Translator::discarded(const Expr& e) {
  DynTypedNodeList ps = ctx_.getParents(e);
  if (ps.size() == 1)
    if (const auto* w = ps[0].get<ExprWithCleanups>()) ps = ctx_.getParents(*w);
  return ps.size() == 1 && ps[0].get<CompoundStmt>() != nullptr;
}

// std::copy(first, last, d_first): resultatet är d_first + (last - first).
// SLV-95: the source may be a whole std::span (`s.begin(), s.end()`) and
// d_first `d.begin()` on a writable std::span; std::ranges::copy(r, out)
// copies all of r, a span or a sequence, as a statement. With a span as
// the destination only the index is given (indexOnly): no iterator into a
// span is followed further.
std::optional<std::expected<Translator::Iter, std::string>> Translator::copyLoop(const CallExpr& c, bool indexOnly) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr) return std::nullopt;
  const std::string name = fd->getQualifiedNameAsString();
  if (name == "std::partition" || name == "std::stable_partition" || name == "std::partition_point")
    return partitionRange(c, name);
  if (isa<CXXOperatorCallExpr>(c) && trustName(*fd) == "std::ranges::partition_point")
    return partitionRange(c, "std::ranges::partition_point");
  if (name == "std::set_intersection" || name == "std::set_union" || name == "std::set_difference" ||
      name == "std::set_symmetric_difference")
    return setOperation(c, name, indexOnly);
  if (name == "std::unique_copy" || name == "std::remove_copy_if" || name == "std::copy_if")  // SLV-225
    return filteredCopy(c, name, indexOnly);
  if (name == "std::copy_backward" || name == "std::move_backward" || name == "std::swap_ranges")  // SLV-225
    return sequencePairLoop(c, name);
  if (auto r = rangesCopy(c, indexOnly)) return *r;  // SLV-229
  std::string n = "std::copy";
  const Expr* whole = nullptr;
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c)) {
    if (oc->getOperator() != OO_Call || fd->getQualifiedNameAsString() != "std::ranges::__copy_fn::operator()")
      return std::nullopt;
    n = "std::ranges::copy";
    if (c.getNumArgs() != 3) return fail(n + " with these arguments (not translated yet)");
    if (!indexOnly || !discarded(c)) return fail(n + " whose result is used (not translated yet)");
    whole = c.getArg(1);
  } else if (fd->getQualifiedNameAsString() != "std::copy" &&
             !(fd->getQualifiedNameAsString() == "std::move" && c.getNumArgs() == 3)) {  // SLV-224
    return std::nullopt;
  } else if (c.getNumArgs() != 3) {
    return fail(n + " with these arguments (not translated yet)");
  } else {
    n = fd->getQualifiedNameAsString();  // std::copy or std::move
  }
  const Expr* out = c.getArg(2);
  if (whole == nullptr)
    if (const Expr* a = wholeArray(c.getArg(0), c.getArg(1)); a != nullptr && spanBegin(out) == nullptr)
      return copyFromArray(*a, out, n);
  std::expected<AlgoRange, std::string> r = std::unexpected(std::string());
  if (whole != nullptr) r = wholeRange(n, whole);
  else if (const Expr* s = wholeSpan(c.getArg(0), c.getArg(1))) r = spanRange(n, s, false);
  else r = algoRange(n, c.getArg(0), c.getArg(1), false);
  if (!r) return std::unexpected(r.error());
  // SLV-230: into std::back_inserter(v): one push_back per element.
  if (const auto* bi = dyn_cast<CallExpr>(out->IgnoreImplicit()->IgnoreParens());
      bi != nullptr && bi->getDirectCallee() != nullptr &&
      bi->getDirectCallee()->getQualifiedNameAsString() == "std::back_inserter") {
    auto vo = vectorOutput(c, n, 2, elementOf(*r).getCanonicalType().getUnqualifiedType(), indexOnly);
    if (!vo) return std::unexpected(vo.error());
    if (vo->object == r->o) return fail(n + " appending to its input (not translated yet)");
    std::string i = "pork_ai" + std::to_string(++loops_);
    return Iter{vo->container, "({ " + rangeHead(*r, n) + vo->setup + "for (unsigned long " + i + " = " + r->f +
                                   "; " + inRange(*r, i) + "; ++" + i + ") { " +
                                   writeElement(*vo, r->o + r->data + "[" + i + "]", n) + "} " + vo->cursor + "; })"};
  }
  Iter d;
  QualType delement;
  if (const Expr* s = spanBegin(out)) {
    if (!indexOnly) return fail(n + " into a std::span, with the resulting iterator used (not translated yet)");
    d = Iter{s, "0ul"};
    delement = spanElement(*silverSpanSpec(s->getType().getNonReferenceType()));
  } else {
    auto it = iterOf(out);
    if (!it) return std::unexpected(n + ": " + it.error());
    const auto* dspec = sequenceSpec(it->container->getType());
    if (dspec == nullptr) return fail(n + " into this container (not translated yet)");
    d = *it;
    delement = optionalValue(*dspec);
  }
  if (!ctx_.hasSameType(delement.getCanonicalType().getUnqualifiedType(),
                        elementOf(*r).getCanonicalType().getUnqualifiedType()))
    return fail(n + " into another element type (not translated yet)");
  TRY(dobj, expr(d.container));
  std::string k = std::to_string(loops_);
  std::string dd = "pork_ad" + k, i = "pork_ai" + k;
  const std::string pre = "precondition of '" + n + "': ";
  std::string overlap = dobj == r->o ? "__CPROVER_assert(!(" + r->f + " <= " + dd + " && " + dd + " < " + r->l + "), " +
                                           quoted(pre + "d_first is not in [first, last)") + "); "
                                     : "";
  return Iter{d.container,
              "({ " + rangeHead(*r, n) + "unsigned long " + dd + " = " + d.index + "; __CPROVER_assert(" + dd +
                  " <= " + dobj + ".size && " + r->l + " - " + r->f + " <= " + dobj + ".size - " + dd + ", " +
                  quoted(pre + "the destination holds [first, last)") + "); " + overlap +
                  "for (unsigned long " + i + " = " + r->f + "; " + inRange(*r, i) + " && " + dd + " + (" + i +
                  " - " + r->f + ") < " + dobj + ".size; ++" + i + ") " + dobj + ".data[" + dd + " + (" + i + " - " +
                  r->f + ")] = " + r->o + r->data + "[" + i + "]; " + dd + " + (" + r->l + " - " + r->f + "); })"};
}

// SLV-225: from a range of a sequence (or the whole of a std::span) to a
// position in a sequence, with elements of one type:
//   - copy_backward(first, last, d_last) and move_backward ([alg.copy],
//     [alg.move]): the elements from the back, *(d_last - k) = *(last - k)
//     for k = 1 .. last - first; the destination holds them before d_last,
//     and d_last is not in (first, last]. The result is d_last - (last -
//     first).
//   - swap_ranges(first1, last1, first2) ([alg.swap]): element i of the
//     two ranges exchanged; first2 holds [first1, last1) and the two ranges
//     do not overlap. The result is first2 + (last1 - first1).
std::expected<Translator::Iter, std::string> Translator::sequencePairLoop(const CallExpr& c, const std::string& n,
                                                                       const AlgoRange* given, unsigned out) {
  const bool swap = n == "std::swap_ranges";
  std::expected<AlgoRange, std::string> r = std::unexpected(std::string());
  if (given != nullptr) {
    r = *given;
  } else {
    if (c.getNumArgs() != 3 || policyFirst(c)) return fail(n + " with these arguments (not translated yet)");
    if (const Expr* s = wholeSpan(c.getArg(0), c.getArg(1))) r = spanRange(n, s, swap);
    else r = algoRange(n, c.getArg(0), c.getArg(1), swap);
  }
  if (!r) return std::unexpected(r.error());
  auto it = iterOf(c.getArg(out));
  if (!it) return std::unexpected(n + ": " + it.error());
  const auto* dspec = sequenceSpec(it->container->getType());
  if (dspec == nullptr) return fail(n + " into this container (not translated yet)");
  if (!ctx_.hasSameType(optionalValue(*dspec).getCanonicalType().getUnqualifiedType(),
                        elementOf(*r).getCanonicalType().getUnqualifiedType()))
    return fail(n + " into another element type (not translated yet)");
  TRY(dobj, expr(it->container));
  std::string k = std::to_string(++loops_);
  std::string dd = "pork_bd" + k, i = "pork_bi" + k, t = "pork_bt" + k;
  const std::string pre = "precondition of '" + n + "': ";
  const std::string count = "(" + r->l + " - " + r->f + ")";
  const std::string head = "({ " + rangeHead(*r, n) + "unsigned long " + dd + " = " + it->index + "; ";
  const bool same = dobj == r->o;
  if (swap) {
    std::string code = head + "__CPROVER_assert(" + dd + " <= " + dobj + ".size && " + count + " <= " + dobj +
                       ".size - " + dd + ", " + quoted(pre + "first2 holds [first1, last1)") + "); ";
    if (same)
      code += "__CPROVER_assert(" + dd + " + " + count + " <= " + r->f + " || " + r->l + " <= " + dd + ", " +
              quoted(pre + "the two ranges do not overlap") + "); ";
    const std::string a = r->o + r->data + "[" + i + "]", b = dobj + ".data[" + dd + " + (" + i + " - " + r->f + ")]";
    return Iter{it->container, code + "for (unsigned long " + i + " = " + r->f + "; " + inRange(*r, i) + " && " + dd +
                                   " + (" + i + " - " + r->f + ") < " + dobj + ".size; ++" + i + ") { " + r->et +
                                   " " + t + " = " + a + "; " + a + " = " + b + "; " + b + " = " + t + "; } " + dd +
                                   " + " + count + "; })"};
  }
  std::string code = head + "__CPROVER_assert(" + dd + " <= " + dobj + ".size && " + count + " <= " + dd + ", " +
                     quoted(pre + "the destination holds [first, last) before d_last") + "); ";
  if (same)
    code += "__CPROVER_assert(!(" + r->f + " < " + dd + " && " + dd + " <= " + r->l + "), " +
            quoted(pre + "d_last is not in (first, last]") + "); ";
  // From the back: the index i runs from last - 1 down to first.
  return Iter{it->container, code + "for (unsigned long " + i + " = " + r->l + "; " + i + " > " + r->f + " && " + i +
                                 " - 1 < " + sizeOf(*r) + rangeLimit(*r, i + " - 1") + " && " + dd + " - (" + r->l + " - " +
                                 i + ") >= 1 && " + dd + " - (" + r->l + " - " + i + ") - 1 < " + dobj +
                                 ".size; --" + i + ") " + dobj + ".data[" + dd + " - (" + r->l + " - " + i +
                                 ") - 1] = " + r->o + r->data + "[" + i + " - 1]; " + dd + " - " + count + "; })"};
}

// SLV-229: std::ranges::copy_if(r, out, pred) and copy_backward(r, out), and
// their forms with two iterators in place of r, as std::copy_if's and
// std::copy_backward's translations (SLV-225) over [ranges::begin(r),
// ranges::end(r)) or [first, last); the default projection only. As
// statements: their result ({in, out}) is not translated yet.
std::optional<std::expected<Translator::Iter, std::string>> Translator::rangesCopy(const CallExpr& c,
                                                                                   bool indexOnly) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(c.getDirectCallee());
  if (oc == nullptr || md == nullptr || oc->getOperator() != OO_Call) return std::nullopt;
  const std::string p = md->getParent()->getQualifiedNameAsString();
  if (p != "std::ranges::__copy_if_fn" && p != "std::ranges::__copy_backward_fn") return std::nullopt;
  const bool filter = p == "std::ranges::__copy_if_fn";
  const std::string n = filter ? "std::ranges::copy_if" : "std::ranges::copy_backward";
  if (!indexOnly || !discarded(c)) return fail(n + " whose result is used (not translated yet)");
  if (c.getNumArgs() < 3) return fail(n + " with these arguments (not translated yet)");
  QualType t1 = c.getArg(1)->getType().getCanonicalType().getNonReferenceType();
  const bool pair = c.getNumArgs() >= 4 && (iterSpec(t1) != nullptr || spanIterator(t1)) &&
                    ctx_.hasSameUnqualifiedType(t1, c.getArg(2)->getType().getNonReferenceType());
  const unsigned out = pair ? 3u : 2u, need = out + (filter ? 2u : 1u);
  if (c.getNumArgs() < need) return fail(n + " with these arguments (not translated yet)");
  for (unsigned a = need; a < c.getNumArgs(); ++a)
    if (!isa<CXXDefaultArgExpr>(c.getArg(a))) return fail(n + " with a projection (not translated yet)");
  std::expected<AlgoRange, std::string> r = std::unexpected(std::string());
  if (!pair) r = wholeRange(n, c.getArg(1));
  else if (const Expr* s = wholeSpan(c.getArg(1), c.getArg(2))) r = spanRange(n, s, false);
  else r = algoRange(n, c.getArg(1), c.getArg(2), filter);
  if (!r) return std::unexpected(r.error());
  return filter ? filteredCopy(c, n, indexOnly, &*r, out) : sequencePairLoop(c, n, &*r, out);
}

// SLV-231: std::ranges::swap_ranges(r1, r2) and swap_ranges(first1, last1,
// first2, last2) ([alg.swap]) exchange the first M elements of the two
// ranges, M the length of the shorter one; the ranges shall not overlap.
// Each range is all of a vector, deque or std::span, or two iterators;
// arithmetic or enumeration elements of one type. As a statement: the
// result ({in1, in2}) is not translated yet.
std::optional<Text> Translator::rangesSwap(const CallExpr& c) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(c.getDirectCallee());
  if (oc == nullptr || md == nullptr || oc->getOperator() != OO_Call ||
      md->getParent()->getQualifiedNameAsString() != "std::ranges::__swap_ranges_fn")
    return std::nullopt;
  const std::string n = "std::ranges::swap_ranges";
  if (!resultUnused(c)) return Text(fail(n + " whose result is used (not translated yet)"));
  if (c.getNumArgs() != 3 && c.getNumArgs() != 5) return Text(fail(n + " with these arguments (not translated yet)"));
  auto rangeAt = [&](unsigned i, bool pair) -> std::expected<AlgoRange, std::string> {
    if (!pair) return wholeRange(n, c.getArg(i));
    if (const Expr* s = wholeSpan(c.getArg(i), c.getArg(i + 1))) return spanRange(n, s, true);
    return algoRange(n, c.getArg(i), c.getArg(i + 1), true);
  };
  const bool pair = c.getNumArgs() == 5;
  auto x = rangeAt(1, pair);
  if (!x) return Text(std::unexpected(x.error()));
  auto y = rangeAt(pair ? 3 : 2, pair);
  if (!y) return Text(std::unexpected(y.error()));
  const AlgoRange& a = *x;
  const AlgoRange& b = *y;
  QualType et = elementOf(a).getCanonicalType().getUnqualifiedType();
  if (!ctx_.hasSameType(et, elementOf(b).getCanonicalType().getUnqualifiedType()))
    return Text(fail(n + " of two element types (not translated yet)"));
  if (!et->isIntegralOrEnumerationType() && !et->isRealFloatingType())
    return Text(fail(n + " with a non-scalar element type (not translated yet)"));
  std::string k = std::to_string(++loops_);
  std::string m = "pork_sm" + k, i = "pork_si" + k, t = "pork_st" + k;
  std::string code = "({ " + rangeHead(a, n) + rangeHead(b, n) + "unsigned long " + m + " = " + a.l + " - " + a.f +
                     " < " + b.l + " - " + b.f + " ? " + a.l + " - " + a.f + " : " + b.l + " - " + b.f + "; ";
  if (a.o == b.o)
    code += "__CPROVER_assert(" + a.f + " + " + m + " <= " + b.f + " || " + b.f + " + " + m + " <= " + a.f + ", " +
            quoted("precondition of '" + n + "': the two ranges do not overlap") + "); ";
  const std::string p = a.o + a.data + "[" + a.f + " + " + i + "]", q = b.o + b.data + "[" + b.f + " + " + i + "]";
  return Text(code + "for (unsigned long " + i + " = 0; " + i + " < " + m + " && " + a.f + " + " + i + " < " +
              sizeOf(a) + " && " + b.f + " + " + i + " < " + sizeOf(b) + rangeLimit(a, i) + "; ++" + i + ") { " +
              a.et + " " + t + " = " + p + "; " + p + " = " + q + "; " + q + " = " + t + "; } })");
}

// SLV-95: std::copy(a.begin(), a.end(), d_first) with a a whole std::array:
// its N elements go to d_first + i, and the result is d_first + N.
// a is another object than the destination (Stone), so there is no
// overlap to check; the destination must hold N elements from d_first.
std::expected<Translator::Iter, std::string> Translator::copyFromArray(const Expr& a, const Expr* dFirst,
                                                                     const std::string& n) {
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
                  quoted("precondition of '" + n + "': the destination holds [first, last)") + "); for (unsigned long " +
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
//
// SLV-157: with an execution policy first (STN-204), Stone has shown that no
// call writes what another call reads or writes: every order of the calls,
// and every interleaving, gives what the order of the elements gives, so
// the call is translated as the one without the policy. A capture by
// reference is then only read (STN-204 (b)), in any order.
// With position, the call is the value of a position in a std::array
// (arrayPosition): its result, d_first + (last - first), is used.
// SLV-112: vd is a local scalar variable, not a reference (so no element of
// a range), and body only reads it (onlyRead).
bool Translator::readOnlyCapture(const VarDecl& vd, const Stmt* body) {
  QualType t = vd.getType().getCanonicalType();
  if (!vd.hasLocalStorage() || t->isReferenceType() || (!t->isIntegralOrEnumerationType() && !t->isRealFloatingType()))
    return false;
  return body != nullptr && onlyRead(vd, body);
}

// The call operator of a function object of type t (SLV-112): nullopt when
// t is no class of the program, an error when it is one that is not
// translated.
// `templates` (SLV-203): one call operator that is a template is taken
// too, as its templated declaration; the caller picks the instance.
std::optional<std::expected<const CXXMethodDecl*, std::string>> Translator::functionObjectOperator(QualType t,
                                                                                                 const std::string& n,
                                                                                                 bool templates) {
  using Result = std::expected<const CXXMethodDecl*, std::string>;
  const CXXRecordDecl* rd = t.getCanonicalType().getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || rd->isLambda() || !rd->hasDefinition() || pork::library::systemDeclaration(*rd))
    return std::nullopt;
  const std::string what = n + " with the function object " + recordName(*rd);
  const CXXMethodDecl* op = nullptr;
  for (const Decl* d : rd->decls()) {
    const auto* ft = dyn_cast<FunctionTemplateDecl>(d);
    const auto* md = ft != nullptr ? dyn_cast<CXXMethodDecl>(ft->getTemplatedDecl()) : dyn_cast<CXXMethodDecl>(d);
    if (md == nullptr || md->getOverloadedOperator() != OO_Call) continue;
    if ((ft != nullptr && !templates) || op != nullptr)
      return Result(fail(what + ", whose call operator is overloaded or a template (not translated yet)"));
    op = md;
  }
  if (op == nullptr || rd->getNumBases() != 0)
    return Result(fail(what + " (not translated yet)"));
  if (!op->isConst() || !objectMember(*op) || !op->isDefined())
    return Result(fail(what + ", whose call operator is not a const member function (the order of the calls is not fixed)"));
  for (const FieldDecl* f : rd->fields()) {
    QualType ft = f->getType().getCanonicalType();
    if (f->isMutable() || ft->isReferenceType() || ft->isPointerType() ||
        (!ft->isIntegralOrEnumerationType() && !ft->isRealFloatingType()))
      return Result(fail(what + ", which has a field that is not a scalar value (not translated yet)"));
  }
  if (userMove(ctx_.getCanonicalTagType(rd)))
    return Result(fail(what + ", which runs a user-provided copy constructor (not translated yet)"));
  return Result(op);
}

std::optional<std::expected<Translator::Iter, std::string>> Translator::transformLoop(const CallExpr& c, bool position) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXOperatorCallExpr>(c)) return std::nullopt;
  const std::string n = fd->getQualifiedNameAsString();
  // SLV-112: std::partial_sum(first, last, d_first) shares the ranges, the
  // destination and the result of std::transform; only the loop differs.
  // SLV-175: std::inclusive_scan(first, last, d_first) and
  // std::exclusive_scan(first, last, d_first, init) too, with std::plus.
  const bool inclusive = n == "std::inclusive_scan", exclusive = n == "std::exclusive_scan";
  const bool adjacent = n == "std::adjacent_difference";
  const bool partial = n == "std::partial_sum" || inclusive || exclusive || adjacent;
  if (n != "std::transform" && !partial) return std::nullopt;
  const unsigned a0 = policyFirst(c) ? 1 : 0;
  if (partial && (a0 != 0 || c.getNumArgs() < (exclusive ? 4u : 3u) ||
                  c.getNumArgs() > (inclusive || exclusive ? 5u : 4u)))
    return fail(n + " with these arguments (not translated yet)");
  // The binary form (first1, last1, first2, d_first, op) has one argument
  // more: the second input, read as far as the first range reaches.
  if (!partial && c.getNumArgs() != a0 + 4 && c.getNumArgs() != a0 + 5)
    return fail(n + " with these arguments (not translated yet)");
  const bool binary = !partial && c.getNumArgs() == a0 + 5;
  const unsigned ad = a0 + (binary ? 3 : 2);  // d_first
  // The input: positions in a std::array (STN-191, as for std::for_each,
  // std::fill and std::sort), else a std::vector or std::string. The
  // destination: the same kind of container.
  AlgoRange r;
  const Expr* dcont = nullptr;
  std::string dobj, ddata = ".data", dsize, dindex;
  QualType dt;
  // SLV-230: std::back_inserter(v) as d_first appends one element per
  // input element to a std::vector (the result is not used).
  std::optional<VectorOutput> append;
  if (auto pr = positionRange(n, c.getArg(a0), c.getArg(a0 + 1), true)) {
    if (!*pr) return std::unexpected(pr->error());
    r = **pr;
    // The result is a position in the destination array: a statement of its
    // own, or a position (arrayPosition).
    if (!position && !resultUnused(c))
      return fail(n + " over an array whose result is used (not translated yet)");
    // For scans Stone also checks a fixed-size C array destination.
    const Expr* d = c.getArg(ad);
    if (auto ap = arrayPosition(d)) {
      if (!*ap) return std::unexpected(ap->error());
      TRY(o, expr((*ap)->array));
      dobj = o;
      dindex = "(unsigned long)(" + (*ap)->index + ")";
      dsize = std::to_string((*ap)->n) + "ul";
      dt = ownedArray((*ap)->array->getType())->getElementType();
    } else if (auto pos = array_positions::position(d, ctx_); partial && pos && pos->length && pos->array &&
               pos->array->getType()->isArrayType() && stablePath(pos->array)) {
      TRY(o, expr(pos->array));
      dobj = o;
      dindex = std::to_string(pos->at) + "ul";
      dsize = std::to_string(*pos->length) + "ul";
      dt = pos->element;
    } else {
      return fail(n + " from an array into this container (not translated yet)");
    }
    ddata = ".v";
  } else if (partial && wholeSpan(c.getArg(0), c.getArg(1))) {
    const Expr* dest = spanBegin(c.getArg(ad));
    if (!dest || !resultUnused(c)) return fail(n + " with this span destination");
    auto src = spanRange(n, wholeSpan(c.getArg(0), c.getArg(1)), true);
    if (!src) return std::unexpected(src.error());
    r = *src;
    TRY(o, expr(dest));
    dobj = o;
    dsize = o + ".size";
    dindex = "0ul";
    dt = spanElement(*silverSpanSpec(dest->getType().getNonReferenceType()));
  } else {
    auto ar = algoRange(n, c.getArg(a0), c.getArg(a0 + 1), true);
    if (!ar) return std::unexpected(ar.error());
    r = *ar;
    const auto* bi = dyn_cast<CallExpr>(c.getArg(ad)->IgnoreImplicit()->IgnoreParens());
    if (bi != nullptr && bi->getDirectCallee() != nullptr &&
        bi->getDirectCallee()->getQualifiedNameAsString() == "std::back_inserter") {
      if (partial) return fail(n + " into std::back_inserter (not translated yet)");
      const auto* vspec = vectorSpec(bi->getNumArgs() == 1
                                         ? bi->getArg(0)->getType().getNonReferenceType()->getAsCXXRecordDecl()
                                         : nullptr);
      if (vspec == nullptr) return fail(n + " into std::back_inserter of another container than std::vector");
      dt = optionalValue(*vspec);
      auto out = vectorOutput(c, n, ad, dt.getCanonicalType(), true);
      if (!out) return std::unexpected(out.error());
      if (out->object == r.o) return fail(n + " appending to its input (not translated yet)");
      append = *out;
      dcont = out->container;
      dobj = out->object;
    } else {
      auto d = iterOf(c.getArg(ad));
      if (!d) return std::unexpected(n + ": " + d.error());
      const auto* dspec = sequenceSpec(d->container->getType());
      if (dspec == nullptr) return fail(n + " into this container (not translated yet)");
      TRY(o, expr(d->container));
      dobj = o;
      dcont = d->container;
      dindex = d->index;
      dsize = dobj + ".size";
      dt = optionalValue(*dspec);
    }
  }
  dt = dt.getCanonicalType().getUnqualifiedType();
  if (!dt->isIntegralOrEnumerationType() && !dt->isRealFloatingType())
    return fail(n + " into a non-scalar element type (not translated yet)");
  // [partial.sum]: an empty range writes nothing; otherwise acc = *first,
  // *d_first = acc, and for each next element acc = acc + *i (in the type
  // of the elements, acc's type) and the next destination element = acc.
  // d_first may be first itself; otherwise in the same container the
  // ranges do not overlap.
  if (partial) {
    QualType at = elementOf(r).getCanonicalType().getUnqualifiedType();
    if (!at->isIntegralOrEnumerationType() && !at->isRealFloatingType())
      return fail(n + " over non-scalar elements (not translated yet)");
    std::string k = std::to_string(loops_);
    std::string dd = "pork_ad" + k, i = "pork_ai" + k, acc = "pork_acc" + k;
    const std::string room = "__CPROVER_assert(" + dd + " <= " + dsize + " && " + r.l + " - " + r.f + " <= " + dsize +
                             " - " + dd + ", " + quoted("precondition of '" + n + "': the destination holds [first, last)") +
                             "); ";
    const std::string overlapCheck =
        dobj == r.o ? "__CPROVER_assert(" + dd + " == " + r.f + " || " + dd + " + (" + r.l + " - " + r.f + ") <= " + r.f +
                          " || " + r.l + " <= " + dd + ", " +
                          quoted("precondition of '" + n + "': d_first is first or the ranges do not overlap") + "); "
                    : "";
    const std::string at_dest = dobj + ddata + "[" + dd + " + (" + i + " - " + r.f + ")]";
    if (adjacent) {
      // Save the original element before the write, including in place.
      if (dt != at || !at->isIntegerType() || at->isBooleanType() || ctx_.getTypeSize(at) < ctx_.getTypeSize(ctx_.IntTy))
        return fail(n + " with these operand types");
      TRY(ct, cType(at));
      std::string prev = acc + "_prev", cur = acc + "_cur";
      std::string step = acc + " = " + acc + " - " + prev + "; ";
      if (c.getNumArgs() == 4) {
        TRY(apply, accumulateStep(n, c.getArg(3), at, at, acc, prev));
        step = apply;
      }
      return Iter{dcont, "({ " + rangeHead(r, n) + "unsigned long " + dd + " = " + dindex + "; " + room +
                         overlapCheck + ct + " " + prev + "; for (unsigned long " + i + " = " + r.f + "; " +
                         inRange(r, i) + " && " + dd + " + (" + i + " - " + r.f + ") < " + dsize + "; ++" + i +
                         ") { " + ct + " " + cur + " = " + r.o + r.data + "[" + i + "], " + acc + " = " + cur +
                         "; if (" + i + " != " + r.f + ") { " + step + " } " + at_dest + " = " + acc + "; " +
                         prev + " = " + cur + "; } " + dd + " + (" + r.l + " - " + r.f + "); })"};
    }
    if (c.getNumArgs() > (exclusive ? 4u : 3u)) {
      const Expr* op = c.getArg(exclusive ? 4 : 3);
      if (dt != at || !at->isIntegerType() || at->isBooleanType() || ctx_.getTypeSize(at) < ctx_.getTypeSize(ctx_.IntTy))
        return fail(n + " with these operand types");
      TRY(ct, cType(at));
      const bool seeded = exclusive || (inclusive && c.getNumArgs() == 5);
      const std::string src = r.o + r.data + "[" + i + "]";
      std::string code = "({ " + rangeHead(r, n) + "unsigned long " + dd + " = " + dindex + "; " + room + overlapCheck;
      std::string loop = "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) +
                         " && " + dd + " + (" + i + " - " + r.f + ") < " + dsize + "; ++" + i + ") { ";
      if (!inclusive && !exclusive) {
        TRY(step, accumulateStep(n, op, at, at, acc, src));
        code += ct + " " + acc + "; " + loop + "if (" + i + " == " + r.f + ") " + acc + " = " + src +
                "; else { " + step + " } " + at_dest + " = " + acc + "; } ";
      } else {
        // A scan preserves the order of its terms. Collapsing any
        // adjacent pair repeatedly gives exactly all parenthesizations.
        std::string terms = acc + "_terms", work = acc + "_work", len = acc + "_n", m = acc + "_m";
        std::string h = acc + "_h", j = acc + "_j", cur = acc + "_cur";
        std::string cap = "(" + (r.size.empty() ? bound() : r.size) + " + 1)";
        code += ct + " " + terms + "[" + cap + "], " + work + "[" + cap + "]; unsigned long " + len + " = 0; ";
        if (seeded) {
          const Expr* init = c.getArg(exclusive ? 3 : 4);
          if (!ctx_.hasSameUnqualifiedType(init->getType(), at)) return fail(n + " with a converting init");
          TRY(v, expr(init));
          code += terms + "[" + len + "++] = " + v + "; ";
        }
        code += loop + ct + " " + cur + " = " + src + "; ";
        const std::string add = terms + "[" + len + "++] = " + cur + "; ";
        if (inclusive) code += add;
        TRY(step, accumulateStep(n, op, at, at, work + "[" + j + "]", work + "[" + j + " + 1]"));
        code += "unsigned long " + m + " = " + len + "; for (unsigned long " + h + " = 0; " + h + " < " + m +
                "; ++" + h + ") " + work + "[" + h + "] = " + terms + "[" + h + "]; while (" + m +
                " > 1) { unsigned long " + j + " = " + nondet("unsigned long") + " % (" + m + " - 1); " + step +
                " --" + m + "; for (unsigned long " + h + " = " + j + " + 1; " + h + " < " + m + "; ++" + h +
                ") " + work + "[" + h + "] = " + work + "[" + h + " + 1]; } " + at_dest + " = " + work + "[0]; ";
        if (exclusive) code += add;
        code += "} ";
      }
      return Iter{dcont, code + dd + " + (" + r.l + " - " + r.f + "); })"};
    }
    if (inclusive || exclusive) {
      // SLV-175: GENERALIZED_NONCOMMUTATIVE_SUM ([numerics.defns]) lets the
      // terms of each output be grouped in any way, in their order: every
      // sum it may compute is a sum of consecutive terms. Integers of int's
      // rank or above, whose + has no promotion. For a signed type each
      // such sum, P[k] - P[j] with P the prefix sums from P[0] = 0, is
      // checked to fit: P[k] fits, and so do P[k] - min and P[k] - max over
      // the earlier prefixes. The value is then the one of adding from the
      // left. exclusive_scan: init, of the elements' type, is the first term,
      // and the last element is in no output.
      if (!at->isIntegerType() || at->isBooleanType() || at->isAnyCharacterType() || at->isEnumeralType() ||
          ctx_.getTypeSize(at) < ctx_.getTypeSize(ctx_.IntTy))
        return fail(n + " over elements that are not integers of at least the rank of int (not translated yet)");
      if (dt != at) return fail(n + " into elements of another type (not translated yet)");
      std::string init;
      if (exclusive) {
        if (fd->getParamDecl(3)->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType() != at)
          return fail(n + " with an init of another type than the elements (not translated yet)");
        TRY(iv, expr(c.getArg(3)));
        init = iv;
      }
      const bool sign = at->isSignedIntegerType();
      TRY(act, cType(at));
      const unsigned width = static_cast<unsigned>(ctx_.getTypeSize(at));
      const std::string suffix =
          width > ctx_.getTypeSize(ctx_.IntTy) ? (at->isSpecificBuiltinType(BuiltinType::LongLong) ? "LL" : "L") : "";
      const std::string max =
          "((" + act + ")" + llvm::toString(llvm::APInt::getSignedMaxValue(width), 10, true) + suffix + ")";
      const std::string min = "(-" + max + " - 1)";
      const std::string msg = quoted("arithmetic overflow in '" + n +
                                     "': a grouping of the terms the standard allows ([numerics.defns]) overflows");
      std::string lo = "pork_ap" + k, hi = "pork_ag" + k, v = "pork_av" + k;
      // acc = acc + x, with the sums of consecutive terms that end at x
      auto term = [&](const std::string& x) {
        if (!sign) return acc + " = " + acc + " + " + x + "; ";
        std::string fits = "(" + x + " > 0 ? " + acc + " <= " + max + " - " + x + " : " + acc + " >= " + min + " - " + x + ")";
        return "__CPROVER_assert(" + fits + ", " + msg + "); " + acc + " = " + fits + " ? " + acc + " + " + x + " : " + acc +
               "; __CPROVER_assert((" + lo + " >= 0 || " + acc + " <= " + max + " + " + lo + ") && (" + hi + " <= 0 || " +
               acc + " >= " + min + " + " + hi + "), " + msg + "); if (" + acc + " < " + lo + ") " + lo + " = " + acc +
               "; if (" + acc + " > " + hi + ") " + hi + " = " + acc + "; ";
      };
      std::string head = "({ " + rangeHead(r, n) + "unsigned long " + dd + " = " + dindex + "; " + room + overlapCheck +
                         act + " " + acc + " = 0; " + act + " " + lo + " = 0; " + act + " " + hi + " = 0; " +
                         (exclusive ? term(init) : std::string()) + "for (unsigned long " + i + " = " + r.f + "; " +
                         inRange(r, i) + " && " + dd + " + (" + i + " - " + r.f + ") < " + dsize + "; ++" + i + ") { " +
                         act + " " + v + " = " + r.o + r.data + "[" + i + "]; ";
      std::string body = inclusive ? term(v) + at_dest + " = " + acc + "; "
                                   : at_dest + " = " + acc + "; if (" + i + " + 1 < " + r.l + ") { " + term(v) + "} ";
      return Iter{dcont, head + body + "} " + dd + " + (" + r.l + " - " + r.f + "); })"};
    }
    QualType st = arithmeticCommon(at, at);
    TRY(act, cType(at));
    TRY(sct, cType(st));
    // acc = acc + *i is converted back as in std::accumulate (SLV-95, op=).
    TRY(sum, convertedValue(st, at, "((" + sct + ")" + acc + " + (" + sct + ")" + r.o + r.data + "[" + i + "])",
                            nullptr, true));
    TRY(store, convertedValue(at, dt, acc));
    std::string overlap = dobj == r.o ? "__CPROVER_assert(" + dd + " == " + r.f + " || " + dd + " + (" + r.l + " - " +
                                            r.f + ") <= " + r.f + " || " + r.l + " <= " + dd + ", " +
                                            quoted("precondition of 'std::partial_sum': d_first is first or the "
                                                   "ranges do not overlap") + "); "
                                      : "";
    std::string at_d = dobj + ddata + "[" + dd + " + (" + i + " - " + r.f + ")]";
    return Iter{dcont,
                "({ " + rangeHead(r, n) + "unsigned long " + dd + " = " + dindex + "; __CPROVER_assert(" + dd +
                    " <= " + dsize + " && " + r.l + " - " + r.f + " <= " + dsize + " - " + dd + ", " +
                    quoted("precondition of 'std::partial_sum': the destination holds [first, last)") + "); " +
                    overlap + act + " " + acc + "; for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) +
                    " && " + dd + " + (" + i + " - " + r.f + ") < " + dsize + "; ++" + i + ") { " + acc + " = " + i +
                    " == " + r.f + " ? " + r.o + r.data + "[" + i + "] : " + sum + "; " + at_d + " = " + store +
                    "; } " + dd + " + (" + r.l + " - " + r.f + "); })"};
  }
  // The second input of the binary form: a position in a std::array or an
  // iterator of a sequence, like the destination.
  std::string sobj, sdata, ssize, sindex;
  QualType st;
  if (binary) {
    const Expr* s2 = c.getArg(a0 + 2);
    if (auto ap = arrayPosition(s2)) {
      if (!*ap) return std::unexpected(ap->error());
      TRY(o, expr((*ap)->array));
      sobj = o;
      sdata = ".v";
      sindex = "(unsigned long)(" + (*ap)->index + ")";
      ssize = std::to_string((*ap)->n) + "ul";
      st = ownedArray((*ap)->array->getType())->getElementType();
    } else {
      auto it = iterOf(s2);
      if (!it) return std::unexpected(n + ": " + it.error());
      const auto* sspec = sequenceSpec(it->container->getType());
      if (sspec == nullptr) return fail(n + " with a second input in this container (not translated yet)");
      TRY(o, expr(it->container));
      sobj = o;
      sdata = ".data";
      sindex = it->index;
      ssize = sobj + ".size";
      st = optionalValue(*sspec);
    }
    st = st.getCanonicalType().getUnqualifiedType();
    if (!st->isIntegralOrEnumerationType() && !st->isRealFloatingType())
      return fail(n + " with a non-scalar second input (not translated yet)");
  }
  const Expr* p = c.getArg(a0 + (binary ? 4 : 3));
  for (;;) {
    p = p->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(p)) p = m->getSubExpr();
    else if (const auto* ce = dyn_cast<CXXConstructExpr>(p); ce != nullptr && ce->getNumArgs() == 1) p = ce->getArg(0);
    else break;
  }
  std::string k = std::to_string(loops_);
  std::string dd = "pork_ad" + k, i = "pork_ai" + k, t = "pork_at" + k, s2 = "pork_as" + k;
  std::string elem = r.o + r.data + "[" + i + "]";
  std::string call, second, secondGuard, fhead;
  QualType rt;
  // SLV-172: the name of a function or a local function pointer (SLV-160):
  // a call of the target it names, with the element as the argument.
  if (auto sf = stdFunctionElementCall(c.getArg(a0 + 3), elem, elementOf(r), false, c.getBeginLoc(), &rt)) {
    if (binary) return fail(n + " with two input sequences and a std::function (not translated yet)");
    if (!*sf) return std::unexpected(sf->error());  // SLV-174
    if (!rt->isIntegralOrEnumerationType() && !rt->isRealFloatingType())
      return fail(n + " with a std::function that returns a non-scalar (not translated yet)");
    call = **sf;
  } else if (auto fc = functionCallable(c.getArg(a0 + 3))) {
    if (binary) return fail(n + " with two input sequences and a function (not translated yet)");
    const FunctionDecl& f0 = *fc->targets.front();
    if (f0.getNumParams() != 1 || f0.getParamDecl(0)->getType()->isReferenceType())
      return fail(n + " with a function whose parameter is not a value (not translated yet)");
    rt = f0.getReturnType().getCanonicalType().getUnqualifiedType();
    if (!rt->isIntegralOrEnumerationType() && !rt->isRealFloatingType())
      return fail(n + " with a function that returns a non-scalar (not translated yet)");
    TRY(x, targetsCall(fc->targets, fc->sel, elem, c.getBeginLoc()));
    call = x;
  } else {
  const LambdaExpr* le = dyn_cast<LambdaExpr>(p);
  const VarDecl* var = nullptr;
  // A function object of the program: a class with one call operator, a
  // const member function that is not a template, and only scalar fields
  // that are not mutable, so that a call changes nothing and the copy
  // std::transform makes has the object's values ([alg.transform] takes op
  // by value).
  const CXXMethodDecl* fop = nullptr;
  if (le == nullptr && !isa<DeclRefExpr>(p->IgnoreParenImpCasts())) {
    if (auto f = functionObjectOperator(p->getType()); f && !*f) return std::unexpected(f->error());
    else if (f) fop = **f;
  }
  if (le == nullptr && fop == nullptr) {
    const auto* dr = dyn_cast<DeclRefExpr>(p->IgnoreParenImpCasts());
    var = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (var != nullptr && lambdaVars_.contains(var)) {
      le = lambdaVars_.at(var);
    } else if (auto f = functionObjectOperator(p->getType()); f && !*f) {
      return std::unexpected(f->error());
    } else if (f) {
      fop = **f;
      var = nullptr;
    } else {
      return fail(n + " without a lambda or function object");
    }
  }
  if (le != nullptr)
    for (const LambdaCapture& cap : le->captures())
      if (cap.capturesThis())
        return fail(n + " with a lambda that captures by reference (the order of the calls is not fixed)");
  QualType et = elementOf(r);
  const CXXMethodDecl* op = fop != nullptr ? fop : callOperatorFor(*le, et);
  if (binary && le != nullptr && op != nullptr && le->getCallOperator()->getDescribedFunctionTemplate() != nullptr) {
    // A generic lambda: the instance for both element types.
    op = nullptr;
    for (const FunctionDecl* sp : le->getCallOperator()->getDescribedFunctionTemplate()->specializations()) {
      auto same = [&](unsigned k, QualType t) {
        return sp->getASTContext().hasSameUnqualifiedType(
            sp->getParamDecl(k)->getType().getNonReferenceType().getUnqualifiedType(), t);
      };
      if (sp->getNumParams() == 2 && same(0, et) && same(1, st)) op = cast<CXXMethodDecl>(sp);
    }
  }
  if (op == nullptr || op->getNumParams() != (binary ? 2u : 1u))
    return fail("no lambda call operator for " + et.getAsString());
  if (mutableCallOperator(*op)) return fail(n + " with a mutable lambda (the order of the calls is not fixed)");
  // Without a policy, a capture by reference is read only: a local scalar
  // variable (not a reference, so no element of a range) that the body only
  // reads. The order of the calls then changes nothing. With a policy,
  // Stone has checked that no call writes it (STN-204).
  if (le != nullptr && a0 == 0)
    for (const LambdaCapture& cap : le->captures())
      if (cap.capturesVariable() && cap.getCaptureKind() == LCK_ByRef &&
          !readOnlyCapture(*cast<VarDecl>(cap.getCapturedVar()), op->getBody()))
        return fail(n + " with a lambda that captures by reference (the order of the calls is not fixed)");
  // The function object: its value once, as the copy op is.
  std::string fobj;
  if (fop != nullptr) {
    TRY(ft, cType(p->getType().getCanonicalType().getUnqualifiedType()));
    TRY(fv, expr(p));
    fobj = "pork_tfo" + std::to_string(loops_);
    fhead = ft + " " + fobj + " = " + fv + "; ";
  }
  rt = op->getReturnType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
  if (!rt->isIntegralOrEnumerationType() && !rt->isRealFloatingType())
    return fail(n + " with a lambda that returns a non-scalar (not translated yet)");
  std::vector<std::string> args{viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + elem : elem};
  // The binary form: first2 holds last1 - first1 elements, and d_first is
  // first2 or does not overlap it ([alg.transform] p8: "result may be equal
  // to first1 or first2").
  if (binary) {
    std::string e2 = sobj + sdata + "[" + s2 + " + (" + i + " - " + r.f + ")]";
    args.push_back(viaPointer(op->getParamDecl(1)->getType(), op) ? "&" + e2 : e2);
    second = "unsigned long " + s2 + " = " + sindex + "; __CPROVER_assert(" + s2 + " <= " + ssize + " && " + r.l +
             " - " + r.f + " <= " + ssize + " - " + s2 + ", " +
             quoted("precondition of 'std::transform': [first2, first2 + (last1 - first1)) is a valid range") +
             "); ";
    if (append && append->object == sobj) return fail(n + " appending to its second input (not translated yet)");
    if (!append && dobj == sobj)
      second += "__CPROVER_assert(" + dd + " == " + s2 + " || " + dd + " + (" + r.l + " - " + r.f + ") <= " + s2 +
                " || " + s2 + " + (" + r.l + " - " + r.f + ") <= " + dd + ", " +
                quoted("precondition of 'std::transform': d_first is first2 or the ranges do not overlap") + "); ";
    secondGuard = " && " + s2 + " + (" + i + " - " + r.f + ") < " + ssize;
  }
  if (fop != nullptr) {
    call = cFunctionName(*op) + "(" + (constSelfPointer(*op) ? "&" + fobj : fobj);
    for (const std::string& a : args) call += ", " + a;
    call += ")";
  } else {
    TRY(lc, lambdaCall(*op, *le, var, args));
    call = lc;
  }
  }
  TRY(rct, cType(rt));
  TRY(conv, convertedValue(rt, dt, t));
  if (append)  // SLV-230: one push_back per element, up to the model's bound
    return Iter{dcont, "({ " + fhead + rangeHead(r, n) + append->setup + second + "for (unsigned long " + i + " = " +
                           r.f + "; " + inRange(r, i) + secondGuard + "; ++" + i + ") { " + rct + " " + t + " = " +
                           call + "; " + writeElement(*append, conv, n) + "} " + append->cursor + "; })"};
  std::string overlap = dobj == r.o ? "__CPROVER_assert(" + dd + " == " + r.f + " || " + dd + " + (" + r.l +
                                          " - " + r.f + ") <= " + r.f + " || " + r.l + " <= " + dd + ", " +
                                          quoted("precondition of 'std::transform': d_first is first or the "
                                                 "ranges do not overlap") + "); "
                                    : "";
  return Iter{dcont,
              "({ " + fhead + rangeHead(r, n) + "unsigned long " + dd + " = " + dindex + "; __CPROVER_assert(" + dd +
                  " <= " + dsize + " && " + r.l + " - " + r.f + " <= " + dsize + " - " + dd + ", " +
                  quoted("precondition of 'std::transform': the destination holds [first, last)") + "); " +
                  overlap + second + "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) + " && " + dd +
                  " + (" + i + " - " + r.f + ") < " + dsize + secondGuard + "; ++" + i + ") { " + rct + " " + t + " = " + call + "; " +
                  dobj + ddata + "[" + dd + " + (" + i + " - " + r.f + ")] = " + conv + "; } " + dd + " + (" + r.l +
                  " - " + r.f + "); })"};
}

// SLV-157: the first argument is an execution policy (std::execution::par).
bool Translator::policyFirst(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || fd->getNumParams() == 0) return false;
  const CXXRecordDecl* rd = fd->getParamDecl(0)->getType().getNonReferenceType()->getAsCXXRecordDecl();
  return rd != nullptr && rd->getQualifiedNameAsString().find("execution::") != std::string::npos &&
         rd->getName().ends_with("_policy");
}

bool Translator::prefixSum(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || policyFirst(c)) return false;
  std::string n = fd->getQualifiedNameAsString();
  const unsigned size = c.getNumArgs();
  return ((n == "std::partial_sum" || n == "std::adjacent_difference") && (size == 3 || size == 4)) ||
         (n == "std::inclusive_scan" && size >= 3 && size <= 5) ||
         (n == "std::exclusive_scan" && (size == 4 || size == 5));
}

// The value of e is not used: a statement of its own, or cast to void.
bool Translator::resultUnused(const Expr& e) {
  DynTypedNode node = DynTypedNode::create(static_cast<const Stmt&>(e));
  for (;;) {
    DynTypedNodeList ps = ctx_.getParents(node);
    if (ps.size() != 1) return false;
    if (ps[0].get<CompoundStmt>() != nullptr) return true;
    const auto* p = ps[0].get<Expr>();
    if (p == nullptr) return false;
    if (const auto* ce = dyn_cast<CastExpr>(p); ce != nullptr && ce->getType()->isVoidType()) return true;
    if (!isa<ExprWithCleanups, CXXBindTemporaryExpr, MaterializeTemporaryExpr, ImplicitCastExpr, ParenExpr>(p))
      return false;
    node = ps[0];
  }
}

// SLV-217, [alg.generate]. Keep the generator invocation inside the
// checked loop, including any checks in the generator and its conversion.
std::optional<Text> Translator::generateCall(const CallExpr& c) {
  const auto* fd = c.getDirectCallee();
  if (!fd || !library::systemDeclaration(*fd)) return std::nullopt;
  std::string n = trustName(*fd);
  const bool ranges = n == "std::ranges::generate" || n == "std::ranges::generate_n";
  if (!ranges && n != "std::generate" && n != "std::generate_n") return std::nullopt;
  const bool counted = n.ends_with("_n");
  const unsigned base = ranges ? 1 : 0;
  const bool whole = ranges && !counted && c.getNumArgs() == 3;
  if (c.getNumArgs() != base + (whole ? 2 : 3) || ranges != isa<CXXOperatorCallExpr>(c) || !resultUnused(c))
    return Text(fail(n + " with these arguments or a used result"));
  const Expr* first = c.getArg(base);
  const Expr* last = whole ? nullptr : c.getArg(base + 1);
  // A counted call needs only the initial position. Build the empty
  // interval at first and replace its upper bound after checking n.
  auto range = inputRange(n, first, counted ? first : last);
  if (!range) return Text(std::unexpected(range.error()));
  const auto& r = *range;
  QualType et = elementOf(r).getCanonicalType().getUnqualifiedType();
  if (!rangeElement(et, true, false)) return Text(fail(n + " with non-scalar elements"));
  const std::string k = std::to_string(++loops_);
  const std::string i = "pork_gi" + k;
  std::string head;
  if (counted) {
    QualType t = last->getType();
    if (!t->isIntegerType() || ctx_.getTypeSize(t) > 64) return Text(fail(n + " with this count type"));
    const std::string count = "pork_gn" + k, m = "pork_gm" + k;
    TRY(once, valueOnce(last, count));
    head = once + "unsigned long " + r.f + " = " + r.first.index + "; unsigned long long " + m + " = " +
           (t->isSignedIntegerType() ? count + " <= 0 ? 0ull : " : "") + "(unsigned long long)" + count + "; " +
           "__CPROVER_assert(" + r.f + " <= " + sizeOf(r) + " && " + m + " <= " + sizeOf(r) + " - " + r.f +
           ", " + quoted("precondition of '" + n + "': [first, first + n) is a valid range") + "); " +
           "unsigned long " + r.l + " = " + r.f + " + " + m + "; ";
  } else {
    head = rangeHead(r, n);
  }

  const Expr* gen = c.getArg(c.getNumArgs() - 1);
  std::string step, invoke;
  QualType result;
  if (auto fc = functionCallable(gen)) {
    const auto& target = *fc->targets.front();
    if (target.getNumParams() || target.isVariadic()) return Text(fail(n + " with this generator signature"));
    result = target.getReturnType();
    TRY(call, targetsCall(fc->targets, fc->sel, "", c.getBeginLoc()));
    invoke = call;
  } else {
    const Expr* p = callableArg(gen);
    const auto* le = dyn_cast_or_null<LambdaExpr>(p);
    const VarDecl* var = nullptr;
    if (!le) {
      const auto* dr = dyn_cast_or_null<DeclRefExpr>(p);
      var = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      if (!var || !lambdaVars_.contains(var)) return Text(fail(n + " without a lambda or function"));
      le = lambdaVars_.at(var);
    }
    const auto* op = le->getCallOperator();
    if (!op || op->getNumParams() || op->isVariadic()) return Text(fail(n + " with this lambda signature"));
    result = op->getReturnType();
    if (var) {
      if (mutableLambda(*le)) return Text(fail(n + " with a stored mutable generator"));
      TRY(call, lambdaCall(*op, *le, var, {}));
      invoke = call;
    } else {
      const bool state = mutableLambda(*le);
      if (state && ranges) return Text(fail(n + " with a mutable generator"));
      std::string args;
      const std::string next = "pork_gs" + k, previous = "pork_gp" + k;
      if (state) {
        // [algorithms.requirements]: the implementation can copy the
        // generator. Start each invocation from any state seen so far.
        // Select a single snapshot for all captures, then update a copy.
        step = "unsigned long " + next + " = " + i + " - " + r.f + " + 1ul; unsigned long " +
               previous + " = " + freeOrder("unsigned long") + " % " + next + "; ";
      }
      auto init = le->capture_init_begin();
      unsigned j = 0;
      for (const auto& cap : le->captures()) {
        const auto* v = cap.capturesVariable() ? dyn_cast<VarDecl>(cap.getCapturedVar()) : nullptr;
        const Expr* e = *init++;
        if (!v || !e || cap.getCaptureKind() != LCK_ByCopy || !v->getType().getNonReferenceType()->isArithmeticType())
          return Text(fail(n + " with captures other than arithmetic values copied into the lambda"));
        const std::string slot = "pork_gc" + k + "_" + std::to_string(j++);
        TRY(ct, cType(v->getType().getNonReferenceType().getUnqualifiedType()));
        TRY(value, expr(e));
        if (!args.empty()) args += ", ";
        if (state) {
          const std::string capacity = r.size.empty() ? arrayCap() : r.size;
          head += ct + " " + slot + "[" + capacity + " + 1ul]; " + slot + "[0] = " + value + "; ";
          step += slot + "[" + next + "] = " + slot + "[" + previous + "]; ";
          args += "&" + slot + "[" + next + "]";
        } else {
          head += ct + " " + slot + " = " + value + "; ";
          args += slot;
        }
      }
      TRY(name, lambdaFunction(*op, le, state));
      invoke = name + "(" + args + ")";
    }
  }
  if (!result->isArithmeticType() && !result->isEnumeralType()) return Text(fail(n + " with this generator result"));
  TRY(rt, cType(result.getUnqualifiedType()));
  const std::string value = "pork_gv" + k;
  TRY(converted, convertedValue(result, et, value));
  return Text("({ " + head + "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) +
              "; ++" + i + ") { " + step + rt + " " + value + " = " + invoke + "; " + r.o + r.data +
              "[" + i + "] = " + converted + "; } (void)0; })");
}

// SLV-157: std::for_each(first, last, f) and std::for_each_n(first, n, f)
// ([alg.foreach]): f(*i) for every i of [first, last) or [first, first +
// n), in order, with n >= 0 and first + n in the container. f is a lambda
// (an expression or a local one) over scalar elements, and the result (f,
// or first + n) is not used. With an execution policy first (STN-204) as
// for std::transform: the calls share nothing written, so the order of the
// elements gives what any order gives.
std::optional<Text> Translator::forEachCall(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr) return std::nullopt;
  std::string n = fd->getQualifiedNameAsString();
  bool ranges = isa<CXXOperatorCallExpr>(c);
  if (ranges) {
    if (!library::systemDeclaration(*fd)) return std::nullopt;
    if (n == "std::ranges::__for_each_fn::operator()") n = "std::ranges::for_each";
    else if (n == "std::ranges::__for_each_n_fn::operator()") n = "std::ranges::for_each_n";
    else return std::nullopt;
  } else if (n != "std::for_each" && n != "std::for_each_n") return std::nullopt;
  const unsigned a0 = ranges || policyFirst(c) ? 1 : 0;
  const bool counted = n.ends_with("_n");
  const bool whole = ranges && !counted && c.getNumArgs() == 4;
  const unsigned fun = a0 + (whole ? 1 : 2);
  if (c.getNumArgs() != fun + (ranges ? 2 : 1) || (ranges && !isa<CXXDefaultArgExpr>(c.getArg(fun + 1))))
    return Text(fail(n + " with these arguments (not translated yet)"));
  if (!resultUnused(c)) return Text(fail(n + " whose result is used (not translated yet)"));
  AlgoRange r;
  std::string pre;
  if (!counted) {
    auto ar = inputRange(n, c.getArg(a0), whole ? nullptr : c.getArg(a0 + 1));
    if (!ar) return Text(std::unexpected(ar.error()));
    r = *ar;
  } else {
    auto it = iterOf(c.getArg(a0));
    if (!it) return Text(std::unexpected(n + ": " + it.error()));
    const auto* spec = sequenceSpec(it->container->getType());
    if (spec == nullptr) return Text(fail(n + " over this container (not translated yet)"));
    QualType et = optionalValue(*spec).getCanonicalType();
    if (!et->isScalarType()) return Text(fail(n + " with a non-scalar element type (not translated yet)"));
    TRY(o, expr(it->container));
    TRY(ct, cType(et));
    TRY(count, expr(c.getArg(a0 + 1)));
    std::string k = std::to_string(++loops_);
    std::string cnt = "pork_an" + k;
    pre = "long " + cnt + " = (long)(" + count + "); ";
    if (!ranges)
      pre += "__CPROVER_assert(" + cnt + " >= 0, " + quoted("precondition of '" + n + "': n >= 0") + "); ";
    r = AlgoRange{*it, {c.getArg(a0 + 1), ""}, o, "pork_af" + k, "pork_al" + k, ct, spec};
    // [first, first + n) is a valid range: rangeHead asserts it.
    r.last.index = "(" + it->index + ") + (unsigned long)(" + cnt + " >= 0 ? " + cnt + " : 0)";
  }
  const Expr* p = c.getArg(fun);
  for (;;) {
    p = p->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(p)) p = m->getSubExpr();
    else if (const auto* ce = dyn_cast<CXXConstructExpr>(p); ce != nullptr && ce->getNumArgs() == 1) p = ce->getArg(0);
    else break;
  }
  // SLV-172: the name of a function or a local function pointer (SLV-160)
  // whose parameter is a value: the element is only read.
  const std::string ei = "pork_ai" + std::to_string(loops_);
  if (auto sf = stdFunctionElementCall(c.getArg(fun), r.o + r.data + "[" + ei + "]", elementOf(r), true,
                                       c.getBeginLoc(), nullptr)) {
    if (!*sf) return Text(std::unexpected(sf->error()));  // SLV-174
    const std::string& i = ei;
    return Text("({ " + pre + rangeHead(r, n) + "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) +
                "; ++" + i + ") { (void)(" + **sf + "); } (void)0; })");
  }
  if (auto fc = functionCallable(c.getArg(fun))) {
    const FunctionDecl& f0 = *fc->targets.front();
    if (f0.getNumParams() != 1 || f0.getParamDecl(0)->getType()->isReferenceType())
      return Text(fail(n + " with a function whose parameter is not a value (not translated yet)"));
    std::string i = "pork_ai" + std::to_string(loops_);
    TRY(call, targetsCall(fc->targets, fc->sel, r.o + r.data + "[" + i + "]", c.getBeginLoc()));
    return Text("({ " + pre + rangeHead(r, n) + "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) +
                "; ++" + i + ") { (void)(" + call + "); } (void)0; })");
  }
  const LambdaExpr* le = dyn_cast<LambdaExpr>(p);
  const VarDecl* var = nullptr;
  if (le == nullptr) {
    const auto* dr = dyn_cast<DeclRefExpr>(p->IgnoreParenImpCasts());
    var = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (var == nullptr || !lambdaVars_.contains(var))
      return Text(fail(n + " without a lambda or a function (not translated yet)"));
    le = lambdaVars_.at(var);
  }
  QualType et = elementOf(r);
  const CXXMethodDecl* op = callOperatorFor(*le, et);
  if (op == nullptr || op->getNumParams() != 1) return Text(fail("no lambda call operator for " + et.getAsString()));
  std::string i = "pork_ai" + std::to_string(loops_);
  std::string elem = r.o + r.data + "[" + i + "]";
  std::string arg = viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + elem : elem;
  TRY(call, lambdaCall(*op, *le, var, {arg}));
  return Text("({ " + pre + rangeHead(r, n) + "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) +
              "; ++" + i + ") { (void)(" + call + "); } (void)0; })");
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

namespace {

// A Silver model restriction in addition to the partition checks for
// binary search. Check only operands in the interval, after evaluation.
// Defer the limit until after checking the entire partition. PORK_LIMIT
// assumes its condition, so an early limit could hide an actual error.
struct SearchOrder {
  std::string setup, update, limit;
};

SearchOrder searchOrder(const std::string& n, QualType et, const std::string& e, QualType vt, const std::string& v) {
  std::string ok;
  if (et->isRealFloatingType()) ok = e + " == " + e;
  if (vt->isRealFloatingType()) {
    if (!ok.empty()) ok += " && ";
    ok += v + " == " + v;
  }
  if (ok.empty()) return {};
  const std::string valid = v + "_ordered";
  return {"_Bool " + valid + " = 1; ", valid + " &= (" + ok + "); ",
          "PORK_LIMIT(" + valid + ", " + quoted(n + " with NaN in search operands") + "); "};
}

// SLV-202: elements a sort can order: scalars, or with a projection the
// class that has the key field (of arithmetic or enum type, STN-261).
bool projectable(QualType et, const FieldDecl* key) {
  if (key == nullptr) return et->isIntegralOrEnumerationType() || et->isRealFloatingType();
  const auto* rd = et->getAsCXXRecordDecl();
  return rd != nullptr && key->getParent()->getCanonicalDecl() == rd->getCanonicalDecl() &&
         (key->getType()->isIntegralOrEnumerationType() || key->getType()->isRealFloatingType());
}

// `&P::k` (STN-261): the field k, else nullptr.
const FieldDecl* projectedField(const Expr* e) {
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else break;
  }
  const auto* u = dyn_cast<UnaryOperator>(e);
  if (u == nullptr || u->getOpcode() != UO_AddrOf || !u->getType()->isMemberDataPointerType()) return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParens());
  const auto* f = dr != nullptr ? dyn_cast<FieldDecl>(dr->getDecl()) : nullptr;
  return f != nullptr && !f->isBitField() ? f : nullptr;
}

// N of a std::array<T, N> or of a C array T[N] (the type of a range
// argument, behind a reference), else none.
std::optional<std::uint64_t> fixedArrayLength(QualType t) {
  t = t.getNonReferenceType().getCanonicalType();
  if (const auto* a = dyn_cast<ConstantArrayType>(t.getTypePtr())) return a->getSize().getZExtValue();
  return array_positions::stdArrayLength(t->getAsCXXRecordDecl());
}

// T of a std::array<T, N> (fixedArrayLength holds).
QualType stdArrayElement(QualType t) {
  const auto* spec = array_positions::stdArrayClass(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  return spec->getTemplateArgs()[0].getAsType();
}

}  // namespace

// [alg.fold] and [alg.foreach] share the same source range. Keep fixed
// extents even when the sequence model uses a smaller dynamic bound.
std::expected<Translator::AlgoRange, std::string> Translator::inputRange(const std::string& n, const Expr* x,
                                                                       const Expr* y) {
  if (y != nullptr) {
    if (auto pr = positionRange(n, x, y, false)) return *pr;
    if (const Expr* span = wholeSpan(x, y)) return spanRange(n, span, false);
    return algoRange(n, x, y, false);
  }
  x = strip(x);
  const auto length = fixedArrayLength(x->getType());
  if (!length) return wholeRange(n, x);
  if (!stablePath(x)) return fail(n + " on a temporary array");
  QualType t = x->getType().getNonReferenceType();
  QualType et = t->isArrayType() ? QualType(t->getArrayElementTypeNoTypeQual(), 0) : stdArrayElement(t);
  if (!et->isScalarType()) return fail(n + " with non-scalar elements");
  TRY(o, expr(x));
  TRY(ct, cType(et));
  std::string k = std::to_string(++loops_);
  std::string size = std::to_string(*length) + "ul";
  return AlgoRange{{x, "0ul"}, {x, size}, o, "pork_af" + k, "pork_al" + k, ct, nullptr, ".v", size, et};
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



std::optional<Text> Translator::algoCall(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr) return std::nullopt;
  std::string n = fd->getQualifiedNameAsString();
  const Expr* first = nullptr;
  const Expr* last = nullptr;
  const Expr* whole = nullptr;  // ranges::sort(c)
  std::optional<bool> greater;  // sort's comparator: std::greater (true) or std::less
  const LambdaExpr* projection = nullptr;
  const Expr* stdOrder = nullptr;
  const FieldDecl* key = nullptr;  // ranges::sort's projection &P::k
  const Expr* comp = nullptr;      // SLV-203: sort's comparator, a lambda or function of the program
  const Expr* middle = nullptr;    // SLV-205: inplace_merge's middle
  unsigned a0 = 0;              // 1 after an execution policy
  std::string base;             // SLV-227: the classic algorithm whose translation it takes
  const auto* niebloid = dyn_cast<CXXOperatorCallExpr>(&c);
  if (niebloid != nullptr && niebloid->getOperator() != OO_Call) return std::nullopt;
  if (niebloid != nullptr &&
      (n == "std::ranges::__fill_fn::operator()" || n == "std::ranges::__reverse_fn::operator()")) {
    // SLV-227: std::ranges::fill(r, value), fill(first, last, value),
    // reverse(r) and reverse(first, last) are std::fill's and
    // std::reverse's over [ranges::begin(r), ranges::end(r)) or [first,
    // last) ([alg.fill], [alg.reverse]), as statements.
    const bool fill = n == "std::ranges::__fill_fn::operator()";
    n = fill ? "std::ranges::fill" : "std::ranges::reverse";
    base = fill ? "std::fill" : "std::reverse";
    if (!resultUnused(c)) return Text(fail(n + " whose result is used (not translated yet)"));
    QualType t1 = c.getNumArgs() >= 2 ? c.getArg(1)->getType().getCanonicalType().getNonReferenceType() : QualType();
    const bool pair = c.getNumArgs() >= 3 && (t1->isPointerType() || iterSpec(t1) != nullptr) &&
                      ctx_.hasSameUnqualifiedType(t1, c.getArg(2)->getType().getNonReferenceType());
    if (c.getNumArgs() != 1u + (pair ? 2u : 1u) + (fill ? 1u : 0u))
      return Text(fail(n + " with these arguments (not translated yet)"));
    if (pair) {
      first = c.getArg(1);
      last = c.getArg(2);
      a0 = 1;  // fill's value is argument 3
    } else {
      QualType wt = c.getArg(1)->getType();
      if (!stablePath(c.getArg(1)) || (sequenceSpec(wt) == nullptr && !fixedArrayLength(wt) &&
                                       silverSpanSpec(wt.getNonReferenceType()) == nullptr))
        return Text(fail(n + " with these arguments (not translated yet)"));
      whole = c.getArg(1);
    }
  } else if (niebloid != nullptr) {
    // std::stable_sort and std::ranges::stable_sort share std::sort's
    // insertion sort; where the two differ is said at the insertion below.
    if (n != "std::ranges::__sort_fn::operator()" && n != "std::ranges::__stable_sort_fn::operator()")
      return std::nullopt;
    n = n == "std::ranges::__sort_fn::operator()" ? "std::ranges::sort" : "std::ranges::stable_sort";
    // SLV-204: the iterator form (first, last, comp, proj): arguments 1
    // and 2 are iterators or pointers of one type (the sentinel is the
    // iterator). Else the range form (r, comp, proj).
    auto iterator = [&](const Expr* e) {
      QualType t = e->getType().getCanonicalType().getNonReferenceType();
      return t->isPointerType() || iterSpec(t) != nullptr;
    };
    const bool pair = c.getNumArgs() >= 3 && !isa<CXXDefaultArgExpr>(c.getArg(2)) && iterator(c.getArg(1)) &&
                      ctx_.hasSameUnqualifiedType(c.getArg(1)->getType().getNonReferenceType(),
                                                  c.getArg(2)->getType().getNonReferenceType());
    const unsigned ci = pair ? 3 : 2;
    // The comparator: the default std::ranges::less, ranges::less or
    // ranges::greater given (SLV-167), or one of the program (SLV-203).
    bool defaults = c.getNumArgs() >= 2;
    if (c.getNumArgs() > ci && !isa<CXXDefaultArgExpr>(c.getArg(ci))) {
      greater = orderObject(c.getArg(ci));
      if (greater) stdOrder = c.getArg(ci);
      if (!greater) comp = c.getArg(ci);
    }
    // SLV-202: the projection `&P::k` (STN-261), a field of the elements.
    if (c.getNumArgs() > ci + 1 && !isa<CXXDefaultArgExpr>(c.getArg(ci + 1))) {
      key = projectedField(c.getArg(ci + 1));
      if (!key) projection = dyn_cast<LambdaExpr>(operationArgument(c.getArg(ci + 1)));
      defaults = defaults && (key != nullptr || projection != nullptr);
    }
    for (unsigned i = ci + 2; i < c.getNumArgs(); ++i) defaults = defaults && isa<CXXDefaultArgExpr>(c.getArg(i));
    if (!defaults) return Text(fail(n + " with these arguments (not translated yet)"));
    if (pair) {
      first = c.getArg(1);
      last = c.getArg(2);
    } else {
      // A std::span (SLV-204) as well as a sequence or an array.
      QualType wt = c.getArg(1)->getType();
      if (!stablePath(c.getArg(1)) ||
          (sequenceSpec(wt) == nullptr && !fixedArrayLength(wt) &&
           silverSpanSpec(wt.getNonReferenceType()) == nullptr))
        return Text(fail(n + " with these arguments (not translated yet)"));
      whole = c.getArg(1);
    }
  } else if (n == "std::fill" || n == "std::reverse" || n == "std::sort" || n == "std::stable_sort" ||
             n == "std::accumulate" || n == "std::iota" || n == "std::binary_search") {
    // SLV-157: std::fill with an execution policy writes every element once,
    // each in its own call (STN-204 checked the elements): as without it.
    if (policyFirst(c)) {
      if (n != "std::fill") return std::nullopt;
      a0 = 1;
    }
    bool sort = n == "std::sort" || n == "std::stable_sort";
    unsigned want = a0 + (n == "std::reverse" || sort ? 2 : 3);
    // SLV-112: std::accumulate(first, last, init, op).
    if (n == "std::accumulate" && c.getNumArgs() == 4) want = 4;
    // SLV-167: sort with std::less or std::greater as its comparator.
    // SLV-203: another comparator is called as the program's function.
    if (sort && c.getNumArgs() == 3) {
      greater = orderObject(c.getArg(2));
      if (greater) stdOrder = c.getArg(2);
      if (!greater) comp = c.getArg(2);
      want = 3;
    }
    if (c.getNumArgs() != want) return Text(fail(n + " with these arguments (not translated yet)"));
    first = c.getArg(a0);
    last = c.getArg(a0 + 1);
  } else if (n == "std::make_heap" || n == "std::push_heap" || n == "std::pop_heap" || n == "std::sort_heap" ||
             n == "std::is_heap" || n == "std::is_sorted" || n == "std::partial_sort" || n == "std::nth_element") {
    // SLV-206: the heap operations over scalars, with operator<, std::less
    // or std::greater (SLV-167); SLV-208: is_sorted, partial_sort and
    // nth_element the same way (the last two with a middle).
    if (policyFirst(c)) return std::nullopt;
    const unsigned base = n == "std::partial_sort" || n == "std::nth_element" ? 3 : 2;
    if (c.getNumArgs() == base + 1) {
      greater = orderObject(c.getArg(base));
      if (!greater) return Text(fail(n + " with a comparator of the program (not translated yet)"));
    } else if (c.getNumArgs() != base) {
      return Text(fail(n + " with these arguments (not translated yet)"));
    }
    first = c.getArg(0);
    if (base == 3) middle = c.getArg(1);
    last = c.getArg(base - 1);
  } else if (n == "std::inplace_merge") {
    // SLV-205: inplace_merge(first, middle, last[, comp]) is the stable
    // sort of [first, last) once both halves are sorted: the merge keeps
    // the order of equivalent elements, those of the first half first
    // ([alg.merge]), as a stable sort of the two halves one after the
    // other does. The halves are checked, then sorted as std::stable_sort.
    if (policyFirst(c)) return std::nullopt;
    if (c.getNumArgs() == 4) {
      greater = orderObject(c.getArg(3));
      if (!greater) comp = c.getArg(3);
    } else if (c.getNumArgs() != 3) {
      return Text(fail(n + " with these arguments (not translated yet)"));
    }
    first = c.getArg(0);
    middle = c.getArg(1);
    last = c.getArg(2);
  } else {
    return std::nullopt;
  }
  if (base.empty()) base = n;
  const bool sorting = n == "std::sort" || n == "std::stable_sort" ||
                       n == "std::ranges::sort" || n == "std::ranges::stable_sort";
  const bool records = sorting || comp != nullptr || key != nullptr;
  AlgoRange r;
  if (const auto length = whole != nullptr ? fixedArrayLength(whole->getType()) : std::nullopt) {
    // SLV-131: all of a std::array or a C array, as std::sort over its two
    // ends: the elements in `.v`, the size N from the type.
    QualType et = whole->getType().getNonReferenceType()->isArrayType()
                      ? QualType(whole->getType().getNonReferenceType()->getArrayElementTypeNoTypeQual(), 0)
                      : stdArrayElement(whole->getType());
    et = et.getCanonicalType();
    if (!projectable(et, key) && ((!sorting && comp == nullptr) || key != nullptr || !et->isRecordType()))
      return Text(fail(n + " with a non-scalar element type (not translated yet)"));
    TRY(o, expr(whole));
    TRY(ct, cType(et));
    std::string k = std::to_string(++loops_);
    r = AlgoRange{{whole, "0ul"}, {whole, std::to_string(*length) + "ul"}, o, "pork_af" + k, "pork_al" + k, ct, nullptr};
    r.element = et;
    r.data = ".v";
    r.size = std::to_string(*length) + "ul";
  } else if (whole != nullptr && silverSpanSpec(whole->getType().getNonReferenceType()) != nullptr) {
    auto sr = spanRange(n, whole, true, records);  // SLV-204: all of a std::span
    if (!sr) return Text(std::unexpected(sr.error()));
    r = *sr;
  } else if (whole != nullptr) {
    const auto* spec = sequenceSpec(whole->getType());
    QualType et = optionalValue(*spec).getCanonicalType();
    if (!projectable(et, key) && ((!sorting && comp == nullptr) || key != nullptr || !et->isRecordType()))
      return Text(fail(n + " with a non-scalar element type (not translated yet)"));
    TRY(o, expr(whole));
    TRY(ct, cType(et));
    std::string k = std::to_string(++loops_);
    r = AlgoRange{{whole, "0ul"}, {whole, "(" + o + ").size"}, o, "pork_af" + k, "pork_al" + k, ct, spec};
  } else if (const Expr* s = wholeSpan(first, last)) {  // SLV-95: all of a std::span
    auto sr = spanRange(n, s, base != "std::fill", records);
    if (!sr) return Text(std::unexpected(sr.error()));
    r = *sr;
  } else if (auto pr = positionRange(n, first, last, base != "std::fill", records)) {  // STN-191
    if (!*pr) return Text(std::unexpected(pr->error()));
    r = **pr;
  } else {
    auto ar = algoRange(n, first, last, base != "std::fill", records);
    if (!ar) return Text(std::unexpected(ar.error()));
    r = *ar;
  }
  // SLV-202: the projection's field is one of the elements' class.
  if (key != nullptr && !projectable(elementOf(r).getCanonicalType(), key))
    return Text(fail(n + " with a non-scalar element type (not translated yet)"));
  std::string k = std::to_string(loops_);
  std::string i = "pork_ai" + k, j = "pork_aj" + k, t = "pork_at" + k;
  std::string head = rangeHead(r, n);
  if (n == "std::make_heap" || n == "std::push_heap" || n == "std::pop_heap" || n == "std::sort_heap" ||
      n == "std::is_heap" || n == "std::is_sorted" || n == "std::partial_sort" || n == "std::nth_element") {
    QualType et = elementOf(r).getCanonicalType();
    if (!et->isIntegralOrEnumerationType() && !et->isRealFloatingType())
      return Text(fail(n + " with a non-scalar element type (not translated yet)"));
    std::string m;  // SLV-208: the middle (nth), checked in [first, last]
    if (middle != nullptr) {
      auto mi = middleIndex(r, n, first, middle);
      if (!mi) return Text(std::unexpected(mi.error()));
      m = "pork_am" + k;
      const char* parts = n == "std::nth_element" ? "[first, nth) and [nth, last) are valid ranges"
                                                  : "[first, middle) and [middle, last) are valid ranges";
      head += "unsigned long " + m + " = " + *mi + "; __CPROVER_assert(" + r.f + " <= " + m + " && " + m +
              " <= " + r.l + ", " + quoted("precondition of '" + n + "': " + parts) + "); ";
    }
    return heapAlgorithm(r, n, greater.value_or(false), head, m);
  }
  // SLV-71: fill konverterar värdet till elementtypen vid varje
  // tilldelning (`*first = value`), accumulate summan till startvärdets typ
  // (`init = init + *first`). Kontrollen ligger i loopen: ett tomt
  // intervall konverterar inget.
  if (base == "std::fill") {
    const Expr* value = c.getArg(a0 + 2);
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
    if (c.getNumArgs() == 4) {
      // [accumulate]: acc = op(std::move(acc), *i) for each i in order;
      // op's result is converted to the type of init as by an assignment.
      auto step = accumulateStep(n, c.getArg(3), rt, et, t, r.o + r.data + "[" + i + "]");
      if (!step) return Text(std::unexpected(step.error()));
      return Text("({ " + head + rct + " " + t + " = " + init + "; for (unsigned long " + i + " = " + r.f + "; " +
                  inRange(r, i) + "; ++" + i + ") { " + *step + " } " + t + "; })");
    }
    TRY(sct, cType(arithmeticCommon(rt, et)));
    TRY(sum, convertedValue(arithmeticCommon(rt, et), rt,
                            "((" + sct + ")" + t + " + (" + sct + ")" + r.o + r.data + "[" + i + "])", nullptr, true));
    return Text("({ " + head + rct + " " + t + " = " + init + "; for (unsigned long " + i + " = " + r.f + "; " +
                inRange(r, i) + "; ++" + i + ") " + t + " = " + sum + "; " + t + "; })");
  }
  // SLV-167: iota assigns value and then increments it, for each element
  // ([numeric.iota]): the last increment happens too.
  if (n == "std::iota") {
    const Expr* value = c.getArg(2);
    QualType vt = value->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
    bool wide = vt->isRealFloatingType() ||
                (vt->isIntegerType() && !vt->isBooleanType() && !vt->isEnumeralType() &&
                 ctx_.getTypeSize(vt) >= ctx_.getTypeSize(ctx_.IntTy) && !vt->isAnyCharacterType());
    if (!wide) return Text(fail(n + " with a value of this type (not translated yet)"));
    TRY(vct, cType(vt));
    TRY(v, expr(value));
    TRY(conv, convertedValue(vt, elementOf(r), t));
    return Text("({ " + head + vct + " " + t + " = " + v + "; for (unsigned long " + i + " = " + r.f + "; " +
                inRange(r, i) + "; ++" + i + ") { " + r.o + r.data + "[" + i + "] = " + conv + "; " + t + " = " + t +
                " + 1; } })");
  }
  // SLV-167: binary_search checks that the range is partitioned with
  // respect to `e < value` and `!(value < e)` ([alg.binary.search]) and
  // then tells whether an element is equivalent to value.
  if (n == "std::binary_search") {
    const Expr* value = c.getArg(2);
    QualType vt = value->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
    QualType et = elementOf(r).getCanonicalType();
    if (!vt->isArithmeticType() || !et->isArithmeticType() || vt->isEnumeralType() || et->isEnumeralType())
      return Text(fail(n + " over non-arithmetic elements or value (not translated yet)"));
    TRY(vct, cType(vt));
    TRY(v, expr(value));
    std::string e = r.o + r.data + "[" + i + "]";
    auto order = searchOrder(n, et, e, vt, t);
    std::string below = "pork_ab" + k, above = "pork_aa" + k, found = "pork_ar" + k;
    return Text("({ " + head + vct + " " + t + " = " + v + "; _Bool " + below + " = 1, " + above + " = 0, " + found +
                " = 0; " + order.setup + "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) + "; ++" + i +
                ") { " + order.update + "__CPROVER_assert(!(" + e + " < " + t + ") || " + below + ", " +
                quoted("precondition of '" + n + "': [first, last) is partitioned with respect to value") +
                "); __CPROVER_assert((" + t + " < " + e + ") || !" + above + ", " +
                quoted("precondition of '" + n + "': [first, last) is partitioned with respect to value") +
                "); if (!(" + e + " < " + t + ")) " + below + " = 0; if (" + t + " < " + e + ") " + above +
                " = 1; if (!(" + e + " < " + t + ") && !(" + t + " < " + e + ")) " + found + " = 1; } " + order.limit + found +
                "; })");
  }
  if (base == "std::reverse")
    return Text("({ " + head + "for (unsigned long " + i + " = 0; " + i + " < (" + r.l + " - " + r.f + ") / 2 && " +
                r.l + " <= " + sizeOf(r) + rangeLimit(r, i) + "; ++" + i + ") { " + r.et + " " + t +
                " = " + r.o + r.data + "[" + r.f + " + " + i + "]; " + r.o + r.data + "[" + r.f + " + " + i + "] = " + r.o +
                r.data + "[" + r.l + " - 1 - " + i + "]; " + r.o + r.data + "[" + r.l + " - 1 - " + i + "] = " + t + "; } })");
  // sort: insättningssortering. För flyttal är < en strikt svag ordning
  // bara utan NaN ([alg.sorting]).
  // SLV-202: with a projection the elements compare by that field, and
  // elements with equivalent keys may end in any order (std::ranges::sort
  // is not stable, [sort]): an insertion may pass an equivalent element or
  // not.
  auto at = [&](const std::string& x) { return key != nullptr ? "(" + x + ")." + key->getNameAsString() : x; };
  std::string nan;
  if ((key != nullptr ? key->getType() : elementOf(r))->isRealFloatingType())
    nan = "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) + "; ++" + i + ") __CPROVER_assert(" +
          at(r.o + r.data + "[" + i + "]") + " == " + at(r.o + r.data + "[" + i + "]") + ", " +
          quoted("precondition of '" + n + "': operator< is a strict weak ordering (no NaN)") + "); ";
  // std::sort is not stable ([sort]): equivalent elements may come out in
  // any order. For integers and enumerations equivalent elements are equal,
  // so the stable insertion sort is exact; -0.0 and 0.0 are equivalent and
  // still tell apart (signbit, 1 / x), and with a projection (SLV-202)
  // elements with equivalent keys differ in their other fields, so there an
  // element may also move past an equivalent one, by a free choice: every
  // order of the equivalent elements is a result. std::stable_sort keeps
  // the stable model, with or without a projection.
  bool stable = n == "std::stable_sort" || n == "std::ranges::stable_sort" || n == "std::inplace_merge";
  std::string m;  // SLV-205: the middle's index, its checks in head
  if (middle != nullptr) {
    auto mi = middleIndex(r, n, first, middle);
    if (!mi) return Text(std::unexpected(mi.error()));
    m = "pork_am" + k;
    head += "unsigned long " + m + " = " + *mi + "; __CPROVER_assert(" + r.f + " <= " + m + " && " + m + " <= " + r.l +
            ", " + quoted("precondition of '" + n + "': [first, middle) and [middle, last) are valid ranges") + "); ";
  }
  // A typed standard comparator can convert the key before comparing.
  // Never substitute a comparison of the original values in that case.
  if (stdOrder && (projection || (!key && elementOf(r)->isRecordType()))) {
    const auto* cls = dyn_cast_or_null<ClassTemplateSpecializationDecl>(stdOrder->getType()->getAsCXXRecordDecl());
    if (cls && cls->getTemplateArgs().size() == 1) {
      QualType arg = cls->getTemplateArgs()[0].getAsType();
      QualType value = elementOf(r).getCanonicalType().getUnqualifiedType();
      if (projection) {
        const auto* op = callOperatorFor(*projection, value);
        if (!op) return Text(fail(n + " with this projection"));
        value = op->getReturnType();
      }
      if (!arg->isVoidType() && !ctx_.hasSameUnqualifiedType(arg, value))
        return Text(fail(n + " with a converting comparator"));
    }
  }
  if (comp != nullptr || projection != nullptr || (key == nullptr && elementOf(r)->isRecordType()))
    return comparatorSort(r, n, comp, key, stable, head, m, projection, greater.value_or(false));
  if (!m.empty()) {
    // both halves sorted with respect to operator< (or std::greater)
    std::string cur = at(r.o + r.data + "[" + i + "]"), pre = at(r.o + r.data + "[" + i + " - 1]");
    head += "for (unsigned long " + i + " = " + r.f + " + 1; " + inRange(r, i) + "; ++" + i + ") if (" + i +
            " != " + m + ") __CPROVER_assert(!(" + (greater.value_or(false) ? pre + " < " + cur : cur + " < " + pre) +
            "), " + quoted("precondition of '" + n + "': [first, middle) and [middle, last) are sorted") + "); ";
  }
  std::string prev = at(r.o + r.data + "[" + j + " - 1]");
  std::string before = greater.value_or(false) ? prev + " < " + at(t) : at(t) + " < " + prev;
  if (!stable && (key != nullptr || elementOf(r)->isRealFloatingType()))
    before = "(" + before + " || (!(" + prev + " < " + at(t) + ") && !(" + at(t) + " < " + prev + ") && " +
             freeOrder() + "))";
  return Text("({ " + head + nan + "for (unsigned long " + i + " = " + r.f + " + 1; " + inRange(r, i) + "; ++" + i +
              ") { " + r.et + " " + t + " = " + r.o + r.data + "[" + i + "]; unsigned long " + j + " = " + i +
              "; while (" + j + " > " + r.f + " && " + before + ") { " + r.o +
              r.data + "[" + j + "] = " + r.o + r.data + "[" + j + " - 1]; " + j + " = " + j + " - 1; } " + r.o + r.data + "[" +
              j + "] = " + t + "; } })");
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
  auto shuffle = [&](const std::string& e) {
    return "for (unsigned long " + q + " = " + r.f + " + 1; " + inRange(r, q) + " && " + q + " < " + e + "; ++" + q +
           ") { unsigned long " + s + " = " + r.f + " + " + nondet("unsigned long") + " % (" + q + " - " + r.f +
           " + 1); " + r.et + " " + t + " = " + el(q) + "; " + el(q) + " = " + el(s) + "; " + el(s) + " = " + t +
           "; } ";
  };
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

// SLV-180: r.first and r.second of `auto r = m.equal_range(k)`, and
// m.equal_range(k).first and .second: the bounds of k. nullopt when e is
// neither.
std::optional<std::expected<Translator::Iter, std::string>> Translator::rangePairIter(const Expr* e) {
  const auto* me = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
  if (me == nullptr || me->isArrow()) return std::nullopt;
  const auto* field = dyn_cast<FieldDecl>(me->getMemberDecl());
  if (field == nullptr || (field->getName() != "first" && field->getName() != "second")) return std::nullopt;
  const bool second = field->getName() == "second";
  const Expr* base = me->getBase()->IgnoreParenImpCasts();
  if (const auto* dr = dyn_cast<DeclRefExpr>(base)) {
    const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
    if (vd == nullptr || !rangePairs_.contains(vd)) return std::nullopt;
    return Iter{rangePairs_.at(vd), varName(*vd) + (second ? "__second" : "__first")};
  }
  for (;;) {
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(base)) base = m->getSubExpr()->IgnoreParenImpCasts();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(base)) base = b->getSubExpr()->IgnoreParenImpCasts();
    else break;
  }
  const auto* mc = dyn_cast<CXXMemberCallExpr>(base);
  if (mc == nullptr || mc->getMethodDecl() == nullptr || memberName(*mc->getMethodDecl()) != "equal_range" ||
      mc->getNumArgs() != 1)
    return std::nullopt;
  const auto* spec = assocSpec(ctx_.getCanonicalTagType(mc->getMethodDecl()->getParent()));
  if (spec == nullptr) return std::nullopt;
  std::string n = assocName(*spec);
  if (!assocOrdered(*spec)) return fail(n + "::equal_range (not translated yet)");
  const Expr* object = mc->getImplicitObjectArgument();
  if (!stablePath(object)) return fail("iterator into a container that is not a variable or field (not translated yet)");
  auto name = cType(ctx_.getCanonicalTagType(spec));
  if (!name) return std::unexpected(name.error());
  auto o = expr(object);
  if (!o) return std::unexpected(o.error());
  auto x = assocArg(mc->getArg(0), assocKey(*spec));
  if (!x) return std::unexpected(x.error());
  return Iter{object, optionalHelper(*name) + "__bound(" + *o + ", " + *x + ", " + (second ? "1" : "0") + ")"};
}

// SLV-181: a std::reverse_iterator is the index of its base iterator
// ([reverse.iterators]): rbegin() is end(), rend() is begin(), *r is the
// element before the base, ++r moves the base back and --r forward. Only
// what is translated here takes one: comparison with == and !=, *, ->, ++
// and -- on a local, and a local initialized from rbegin(), rend() or
// another; everything else with one is not translated yet. nullopt when e
// is not a reverse iterator.
std::optional<std::expected<Translator::Iter, std::string>> Translator::revIterOf(const Expr* e) {
  if (!reverseIterType(e->getType())) return std::nullopt;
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
               ce != nullptr && ce->getNumArgs() == 1 && reverseIterType(ce->getArg(0)->getType())) {
      e = ce->getArg(0);  // a copy, or reverse_iterator<iterator> to <const_iterator>
    } else {
      break;
    }
  }
  if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
    const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
    if (vd != nullptr && revIters_.contains(vd)) return Iter{revIters_.at(vd), varName(*vd)};
    return fail("reverse iterator '" + dr->getDecl()->getNameAsString() + "' from outside the function (not translated yet)");
  }
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
  const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
  std::string member;
  const Expr* object = nullptr;
  if (md != nullptr && mc->getNumArgs() == 0) {
    member = memberName(*md);
    object = mc->getImplicitObjectArgument();
  } else if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && mc == nullptr) {
    // [iterator.range], [range.access.rbegin], [range.access.rend]:
    // std::rbegin(c) is c.rbegin(), and of an array a it is the reverse
    // iterator of a + N; rend, crbegin and crend, and the std::ranges
    // objects of those names (an operator() call on the object), likewise.
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c); oc != nullptr) {
      const auto* ref = oc->getOperator() == OO_Call && oc->getNumArgs() == 2
                            ? dyn_cast<DeclRefExpr>(oc->getArg(0)->IgnoreParenImpCasts())
                            : nullptr;
      const auto* var = ref != nullptr ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
      if (var != nullptr && var->getIdentifier() != nullptr && library::rangesNamespace(var->getDeclContext())) {
        member = var->getName().str();
        object = oc->getArg(1);
      }
    } else if (const FunctionDecl* f = c->getDirectCallee(); f != nullptr && c->getNumArgs() == 1 &&
                                                              !isa<CXXMethodDecl>(f) && f->getIdentifier() != nullptr &&
                                                              library::inStdNamespace(*f)) {
      member = f->getName().str();
      object = c->getArg(0);
    }
  }
  bool first = member == "rbegin" || member == "crbegin";
  if (object == nullptr || (!first && member != "rend" && member != "crend"))
    return fail("reverse iterator expression (not translated yet)");
  if (!stablePath(object)) return fail("iterator into a container that is not a variable or field (not translated yet)");
  auto o = expr(object);
  if (!o) return std::unexpected(o.error());
  QualType ot = object->getType().getNonReferenceType();
  // An array of the program's own or a std::array<T, N>: the base runs from
  // N down to 0 (revLength).
  if (const ConstantArrayType* at = ownedArray(ot); at != nullptr && bitsetSpec(ot.getCanonicalType()) == nullptr)
    return Iter{object, first ? std::to_string(at->getSize().getZExtValue()) + "ul" : std::string("0ul")};
  // A std::string or std::string_view, whose iterator is a pointer: as a
  // sequence, size down to 0.
  if (stringSpec(ot) != nullptr || viewSpec(ot) != nullptr)
    return Iter{object, first ? "(" + *o + ").size" : std::string("0ul")};
  if (md == nullptr) return fail("reverse iterator of this container (not translated yet)");
  if (sequenceSpec(md->getParent()) != nullptr && !forwardList(object->getType()))
    return Iter{object, first ? "(" + *o + ").size" : std::string("0ul")};
  if (const auto* as = assocSpec(ctx_.getCanonicalTagType(md->getParent())); as != nullptr && assocOrdered(*as)) {
    if (first) return Iter{object, bound()};
    auto name = cType(ctx_.getCanonicalTagType(as));
    if (!name) return std::unexpected(name.error());
    return Iter{object, optionalHelper(*name) + "__after(" + *o + ", " + bound() + ")"};
  }
  return fail("reverse iterator of this container (not translated yet)");
}

// *r: the element before the base; the base is not begin() (r != rend()).
Text Translator::revDeref(const Expr* e) {
  auto it = revIterOf(e);
  if (!it) return fail("reverse iterator expression (not translated yet)");
  if (!*it) return std::unexpected(it->error());
  const Iter& r = **it;
  TRY(o, expr(r.container));
  std::string k = "pork_ri" + std::to_string(++loops_);
  std::string msg = "precondition of 'std::reverse_iterator::operator*': it != rend()";
  if (const auto* as = assocSpec(r.container->getType())) {
    TRY(name, cType(ctx_.getCanonicalTagType(as)));
    return "(*({ unsigned long " + k + " = " + optionalHelper(name) + "__before(" + o + ", " + r.index +
           "); __CPROVER_assert(" + k + " < " + bound() + ", " + quoted(msg) + "); &" + o + ".data[" + k + " < " +
           bound() + " ? " + k + " : 0]; }))";
  }
  auto [size, elements] = revLength(r.container, o);
  return "(*({ unsigned long " + k + " = " + r.index + "; __CPROVER_assert(" + k + " > 0 && " + k + " <= " + size +
         ", " + quoted(msg) + "); &" + elements + "[" + k + " > 0 && " + k + " <= " + size + " ? " + k +
         " - 1 : 0]; }))";
}

// SLV-181: the length and the elements of what a reverse iterator walks:
// N and `.v` of an array of the program's own or a std::array<T, N>,
// `.size` and `.data` of a sequence or a string.
std::pair<std::string, std::string> Translator::revLength(const Expr* container, const std::string& o) const {
  QualType t = container->getType().getNonReferenceType();
  if (const ConstantArrayType* at = ownedArray(t); at != nullptr && bitsetSpec(t.getCanonicalType()) == nullptr)
    return {std::to_string(at->getSize().getZExtValue()) + "ul", o + ".v"};
  return {o + ".size", o + ".data"};
}

std::optional<Text> Translator::reverseCall(const CallExpr& c) {
  bool involves = reverseIterType(c.getType());
  for (const Expr* a : c.arguments()) involves = involves || reverseIterType(a->getType());
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c))
    involves = involves || reverseIterType(mc->getImplicitObjectArgument()->getType());
  if (!involves) return std::nullopt;
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  OverloadedOperatorKind op = oc != nullptr ? oc->getOperator() : OO_None;
  const std::string no = "std::reverse_iterator: this operation (not translated yet)";
  if ((op == OO_EqualEqual || op == OO_ExclaimEqual) && c.getNumArgs() == 2) {
    auto a = revIterOf(c.getArg(0));
    auto b = revIterOf(c.getArg(1));
    if (!a || !b) return Text(fail(no));
    if (!*a) return Text(std::unexpected(a->error()));
    if (!*b) return Text(std::unexpected(b->error()));
    TRY(ca, expr((*a)->container));
    TRY(cb, expr((*b)->container));
    if (ca != cb) return Text(fail("comparison of reverse iterators into different containers"));
    return Text("(" + (*a)->index + (op == OO_EqualEqual ? " == " : " != ") + (*b)->index + ")");
  }
  if (op == OO_Star && c.getNumArgs() == 1) return revDeref(c.getArg(0));
  if ((op == OO_PlusPlus || op == OO_MinusMinus) && (c.getNumArgs() == 1 || c.getNumArgs() == 2)) {
    const auto* dr = dyn_cast<DeclRefExpr>(strip(c.getArg(0)));
    const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (vd == nullptr || !revIters_.contains(vd))
      return Text(fail("change of a reverse iterator that is not a local variable (not translated yet)"));
    const Expr* container = revIters_.at(vd);
    TRY(o, expr(container));
    std::string n = varName(*vd);
    const bool inc = op == OO_PlusPlus;
    std::string msg = std::string("precondition of 'std::reverse_iterator::") + (inc ? "operator++" : "operator--") +
                      "': " + (inc ? "it != rend()" : "it != rbegin()");
    std::string step;
    if (const auto* as = assocSpec(container->getType())) {
      TRY(name, cType(ctx_.getCanonicalTagType(as)));
      std::string h = optionalHelper(name);
      // ++r: the base moves to the key before it; --r: after it.
      step = inc ? "__CPROVER_assert(" + h + "__before(" + o + ", " + n + ") < " + bound() + ", " + quoted(msg) +
                       "); " + n + " = " + h + "__before(" + o + ", " + n + ")"
                 : "__CPROVER_assert(" + n + " < " + bound() + ", " + quoted(msg) + "); " + n + " = " + h +
                       "__after(" + o + ", " + n + ")";
    } else {
      step = inc ? "__CPROVER_assert(" + n + " > 0, " + quoted(msg) + "); " + n + " = " + n + " - 1"
                 : "__CPROVER_assert(" + n + " < " + revLength(container, o).first + ", " + quoted(msg) + "); " + n +
                       " = " + n + " + 1";
    }
    if (c.getNumArgs() == 2) {  // r++: the old value
      std::string k = "pork_ro" + std::to_string(++loops_);
      return Text("({ unsigned long " + k + " = " + n + "; " + step + "; " + k + "; })");
    }
    return Text("({ " + step + "; " + n + "; })");
  }
  return Text(fail(no));
}

// begin/end/find/erase(it) som iteratorer (SLV-58).
std::optional<std::expected<Translator::Iter, std::string>> Translator::assocIter(const CXXMemberCallExpr& mc, const CXXMethodDecl& md,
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
  // SLV-58: insert and emplace into a multiset or multimap give the new
  // element's slot.
  if (assocMulti(*spec) && (member == "insert" || member == "emplace")) {
    auto add = assocCall(mc, md, object, 0, *spec);
    if (!add) return std::unexpected(add.error());
    return Iter{object, *add};
  }
  if (member == "find" && mc.getNumArgs() == 1) {
    auto x = assocArg(mc.getArg(0), assocKey(*spec));
    if (!x) return std::unexpected(x.error());
    if (assocMulti(*spec)) {
      // Retain a possible match or replace it with any later match.
      // No match is the only way to produce end().
      std::string k = std::to_string(++loops_), slot = "pork_slot" + k, i = "pork_probe" + k, key = "pork_key" + k;
      TRY(kt, cType(assocKey(*spec)));
      TRY(eq, keyEq(assocKey(*spec), assocKeyAt(*spec, *o + ".data[" + i + "]"), key));
      return Iter{object, "({ " + kt + " " + key + " = " + *x + "; unsigned long " + slot + " = " + bound() +
                          "; for (unsigned long " + i + " = 0; " + i + " < " + bound() + "; ++" + i + ") if (" +
                          *o + ".used[" + i + "] && (" + eq + ") && (" + slot + " == " + bound() + " || " +
                          nondet("_Bool") + ")) " + slot + " = " + i + "; " + slot + "; })"};
    }
    return Iter{object, h + "__find(" + *o + ", " + *x + ")"};
  }
  // SLV-180: lower_bound(k) and upper_bound(k) on an ordered container.
  if ((member == "lower_bound" || member == "upper_bound") && mc.getNumArgs() == 1) {
    if (!assocOrdered(*spec)) return fail(n + "::" + member + " (not translated yet)");
    auto x = assocArg(mc.getArg(0), assocKey(*spec));
    if (!x) return std::unexpected(x.error());
    return Iter{object, h + "__bound(" + *o + ", " + *x + ", " + (member == "upper_bound" ? "1" : "0") + ")"};
  }
  if (member == "erase" && mc.getNumArgs() == 1 && assocIterType(mc.getArg(0)->getType())) {
    if (!assocOrdered(*spec) && !resultUnused(mc)) return fail(n + "::erase(iterator) (the next element is unspecified; not translated yet)");
    auto it = iterOf(mc.getArg(0));
    if (!it) return it;
    auto c = expr(it->container);
    if (!c) return std::unexpected(c.error());
    if (*c != *o) return fail(n + "::erase with an iterator into another container");
    std::string k = std::to_string(++loops_);
    std::string sv = "pork_eb" + k, nx = "pork_en" + k;
    std::string next = assocOrdered(*spec) ? h + "__after(" + *o + ", " + sv + ")" : bound();
    return Iter{object, "({ unsigned long " + sv + " = " + it->index + "; __CPROVER_assert(" + sv + " < " +
                            bound() + ", " + quoted("precondition of '" + n + "::erase': pos != end()") +
                            "); unsigned long " + nx + " = " + next + "; if (" + sv +
                            " < " + bound() + ") { " + *o + ".used[" + sv + "] = 0; " + *o + ".size = " + *o +
                            ".size - 1; } " + nx + "; })"};
  }
  return fail(n + "::" + member + " as an iterator (not translated yet)");
}

// *it: elementet, med kontrollen it < end() (sedan i gräns, så data aldrig
// läses utanför när kontrollen fallerar).
Text Translator::iterDeref(const Expr* e) {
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

std::string Translator::iterMessage(const Iter& it, const std::string& op, const std::string& cond) {
  const auto* as = assocSpec(it.container->getType());
  if (as == nullptr && sequenceSpec(it.container->getType()) == nullptr)  // a std::string_view
    return "precondition of 'std::string_view::iterator::" + op + "': " + cond;
  std::string cn = as != nullptr ? assocName(*as) : sequenceName(*sequenceSpec(it.container->getType()));
  return "precondition of '" + cn + "::iterator::" + op +
         "': " + cond;
}

// Ett index flyttat n steg: resultatet ska ligga i [0, size()].
Text Translator::iterMove(const Iter& it, const std::string& n, const std::string& op) {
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
std::expected<std::pair<Translator::Iter, Translator::Iter>, std::string> Translator::iterPair(const Expr* x, const Expr* y) {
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
const VarDecl* Translator::iterVar(const Expr* e) {
  const auto* dr = dyn_cast<DeclRefExpr>(strip(e));
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  return vd != nullptr && iters_.contains(vd) ? vd : nullptr;
}

// Ett heltalsargument, eller standardvärdet 1 (std::next/prev).
Text Translator::countArg(const Expr* e) {
  if (isa<CXXDefaultArgExpr>(e)) return std::string("1");
  return expr(e);
}

// Iteratoroperationer som ger en iterator: ++/--, = , +=/-=, + och -, next/prev.
std::optional<std::expected<Translator::Iter, std::string>> Translator::iterStep(const CallExpr& c) {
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

// Through implicit wrappers and std's iterator conversions
// (iterator -> const_iterator).
const Expr* Translator::throughIterConversions(const Expr* e) const {
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* ce = dyn_cast<CXXConstructExpr>(e);
             ce != nullptr && ce->getNumArgs() == 1 &&
             pork::library::systemDeclaration(*ce->getConstructor()))
      e = ce->getArg(0);
    else
      return e;
  }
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
    if (out.algo == "count" || out.algo == "count_if" || out.algo == "all_of" || out.algo == "any_of" ||
        out.algo == "none_of")
      if (auto pr = positionRange(n, c.getArg(a0), c.getArg(a0 + 1), false)) {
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

// Anrop på iteratorer: jämförelse (samma behållare), *it, it[n], it - it,
// std::distance, och de som ger en iterator (iterStep). Allt annat med en
// iterator översätts inte än.
std::optional<Text> Translator::iteratorCall(const CallExpr& c) {
  if (auto r = generateCall(c)) return *r;
  if (isa<CXXOperatorCallExpr>(c)) {
    if (auto r = foldCall(c)) return *r;
    if (auto r = forEachCall(c)) return *r;
  }
  if (auto r = reverseCall(c)) return *r;  // SLV-181
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c); mc && mc->getMethodDecl() && !mc->getNumArgs()) {
    const auto* d = dyn_cast<DeclRefExpr>(strip(mc->getImplicitObjectArgument()));
    const auto* v = d ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    if (v && searchRanges_.contains(v)) {
      std::string method = memberName(*mc->getMethodDecl());
      std::string name = varName(*v);
      if (method == "empty") return Text("(" + name + "__begin == " + name + "__end)");
      if (method == "size") return Text("(" + name + "__end - " + name + "__begin)");
    }
  }
  if (auto r = scanCall(c)) return *r;
  if (const auto* fd = c.getDirectCallee(); fd && library::systemDeclaration(*fd)) {
    const std::string n = trustName(*fd);
    if (n == "std::lexicographical_compare" || n == "std::ranges::lexicographical_compare" ||
        n == "std::lexicographical_compare_three_way")
      return compareRanges(c, n);
    if (n == "std::includes" || n == "std::ranges::includes" || n == "std::ranges::set_union" ||
        n == "std::ranges::set_difference" || n == "std::ranges::set_intersection" ||
        n == "std::ranges::set_symmetric_difference") {
      auto r = setOperation(c, n, true);
      if (!r) return Text(std::unexpected(r.error()));
      return Text(r->index);
    }
  }
  if (auto r = equalCall(c)) return *r;  // SLV-213
  if (auto r = permutationCall(c)) return *r;  // SLV-215
  if (const auto* fd = c.getDirectCallee(); fd && library::systemDeclaration(*fd)) {
    const std::string n = trustName(*fd);
    if (n == "std::partition" || n == "std::stable_partition" || n == "std::partition_point" ||
        n == "std::is_partitioned" || n == "std::partition_copy" || n == "std::ranges::partition" ||
        n == "std::ranges::stable_partition" || n == "std::ranges::partition_point" ||
        n == "std::ranges::is_partitioned" || n == "std::ranges::partition_copy") {
      auto r = partitionRange(c, n);
      if (!r) return Text(std::unexpected(r.error()));
      return Text(r->index);
    }
  }
  // SLV-131, SLV-204: std::ranges::sort and std::ranges::stable_sort, in
  // every form: over a std::array, a C array or a std::span, which have no
  // iterator among their arguments, and over pointers. SLV-227: the same
  // for std::ranges::fill and std::ranges::reverse.
  if (const FunctionDecl* f = c.getDirectCallee();
      f != nullptr && isa<CXXOperatorCallExpr>(&c) && c.getNumArgs() >= 2 &&
      (f->getQualifiedNameAsString() == "std::ranges::__sort_fn::operator()" ||
       f->getQualifiedNameAsString() == "std::ranges::__stable_sort_fn::operator()" ||
       f->getQualifiedNameAsString() == "std::ranges::__fill_fn::operator()" ||
       f->getQualifiedNameAsString() == "std::ranges::__reverse_fn::operator()"))
    return algoCall(c);
  // SLV-228: std::ranges::replace, replace_if, remove, remove_if, unique and
  // rotate, over a whole range or two iterators.
  if (const auto* md = dyn_cast_or_null<CXXMethodDecl>(c.getDirectCallee());
      md != nullptr && isa<CXXOperatorCallExpr>(&c) && cast<CXXOperatorCallExpr>(c).getOperator() == OO_Call) {
    static const std::set<std::string> inPlace{"replace", "replace_if", "remove", "remove_if", "unique", "rotate"};
    const std::string p = md->getParent()->getQualifiedNameAsString();
    if (p.starts_with("std::ranges::__") && p.ends_with("_fn") && inPlace.contains(p.substr(15, p.size() - 18)))
      if (auto r = arrayInPlace(c, "std::ranges::" + p.substr(15, p.size() - 18))) return *r;
  }
  if (auto r = rangesSwap(c)) return *r;  // SLV-231
  // SLV-230: std::ranges::copy_if and copy_backward, also with no iterator
  // among their arguments (into std::back_inserter(v)).
  if (auto r = rangesCopy(c, true)) {
    if (!*r) return Text(std::unexpected((*r).error()));
    return Text((*r)->index);
  }
  bool involves = iterSpec(c.getType()) != nullptr;
  for (const Expr* a : c.arguments()) involves = involves || iterSpec(a->getType()) != nullptr;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c))
    involves = involves || iterSpec(mc->getImplicitObjectArgument()->getType()) != nullptr;
  // STN-191: a range of positions in an array or data() (`std::sort(a, a + 4)`).
  // SLV-157: std::for_each and std::for_each_n over one too, also after an
  // execution policy, and std::transform (SLV-112).
  const unsigned a0 = policyFirst(c) ? 1 : 0;
  if (!involves && c.getNumArgs() >= a0 + 2 && c.getArg(a0)->getType()->isPointerType() &&
      (array_positions::position(c.getArg(a0), ctx_) || isArrayPosition(c.getArg(a0)))) {  // and SLV-134
    if (auto r = arrayCountCall(c)) return *r;  // SLV-217
    if (auto r = forEachCall(c)) return *r;
    if (auto r = transformLoop(c)) {  // SLV-112: a statement of its own over an array
      if (!*r) return Text(std::unexpected(r->error()));
      return Text("(void)" + (*r)->index);
    }
    if (auto r = transformReduceCall(c)) return *r;
    if (auto r = algoCall(c)) return *r;
  }
  // SLV-95: std::copy, std::ranges::copy and the algorithms of algoCall
  // over the whole of a std::span or into one.
  if (!involves && std::ranges::any_of(c.arguments(), [&](const Expr* a) {
        return spanIterator(a->getType()) || silverSpanSpec(a->getType().getNonReferenceType()) != nullptr;
      })) {
    if (prefixSum(c)) {
      auto r = transformLoop(c);
      if (!r || !*r) return Text(fail(r ? r->error() : "unsupported scan"));
      return Text((*r)->index);
    }
    if (auto r = copyLoop(c, true)) {
      if (!*r) return Text(std::unexpected((*r).error()));
      return Text((*r)->index);
    }
    if (std::ranges::any_of(c.arguments(), [&](const Expr* a) { return spanIterator(a->getType()); }))
      if (auto r = algoCall(c)) return *r;
  }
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
  if (oc && f && trustName(*f) == "std::ranges::distance" && c.getNumArgs() == 3) {
    auto p = iterPair(c.getArg(1), c.getArg(2));
    if (!p || !sequenceSpec(p->first.container->getType())) return Text(fail("ranges::distance over these iterators"));
    return Text("((long)(" + p->second.index + ") - (long)(" + p->first.index + "))");
  }
  if (name == "std::distance" && two) {
    auto p = iterPair(c.getArg(0), c.getArg(1));
    if (!p) return Text(fail("std::distance of " + p.error()));
    if (const auto* spec = assocSpec(p->first.container->getType())) {
      if (!assocOrdered(*spec)) return Text(fail("distance in an unordered container"));
      TRY(ct, cType(ctx_.getCanonicalTagType(spec)));
      TRY(o, expr(p->first.container));
      std::string h = optionalHelper(ct), k = std::to_string(++loops_);
      std::string i = "pork_from" + k, end = "pork_to" + k, steps = "pork_steps" + k;
      return Text("({ unsigned long " + i + " = " + p->first.index + ", " + end + " = " + p->second.index +
                  "; long " + steps + " = 0; while (" + i + " != " + end + " && " + i + " != " + bound() +
                  ") { " + i + " = " + h + "__after(" + o + ", " + i + "); ++" + steps + "; } __CPROVER_assert(" +
                  i + " == " + end + ", " + quoted("precondition of 'std::distance': last reachable from first") +
                  "); " + steps + "; })");
    }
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
    if (member == "erase" || member == "insert" || member == "erase_after" || member == "insert_after" ||
        member == "emplace" || member == "emplace_after" || member == "insert_range") {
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
  if (auto r = copyLoop(c, true)) {
    if (!*r) return Text(std::unexpected((*r).error()));
    return Text((*r)->index);
  }
  if (auto r = transformLoop(c)) {
    if (!*r) return Text(std::unexpected((*r).error()));
    return Text((*r)->index);
  }
  if (auto r = forEachCall(c)) return *r;
  if (auto r = transformReduceCall(c)) return *r;
  if (f != nullptr && !isa<CXXOperatorCallExpr>(c)) {  // SLV-224
    const std::string fn = f->getQualifiedNameAsString();
    if (fn == "std::replace" || fn == "std::replace_if" || fn == "std::remove" || fn == "std::remove_if" ||
        fn == "std::unique" || fn == "std::rotate" || fn == "std::_V2::rotate")
      if (auto r = arrayInPlace(c, fn == "std::_V2::rotate" ? std::string("std::rotate") : fn)) return *r;
  }
  if (auto r = algoCall(c)) return *r;
  return Text(fail("iterator operation " + (f != nullptr ? f->getQualifiedNameAsString() : std::string("call")) +
                   " (not translated yet)"));
}

// a < b med C++20-omskrivning (<=>) på iteratorer: indexen i samma behållare.
std::optional<Text> Translator::iterRelational(const CXXRewrittenBinaryOperator& rw) {
  CXXRewrittenBinaryOperator::DecomposedForm d = rw.getDecomposedForm();
  if (iterSpec(d.LHS->getType()) == nullptr || iterSpec(d.RHS->getType()) == nullptr) return std::nullopt;
  auto p = iterPair(d.LHS, d.RHS);
  if (!p) return Text(fail("comparison of " + p.error()));
  return Text("(" + p->first.index + " " + BinaryOperator::getOpcodeStr(d.Opcode).str() + " " + p->second.index +
              ")");
}

// a < b med C++20-omskrivning ((a <=> b) < 0) på strängar och vyer: tecknet
// av pork_s_compare. Operanderna är strängar, vyer eller literaler.
std::optional<Text> Translator::seqRelational(const CXXRewrittenBinaryOperator& rw) {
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
// With more variants, a call per combination of their indexes.
Text Translator::visit(const CallExpr& c) {
  if (c.getNumArgs() < 2) return fail("std::visit without a variant");
  const Expr* visitor = c.getArg(0)->IgnoreImplicit();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(visitor)) visitor = m->getSubExpr()->IgnoreImplicit();
  const LambdaExpr* le = dyn_cast<LambdaExpr>(visitor);
  const VarDecl* var = nullptr;
  // An overload set of lambdas (STN-40) is Stone: which lambda an alternative
  // calls is overload resolution, which the translation does not redo.
  if (le == nullptr && overloadSetOfLambdas(c.getArg(0))) return fail("std::visit with an overload set of lambdas");
  // The call of the visitor for one alternative (or combination). SLV-52:
  // the statements of an instance translated for this dispatch alone are
  // an arm (an instance translated before is called from elsewhere too).
  auto armCall = [&](const CXXMethodDecl& op, const std::vector<std::string>& args) -> Text {
    const std::size_t firstReach = out_.reach.size();
    TRY(call, lambdaCall(op, *le, var, args));
    if (out_.reach.size() > firstReach) {
      std::set<std::size_t> arm;
      for (std::size_t r = firstReach; r < out_.reach.size(); ++r) arm.insert(r);
      out_.dispatchArms.push_back(std::move(arm));
    }
    return call;
  };
  if (c.getNumArgs() > 2) {
    if (le == nullptr) {
      const auto* dr = dyn_cast<DeclRefExpr>(visitor->IgnoreParenImpCasts());
      var = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      if (var == nullptr || !lambdaVars_.contains(var)) return fail("std::visit without a lambda");
      le = lambdaVars_.at(var);
    }
    std::vector<std::string> vs;
    std::vector<std::vector<QualType>> alts;
    std::vector<std::size_t> counts;
    for (unsigned i = 1; i < c.getNumArgs(); ++i) {
      const auto* spec = variantSpec(c.getArg(i)->getType());
      if (spec == nullptr) return fail("std::visit over a non-variant");
      if (!isPath(c.getArg(i))) return fail("std::visit over a temporary");
      TRY(v, expr(c.getArg(i)));
      vs.push_back(v);
      alts.push_back(variantAlternatives(*spec));
      counts.push_back(alts.back().size());
    }
    std::vector<std::vector<std::size_t>> combos = visitCombinations(counts, 64);
    if (combos.empty()) return fail("std::visit over more than 64 combinations of alternatives");
    std::string out;
    for (std::size_t n = combos.size(); n-- > 0;) {
      std::vector<QualType> types;
      for (std::size_t i = 0; i < combos[n].size(); ++i) types.push_back(alts[i][combos[n][i]]);
      const CXXMethodDecl* op = callOperatorForAll(*le, types);
      if (op == nullptr) return fail("no lambda call operator for these alternatives");
      std::vector<std::string> args;
      std::string test;
      for (std::size_t i = 0; i < combos[n].size(); ++i) {
        std::string k = std::to_string(combos[n][i]);
        std::string slot = vs[i] + ".u.a" + k;
        args.push_back(viaPointer(op->getParamDecl(unsigned(i))->getType(), op) ? "&" + slot : slot);
        test += (test.empty() ? "" : " && ") + vs[i] + ".index == " + k + "ul";
      }
      TRY(call, armCall(*op, args));
      out = out.empty() ? call : "(" + test + " ? " + call + " : " + out + ")";
    }
    return out;
  }
  if (le == nullptr) {
    const auto* dr = dyn_cast<DeclRefExpr>(visitor->IgnoreParenImpCasts());
    var = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (var == nullptr || !lambdaVars_.contains(var)) return fail("std::visit without a lambda");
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
    TRY(call, armCall(*op, {arg}));
    out = out.empty() ? call : "(" + v + ".index == " + std::to_string(k) + "ul ? " + call + " : " + out + ")";
  }
  return out;
}

Text Translator::zero(QualType t) {
  TRY(ct, cType(t));
  bool compound = t.getCanonicalType()->getAsCXXRecordDecl() != nullptr || t->isArrayType();
  return compound ? "(" + ct + "){0}" : "((" + ct + ")0)";
}

// SLV-45: a std::string_view or a std::span of const elements inside an
// input (an element of a vector, a member of a pair, a field) has data of
// its own, as a view that is a parameter has (SLV-45, SLV-67): an object
// of the model's capacity, which outlives the call (it may be the value of
// a contract), with size at most the bound or the span's extent. Views
// that read the same characters in the program are separate here, which
// changes nothing as nothing is written through them. The fuzzer runs the
// program and makes such a view empty. A span of elements that may be
// written is left as it was. Nothing for another type.
std::optional<std::string> Translator::viewInInput(QualType t, const std::string& path) {
  const auto* spanSpec = silverSpanSpec(t);
  const auto* view = viewSpec(t);
  if (spanSpec == nullptr && view == nullptr) return std::nullopt;
  QualType et = spanSpec != nullptr ? spanElement(*spanSpec) : ctx_.CharTy;
  if (spanSpec != nullptr && !spanSpec->getTemplateArgs()[0].getAsType().isConstQualified()) return std::string();
  auto ect = cType(et.getUnqualifiedType());
  if (!ect) return std::string();  // the error is in out_ already (fail)
  std::optional<uint64_t> extent = spanSpec != nullptr ? spanExtent(*spanSpec) : std::nullopt;
  std::string room = extent ? std::to_string(*extent) + "ul" : arrayCap();
  std::string size = extent ? "== " + std::to_string(*extent) + "ul" : "<= " + inputBound();
  if (!extent) {
    out_.assumptions.insert(std::string(view != nullptr ? "std::string_view" : "std::span") + " size <= " +
                            std::to_string(options_.vectorBound));
    out_.bounded = true;
    otherBound_ = true;
  }
  out_.decls.emplace_back("proto:malloc", "void *malloc(unsigned long);\n");
  std::string out = "#ifdef PORK_FUZZ_H\n  " + path + ".size = 0;\n  " + path + ".data = 0;\n#else\n  __CPROVER_assume(" +
                    path + ".size " + size + ");\n  " + path + ".data = (" + *ect + " *)malloc(" + room + " * sizeof(" +
                    *ect + "));\n  __CPROVER_assume(" + path + ".data != 0);\n";
  std::string k = "pork_k" + std::to_string(++loops_);
  std::string inner = assumeValid(et, "((" + *ect + " *)" + path + ".data)[" + k + "]");
  if (!inner.empty())
    out += "  for (unsigned long " + k + " = 0; " + k + " < " + room + "; ++" + k + ") {\n" + inner + "  }\n";
  return out + "#endif\n";
}

// SLV-19: the invariants of the objects inside an object of type t (not
// its own): in its fields, the elements of a std::array or std::vector, the
// value of an engaged std::optional, at any depth. A C condition ("" when
// there are none); `types` gets the names of the types whose invariants it
// calls. The elements of a vector are those below its size.
std::string Translator::nestedInvariants(QualType t, const std::string& value, std::set<std::string>& types,
                                         unsigned depth, bool viaReferences) {
  if (depth > 8) return "";
  t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
  // the object itself, at a deeper level
  auto whole = [&](QualType et, const std::string& v) {
    std::string out;
    if (const CXXMethodDecl* inv = invariantOf(et); inv != nullptr && !invariantHelper(*inv, fd_)) {
      out_.contractCallees.insert(usrOf(*inv));
      types.insert(inv->getParent()->getQualifiedNameAsString());
      out = cFunctionName(*inv) + "(" + (constSelfPointer(*inv) ? "&(" + v + ")" : v) + ")";
    }
    // The objects inside first: the invariant assumes theirs on entry.
    std::string inner = nestedInvariants(et, v, types, depth + 1, viaReferences);
    if (inner.empty()) return out;
    return out.empty() ? inner : inner + " && " + out;
  };
  auto each = [&](QualType et, const std::string& data, const std::string& n, const std::string& limit = "") {
    std::string k = "pork_i" + std::to_string(++loops_);
    std::string inner = whole(et, data + "[" + k + "]");
    if (inner.empty()) return std::string();
    // A symbolic size alone makes CBMC expand the invariant up to --unwind.
    // Keep the model limit visible in the loop and reject oversized sequences
    // so checking a prefix can never establish the whole invariant.
    std::string cap = limit.empty() ? "" : k + " < " + limit + " && ";
    std::string complete = limit.empty() ? "" : " && " + n + " <= " + limit;
    return "({ _Bool pork_ok = 1; for (unsigned long " + k + " = 0; " + cap + "pork_ok && " + k + " < " + n +
           "; ++" + k + ") pork_ok = " + inner + "; pork_ok" + complete + "; })";
  };
  if (const auto* at = ownedArray(t))
    return each(at->getElementType(), "(" + value + ").v", llvm::toString(at->getSize(), 10, false) + "ul");
  const auto* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return "";
  if (const auto* spec = optionalSpec(rd)) {
    std::string inner = whole(optionalValue(*spec), "(" + value + ").v");
    return inner.empty() ? "" : "(!(" + value + ").has || " + inner + ")";
  }
  if (const auto* spec = sequenceSpec(rd)) {
    auto et = cType(optionalValue(*spec));
    if (!et) return "";
    return each(optionalValue(*spec), "((" + *et + " *)(" + value + ").data)", "(" + value + ").size",
                seqLimit(*spec));
  }
  if (pork::library::systemDeclaration(*rd)) return "";
  std::string out;
  for (const FieldDecl* f : allFields(*rd->getDefinition())) {
    if (owning_.owning(f)) continue;
    std::string inner;
    if (const auto* ref = f->getType()->getAs<LValueReferenceType>()) {
      // SLV-19: the object a context reference reaches (as havocInto: not a
      // port, which has no fields of its own here).
      if (!viaReferences) continue;
      QualType pt = ref->getPointeeType();
      const CXXRecordDecl* prd = pt->getAsCXXRecordDecl();
      if (prd == nullptr || !prd->hasDefinition() || prd->getDefinition()->isPolymorphic()) continue;
      inner = whole(pt, "(*(" + value + ")." + f->getNameAsString() + ")");
    } else {
      inner = whole(f->getType(), "(" + value + ")." + f->getNameAsString());
    }
    if (!inner.empty()) out += (out.empty() ? "" : " && ") + inner;
  }
  return out;
}

std::string Translator::invariantCondition(QualType t, const std::string& value) {
  std::set<std::string> types;
  std::string out;
  if (const CXXMethodDecl* inv = invariantOf(t); inv != nullptr && !invariantHelper(*inv, fd_)) {
    out_.contractCallees.insert(usrOf(*inv));
    out = cFunctionName(*inv) + "(" + (constSelfPointer(*inv) ? "&(" + value + ")" : value) + ")";
  }
  std::string nested = nestedInvariants(t, value, types, 0, true);
  if (nested.empty()) return out;
  return out.empty() ? nested : nested + " && " + out;  // the objects inside first, as in nestedInvariants
}

// Antaganden om godtyckliga indata: flyttal ändliga, enums inom sitt intervall.
std::string Translator::assumeValid(QualType t, const std::string& path) {
  t = t.getCanonicalType();
  if (QualType c = adaptedContainer(t); !c.isNull()) return assumeValid(c, path);  // SLV-168
  if (isOrdering(t)) return "  __CPROVER_assume(" + path + " >= -1 && " + path + " <= 1);\n";
  if (std::optional<std::string> view = viewInInput(t, path)) return *view;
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
  if (const auto* spec = complexSpec(t)) {  // SLV-236: finite parts, as a floating-point input
    QualType et = spec->getTemplateArgs()[0].getAsType();
    return assumeValid(et, path + ".re") + assumeValid(et, path + ".im");
  }
  if (const auto* spec = assocSpec(t)) return assocValid(*spec, path);
  if (const auto* spec = uniqueSpec(t); spec != nullptr && uniqueArrayElement(*spec) != nullptr) {
    // SLV-146: an array of at most the bound elements, like a std::vector.
    QualType et(uniqueArrayElement(*spec), 0);
    std::string k = "pork_k" + std::to_string(++loops_);
    std::string inner = assumeValid(et, path + ".data[" + k + "]");
    std::string out = "  __CPROVER_assume(" + path + ".size <= " + inputBound() + ");\n";
    if (!inner.empty())
      out += "  for (unsigned long " + k + " = 0; " + k + " < " + bound() + "; ++" + k + ") {\n" + inner + "  }\n";
    return out;
  }
  if (const auto* spec = indirectSpec(t)) {  // SLV-148: as std::unique_ptr
    std::string inner = assumeValid(spec->getTemplateArgs()[0].getAsType(), path + ".v");
    if (inner.empty()) return "";
    return "  if (" + path + ".has) {\n" + inner + "  }\n";
  }
  if (const auto* spec = uniqueSpec(t)) {
    if (polymorphicPointee(t) != nullptr) return "";  // SLV-190: only has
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
    // SLV-147: an inplace_vector<T, N> has at most N elements; with N <=
    // --vector-bound that is no bound of the model.
    std::string most;
    if (auto n = inplaceCapacity(*spec); n && *n <= options_.vectorBound) {
      most = std::to_string(*n) + "ul";
    } else {
      most = inputBound();
      if (n) most = "(" + most + " < " + std::to_string(*n) + "ul ? " + most + " : " + std::to_string(*n) + "ul)";
    }
    std::string out;
    // Keep the original bound and backing storage. The extra assumption
    // is active only in a separate existential query for a record vector.
    if (options_.smallWitness && options_.vectorBound > 1 && vectorSpec(spec) &&
        optionalValue(*spec)->isRecordType() && !path.contains('[') &&
        TranslationHarness::witnessPath(path))
      out = "#ifdef PORK_SINGLE_INPUT\n  __CPROVER_assume(" + path + ".size == 1ul);\n#endif\n";
    out += "  __CPROVER_assume(" + path + ".size <= " + most + ");\n";
    if (!inner.empty())
      out += "  for (unsigned long " + k + " = 0; " + k + " < " + seqLimit(*spec) + "; ++" + k + ") {\n" + inner + "  }\n";
    return out;
  }
  std::string out;
  // SLV-201: a struct of C: its observing pointer fields, also in a struct
  // or an array field (its other fields need no assumption in C).
  if (const auto* rd = dyn_cast_or_null<RecordDecl>(tag);
      rd != nullptr && !isa<CXXRecordDecl>(rd) && !rd->isUnion() && rd->getDefinition() != nullptr)
    for (const FieldDecl* f : rd->getDefinition()->fields()) {
      std::string field = path + "." + f->getNameAsString();
      if (observedPointer(f)) out += observedPointerInput(f->getType(), field);
      else if (cObservingArray(*f)) {  // STN-260: each element of `const T *p[N]`
        const auto* at = ctx_.getAsConstantArrayType(f->getType());
        if (observedPointee(at->getElementType()))
          for (std::uint64_t k = 0; k < at->getSize().getZExtValue(); ++k)
            out += observedPointerInput(at->getElementType(), field + ".v[" + std::to_string(k) + "]");
      } else if (f->getType()->isRecordType() || (f->getType()->isArrayType() &&
                                                 f->getType()->getBaseElementTypeUnsafe()->isRecordType()))
        out += assumeValid(f->getType(), field);
    }
  if (const auto* rd = dyn_cast_or_null<CXXRecordDecl>(tag); rd != nullptr && rd->getDefinition())
    for (const FieldDecl* f : allFields(*rd->getDefinition())) {
      std::string field = path + "." + f->getNameAsString();
      // SLV-201: also when this function does not read it: a callee may.
      if (observedPointer(f)) {
        out += observedPointerInput(f->getType(), field);
        continue;
      }
      if (reads_ != nullptr && !reads_->contains(f)) continue;  // läses inte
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
        if (const auto* length = arrayLength(*f)) {
          std::string n = path + "." + length->getNameAsString();
          out += "  __CPROVER_assume(" + n + " <= " + inputBound() + " && " + field +
                 ".size == " + n + " && (" + field + ".has || !" + n + "));\n";
          continue;
        }
        std::string inner = assumeValid(f->getType()->getPointeeType(), field + ".v");
        if (!inner.empty()) out += "  if (" + field + ".has) {\n" + inner + "  }\n";
        continue;
      }
      out += assumeValid(f->getType(), field);
    }
  return out;
}

// SLV-48: v.begin(), v.cbegin(), v.end() or v.cend() of a std::string_view
// that is a stable path, written in place: its iterator is a const char*,
// a position in the view as for a std::string. Else nullptr.
const CXXMemberCallExpr* Translator::viewIterCall(const Expr* e) const {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
  if (mc == nullptr || mc->getNumArgs() != 0 || mc->getMethodDecl() == nullptr) return nullptr;
  const CXXMethodDecl* md = mc->getMethodDecl();
  if (viewSpec(ctx_.getCanonicalTagType(md->getParent())) == nullptr) return nullptr;
  std::string m = memberName(*md);
  if (m != "begin" && m != "cbegin" && m != "end" && m != "cend") return nullptr;
  return stablePath(mc->getImplicitObjectArgument()) ? mc : nullptr;
}

// SLV-48: *v.begin(), and == and != of two such positions in the same view
// (Stone takes no other pointer operation on them).
std::optional<Text> Translator::viewIterExpr(const Expr* e) {
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_Deref) {
    if (const CXXMemberCallExpr* mc = viewIterCall(u->getSubExpr())) return iterDeref(mc);
    return std::nullopt;
  }
  const auto* b = dyn_cast<BinaryOperator>(e);
  if (b == nullptr || !b->isEqualityOp()) return std::nullopt;
  const CXXMemberCallExpr* l = viewIterCall(b->getLHS());
  const CXXMemberCallExpr* r = viewIterCall(b->getRHS());
  if (l == nullptr || r == nullptr) return std::nullopt;
  auto p = iterPair(l, r);
  if (!p) return Text(fail("comparison of " + p.error()));
  return Text("(" + p->first.index + " " + b->getOpcodeStr().str() + " " + p->second.index + ")");
}

// SLV-48: s.rbegin(), s.crbegin(), s.rend() or s.crend() of a std::string or
// std::string_view that is a stable path, written in place: the position
// of its base() ([reverse.iterators]): rbegin() is size, rend() is 0, and
// the element is the one before it. std::nullopt when e is no such call.
std::optional<std::expected<Translator::Iter, std::string>> Translator::reverseIterOf(const Expr* e) {
  for (;;) {
    e = e->IgnoreParens();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* bt = dyn_cast<CXXBindTemporaryExpr>(e)) e = bt->getSubExpr();
    else if (const auto* ic = dyn_cast<ImplicitCastExpr>(e);
             ic != nullptr && (ic->getCastKind() == CK_NoOp || ic->getCastKind() == CK_ConstructorConversion))
      e = ic->getSubExpr();
    else break;
  }
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
  if (mc == nullptr || mc->getNumArgs() != 0 || mc->getMethodDecl() == nullptr) return std::nullopt;
  const CXXMethodDecl* md = mc->getMethodDecl();
  QualType owner = ctx_.getCanonicalTagType(md->getParent());
  if (stringSpec(owner) == nullptr && viewSpec(owner) == nullptr) return std::nullopt;
  std::string m = memberName(*md);
  bool first = m == "rbegin" || m == "crbegin";
  if (!first && m != "rend" && m != "crend") return std::nullopt;
  const Expr* object = mc->getImplicitObjectArgument();
  if (!stablePath(object))
    return fail("reverse iterator into a string that is not a variable or field (not translated yet)");
  if (!first) return Iter{object, "0ul"};
  auto o = expr(object);
  if (!o) return std::unexpected(o.error());
  return Iter{object, "(" + *o + ").size"};
}

// SLV-48: *r of a reverse iterator written in place is the element before
// its base, which must not be 0 (r != rend()); == and != compare the bases.
std::optional<Text> Translator::reverseIterCall(const CallExpr& c) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  if (oc == nullptr) return std::nullopt;
  OverloadedOperatorKind op = oc->getOperator();
  if (op == OO_Star && c.getNumArgs() == 1) {
    auto it = reverseIterOf(c.getArg(0));
    if (!it) return std::nullopt;
    if (!*it) return Text(std::unexpected(it->error()));
    TRY(o, expr((*it)->container));
    std::string k = "pork_ri" + std::to_string(++loops_);
    std::string msg = iterMessage(**it, "operator*", "it != rend()");
    if (std::size_t at = msg.find("::iterator::"); at != std::string::npos)
      msg.replace(at, 12, "::reverse_iterator::");
    return Text("(*({ unsigned long " + k + " = " + (*it)->index + "; __CPROVER_assert(" + k + " > 0, " +
                quoted(msg) + "); &" + o + ".data[" + k + " > 0 && " + k + " <= " + o + ".size ? " + k + " - 1 : 0]; }))");
  }
  if ((op != OO_EqualEqual && op != OO_ExclaimEqual) || c.getNumArgs() != 2) return std::nullopt;
  std::string cmp = op == OO_EqualEqual ? "==" : "!=";
  auto a = reverseIterOf(c.getArg(0));
  auto b = reverseIterOf(c.getArg(1));
  if (!a || !b) return std::nullopt;
  if (!*a) return Text(std::unexpected(a->error()));
  if (!*b) return Text(std::unexpected(b->error()));
  TRY(ca, expr((*a)->container));
  TRY(cb, expr((*b)->container));
  if (ca != cb) return Text(fail("comparison of reverse iterators into different strings"));
  return Text("(" + (*a)->index + " " + cmp + " " + (*b)->index + ")");
}

}  // namespace pork::ctranslate
