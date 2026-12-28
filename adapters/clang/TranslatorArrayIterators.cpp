// The translation to C: iterators of a std::array (SLV-134).
//
// std::array<T, N>::iterator is `T*`. Stone lets it be stepped as an
// iterator class is (STN-39) and leaves whether the position exists to
// Silver. Here a local iterator is an index into the array's model (`.v`,
// SLV-44), with the array known from where the position was formed:
//
//   - forming a position (`a.begin() + k`, `it += k`, `++it`, `--it`,
//     std::next, std::prev) checks that it is in [begin(), end()], 0 <= index
//     <= N ([expr.add]/4: already forming one beyond the end is undefined);
//   - `*it` and `it->m` check index < N;
//   - a position passed to a function checks index < N: the function's proof
//     has its pointer parameter point at an object (SLV-50);
//   - == and != compare the indexes of positions into the same array.
//
// Any other use of such an iterator (a parameter, a return value, a capture
// by a lambda, a pointer to another array) stays untranslated, so no
// position leaves the index model unchecked.
#include "LibraryOrigin.hpp"
#include "Translator.hpp"
#include "Lookup.hpp"

#include "StdIterator.hpp"

using namespace clang;

namespace pork::ctranslate {

namespace {

bool partitionPosition(const CallExpr& c) {
  const auto* f = c.getDirectCallee();
  if (!f || c.getNumArgs() != 3 || !library::systemDeclaration(*f)) return false;
  std::string n = f->getQualifiedNameAsString();
  return n == "std::partition" || n == "std::stable_partition" || n == "std::partition_point";
}

bool midpointPosition(const CallExpr& c) {
  const auto* f = c.getDirectCallee();
  return f && c.getNumArgs() == 2 && f->getQualifiedNameAsString() == "std::midpoint" &&
         library::systemDeclaration(*f) && c.getType()->isPointerType();
}

const Expr* peelPosition(const Expr* e) {
  for (;;) {
    e = strip(e);
    if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_LValueToRValue) {
      e = c->getSubExpr();
    } else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) {
      e = m->getSubExpr();
    } else {
      return e;
    }
  }
}

std::string arrayIterMessage(const std::string& op, const std::string& cond) {
  return "precondition of 'std::array::iterator::" + op + "': " + cond;
}

}  // namespace

// a.begin(), a.end(), a.cbegin(), a.cend(), std::begin(a), std::end(a),
// std::cbegin(a), std::cend(a) on a std::array<T, N>: the array and whether
// it is the end.
std::optional<std::pair<const Expr*, bool>> Translator::arrayEnd(const Expr* e) const {
  e = peelPosition(e);
  if (!e->getType()->isPointerType()) return std::nullopt;
  const Expr* object = nullptr;
  std::string name;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
    const CXXMethodDecl* md = mc->getMethodDecl();
    if (md == nullptr || mc->getNumArgs() != 0) return std::nullopt;
    name = md->getNameAsString();
    object = mc->getImplicitObjectArgument();
  } else if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && c->getNumArgs() == 1) {
    const FunctionDecl* f = c->getDirectCallee();
    if (f == nullptr || !library::inStdNamespace(*f)) return std::nullopt;
    name = f->getNameAsString();
    object = c->getArg(0);
  } else {
    return std::nullopt;
  }
  if (name != "begin" && name != "cbegin" && name != "end" && name != "cend") return std::nullopt;
  if (stdArraySpec(object->getType().getNonReferenceType().getCanonicalType()) == nullptr) return std::nullopt;
  return std::pair{object, name == "end" || name == "cend"};
}

// Is e a position that arrayPosition reads? Without translating it.
bool Translator::isArrayPosition(const Expr* e) const {
  e = peelPosition(e);
  if (!e->getType()->isPointerType()) return false;
  if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
    const auto* vd = dyn_cast<VarDecl>(d->getDecl());
    return vd != nullptr && arrayIters_.contains(vd);
  }
  if (const auto* c = dyn_cast<CallExpr>(e); c && partitionPosition(*c))
    return isArrayPosition(c->getArg(0));
  if (const auto* c = dyn_cast<CallExpr>(e); c && midpointPosition(*c))
    return isArrayPosition(c->getArg(0)) && isArrayPosition(c->getArg(1));
  if (arrayEnd(e)) return true;
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && (b->getOpcode() == BO_Add || b->getOpcode() == BO_Sub))
    return b->getLHS()->getType()->isPointerType() ? isArrayPosition(b->getLHS())
                                                   : b->getOpcode() == BO_Add && isArrayPosition(b->getRHS());
  if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && c->getDirectCallee() != nullptr &&
                                             (c->getDirectCallee()->getQualifiedNameAsString() == "std::transform" ||
                                              prefixSum(*c))) {
    const unsigned a0 = policyFirst(*c) ? 1 : 0;  // SLV-112: d_first + (last - first)
    const unsigned n = c->getNumArgs();
    if (prefixSum(*c)) return isArrayPosition(c->getArg(2));
    return (n == a0 + 4 || n == a0 + 5) && isArrayPosition(c->getArg(n - 2));
  }
  if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && c->getNumArgs() >= 1 && c->getNumArgs() <= 2) {
    const FunctionDecl* f = c->getDirectCallee();
    return f != nullptr && library::inStdNamespace(*f) && (hasName(f, "next") || hasName(f, "prev")) &&
           isArrayPosition(c->getArg(0));
  }
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->isIncrementDecrementOp())
    return isArrayPosition(u->getSubExpr());
  if (const auto* b = dyn_cast<BinaryOperator>(e);
      b != nullptr && (b->getOpcode() == BO_Assign || b->getOpcode() == BO_AddAssign || b->getOpcode() == BO_SubAssign))
    return isArrayPosition(b->getLHS());
  return false;
}

