// The translation to C: iterator operations and comparisons.
#include "Translator.hpp"
#include "LibraryOrigin.hpp"

using namespace clang;

namespace pork::ctranslate {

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