// A position in a std::array: nullopt when e is none (another pointer), an
// error when it is one that is not translated.
std::optional<std::expected<Translator::ArrayPos, std::string>> Translator::arrayPosition(const Expr* e) {
  using Result = std::expected<ArrayPos, std::string>;
  e = peelPosition(e);
  if (!e->getType()->isPointerType()) return std::nullopt;
  if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
    const auto* vd = dyn_cast<VarDecl>(d->getDecl());
    auto it = vd != nullptr ? arrayIters_.find(vd) : arrayIters_.end();
    if (it == arrayIters_.end()) return std::nullopt;
    return Result(ArrayPos{it->second.first, it->second.second, varName(*vd)});
  }
  if (auto end = arrayEnd(e)) {
    const ConstantArrayType* at = ownedArray(end->first->getType());
    // SLV-134: a std::array of size 0 has begin() == end() at index 0; its
    // C struct keeps one unused element (SLV-79), and every read through a
    // position checks index < 0, so each is a finding.
    if (at == nullptr) return Result(fail("iterator of a std::array (not translated yet)"));
    if (!stablePath(end->first))
      return Result(fail("iterator into a std::array that is not a variable or field (not translated yet)"));
    std::uint64_t n = at->getSize().getZExtValue();
    return Result(ArrayPos{end->first, n, end->second ? std::to_string(n) + "l" : std::string("0l")});
  }
  if (const auto* c = dyn_cast<CallExpr>(e); c && midpointPosition(*c)) {
    auto a = arrayPosition(c->getArg(0));
    auto b = arrayPosition(c->getArg(1));
    if (!a || !*a) return a;
    if (!b || !*b) return b;
    TRY(x, expr((*a)->array));
    TRY(y, expr((*b)->array));
    if (x != y) return Result(fail("std::midpoint of different arrays"));
    std::string i = "pork_mid" + std::to_string(++loops_);
    return Result(ArrayPos{(*a)->array, (*a)->n, "({ long " + i + " = " + (*a)->index + "; " + i +
                           " + ((" + (*b)->index + ") - " + i + ") / 2l; })"});
  }
  // it + n, n + it, it - n
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && (b->getOpcode() == BO_Add || b->getOpcode() == BO_Sub)) {
    bool left = b->getLHS()->getType()->isPointerType();
    if (!left && b->getOpcode() == BO_Sub) return std::nullopt;
    auto p = arrayPosition(left ? b->getLHS() : b->getRHS());
    if (!p || !*p) return p;
    const std::string op = b->getOpcode() == BO_Add ? "operator+" : "operator-";
    auto moved = arrayMove(**p, left ? b->getRHS() : b->getLHS(), b->getOpcode() == BO_Sub, op);
    if (!moved) return Result(std::unexpected(moved.error()));
    return Result(ArrayPos{(*p)->array, (*p)->n, *moved});
  }
  if (const auto* c = dyn_cast<CallExpr>(e); c && partitionPosition(*c)) {
    auto first = arrayPosition(c->getArg(0));
    if (!first || !*first) return first;
    auto pos = partitionRange(*c, c->getDirectCallee()->getQualifiedNameAsString());
    if (!pos) return Result(std::unexpected(pos.error()));
    return Result(ArrayPos{(*first)->array, (*first)->n, "(long)" + pos->index});
  }
  // SLV-112: std::transform into a std::array: d_first + (last - first),
  // which its precondition keeps in [0, N].
  if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && c->getDirectCallee() != nullptr &&
                                             (c->getDirectCallee()->getQualifiedNameAsString() == "std::transform" ||
                                              prefixSum(*c))) {
    const bool partial = prefixSum(*c);
    const unsigned a0 = policyFirst(*c) ? 1 : 0;
    const unsigned n = c->getNumArgs();  // d_first is the one before op, or the third
    if (!partial && n != a0 + 4 && n != a0 + 5) return std::nullopt;
    auto d = arrayPosition(c->getArg(partial ? 2 : n - 2));
    if (!d || !*d) return d;
    auto t = transformLoop(*c, true);
    if (!t) return std::nullopt;
    if (!*t) return Result(std::unexpected(t->error()));
    return Result(ArrayPos{(*d)->array, (*d)->n, "(long)" + (*t)->index});
  }
  // std::next(it, n), std::prev(it, n)
  if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && c->getNumArgs() >= 1 && c->getNumArgs() <= 2) {
    const FunctionDecl* f = c->getDirectCallee();
    if (f == nullptr || !library::inStdNamespace(*f) || (!hasName(f, "next") && !hasName(f, "prev")))
      return std::nullopt;
    auto p = arrayPosition(c->getArg(0));
    if (!p || !*p) return p;
    const Expr* n = c->getNumArgs() == 2 && !isa<CXXDefaultArgExpr>(c->getArg(1)) ? c->getArg(1) : nullptr;
    auto moved = arrayMove(**p, n, f->getName() == "prev", "std::" + f->getName().str());
    if (!moved) return Result(std::unexpected(moved.error()));
    return Result(ArrayPos{(*p)->array, (*p)->n, *moved});
  }
  // ++it, it++, --it, it--, it = x, it += n, it -= n as a value
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->isIncrementDecrementOp()) {
    auto t = arrayIterUnary(*u);
    if (!t) return std::nullopt;
    if (!*t) return Result(std::unexpected(t->error()));
    auto p = arrayPosition(u->getSubExpr());
    return Result(ArrayPos{(*p)->array, (*p)->n, **t});
  }
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->isAssignmentOp()) {
    auto t = arrayIterAssign(*b);
    if (!t) return std::nullopt;
    if (!*t) return Result(std::unexpected(t->error()));
    auto p = arrayPosition(b->getLHS());
    return Result(ArrayPos{(*p)->array, (*p)->n, **t});
  }
  return std::nullopt;
}

// The index of p moved n steps (n null: one), checked to be in [0, N].
// p's index is in [0, N] already, so n is first checked against N: the sum
// can then not overflow, also for an n near the limits of its type.
Text Translator::arrayMove(const ArrayPos& p, const Expr* n, bool back, const std::string& op) {
  std::string k = std::to_string(++loops_);
  std::string at = "pork_pa" + k, s = "pork_ps" + k, r = "pork_pr" + k;
  std::string bound = std::to_string(p.n) + "l";
  std::string message = quoted(op.starts_with("std::") ? "precondition of '" + op + "': the result is in [begin(), end()]"
                                                       : arrayIterMessage(op, "the result is in [begin(), end()]"));
  std::string head = "({ long " + at + " = " + p.index + "; ";
  std::string sum;
  if (n == nullptr) {
    sum = "long " + r + " = " + at + (back ? " - 1" : " + 1") + "; ";
  } else {
    if (!n->getType()->isIntegerType()) return fail(op + " with a step that is not an integer");
    TRY(x, expr(n));
    if (n->getType()->isUnsignedIntegerType()) {
      head += "unsigned long long " + s + " = " + x + "; ";
      sum = "long " + r + " = " + s + " <= (unsigned long long)" + bound + " ? " + at + (back ? " - " : " + ") +
            "(long)" + s + " : -1l; ";
    } else {
      head += "long long " + s + " = " + x + "; ";
      sum = "long " + r + " = " + s + " >= -" + bound + " && " + s + " <= " + bound + " ? " + at +
            (back ? " - " : " + ") + "(long)" + s + " : -1l; ";
    }
  }
  return head + sum + "__CPROVER_assert(" + r + " >= 0l && " + r + " <= " + bound + ", " + message + "); " + r + "; })";
}

// The element at p, checked to exist: an lvalue.
Text Translator::arrayElement(const ArrayPos& p, const std::string& op) {
  TRY(a, expr(p.array));
  std::string k = "pork_pe" + std::to_string(++loops_);
  std::string n = std::to_string(p.n) + "ul";
  return "(*({ long " + k + " = " + p.index + "; __CPROVER_assert((unsigned long)" + k + " < " + n + ", " +
         quoted(arrayIterMessage(op, "it != end()")) + "); &" + a + ".v[(unsigned long)" + k + " < " + n + " ? " +
         k + " : 0]; }))";
}

// `auto it = a.begin() + k;`: a local iterator of a std::array is its index.
// It is not translated when a lambda captures it, since the lambda's C
// function would take it as a pointer.
std::optional<Text> Translator::arrayIterLocal(const VarDecl& vd) {
  if (vd.getInit() == nullptr) return std::nullopt;
  // `auto e = std::transform(...)` into a std::array: e's type is the
  // template parameter's, `int *` without the iterator's name (SLV-112).
  const auto* call = dyn_cast<CallExpr>(peelPosition(vd.getInit()));
  const bool transformed = call != nullptr && call->getDirectCallee() != nullptr &&
                           (call->getDirectCallee()->getQualifiedNameAsString() == "std::transform" ||
                            prefixSum(*call) || partitionPosition(*call) || midpointPosition(*call)) &&
                           vd.getType()->isPointerType() && isArrayPosition(vd.getInit());
  if (!isStdIteratorPointer(vd.getType()) && !transformed) return std::nullopt;
  auto p = arrayPosition(vd.getInit());
  if (!p) return std::nullopt;
  if (!*p) return Text(std::unexpected(p->error()));
  bool captured = false;
  std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
    if (s == nullptr || captured) return;
    if (const auto* le = dyn_cast<LambdaExpr>(s))
      for (const LambdaCapture& cap : le->captures())
        if (cap.capturesVariable() && cap.getCapturedVar() == &vd) captured = true;
    for (const Stmt* c : s->children()) scan(c);
  };
  scan(fd_.getBody());
  if (captured)
    return Text(fail("std::array iterator '" + vd.getNameAsString() + "' captured by a lambda (not translated yet)"));
  arrayIters_[&vd] = {(*p)->array, (*p)->n};
  return Text("long " + varName(vd) + " = " + (*p)->index + ";\n");
}

// ++it, it++, --it, it-- on a local iterator of a std::array.
std::optional<Text> Translator::arrayIterUnary(const UnaryOperator& u) {
  if (!u.isIncrementDecrementOp()) return std::nullopt;
  const auto* d = dyn_cast<DeclRefExpr>(peelPosition(u.getSubExpr()));
  const auto* vd = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
  if (vd == nullptr || !arrayIters_.contains(vd)) return std::nullopt;
  auto p = arrayPosition(u.getSubExpr());
  bool inc = u.isIncrementOp();
  std::string name = varName(*vd);
  std::string bound = std::to_string((*p)->n) + "l";
  std::string check = "__CPROVER_assert(" + name + (inc ? " < " + bound : " > 0l") + ", " +
                      quoted(arrayIterMessage(inc ? "operator++" : "operator--",
                                              inc ? "it != end()" : "it != begin()")) + "); ";
  if (u.isPrefix()) return Text("({ " + check + name + (inc ? " += 1l" : " -= 1l") + "; " + name + "; })");
  std::string old = "pork_po" + std::to_string(++loops_);
  return Text("({ long " + old + " = " + name + "; " + check + name + (inc ? " += 1l" : " -= 1l") + "; " + old + "; })");
}

// it = x, it += n, it -= n on a local iterator of a std::array; x a
// position into the same array.
std::optional<Text> Translator::arrayIterAssign(const BinaryOperator& b) {
  BinaryOperatorKind op = b.getOpcode();
  if (op != BO_Assign && op != BO_AddAssign && op != BO_SubAssign) return std::nullopt;
  const auto* d = dyn_cast<DeclRefExpr>(peelPosition(b.getLHS()));
  const auto* vd = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
  if (vd == nullptr || !arrayIters_.contains(vd)) return std::nullopt;
  auto p = arrayPosition(b.getLHS());
  std::string name = varName(*vd);
  if (op != BO_Assign) {
    auto moved = arrayMove(**p, b.getRHS(), op == BO_SubAssign, op == BO_AddAssign ? "operator+=" : "operator-=");
    if (!moved) return Text(std::unexpected(moved.error()));
    return Text("(" + name + " = " + *moved + ")");
  }
  auto x = arrayPosition(b.getRHS());
  if (!x) return Text(fail("assignment to std::array iterator '" + vd->getNameAsString() + "' (not translated yet)"));
  if (!*x) return Text(std::unexpected(x->error()));
  TRY(to, expr((*p)->array));
  TRY(from, expr((*x)->array));
  if (to != from) return Text(fail("assignment of an iterator into another std::array (not translated yet)"));
  return Text("(" + name + " = " + (*x)->index + ")");
}

// SLV-216: std::advance(it, n) on a local iterator of a std::array is
// `it += n` ([iterator.operations]: for a random access iterator it is
// `i += n`), with the same check that the result is in [begin(), end()].
std::optional<Text> Translator::arrayAdvance(const CallExpr& c) {
  const FunctionDecl* f = c.getDirectCallee();
  if (f == nullptr || f->getQualifiedNameAsString() != "std::advance" || c.getNumArgs() != 2) return std::nullopt;
  const auto* d = dyn_cast<DeclRefExpr>(peelPosition(c.getArg(0)));
  const auto* vd = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
  if (vd == nullptr || !arrayIters_.contains(vd)) return std::nullopt;
  auto p = arrayPosition(c.getArg(0));
  if (!p) return std::nullopt;
  if (!*p) return Text(std::unexpected(p->error()));
  auto moved = arrayMove(**p, c.getArg(1), false, "std::advance");
  if (!moved) return Text(std::unexpected(moved.error()));
  return Text("((void)(" + varName(*vd) + " = " + *moved + "))");
}

std::optional<std::expected<Translator::ArrayPlace, std::string>> Translator::arrayPlace(const Expr* e) {
  if (auto p = array_positions::position(e, ctx_); p && !p->runTimeLength()) {
    auto o = expr(p->array);
    if (!o) return std::unexpected(o.error());
    return ArrayPlace{*o, std::to_string(p->at) + "ul", std::to_string(*p->length) + "ul", p->element};
  }
  auto ap = arrayPosition(e);
  if (!ap) return std::nullopt;
  if (!*ap) return std::unexpected(ap->error());
  const ConstantArrayType* at = ownedArray((*ap)->array->getType());
  if (at == nullptr) return std::nullopt;
  auto o = expr((*ap)->array);
  if (!o) return std::unexpected(o.error());
  return ArrayPlace{*o, "(unsigned long)(" + (*ap)->index + ")", std::to_string((*ap)->n) + "ul",
                    at->getElementType()};
}

// The declaration of a C variable `name` holding e, evaluated once, in e's
// own type.
Text Translator::valueOnce(const Expr* e, const std::string& name) {
  TRY(ct, cType(e->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType()));
  TRY(x, expr(e));
  return ct + " " + name + " = " + x + "; ";
}

// SLV-217: std::fill_n(first, n, value) and std::copy_n(first, n, result)
// over places in arrays of fixed size, as a statement: for n > 0 the n
// places from first (and from result) must exist ([alg.fill], [alg.copy]),
// which a run-time n or position makes Silver's to check; n <= 0 does
// nothing. copy_n within one array is not translated (the standard gives
// no order for overlapping places).
std::optional<Text> Translator::arrayCountCall(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXOperatorCallExpr>(c)) return std::nullopt;
  const std::string n = fd->getQualifiedNameAsString();
  if (n == "std::copy" || n == "std::copy_backward" || n == "std::reverse_copy" ||
      (n == "std::move" && c.getNumArgs() == 3))  // SLV-223: move of scalars is a copy
    return arrayCopy(c, n);
  if (n == "std::copy_if") return arrayCopyVariant(c, n);
  if (n == "std::replace" || n == "std::replace_if" || n == "std::remove" || n == "std::remove_if" ||
      n == "std::unique" || n == "std::rotate" || n == "std::_V2::rotate")
    return arrayInPlace(c, n == "std::_V2::rotate" ? std::string("std::rotate") : n);
  if (n == "std::replace_copy" || n == "std::replace_copy_if" || n == "std::remove_copy" ||
      n == "std::remove_copy_if" || n == "std::rotate_copy")
    return arrayCopyVariant(c, n);
  if (n == "std::equal" || n == "std::swap_ranges" || n == "std::iter_swap") return arrayPairCall(c, n);
  const bool fill = n == "std::fill_n";
  if (!fill && n != "std::copy_n") return std::nullopt;
  if (c.getNumArgs() != 3) return Text(fail(n + " with these arguments (not translated yet)"));
  auto first = arrayPlace(c.getArg(0));
  if (!first) return std::nullopt;
  if (!*first) return Text(std::unexpected(first->error()));
  if (!resultUnused(c)) return Text(fail(n + " over an array whose result is used (not translated yet)"));
  const Expr* count = c.getArg(1);
  if (!count->getType()->isIntegerType()) return Text(fail(n + " with a count that is not an integer"));
  QualType et = (*first)->element.getCanonicalType().getUnqualifiedType();
  if (!et->isIntegralOrEnumerationType() && !et->isRealFloatingType())
    return Text(fail(n + " with a non-scalar element type (not translated yet)"));
  TRY(cnt, expr(count));
  std::string k = std::to_string(++loops_);
  std::string f = "pork_cf" + k, m = "pork_cm" + k, i = "pork_ci" + k, v = "pork_cv" + k, d = "pork_cd" + k;
  // m: the count as an unsigned value, 0 when n <= 0.
  std::string head = "unsigned long " + f + " = " + (*first)->index + "; unsigned long long " + m + " = " +
                     (count->getType()->isSignedIntegerType() ? "(long long)(" + cnt + ") > 0 ? (unsigned long long)(" +
                                                                    cnt + ") : 0ull"
                                                              : "(unsigned long long)(" + cnt + ")") +
                     "; ";
  auto holds = [&](const std::string& at, const std::string& size, const std::string& what) {
    return "__CPROVER_assert(" + m + " <= (unsigned long long)(" + size + " - " + at + "), " +
           quoted("precondition of '" + n + "': " + what) + "); ";
  };
  TRY(ct, cType(et));
  if (fill) {
    // value is evaluated once, at the call; it is converted to the element
    // type only by an assignment, so only when n > 0.
    TRY(once, valueOnce(c.getArg(2), v));
    TRY(val, convertedValue(c.getArg(2)->getType(), et, v, c.getArg(2)));
    return Text("({ " + once + head + holds(f, (*first)->size, "[first, first + n) is a valid range") +
                "for (unsigned long long " + i + " = 0; " + i + " < " + m + " && " + f + " + " + i + " < " +
                (*first)->size + "; ++" + i + ") " + (*first)->obj + ".v[" + f + " + " + i + "] = " + val + "; })");
  }
  auto out = arrayPlace(c.getArg(2));
  if (!out) return Text(fail(n + " into this container (not translated yet)"));
  if (!*out) return Text(std::unexpected(out->error()));
  if (!ctx_.hasSameType(et, (*out)->element.getCanonicalType().getUnqualifiedType()))
    return Text(fail(n + " into another element type (not translated yet)"));
  if ((*out)->obj == (*first)->obj) return Text(fail(n + " within one array (not translated yet)"));
  return Text("({ " + head + "unsigned long " + d + " = " + (*out)->index + "; " +
              holds(f, (*first)->size, "[first, first + n) is a valid range") +
              holds(d, (*out)->size, "the destination holds n elements") + "for (unsigned long long " + i + " = 0; " +
              i + " < " + m + " && " + f + " + " + i + " < " + (*first)->size + " && " + d + " + " + i + " < " +
              (*out)->size + "; ++" + i + ") " + (*out)->obj + ".v[" + d + " + " + i + "] = " + (*first)->obj +
              ".v[" + f + " + " + i + "]; })");
}

// SLV-218: std::copy(first, last, d_first) as a statement, from a range of
// positions in an array of fixed size (positionRange) into a place in
// another such array: d_first must hold last - first elements
// ([alg.copy]). Other destinations are left to copyLoop.
// SLV-220: std::reverse_copy(first, last, d_first) the same, in reverse
// order ([alg.reverse]); std::copy_backward(first, last, d_last) into the
// last - first places before d_last ([alg.copy]).
std::optional<Text> Translator::arrayCopy(const CallExpr& c, const std::string& n) {
  if (c.getNumArgs() != 3) return std::nullopt;
  auto out = arrayPlace(c.getArg(2));
  if (!out) return std::nullopt;
  if (!*out) return Text(std::unexpected(out->error()));
  auto r = positionRange(n, c.getArg(0), c.getArg(1), true);
  if (!r) return std::nullopt;
  if (!*r) return Text(std::unexpected(r->error()));
  if (!resultUnused(c)) return Text(fail(n + " over an array whose result is used (not translated yet)"));
  if (!ctx_.hasSameType(elementOf(**r).getCanonicalType().getUnqualifiedType(),
                        (*out)->element.getCanonicalType().getUnqualifiedType()))
    return Text(fail(n + " into another element type (not translated yet)"));
  if ((*out)->obj == (*r)->o) return Text(fail(n + " within one array (not translated yet)"));
  std::string k = std::to_string(++loops_);
  std::string d = "pork_cd" + k, i = "pork_ci" + k;
  const AlgoRange& s = **r;
  if (n == "std::copy_backward") {
    // d: d_last's index; the places [d - (l - f), d) must exist.
    return Text("({ " + rangeHead(s, n) + "unsigned long " + d + " = " + (*out)->index + "; __CPROVER_assert(" + s.l +
                " - " + s.f + " <= " + d + ", " +
                quoted("precondition of '" + n + "': [d_last - (last - first), d_last) is a valid range") +
                "); for (unsigned long " + i + " = " + s.f + "; " + inRange(s, i) + " && " + s.l + " - " + s.f +
                " <= " + d + "; ++" + i + ") " + (*out)->obj + ".v[" + d + " - (" + s.l + " - " + i + ")] = " + s.o +
                s.data + "[" + i + "]; })");
  }
  if (n == "std::reverse_copy")
    return Text("({ " + rangeHead(s, n) + "unsigned long " + d + " = " + (*out)->index + "; __CPROVER_assert(" + s.l +
                " - " + s.f + " <= " + (*out)->size + " - " + d + ", " +
                quoted("precondition of '" + n + "': the destination holds [first, last)") +
                "); for (unsigned long " + i + " = " + s.f + "; " + inRange(s, i) + " && " + d + " + (" + i + " - " +
                s.f + ") < " + (*out)->size + "; ++" + i + ") " + (*out)->obj + ".v[" + d + " + (" + i + " - " + s.f +
                ")] = " + s.o + s.data + "[" + s.l + " - 1ul - (" + i + " - " + s.f + ")]; })");
  return Text("({ " + rangeHead(s, n) + "unsigned long " + d + " = " + (*out)->index + "; __CPROVER_assert(" + s.l +
              " - " + s.f + " <= " + (*out)->size + " - " + d + ", " +
              quoted("precondition of '" + n + "': the destination holds [first, last)") + "); for (unsigned long " +
              i + " = " + s.f + "; " + inRange(s, i) + " && " + d + " + (" + i + " - " + s.f + ") < " +
              (*out)->size + "; ++" + i + ") " + (*out)->obj + ".v[" + d + " + (" + i + " - " + s.f + ")] = " + s.o +
              s.data + "[" + i + "]; })");
}

// SLV-219: over arrays of fixed size, with scalar elements of one type:
//   - std::equal(first1, last1, first2[, last2]) without a predicate: the
//     elements compared with ==; with three arguments first2 must hold
//     last1 - first1 elements ([alg.equal]), with four the lengths are
//     compared first;
//   - std::swap_ranges(first1, last1, first2) as a statement, into another
//     array: first2 must hold the range ([alg.swap]);
//   - std::iter_swap(a, b) as a statement: both must name an element.
std::optional<Text> Translator::arrayPairCall(const CallExpr& c, const std::string& n) {
  auto same = [&](QualType a, QualType b) {
    return ctx_.hasSameType(a.getCanonicalType().getUnqualifiedType(), b.getCanonicalType().getUnqualifiedType());
  };
  auto scalar = [](QualType t) {
    t = t.getCanonicalType();
    return t->isIntegralOrEnumerationType() || t->isRealFloatingType();
  };
  std::string k = std::to_string(++loops_);
  std::string d = "pork_qd" + k, i = "pork_qi" + k, r = "pork_qr" + k, t = "pork_qt" + k;
  if (n == "std::iter_swap") {
    if (c.getNumArgs() != 2) return std::nullopt;
    auto a = arrayPlace(c.getArg(0));
    auto b = a ? arrayPlace(c.getArg(1)) : std::nullopt;
    if (!a || !b) return std::nullopt;
    if (!*a) return Text(std::unexpected(a->error()));
    if (!*b) return Text(std::unexpected(b->error()));
    if (!same((*a)->element, (*b)->element) || !scalar((*a)->element))
      return Text(fail(n + " of these element types (not translated yet)"));
    TRY(ct, cType((*a)->element.getCanonicalType().getUnqualifiedType()));
    std::string msg = quoted("precondition of '" + n + "': both iterators name an element");
    return Text("({ unsigned long " + i + " = " + (*a)->index + "; unsigned long " + d + " = " + (*b)->index +
                "; __CPROVER_assert(" + i + " < " + (*a)->size + " && " + d + " < " + (*b)->size + ", " + msg +
                "); if (" + i + " < " + (*a)->size + " && " + d + " < " + (*b)->size + ") { " + ct + " " + t + " = " +
                (*a)->obj + ".v[" + i + "]; " + (*a)->obj + ".v[" + i + "] = " + (*b)->obj + ".v[" + d + "]; " +
                (*b)->obj + ".v[" + d + "] = " + t + "; } })");
  }
  const bool eq = n == "std::equal";
  if (c.getNumArgs() != 3 && !(eq && c.getNumArgs() == 4)) return std::nullopt;
  if (eq && c.getNumArgs() == 4 && !c.getArg(3)->getType()->isPointerType()) return std::nullopt;  // a predicate
  auto s1 = positionRange(n, c.getArg(0), c.getArg(1), true);
  if (!s1) return std::nullopt;
  if (!*s1) return Text(std::unexpected(s1->error()));
  const AlgoRange& x = **s1;
  if (c.getNumArgs() == 4) {
    auto s2 = positionRange(n, c.getArg(2), c.getArg(3), true);
    if (!s2) return std::nullopt;
    if (!*s2) return Text(std::unexpected(s2->error()));
    const AlgoRange& y = **s2;
    if (!same(elementOf(x), elementOf(y))) return Text(fail(n + " of two element types (not translated yet)"));
    return Text("({ " + rangeHead(x, n) + rangeHead(y, n) + "_Bool " + r + " = " + x.l + " - " + x.f + " == " + y.l +
                " - " + y.f + "; for (unsigned long " + i + " = 0; " + r + " && " + x.f + " + " + i + " < " + x.l +
                "; ++" + i + ") " + r + " = " + x.o + x.data + "[" + x.f + " + " + i + "] == " + y.o + y.data + "[" +
                y.f + " + " + i + "]; " + r + "; })");
  }
  auto two = arrayPlace(c.getArg(2));
  if (!two) return std::nullopt;
  if (!*two) return Text(std::unexpected(two->error()));
  if (!same(elementOf(x), (*two)->element)) return Text(fail(n + " of two element types (not translated yet)"));
  const std::string room = "__CPROVER_assert(" + x.l + " - " + x.f + " <= " + (*two)->size + " - " + d + ", " +
                           quoted("precondition of '" + n + "': first2 holds [first1, last1)") + "); ";
  const std::string head = "({ " + rangeHead(x, n) + "unsigned long " + d + " = " + (*two)->index + "; " + room;
  const std::string guard = x.f + " + " + i + " < " + x.l + " && " + d + " + " + i + " < " + (*two)->size;
  const std::string a = x.o + x.data + "[" + x.f + " + " + i + "]", b = (*two)->obj + ".v[" + d + " + " + i + "]";
  if (eq)
    return Text(head + "_Bool " + r + " = 1; for (unsigned long " + i + " = 0; " + r + " && " + guard + "; ++" + i +
                ") " + r + " = " + a + " == " + b + "; " + r + "; })");
  if (!resultUnused(c)) return Text(fail(n + " over an array whose result is used (not translated yet)"));
  if (!scalar(elementOf(x))) return Text(fail(n + " with a non-scalar element type (not translated yet)"));
  if ((*two)->obj == x.o) return Text(fail(n + " within one array (not translated yet)"));
  TRY(ct, cType(elementOf(x).getCanonicalType().getUnqualifiedType()));
  return Text(head + "for (unsigned long " + i + " = 0; " + guard + "; ++" + i + ") { " + ct + " " + t + " = " + a +
              "; " + a + " = " + b + "; " + b + " = " + t + "; } })");
}

// SLV-222: the other copying forms, as statements, from positions in an
// array of fixed size into a place in another such array, with integer
// elements of one type ([alg.replace], [alg.remove], [alg.rotate]):
//   - replace_copy(first, last, result, old, new) and replace_copy_if(...,
//     pred, new): the destination holds [first, last); an element equal to
//     old (or for which pred holds) is written as new;
//   - remove_copy(first, last, result, value) and remove_copy_if(..., pred):
//     the kept elements, each write checked to have room;
//   - rotate_copy(first, middle, last, result): [middle, last) then
//     [first, middle); middle in [first, last), and the destination holds
//     [first, last).
// pred is a lambda without captures taking the element by value.
std::optional<Text> Translator::arrayCopyVariant(const CallExpr& c, const std::string& n) {
  const bool rotate = n == "std::rotate_copy", replace = n.starts_with("std::replace_copy");
  const bool pred = n.ends_with("_if"), keepIf = n == "std::copy_if";
  const unsigned args = rotate ? 4u : replace ? 5u : keepIf ? 4u : 4u;
  if (c.getNumArgs() != args) return std::nullopt;
  const unsigned at = rotate ? 3u : 2u;
  auto out = arrayPlace(c.getArg(at));
  if (!out) return std::nullopt;
  if (!*out) return Text(std::unexpected(out->error()));
  // [first, last), or [first, middle) for rotate_copy.
  auto r = positionRange(n, c.getArg(0), c.getArg(1), true);
  if (!r) return std::nullopt;
  if (!*r) return Text(std::unexpected(r->error()));
  std::optional<std::expected<AlgoRange, std::string>> tail;
  if (rotate) {
    tail = positionRange(n, c.getArg(1), c.getArg(2), true);
    if (!tail) return std::nullopt;
    if (!*tail) return Text(std::unexpected(tail->error()));
    if ((*tail)->o != (*r)->o) return Text(fail(n + " with first, middle and last in two arrays"));
  }
  if (!resultUnused(c)) return Text(fail(n + " over an array whose result is used (not translated yet)"));
  QualType et = elementOf(**r).getCanonicalType().getUnqualifiedType();
  if (!ctx_.hasSameType(et, (*out)->element.getCanonicalType().getUnqualifiedType()))
    return Text(fail(n + " into another element type (not translated yet)"));
  if (!et->isIntegerType() || et->isBooleanType())
    return Text(fail(n + " needs integer elements (not translated yet)"));
  if ((*out)->obj == (*r)->o) return Text(fail(n + " within one array (not translated yet)"));
  const AlgoRange& s = **r;
  std::string k = std::to_string(++loops_);
  std::string d = "pork_cd" + k, i = "pork_ci" + k, w = "pork_cw" + k;
  const std::string x = s.o + s.data + "[" + i + "]";
  const std::string dst = (*out)->obj + ".v";
  const std::string size = (*out)->size;
  auto room = [&](const std::string& count) {
    return "__CPROVER_assert(" + count + " <= " + size + " - " + d + ", " +
           quoted("precondition of '" + n + "': the destination holds [first, last)") + "); ";
  };
  std::string head = "({ " + rangeHead(s, n) + "unsigned long " + d + " = " + (*out)->index + "; ";
  if (rotate) {
    const AlgoRange& t = **tail;
    // s is [first, middle), t is [middle, last): one middle, both in [0, N].
    // rangeHead checks first <= middle and middle <= last <= N.
    head += rangeHead(t, n) + "__CPROVER_assert(" + s.l + " == " + t.f + ", " +
            quoted("precondition of '" + n + "': middle is in [first, last]") + "); ";
    const std::string total = "(" + t.l + " - " + s.f + ")";
    const std::string j = "pork_cj" + k;
    return Text(head + room(total) + "unsigned long " + w + " = 0; for (unsigned long " + j + " = " + t.f + "; " +
                inRange(t, j) + " && " + d + " + " + w + " < " + size + "; ++" + j + ") { " + dst + "[" + d + " + " +
                w + "] = " + t.o + t.data + "[" + j + "]; ++" + w + "; } for (unsigned long " + i + " = " + s.f +
                "; " + inRange(s, i) + " && " + d + " + " + w + " < " + size + "; ++" + i + ") { " + dst + "[" + d +
                " + " + w + "] = " + x + "; ++" + w + "; } })");
  }
  // The value arguments are evaluated once, at the call, also when the
  // range is empty or nothing matches; new is converted only when written.
  std::string test;
  if (pred) {
    TRY(p, integerPredicate(c.getArg(3), et, x));
    test = p;
  } else {
    const std::string old = "pork_co" + k;
    TRY(once, valueOnce(c.getArg(3), old));
    head = "({ " + once + head.substr(3);
    test = x + " == " + old;
  }
  if (replace) {
    const std::string nv = "pork_cn" + k;
    TRY(once, valueOnce(c.getArg(4), nv));
    head = "({ " + once + head.substr(3);
    TRY(val, convertedValue(c.getArg(4)->getType(), et, nv, c.getArg(4)));
    return Text(head + room("(" + s.l + " - " + s.f + ")") + "for (unsigned long " + i + " = " + s.f + "; " +
                inRange(s, i) + " && " + d + " + (" + i + " - " + s.f + ") < " + size + "; ++" + i + ") " + dst +
                "[" + d + " + (" + i + " - " + s.f + ")] = (" + test + ") ? " + val + " : " + x + "; })");
  }
  // remove_copy: only the kept elements are written, each one checked;
  // copy_if (SLV-223) keeps those for which pred holds.
  return Text(head + "unsigned long " + w + " = 0; for (unsigned long " + i + " = " + s.f + "; " + inRange(s, i) +
              "; ++" + i + ") { if (" + (keepIf ? "" : "!") + "(" + test + ")) { __CPROVER_assert(" + d + " + " + w + " < " + size + ", " +
              quoted("precondition of '" + n + "': the destination has room") + "); if (" + d + " + " + w + " < " +
              size + ") " + dst + "[" + d + " + " + w + "] = " + x + "; ++" + w + "; } } })");
}

// SLV-223: the modifying algorithms in place over positions in an array of
// fixed size with integer elements, as statements ([alg.replace],
// [alg.remove], [alg.unique], [alg.rotate]):
//   - replace(first, last, old, new), replace_if(first, last, pred, new);
//   - remove(first, last, value), remove_if(first, last, pred) and
//     unique(first, last): the kept elements move to the front in order;
//     the places after them hold values the standard leaves unspecified,
//     so they are chosen freely;
//   - rotate(first, middle, last): three reversals.
// pred is a lambda without captures taking the element by value.
// SLV-228: the std::ranges forms too (n "std::ranges::remove", ...): the
// niebloid object is argument 0, then a range of a sequence or a std::span
// (r, ...) or two iterators (first, last, ...), and the projection, and
// unique's comparator, only the default ones.
std::optional<Text> Translator::arrayInPlace(const CallExpr& c, const std::string& n, const Expr** result) {
  const std::string base = n.starts_with("std::ranges::") ? "std::" + n.substr(13) : n;
  const bool rotate = base == "std::rotate", unique = base == "std::unique", replace = base.starts_with("std::replace");
  const bool pred = base.ends_with("_if");
  const unsigned values = rotate || unique ? 0u : replace ? 2u : 1u;  // after the range
  const bool niebloid = isa<CXXOperatorCallExpr>(&c);
  const unsigned o = niebloid ? 1u : 0u;  // the first argument of the algorithm
  bool pair = true;                       // (first, last, ...), not (r, ...)
  if (niebloid) {
    if (c.getNumArgs() < 2) return std::nullopt;
    QualType t1 = c.getArg(1)->getType().getCanonicalType().getNonReferenceType();
    pair = c.getNumArgs() >= 3 && (t1->isPointerType() || iterSpec(t1) != nullptr) &&
           ctx_.hasSameUnqualifiedType(t1, c.getArg(2)->getType().getNonReferenceType());
    const unsigned need = o + (pair ? 2u : 1u) + (rotate ? 1u : values);
    if (c.getNumArgs() < need) return Text(fail(n + " with these arguments (not translated yet)"));
    for (unsigned a = need; a < c.getNumArgs(); ++a)
      if (!isa<CXXDefaultArgExpr>(c.getArg(a)))
        return Text(fail(n + " with a projection or comparator (not translated yet)"));
  } else if (c.getNumArgs() != (rotate ? 3u : 2u + values)) {
    return std::nullopt;
  }
  const unsigned v = o + (pair ? 2u : 1u);  // the first value argument
  // SLV-224: also iterators of a sequence or a std::span ([first, last) of
  // one container, as std::reverse takes them).
  auto rangeOf = [&](const Expr* x, const Expr* y) -> std::optional<std::expected<AlgoRange, std::string>> {
    if (auto pr = positionRange(n, x, y, true)) return pr;
    if (iterSpec(x->getType()) == nullptr && !spanIterator(x->getType())) return std::nullopt;
    if (const Expr* s = wholeSpan(x, y)) return spanRange(n, s, true);
    return algoRange(n, x, y, true);
  };
  std::optional<std::expected<AlgoRange, std::string>> r, tail;
  if (!pair) {
    // SLV-228: all of r, [ranges::begin(r), ranges::end(r)); rotate's
    // (r, middle) is [begin, middle) and [middle, end).
    auto whole = wholeRange(n, c.getArg(1));
    if (!whole) return Text(std::unexpected(whole.error()));
    r = *whole;
    if (rotate) {
      auto mid = iterOf(c.getArg(2));
      if (!mid) return Text(std::unexpected(n + ": " + mid.error()));
      TRY(mo, expr(mid->container));
      if (mo != whole->o) return Text(fail(n + " with middle in another container"));
      AlgoRange u = *whole;
      (*r)->last = Iter{whole->first.container, mid->index};
      u.first = Iter{whole->first.container, mid->index};
      u.f += "m";
      u.l += "m";
      tail = u;
    }
  } else {
    r = rangeOf(c.getArg(o), c.getArg(o + 1));
    if (!r) return std::nullopt;
    if (!*r) return Text(std::unexpected(r->error()));
    if (rotate) {
      tail = rangeOf(c.getArg(o + 1), c.getArg(o + 2));
      if (!tail) return std::nullopt;
      if (!*tail) return Text(std::unexpected(tail->error()));
      if ((*tail)->o != (*r)->o) return Text(fail(n + " with first, middle and last in two containers"));
    }
  }
  if (result == nullptr && !resultUnused(c)) return Text(fail(n + " whose result is used (not translated yet)"));
  const AlgoRange& s = **r;
  if (result != nullptr) *result = s.first.container;
  QualType et = elementOf(s).getCanonicalType().getUnqualifiedType();
  if (!et->isIntegerType() || et->isBooleanType())
    return Text(fail(n + " needs integer elements (not translated yet)"));
  std::string k = std::to_string(++loops_);
  std::string i = "pork_mi" + k, j = "pork_mj" + k, w = "pork_mw" + k, t = "pork_mt" + k;
  auto at = [&](const std::string& p) { return s.o + s.data + "[" + p + "]"; };
  const std::string x = at(i);
  TRY(ct, cType(et));
  std::string head = "({ " + rangeHead(s, n);
  if (rotate) {
    const AlgoRange& u = **tail;
    // [first, middle) is s, [middle, last) is u; reverse each, then the whole.
    auto reverse = [&](const std::string& from, const std::string& to) {
      return "{ unsigned long " + i + " = " + from + ", " + j + " = " + to + "; while (" + i + " < " + j + ") { --" +
             j + "; " + ct + " " + t + " = " + at(i) + "; " + at(i) + " = " + at(j) + "; " + at(j) + " = " + t +
             "; ++" + i + "; } } ";
    };
    return Text(head + rangeHead(u, n) + "__CPROVER_assert(" + s.l + " == " + u.f + ", " +
                quoted("precondition of '" + n + "': middle is in [first, last]") + "); " + reverse(s.f, s.l) +
                reverse(u.f, u.l) + reverse(s.f, u.l) +
                (result != nullptr ? s.f + " + (" + u.l + " - " + u.f + "); " : std::string()) + "})");
  }
  std::string test;
  if (unique) {
    test = "";
  } else if (pred) {
    TRY(p, integerPredicate(c.getArg(v), et, x));
    test = p;
  } else {
    // Evaluated once, at the call (as for the copying forms).
    const std::string old = "pork_mo" + k;
    TRY(once, valueOnce(c.getArg(v), old));
    head = "({ " + once + head.substr(3);
    test = x + " == " + old;
  }
  if (replace) {
    const std::string nv = "pork_mn" + k;
    TRY(once, valueOnce(c.getArg(v + 1), nv));
    head = "({ " + once + head.substr(3);
    TRY(val, convertedValue(c.getArg(v + 1)->getType(), et, nv, c.getArg(v + 1)));
    return Text(head + "for (unsigned long " + i + " = " + s.f + "; " + inRange(s, i) + "; ++" + i + ") if (" + test +
                ") " + x + " = " + val + "; })");
  }
  // remove, remove_if, unique: w is the next place to keep into.
  const std::string keep = unique ? "(" + w + " == " + s.f + " || " + x + " != " + at(w + " - 1") + ")"
                                  : "!(" + test + ")";
  return Text(head + "unsigned long " + w + " = " + s.f + "; for (unsigned long " + i + " = " + s.f + "; " +
              inRange(s, i) + "; ++" + i + ") if (" + keep + ") { " + at(w) + " = " + x + "; ++" + w +
              "; } for (unsigned long " + i + " = " + w + "; " + inRange(s, i) + "; ++" + i + ") " + x + " = " +
              nondet(ct) + "; " + (result != nullptr ? w + "; " : std::string()) + "})");
}

// SLV-226: the result of remove, remove_if, unique ([alg.remove],
// [alg.unique]: the end of the kept elements) and rotate ([alg.rotate]:
// first + (last - middle)) over iterators of a sequence, as a position in
// it. Over a std::array or a std::span their results are not translated yet.
std::optional<std::expected<Translator::Iter, std::string>> Translator::inPlaceResult(const CallExpr& c) {
  const FunctionDecl* f = c.getDirectCallee();
  if (f == nullptr || isa<CXXOperatorCallExpr>(c) || c.getNumArgs() == 0) return std::nullopt;
  std::string n = f->getQualifiedNameAsString();
  if (n == "std::_V2::rotate") n = "std::rotate";
  if (n != "std::remove" && n != "std::remove_if" && n != "std::unique" && n != "std::rotate") return std::nullopt;
  if (iterSpec(c.getArg(0)->getType()) == nullptr) return std::nullopt;
  const Expr* container = nullptr;
  auto t = arrayInPlace(c, n, &container);
  if (!t) return std::nullopt;
  if (!*t) return std::unexpected(t->error());
  if (container == nullptr) return fail(n + " whose result is used (not translated yet)");
  return Iter{container, **t};
}

// `it == jt`, `it != jt` of positions into the same array: their indexes.
// Any other operator whose operand is such a position is left untranslated
// (a comma translates its sides, and a position used as a value fails there).
std::optional<Text> Translator::arrayIterBinary(const BinaryOperator& b) {
  if (auto t = arrayIterAssign(b)) return t;
  if (b.getOpcode() == BO_Comma) return std::nullopt;  // `++it, ++k`: each side on its own
  if (!b.getLHS()->getType()->isPointerType() && !b.getRHS()->getType()->isPointerType()) return std::nullopt;
  auto l = arrayPosition(b.getLHS());
  auto r = arrayPosition(b.getRHS());
  if (!l && !r) return std::nullopt;
  if (!b.isEqualityOp() || !l || !r)
    return Text(fail("std::array iterator used as a pointer (not translated yet)"));
  if (!*l) return Text(std::unexpected(l->error()));
  if (!*r) return Text(std::unexpected(r->error()));
  TRY(la, expr((*l)->array));
  TRY(ra, expr((*r)->array));
  if (la != ra) return Text(fail("comparison of iterators into different std::arrays (not translated yet)"));
  return Text("((" + (*l)->index + ") " + (b.getOpcode() == BO_EQ ? "==" : "!=") + " (" + (*r)->index + "))");
}

// A position passed to a function's pointer parameter: the address of its
// element, which must exist.
std::optional<Text> Translator::arrayIterArgument(const FunctionDecl& callee, const Expr* arg) {
  auto p = arrayPosition(arg);
  if (!p) return std::nullopt;
  if (!*p) return Text(std::unexpected(p->error()));
  TRY(a, expr((*p)->array));
  std::string k = "pork_pg" + std::to_string(++loops_);
  std::string n = std::to_string((*p)->n) + "ul";
  return Text("({ long " + k + " = " + (*p)->index + "; __CPROVER_assert((unsigned long)" + k + " < " + n + ", " +
              quoted("precondition of '" + callee.getNameAsString() +
                     "': an iterator of a std::array passed to it is not end()") +
              "); &" + a + ".v[(unsigned long)" + k + " < " + n + " ? " + k + " : 0]; })");
}

// Two positions into the same std::array given to an algorithm as [first,
// last) (`std::sort(a.begin() + 1, a.end())`): the array's elements, as
// positionRange does for an owned array; rangeHead asserts first <= last.
std::optional<std::expected<Translator::AlgoRange, std::string>> Translator::arrayIterRange(const std::string& n,
                                                                                         const Expr* x, const Expr* y,
                                                                                         bool scalar, bool records) {
  using Result = std::expected<AlgoRange, std::string>;
  auto first = arrayPosition(x);
  auto last = arrayPosition(y);
  if (!first || !last) return std::nullopt;
  if (!*first) return Result(std::unexpected(first->error()));
  if (!*last) return Result(std::unexpected(last->error()));
  const ConstantArrayType* at = ownedArray((*first)->array->getType());
  QualType et = at->getElementType().getCanonicalType().getUnqualifiedType();
  if (!rangeElement(et, scalar, records)) return Result(fail(n + " with a non-scalar element type (not translated yet)"));
  auto o = expr((*first)->array);
  if (!o) return Result(std::unexpected(o.error()));
  auto other = expr((*last)->array);
  if (!other) return Result(std::unexpected(other.error()));
  if (*o != *other) return Result(fail(n + " over iterators into different std::arrays (not translated yet)"));
  auto ct = cType(et);
  if (!ct) return Result(std::unexpected(ct.error()));
  std::string k = std::to_string(++loops_);
  AlgoRange r{{x, "(unsigned long)(" + (*first)->index + ")"},
              {y, "(unsigned long)(" + (*last)->index + ")"},
              *o,
              "pork_af" + k,
              "pork_al" + k,
              *ct,
              nullptr};
  r.element = et;
  r.data = ".v";
  r.size = std::to_string((*first)->n) + "ul";
  return r;
}

}  // namespace pork::ctranslate
