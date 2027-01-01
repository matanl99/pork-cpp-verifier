// The translation to C: members, unary operators, bytes, calls, construction, initialization.
#include "StdOutput.hpp"
#include "Translator.hpp"
#include "Intrinsics.hpp"
#include "PureExchange.hpp"
#include "FunctionPointer.hpp"
#include "Lookup.hpp"
#include "LibraryOrigin.hpp"

using namespace clang;

namespace pork::ctranslate {

Text Translator::member(const MemberExpr& m) {
  if (const auto* d = dyn_cast<DeclRefExpr>(strip(m.getBase())))
    if (const auto* v = dyn_cast<VarDecl>(d->getDecl()); v && extremaResults_.contains(v)) {
      std::string field = m.getMemberDecl()->getNameAsString();
      const bool low = field == "first" || field == "min";
      if (!low && field != "second" && field != "max") return fail("unsupported member of minmax result");
      std::string value = varName(*v) + (low ? "__min" : "__max");
      const auto* member = dyn_cast<FieldDecl>(m.getMemberDecl());
      return member && member->getType()->isReferenceType() ? "(*" + value + ")" : value;
    }
  if (const auto* d = dyn_cast<DeclRefExpr>(strip(m.getBase())))
    if (const auto* v = dyn_cast<VarDecl>(d->getDecl()); v && foldResults_.contains(v) &&
        m.getMemberDecl()->getNameAsString() == "value")
      return varName(*v) + "__value";
  if (const auto* d = dyn_cast<DeclRefExpr>(m.getBase()->IgnoreParenImpCasts());
      d && m.getType()->isBooleanType() && m.getMemberDecl()->getNameAsString() == "second")
    if (const auto* v = dyn_cast<VarDecl>(d->getDecl()); v && rangePairs_.contains(v))
      return varName(*v) + "__second";
  if (const auto* vd = dyn_cast<VarDecl>(m.getMemberDecl())) {
    if (std::optional<Text> object = evaluatedObject(m)) {
      if (!*object) return *object;
      TRY(v, constantVar(*vd));
      return "((void)(" + **object + "), " + v + ")";
    }
    return constantVar(*vd);
  }
  if (toCharsResult(m.getBase()->getType()) && m.getMemberDecl()->getName() != "ec")
    return fail("std::to_chars_result::ptr outside std::string(b.data(), ptr) of the array it wrote");
  if (fromCharsResult(m.getBase()->getType())) {
    if (m.getMemberDecl()->getName() != "ec")
      return fail("std::from_chars_result::ptr outside a comparison with the text it was parsed from");
    TRY(b, expr(m.getBase()));
    return "(" + b + ").ec";
  }
  if (auto u = unionMember(m)) return *u;  // SLV-254
  const FieldDecl* f = asField(m.getMemberDecl());
  if (f == nullptr) return fail("member " + m.getMemberDecl()->getNameAsString());
  if (unusedPointer(f) && !allowUnusedPointer_) return unusedPointerUse(*f);
  std::string name = cField(*f);
  if (m.isArrow())
    if (auto p = arrayPosition(m.getBase())) {  // SLV-134
      if (!*p) return std::unexpected(p->error());
      TRY(el, arrayElement(**p, "operator->"));
      return el + "." + name;
    }
  if (m.isArrow())
    if (auto p = readPosition(m.getBase())) {  // STN-191
      TRY(el, positionElement(*p, std::to_string(p->at) + "ul"));
      return el + "." + name;
    }
  // Basklassens fält via this: C-structen är platt (allFields).
  const Expr* base = m.getBase();
  for (;;) {
    const auto* c = dyn_cast<ImplicitCastExpr>(strip(base));
    if (c == nullptr || (c->getCastKind() != CK_UncheckedDerivedToBase && c->getCastKind() != CK_DerivedToBase)) break;
    base = c->getSubExpr();
  }
  if (f->getType()->isReferenceType()) {  // kontextreferens: pekaren i structen
    if (isThis(base)) {
      if (self_ == Self::none) return fail("'this' outside a method");
      return "(*" + selfName_ + (selfIsPointer() ? "->" : ".") + name + ")";
    }
    if (m.isArrow()) return fail("reference field '" + name + "' through a pointer");
    TRY(b, expr(base));
    return "(*" + b + "." + name + ")";
  }
  if (isThis(base)) {
    if (self_ == Self::none) return fail("'this' outside a method");
    return selfName_ + (selfIsPointer() ? "->" : ".") + name;
  }
  if (const FieldDecl* of = m.isArrow() ? owningField(base) : nullptr) {  // this->f->m (SLV-75)
    TRY(b, expr(base));
    return ownedDeref(b, *of) + "." + name;
  }
  if (m.isArrow() && observedElementRead(m.getBase()) != nullptr) {  // SLV-201: r.p[k]->n
    TRY(d, observedElementDeref(m.getBase()));
    return d + "." + name;
  }
  if (m.isArrow() && observedPointerRead(m.getBase()) != nullptr) {  // SLV-201: r.p->n (Stone: not null here)
    TRY(b, expr(m.getBase()));
    return "(" + b + ")->" + name;
  }
  // std::get_if<A>(&v)->f, as *std::get_if<A>(&v) (unary).
  if (const auto* g = dyn_cast<CallExpr>(m.getBase()->IgnoreParenImpCasts());
      m.isArrow() && g != nullptr && g->getDirectCallee() != nullptr &&
      g->getDirectCallee()->getQualifiedNameAsString() == "std::get_if") {
    auto slot = getIfSlot(*g, m.getBase()->getType()->getPointeeType());
    if (!slot) return std::unexpected(slot.error());
    return "(" + slot->first + " ? &" + slot->second + " : 0)->" + name;
  }
  if (m.isArrow() && !isThis(m.getBase()) && isa<DeclRefExpr>(m.getBase()->IgnoreParenImpCasts())) {  // x->f, get_if
    TRY(b, expr(m.getBase()));
    return b + "->" + name;
  }
  if (m.isArrow()) {  // o->f med std::optional::operator->: (*o).f
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(strip(m.getBase()));
    if (oc != nullptr && oc->getOperator() == OO_Arrow && iterSpec(oc->getArg(0)->getType()) != nullptr) {
      TRY(d, iterDeref(oc->getArg(0)));
      return d + "." + name;
    }
    if (oc != nullptr && oc->getOperator() == OO_Arrow && reverseIterType(oc->getArg(0)->getType())) {  // SLV-181
      TRY(d, revDeref(oc->getArg(0)));
      return d + "." + name;
    }
    if (oc != nullptr && oc->getOperator() == OO_Arrow && indirectSpec(oc->getArg(0)->getType()) != nullptr) {
      if (!isPath(oc->getArg(0))) return fail("std::indirect::operator-> on a temporary");
      TRY(o, expr(oc->getArg(0)));
      return indirectDeref(o, "operator->") + "." + name;
    }
    if (oc != nullptr && oc->getOperator() == OO_Arrow && uniqueSpec(oc->getArg(0)->getType()) != nullptr) {
      if (polymorphicPointee(oc->getArg(0)->getType()) != nullptr)  // SLV-190
        return fail("member of an object owned by a std::unique_ptr to a polymorphic type (not translated yet)");
      if (!isPath(oc->getArg(0))) return fail("std::unique_ptr::operator-> on a temporary");
      TRY(o, expr(oc->getArg(0)));
      return uniqueDeref(o, "operator->") + "." + name;
    }
    if (oc != nullptr && oc->getOperator() == OO_Arrow &&
        sharedOwnerSpec(oc->getArg(0)->IgnoreParenImpCasts()->getType()) != nullptr) {
      // SLV-118: the object of a local std::shared_ptr (operator-> is in a
      // base in libstdc++), with the check.
      const Expr* so = oc->getArg(0)->IgnoreParenImpCasts();
      if (!isPath(so)) return fail("std::shared_ptr::operator-> on a temporary");
      TRY(o, expr(so));
      return sharedDeref(o, "operator->") + "." + name;
    }
    if (oc == nullptr || oc->getOperator() != OO_Arrow || !optionalSpec(oc->getArg(0)->getType()))
      return fail("member access through pointer");
    const Expr* object = oc->getArg(0);
    TRY(o, expr(object));
    if (!isPath(object)) return fail("std::optional::operator-> on a temporary");
    return optionalDeref(o, "operator->") + "." + name;
  }
  // SLV-58: m.insert(x).second: assocCall ger `inserted` direkt. Bara de
  // anrop som ger pair<iterator, bool> (inte m.at(k).second, ett fält).
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(strip(m.getBase()->IgnoreImplicit()));
      mc != nullptr && mc->getMethodDecl() != nullptr && mc->getMethodDecl()->getIdentifier() != nullptr &&
      assocSpec(ctx_.getCanonicalTagType(mc->getMethodDecl()->getParent())) != nullptr &&
      llvm::is_contained(std::initializer_list<llvm::StringRef>{"insert", "emplace", "try_emplace", "insert_or_assign"},
                         mc->getMethodDecl()->getName())) {
    if (name != "second") return fail("the iterator in the result of " + displayName(*mc->getMethodDecl()) +
                                      " (not translated yet)");
    return expr(mc);
  }
  TRY(b, expr(base));  // utan omvandlingen till basen (platt struct): ett lvalue
  return b + "." + name;
}

Text Translator::unary(const UnaryOperator& u) {
  if (u.getOpcode() == UO_AddrOf) return address(u.getSubExpr());  // SLV-50
  if (u.getOpcode() == UO_Deref && isThis(u.getSubExpr())) return selfValue();
  if (u.getOpcode() == UO_Deref && isa<CXXThisExpr>(strip(u.getSubExpr()))) return selfValue();
  // *std::get_if<A>(&v) in an expression ([variant.get]): the alternative,
  // or null when v holds another, which the prover checks at the read.
  if (const auto* g = dyn_cast<CallExpr>(u.getSubExpr()->IgnoreParenImpCasts());
      u.getOpcode() == UO_Deref && g != nullptr && g->getDirectCallee() != nullptr &&
      g->getDirectCallee()->getQualifiedNameAsString() == "std::get_if") {
    auto slot = getIfSlot(*g, u.getType());
    if (!slot) return std::unexpected(slot.error());
    return "(*(" + slot->first + " ? &" + slot->second + " : 0))";
  }
  if (auto t = arrayIterUnary(u)) return *t;  // SLV-134
  if (u.getOpcode() == UO_Deref)
    if (auto p = arrayPosition(u.getSubExpr())) {
      if (!*p) return std::unexpected(p->error());
      return arrayElement(**p, "operator*");
    }
  if (u.getOpcode() == UO_Deref)
    if (auto p = readPosition(u.getSubExpr())) return positionElement(*p, std::to_string(p->at) + "ul");
  TRY(x, expr(u.getSubExpr()));
  if (u.isIncrementDecrementOp()) {
    QualType t = u.getSubExpr()->getType();
    if (t->isIntegerType() && !t->isBooleanType() && ctx_.getIntWidth(t) < ctx_.getIntWidth(ctx_.IntTy))
      return narrowIncrement(u, t, x);
  }
  if (auto guarded = assumedNegation(u, x)) return *guarded;
  switch (u.getOpcode()) {
    case UO_Plus: return "(+" + x + ")";
    case UO_Minus: return "(-" + x + ")";
    case UO_Not: return "(~" + x + ")";
    case UO_LNot: return "(!" + x + ")";
    case UO_PreInc: return "(++" + x + ")";
    case UO_PreDec: return "(--" + x + ")";
    case UO_PostInc: return "(" + x + "++)";
    case UO_PostDec: return "(" + x + "--)";
    case UO_Deref: {  // get_if-pekare och observerande pekare (Stone har kontrollerat null)
      if (const FieldDecl* f = owningField(u.getSubExpr())) return ownedDeref(x, *f);
      // SLV-187: begin() or end() of a local std::initializer_list, moved by
      // an integer: a pointer into the list's own C array, whose bounds the
      // prover checks.
      std::function<bool(const Expr*)> listPointer = [&](const Expr* e) {
        e = e->IgnoreParenImpCasts();
        if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e))
          return mc->getMethodDecl() != nullptr && mc->getMethodDecl()->getIdentifier() != nullptr &&
                 (mc->getMethodDecl()->getName() == "begin" || mc->getMethodDecl()->getName() == "end") &&
                 initListSpec(ctx_.getCanonicalTagType(mc->getMethodDecl()->getParent())) != nullptr;
        if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && (b->getOpcode() == BO_Add || b->getOpcode() == BO_Sub))
          return (listPointer(b->getLHS()) && b->getRHS()->getType()->isIntegerType()) ||
                 (b->getOpcode() == BO_Add && b->getLHS()->getType()->isIntegerType() && listPointer(b->getRHS()));
        return false;
      };
      if (listPointer(u.getSubExpr())) return "(*" + x + ")";
      if (observedElementRead(u.getSubExpr()) != nullptr) return observedElementDeref(u.getSubExpr());  // SLV-201
      if (observedPointerRead(u.getSubExpr()) != nullptr) return "(*" + x + ")";  // SLV-201
      const auto* dr = dyn_cast<DeclRefExpr>(u.getSubExpr()->IgnoreParenImpCasts());
      const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      if (vd == nullptr || (!nullables_.contains(vd) && !observing_.contains(vd)))
        return fail("dereference of this pointer");
      return "(*" + x + ")";
    }
    default: return fail(std::string("operator ") + UnaryOperator::getOpcodeStr(u.getOpcode()).str());
  }
}

// ++/-- på en typ smalare än int: C++ räknar i int och konverterar tillbaka
// ([expr.pre.incr]: ++x är x += 1), så additionen kan inte svämma över och
// konverteringen är definierad (modulo, C++20). Med --silver-strict kontrolleras
// konverteringen (SLV-30). C:s ++ på char räknas av bevisaren i char.
Text Translator::narrowIncrement(const UnaryOperator& u, QualType t, const std::string& x) {
  TRY(ct, cType(t));
  std::string step = std::string("(int)pork_old ") + (u.isIncrementOp() ? "+" : "-") + " 1";
  std::string back = "(" + ct + ")(" + step + ")";
  if (options_.strict && !fits(ctx_.IntTy, t)) {
    TRY(checked, intToInt(ctx_.IntTy, t, "(" + step + ")"));
    back = checked;
  }
  return "({ " + ct + "* pork_p = &(" + x + "); " + ct + " pork_old = *pork_p; *pork_p = " + back + "; " +
         (u.isPrefix() ? "*pork_p" : "pork_old") + "; })";
}

// a << b med signed a i C++20 och senare ([expr.shift]): värdet är a × 2^b modulo
// 2^N, så ett resultat som inte ryms är definierat. Bara ett skiftavstånd som
// är negativt eller minst bredden är odefinierat. I C och före C++20 är
// överspillet odefinierat, och med --silver-strict räknas det som ett ändrat
// värde: då står skiftet kvar som i C, och bevisaren kontrollerar det.
std::optional<Text> Translator::signedShiftLeft(const BinaryOperator& b, const std::string& l, const std::string& r) {
  if (b.getOpcode() != BO_Shl && b.getOpcode() != BO_ShlAssign) return std::nullopt;
  if (!ctx_.getLangOpts().CPlusPlus20 || options_.strict) return std::nullopt;
  const auto* ca = dyn_cast<CompoundAssignOperator>(&b);
  QualType comp = ca != nullptr ? ca->getComputationResultType() : b.getType();
  if (!comp->isSignedIntegerType()) return std::nullopt;
  auto cc = cType(comp);
  auto cu = cType(ctx_.getCorrespondingUnsignedType(comp));
  if (!cc) return Text(std::unexpected(cc.error()));
  if (!cu) return Text(std::unexpected(cu.error()));
  std::string width = std::to_string(ctx_.getIntWidth(comp));
  auto distance = cType(b.getRHS()->getType());
  if (!distance) return Text(std::unexpected(distance.error()));
  auto shift = [&](const std::string& value) {
    return "({ " + *cc + " pork_sa = " + value + "; " + *distance + " pork_sd = (" + r +
           "); __CPROVER_assert(pork_sd >= 0 && pork_sd < " + width +
           ", \"shift distance out of range\"); (" + *cc + ")((" + *cu + ")pork_sa << pork_sd); })";
  };
  if (ca == nullptr) return Text(shift(l));
  auto ct = cType(b.getLHS()->getType());
  if (!ct) return Text(std::unexpected(ct.error()));
  return Text("({ " + *ct + "* pork_p = &(" + l + "); *pork_p = (" + *ct + ")" + shift("(" + *cc + ")*pork_p") +
              "; *pork_p; })");
}

// x op= y räknas i beräkningstypen och konverteras sedan tillbaka till x:s typ
// ([expr.ass]). Konverteringen syns inte som en cast i AST:n: ett smalare
// flyttal kontrolleras alltid (SLV-9), ett heltal som kan tappa värdet med
// --silver-strict (SLV-30). nullopt: ingen kontroll behövs.
// An expression that changes nothing and calls nothing: names, literals,
// members, built-in subscripts, casts and operators other than assignment,
// ++/-- and comma. Anything else may have an effect.
bool Translator::effectFree(const Expr* e) {
  e = e->IgnoreParens();
  if (isa<DeclRefExpr, IntegerLiteral, FloatingLiteral, CharacterLiteral, CXXBoolLiteralExpr, CXXNullPtrLiteralExpr,
          StringLiteral, UnaryExprOrTypeTraitExpr, SizeOfPackExpr, RequiresExpr, CXXNoexceptExpr>(e))
    return true;
  if (const auto* m = dyn_cast<MemberExpr>(e)) return effectFree(m->getBase());
  if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) return effectFree(a->getBase()) && effectFree(a->getIdx());
  if (const auto* c = dyn_cast<CastExpr>(e)) return effectFree(c->getSubExpr());
  if (const auto* u = dyn_cast<UnaryOperator>(e)) return !u->isIncrementDecrementOp() && effectFree(u->getSubExpr());
  if (const auto* b = dyn_cast<BinaryOperator>(e))
    return !b->isAssignmentOp() && b->getOpcode() != BO_Comma && effectFree(b->getLHS()) && effectFree(b->getRHS());
  if (const auto* c = dyn_cast<ConditionalOperator>(e))
    return effectFree(c->getCond()) && effectFree(c->getTrueExpr()) && effectFree(c->getFalseExpr());
  return false;
}

std::optional<Text> Translator::narrowCompound(const CompoundAssignOperator& ca, const std::string& l, const std::string& r) {
  QualType t = ca.getLHS()->getType(), comp = ca.getComputationResultType();
  bool floating = t->isRealFloatingType() && comp->isRealFloatingType() && ctx_.getFloatingTypeOrder(t, comp) < 0;
  bool integer = options_.strict && t->isIntegerType() && !t->isBooleanType() && comp->isIntegerType() &&
                 !fits(comp, t);
  if (!floating && !integer) return std::nullopt;
  auto ct = cType(t);
  auto cc = cType(comp);
  if (!ct) return Text(std::unexpected(ct.error()));
  if (!cc) return Text(std::unexpected(cc.error()));
  std::string op = BinaryOperator::getOpcodeStr(BinaryOperator::getOpForCompoundAssignment(ca.getOpcode())).str();
  std::string value = "((" + *cc + ")*pork_p " + op + " (" + r + "))";
  Text back = floating ? narrowFloat(comp, t, value) : intToInt(comp, t, value);
  if (!back) return back;
  return Text("({ " + *ct + "* pork_p = &(" + l + "); *pork_p = " + *back + "; *pork_p; })");
}

// &(väg) för ett T&-argument.
// STN-17, STN-39: memset, memcpy och memmove över hela objekt och
// std::bit_cast, i de former Stone godtar (Memset.hpp, LocalCheck). Objekten
// har samma fält i C, så bytena i C-objektet ger samma värden: memset och
// omtolkningar blir memset/memcpy i C över hela C-objektet; en kopia av
// samma typ blir en tilldelning. Prototyperna i stället för string.h.
void Translator::byteDecls() {
  out_.decls.emplace_back("proto:pork_bytes",
                          "void *memset(void *, int, unsigned long);\n"
                          "void *memcpy(void *, const void *, unsigned long);\n");
}

// SLV-11 för omtolkade bitar (STN-39): bitarna i lv (av typen t) är ett
// värde: en bool har byten 0 eller 1, en enum utan fast typ ligger i sitt
// intervall, elementvis i en array. Påståenden att lägga efter kopian, eller
// "" när varje bitmönster är ett värde. En bool prövas på källans byte (src,
// på byte `at`): ESBMC normaliserar en _Bool som bytes kopieras in i.
Text Translator::validBits(QualType t, const std::string& lv, const std::string& src, const std::string& at) {
  t = t.getCanonicalType().getUnqualifiedType();
  if (const auto* arr = ownedArray(t)) {
    std::string k = "pork_q" + std::to_string(++loops_);
    TRY(size, cType(arr->getElementType()));
    TRY(inner, validBits(arr->getElementType(), lv + ".v[" + k + "]", src,
                         "(" + at + ") + " + k + " * sizeof(" + size + ")"));
    if (inner.empty()) return std::string();
    return "for (unsigned long " + k + " = 0; " + k + " < " + llvm::toString(arr->getSize(), 10, false) + "ul; ++" +
           k + ") { " + inner + " } ";
  }
  if (t->isBooleanType())
    return "__CPROVER_assert(((const unsigned char *)&(" + src + "))[" + at +
           "] <= 1, \"reinterpreted bits that are not a bool\"); ";
  if (const EnumDecl* ed = unfixedEnum(t)) {
    auto range = enumRange(*ed);
    if (!range) return fail("reinterpreting bits as an enum whose values do not fit in long long");
    std::string cond = "(long long)(" + lv + ") >= " + std::to_string(range->first) + "LL && (long long)(" + lv +
                       ") < " + std::to_string(range->second) + "LL";
    if (!ed->getIntegerType()->isSignedIntegerOrEnumerationType())
      cond = "(unsigned long long)(" + lv + ") < 9223372036854775808ULL && " + cond;
    return "__CPROVER_assert(" + cond + ", \"conversion to enum out of range\"); ";
  }
  return std::string();
}

std::optional<Text> Translator::byteCall(const CallExpr& c) {
  // STN-255: a write into a buffer of bytes (a span or an array of variable
  // length, both {size, data} in C). The bytes are inside the buffer; for
  // memcpy between buffers, the two ranges do not overlap.
  if (!memsetWhole(c) && !memcpyWhole(c))
    if (auto w = bufferWrite(c)) {
      byteDecls();
      out_.decls.emplace_back("proto:pork_memmove", "void *memmove(void *, const void *, unsigned long);\n");
      const std::string n = std::to_string(++loops_);
      std::string code;
      auto position = [&](const BytePlace& p, const std::string& name) -> Text {
        TRY(b, expr(p.ref));
        std::string k = "0ul";
        if (p.offset != nullptr) {
          TRY(o, expr(p.offset));
          k = p.offset->getType()->isSignedIntegerType()
                  ? "({ long long pork_k = (long long)(" + o + "); __CPROVER_assert(pork_k >= 0, \"buffer position not negative\"); (unsigned long)pork_k; })"
                  : "(unsigned long)(" + o + ")";
        }
        code += "unsigned long " + name + " = " + k + "; ";
        if (p.vla) code += "__CPROVER_assert((" + b + ").data != 0, \"null pointer to an array of variable length\"); ";
        return b;
      };
      auto inside = [&](const std::string& b, const std::string& k, const std::string& count) {
        code += "__CPROVER_assert(" + k + " <= (" + b + ").size && (" + b + ").size - " + k + " >= " + count +
                ", \"bytes inside the buffer\"); ";
      };
      std::string k = "pork_wk" + n;
      TRY(to, position(w->to, k));
      std::string count = "pork_wn" + n;
      if (w->kind == BufferWrite::Kind::store) {
        TRY(x, expr(w->xRef));
        code += "unsigned long " + count + " = sizeof(" + x + "); ";
        inside(to, k, count);
        code += "memcpy((" + to + ").data + " + k + ", &(" + x + "), " + count + "); ";
        return "({ " + code + "(void)0; })";
      }
      TRY(nx, expr(w->count));
      if (w->count->getType()->isSignedIntegerType())
        code += "__CPROVER_assert((long long)(" + nx + ") >= 0, \"byte count not negative\"); ";
      code += "unsigned long " + count + " = (unsigned long)(" + nx + "); ";
      inside(to, k, count);
      if (w->kind == BufferWrite::Kind::set) {
        TRY(v, expr(w->value));
        code += "memset((" + to + ").data + " + k + ", (int)(" + v + "), " + count + "); ";
        return "({ " + code + "(void)0; })";
      }
      std::string j = "pork_wj" + n;
      TRY(from, position(*w->from, j));
      inside(from, j, count);
      std::string d = "(" + to + ").data + " + k, src = "(" + from + ").data + " + j;
      if (!w->overlap)
        code += "__CPROVER_assert((unsigned long)(" + d + ") + " + count + " <= (unsigned long)(" + src +
                ") || (unsigned long)(" + src + ") + " + count + " <= (unsigned long)(" + d + "), \"memcpy between overlapping bytes (memmove allows it)\"); ";
      code += std::string(w->overlap ? "memmove(" : "memcpy(") + d + ", " + src + ", " + count + "); ";
      return "({ " + code + "(void)0; })";
    }
  if (auto m = memsetWhole(c)) {
    byteDecls();
    TRY(x, expr(m->second));
    TRY(v, expr(c.getArg(1)));
    return "memset(&(" + x + "), " + v + ", sizeof(" + x + "))";
  }
  if (auto m = memcpyWhole(c); m && m->fromVla) {
    // STN-254: sizeof x bytes from position k of the array a points to.
    TRY(x, expr(m->xRef));
    TRY(a, expr(m->fromVla->array));
    std::string k = "0ul";
    if (m->fromVla->offset != nullptr) {
      TRY(o, expr(m->fromVla->offset));
      k = "(unsigned long)(" + o + ")";
      if (m->fromVla->offset->getType()->isSignedIntegerType())
        k = "({ long long pork_k = (long long)(" + o + "); __CPROVER_assert(pork_k >= 0, \"" +
            "array position not negative\"); (unsigned long)pork_k; })";
    }
    byteDecls();
    TRY(vt, vlaStruct(vlaPointee(m->fromVla->array->getType())));
    std::string n = std::to_string(++loops_);
    std::string at = "pork_bk" + n, v = "pork_bv" + n;
    std::string read = vt + " " + v + " = " + a + "; unsigned long " + at + " = " + k + "; __CPROVER_assert(" + v +
                       ".data != 0, \"null pointer to an array of variable length\"); __CPROVER_assert(" + at +
                       " <= " + v + ".size && " + v + ".size - " + at + " >= sizeof(" + x +
                       "), \"read inside the array\"); memcpy(&(" + x + "), " + v + ".data + " + at + ", sizeof(" + x +
                       ")); ";
    // A bool is checked on the source's bytes (validBits).
    TRY(check, validBits(m->x->getType().getNonReferenceType(), x, v + ".data[" + at + "]"));
    return "({ " + read + check + "(void)0; })";
  }
  if (auto m = memcpyWhole(c); m && m->from) {
    // STN-253: sizeof x bytes from position k of the span into x. The
    // bytes shall be inside the span's size (not its capacity in the model).
    TRY(x, expr(m->xRef));
    TRY(s, expr(m->from->spanRef));
    std::string k = "0ul";
    if (m->from->offset != nullptr) {
      TRY(o, expr(m->from->offset));
      k = "(unsigned long)(" + o + ")";
      if (m->from->offset->getType()->isSignedIntegerType())
        k = "({ long long pork_k = (long long)(" + o + "); __CPROVER_assert(pork_k >= 0, \"" +
            "buffer position not negative\"); (unsigned long)pork_k; })";
    }
    byteDecls();
    QualType tx = m->x->getType().getNonReferenceType();
    std::string n = std::to_string(++loops_);
    std::string at = "pork_bk" + n;
    std::string read = "unsigned long " + at + " = " + k + "; __CPROVER_assert(" + at + " <= (" + s + ").size && (" + s +
                       ").size - " + at + " >= sizeof(" + x + "), \"buffer read inside the span\"); memcpy(&(" + x +
                       "), (" + s + ").data + " + at + ", sizeof(" + x + ")); ";
    TRY(check, validBits(tx, x, "(" + s + ").data[" + at + "]"));
    return "({ " + read + check + "(void)0; })";
  }
  if (auto m = memcpyWhole(c)) {
    TRY(x, expr(m->xRef));
    if (m->literal != nullptr) {
      byteDecls();
      if (m->literal->getCharByteWidth() != 1) return fail("wide string literal in memcpy");
      std::string l = "\"";
      for (unsigned char ch : m->literal->getBytes()) {  // oktalt: inga escape- eller trigraffällor
        char buf[5];
        std::snprintf(buf, sizeof buf, "\\%03o", ch);
        l += buf;
      }
      l += "\"";
      return "memcpy(&(" + x + "), " + l + ", sizeof(" + x + "))";
    }
    TRY(y, expr(m->yRef));
    QualType tx = m->x->getType().getNonReferenceType();
    QualType ty = m->y->getType().getNonReferenceType();
    if (ctx_.hasSameUnqualifiedType(tx, ty)) return "(" + x + " = " + y + ")";
    byteDecls();
    TRY(check, validBits(tx, x, y));
    if (check.empty()) return "memcpy(&(" + x + "), &(" + y + "), sizeof(" + x + "))";
    return "({ memcpy(&(" + x + "), &(" + y + "), sizeof(" + x + ")); " + check + "(void)0; })";
  }
  if (const FunctionDecl* fd = c.getDirectCallee(); fd != nullptr && c.getNumArgs() == 1 &&
                                                     pork::library::systemDeclaration(*fd) &&
                                                     fd->getQualifiedNameAsString() == "std::bit_cast") {
    TRY(to, cType(c.getType()));
    TRY(from, cType(c.getArg(0)->getType().getUnqualifiedType()));
    TRY(a, expr(c.getArg(0)));
    byteDecls();
    // Kopian och SLV-11-kontrollen på anropsstället, så att ett fel får
    // raden i källan. Egna namn per anrop: bit_cast kan stå i bit_cast.
    std::string n = std::to_string(++loops_);
    std::string v = "pork_bv" + n, t = "pork_bt" + n;
    TRY(check, validBits(c.getType(), t, v));
    return "({ " + from + " " + v + " = " + a + "; " + to + " " + t + "; memcpy(&" + t + ", &" + v + ", sizeof " + t +
           "); " + check + t + "; })";
  }
  return std::nullopt;
}

// SLV-76, [utility.exchange]: std::exchange(obj, v) is `T old =
// std::move(obj); obj = std::forward<U>(v); return old;`, with v bound
// before the body runs. In C: v's value first, then obj's, then the store.
// obj is a path that is no owning field (those have their own forms), and
// v a value of obj's type that nothing reads afterwards: a temporary, or a
// path of a scalar type (a copy); a null pointer constant for a pointer.
std::optional<Text> Translator::exchangeFunction(const CallExpr& c, const FunctionDecl& callee) {
  if (c.getNumArgs() != 2 || !pork::library::systemDeclaration(callee) ||
      callee.getQualifiedNameAsString() != "std::exchange")
    return std::nullopt;
  const Expr* obj = c.getArg(0);
  if (owningField(obj) != nullptr) return std::nullopt;
  if (!isPath(obj, true)) return fail("std::exchange of this object (not translated yet)");
  QualType t = obj->getType().getNonReferenceType().getUnqualifiedType();
  const Expr* value = strip(c.getArg(1));
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(value)) value = strip(m->getSubExpr());
  const bool null = t->isPointerType() && value->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull);
  const bool same = ctx_.hasSameUnqualifiedType(t, value->getType().getNonReferenceType());
  if (!null && !(same && (!value->isGLValue() || t->isScalarType())))
    return fail("std::exchange with this new value (not translated yet)");
  TRY(ct, cType(t));
  TRY(x, expr(obj));
  std::string y = "0";
  if (!null) {
    TRY(v, expr(value));
    y = v;
  }
  std::string n = std::to_string(++loops_);
  std::string in = "pork_exv" + n, old = "pork_exo" + n;
  return Text("({ " + ct + " " + in + " = " + y + "; " + ct + " " + old + " = " + x + "; " + x + " = " + in + "; " +
              old + "; })");
}

// SLV-162: the variable a reference field of an aggregate is bound to, when
// its C object is the C++ object: a local or a value parameter (not a
// reference, not static), or a T& parameter (a pointer in C). A const T&
// parameter is a copy in C (SLV-39), and a temporary is not bound here.
const Expr* Translator::refFieldTarget(const Expr* e) const {
  const Expr* x = e->IgnoreParenImpCasts();
  const auto* dr = dyn_cast<DeclRefExpr>(x);
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || !vd->hasLocalStorage()) return nullptr;
  if (vd->getType()->isReferenceType()) return isa<ParmVarDecl>(vd) && pointers_.contains(vd) ? x : nullptr;
  return x;
}

Text Translator::address(const Expr* e) {
  if (isThis(e)) {
    if (self_ == Self::none) return fail("'this' outside a method");
    return selfPointer();
  }
  if (isa<MaterializeTemporaryExpr>(strip(e)))
    return fail("temporary passed as non-const reference");
  TRY(x, expr(e));
  return "&" + x;
}

// SLV-59: en referensparameter är en pekare i C om den är T& (som förut)
// eller const std::string& i en funktion som översätts (inte ett kontrakt):
// en std::string_view in i den pekar då på anroparens sträng, som i C++.
bool Translator::viaPointer(QualType param, const FunctionDecl* callee) const {
  const auto* ref = param->getAs<ReferenceType>();
  if (ref == nullptr) return false;
  QualType t = ref->getPointeeType();
  if (!t.isConstant(ctx_)) return true;
  std::set<const CXXRecordDecl*> seen;
  return callee != nullptr && !isTrustedCallee(*callee) && (holdsString(t, seen) || large(t) || addressTaken(t, *callee));
}

// SLV-201: does the callee take the address of a `const T&` parameter of
// type t (`&v`, `&v.f`, `&v[k]`), as `Holder(const V& v) : p(&v)` does?
// Then the parameter is a pointer in C, so that the address is the
// caller's object, which lives on after the call, and not a copy's.
bool Translator::addressTaken(QualType t, const FunctionDecl& callee) const {
  const FunctionDecl* def = nullptr;
  if (!callee.hasBody(def) || def == nullptr) return false;
  auto [it, fresh] = addressTaken_.try_emplace(def);
  if (fresh) {
    std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
      if (st == nullptr) return;
      if (const auto* u = dyn_cast<UnaryOperator>(st); u != nullptr && u->getOpcode() == UO_AddrOf) {
        const Expr* e = u->getSubExpr();
        for (;;) {
          e = e->IgnoreParenImpCasts();
          if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && !m->isArrow()) e = m->getBase();
          else if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) e = a->getBase();
          else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e); oc != nullptr && oc->getOperator() == OO_Subscript)
            e = oc->getArg(0);
          else break;
        }
        if (const auto* dr = dyn_cast<DeclRefExpr>(e))
          if (const auto* pv = dyn_cast<ParmVarDecl>(dr->getDecl()); pv != nullptr && pv->getType()->isReferenceType())
            it->second.insert(pv->getType()->getPointeeType().getCanonicalType().getUnqualifiedType().getTypePtr());
      }
      for (const Stmt* c : st->children()) walk(c);
    };
    walk(def->getBody());
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(def))
      for (const CXXCtorInitializer* init : ctor->inits()) walk(init->getInit());
  }
  return it->second.contains(t.getCanonicalType().getUnqualifiedType().getTypePtr());
}

// SLV-59: an object of at least kLargeObjectBytes (a std::array of 64 KiB,
// a struct with one): copying it in C costs the prover in every call and
// every postcondition, so a const T& to it is a pointer, as T& is.
bool Translator::large(QualType t) const { return options_.largeByPointer && largeObject(t); }

bool Translator::largeObject(QualType t) const {
  t = t.getCanonicalType().getNonReferenceType();
  if (t->isIncompleteType() || t->isDependentType()) return false;
  return ctx_.getTypeSizeInChars(t).getQuantity() >= kLargeObjectBytes;
}

// *this i en const-metod: en pekare om klassen innehåller en std::string och
// metoden översätts (SLV-59), annars ett värde.
bool Translator::constSelfPointer(const CXXMethodDecl& md) const {
  if (!md.isConst() || !objectMember(md) || isTrustedCallee(md)) return false;
  std::set<const CXXRecordDecl*> seen;
  QualType self = selfTypeOf(md);
  return holdsString(self, seen) || large(self);
}

// Innehåller ett T en std::string (fält, baser, arrayelement, typargument
// till std-typer), som en vy kan peka in i?
bool Translator::holdsString(QualType t, std::set<const CXXRecordDecl*>& seen) const {
  t = t.getCanonicalType().getNonReferenceType();
  while (const auto* at = ctx_.getAsArrayType(t)) t = at->getElementType().getCanonicalType();
  if (stringSpec(t) != nullptr) return true;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  if (!seen.insert(rd).second) return false;
  if (pork::library::systemDeclaration(*rd)) {
    if (viewSpec(t) != nullptr) return false;
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
        if (a.getKind() == TemplateArgument::Type && holdsString(a.getAsType(), seen)) return true;
        if (a.getKind() == TemplateArgument::Pack)
          for (const TemplateArgument& b : a.pack_elements())
            if (b.getKind() == TemplateArgument::Type && holdsString(b.getAsType(), seen)) return true;
      }
    return false;
  }
  for (const CXXBaseSpecifier& b : rd->bases())
    if (holdsString(b.getType(), seen)) return true;
  for (const FieldDecl* f : rd->fields())
    if (!f->getType()->isReferenceType() && holdsString(f->getType(), seen)) return true;
  return false;
}

// Argumentet till en sådan parameter: adressen till en väg, annars till en
// kopia som lever i anroparens block (en C++-temporär lever till slutet av
// det fullständiga uttrycket; Stone har underkänt lån som lever längre).
Text Translator::pointerArgument(QualType param, const Expr* arg) {
  QualType t = param->getPointeeType();
  if (isOutputStreamRef(param)) return streamPointer(arg);  // SLV-138
  if (isInputStreamRef(param)) return inputStreamPointer(arg);  // SLV-152
  // SLV-76: T&& från std::move(x): x själv (flyttkonstruktorn ändrar källan).
  if (param->isRValueReferenceType())
    if (const Expr* src = movedPath(arg)) return address(src);
  // A prvalue bound to T&& (`std::exchange(x, T(...))`, `keep(T(...))`):
  // the temporary, a C object of the caller's block, below.
  const bool temporary = param->isRValueReferenceType() && isa<MaterializeTemporaryExpr>(strip(arg));
  if (!temporary && (!t.isConstant(ctx_) || isPath(arg))) return address(arg);
  TRY(ct, cType(t.getUnqualifiedType()));
  TRY(x, expr(arg));
  return "&((" + ct + "[1]){ " + x + " })[0]";
}

// Alltid kontrakt: pork::trusted och systemheaders. (Egna funktioner utan
// definition här avgörs av Silver, se CFunction::externals.)
bool Translator::isTrustedCallee(const FunctionDecl& callee) {
  return hasAnnotation(callee, Annotation::trusted) || pork::library::systemDeclaration(callee);
}

// std::hypot(float, float) -> std__hypot__float__float
// SLV-68: a std::span from an owned array larger than the model's capacity,
// given straight to a function that callers know by its contract
// (PORK_POST, SLV-18). The caller's proof checks the precondition with the
// real size and, for a std::span<T>, the contract gives the elements new
// values (havocSpan, any size when every bit pattern of T is a value). The
// span is used nowhere else, so no loop of the caller runs over it.
bool Translator::largeSpanArgument(const CXXConstructExpr& c, const FunctionDecl*& withoutPost) {
  const auto* spec = silverSpanSpec(c.getType());
  if (spec == nullptr || (writableSpan(*spec) && !everyBitPatternIsAValue(spanElement(*spec)))) return false;
  const Expr* at = &c;
  for (;;) {
    DynTypedNodeList ps = ctx_.getParents(*at);
    if (ps.size() != 1) return false;
    const auto* e = ps[0].get<Expr>();
    if (e == nullptr) return false;
    if (isa<MaterializeTemporaryExpr, CXXBindTemporaryExpr, ParenExpr>(e) ||
        (isa<ImplicitCastExpr>(e) && (cast<ImplicitCastExpr>(e)->getCastKind() == CK_NoOp ||
                                      cast<ImplicitCastExpr>(e)->getCastKind() == CK_ConstructorConversion))) {
      at = e;
      continue;
    }
    const auto* call = dyn_cast<CallExpr>(e);
    if (call == nullptr || isa<CXXOperatorCallExpr>(call)) return false;
    const FunctionDecl* callee = call->getDirectCallee();
    if (callee == nullptr || isTrustedCallee(*callee) || !callee->isDefined()) return false;
    if (!hasPost(*callee->getDefinition())) {
      withoutPost = callee;
      return false;
    }
    for (unsigned i = 0; i < call->getNumArgs(); ++i)
      if (call->getArg(i) == at) {
        const ConstantArrayType* arr = ownedArray(c.getArg(0)->IgnoreParenImpCasts()->getType());
        std::uint64_t& n = out_.largeSpanCallees[usrOf(*callee)];
        n = std::max(n, arr->getSize().getZExtValue());
        return true;
      }
    return false;
  }
}

// An integer or character type other than bool: every bit pattern is a
// value, so its bytes may be given new values at once.
bool Translator::everyBitPatternIsAValue(QualType t) {
  t = t.getCanonicalType();
  return t->isIntegerType() && !t->isBooleanType() && !t->isEnumeralType();
}

Text Translator::contractFor(const FunctionDecl& callee) {
  if (const auto* md = dyn_cast<CXXMethodDecl>(&callee); md != nullptr && objectMember(md))
    return fail("call to trusted member function '" + displayName(callee) + "'");
  std::string name = ident(trustName(callee));
  std::string params;
  for (const ParmVarDecl* p : callee.parameters()) {
    QualType t = p->getType();
    bool pointer = viaPointer(t, &callee);  // samma C-signatur som en översättning (SLV-59)
    if (const auto* ref = t->getAs<ReferenceType>()) t = ref->getPointeeType();
    if (isConstCharPointer(t)) {  // bara för strängliteraler (StringLiteralArg.hpp)
      name += "__const_char_ptr";
      params += (params.empty() ? "" : ", ") + std::string("const char *");
      continue;
    }
    TRY(ct, cType(t));
    name += "__" + ident(ct);
    params += (params.empty() ? "" : ", ") + ct + (pointer ? " *" : "");
  }
  // PR2 (granskning 2026-12-04): utan parametrar `name__void`, aldrig det
  // nakna namnet: bevisarna har egna modeller för libc-namn (`rand`), som
  // annars ersätter ett saknat kontrakt.
  if (callee.parameters().empty()) name += "__void";
  QualType rt = callee.getReturnType();
  std::string ret = "void";
  if (!rt->isVoidType()) {
    if (const auto* ref = rt->getAs<ReferenceType>()) {
      if (!ref->getPointeeType().isConstant(ctx_))
        return fail("trusted '" + displayName(callee) + "' returns a non-const reference");
      rt = ref->getPointeeType();
    }
    TRY(r, cType(rt));
    ret = r;
  }
  if (!out_.contracts.contains(name)) {
    out_.contracts.emplace(name, trustName(callee));
    out_.decls.emplace_back(name, ret + " " + name + "(" + (params.empty() ? "void" : params) + ");\n");
  }
  return name;
}

void Translator::externalCall(const FunctionDecl& callee, const std::string& name) {
  out_.exitsWanted.insert(usrOf(callee));  // SLV-249
  auto contract = contractFor(callee);
  out_.externals[name] = contract ? *contract : std::string();
  out_.contracts.emplace(name, trustName(callee));
  if (contract) return;
  QualType rt = callee.getReturnType();
  if (rt->isReferenceType()) return;
  std::string ret = "void";
  if (!rt->isVoidType()) {
    auto r = cType(rt);
    if (!r) return;
    ret = *r;
  }
  out_.bodiless[name] = ret + " " + name + "();\n";
}

// SLV-137: a static member function of std::numeric_limits<T> for an
// arithmetic T (max(), min(), lowest(), epsilon(), ...) is constexpr and
// takes nothing: clang evaluates it, and C gets the value as a constant.
// infinity() is the compiler's constant for it. SLV-212: a quiet NaN
// (quiet_NaN(), and the macro NAN, __builtin_nan("")) is a value the provers
// read as NaN.
std::optional<Text> Translator::limitsCall(const CallExpr& c, const FunctionDecl& callee) {
  // The compiler's infinity, as the macros INFINITY and HUGE_VAL spell it.
  unsigned builtin = callee.getBuiltinID();
  if (const auto* bt = c.getType().getCanonicalType()->getAs<BuiltinType>();
      bt != nullptr && (bt->getKind() == BuiltinType::Float || bt->getKind() == BuiltinType::Double)) {
    bool nan = (builtin == Builtin::BI__builtin_nan || builtin == Builtin::BI__builtin_nanf) && c.getNumArgs() == 1 &&
               isa<StringLiteral>(c.getArg(0)->IgnoreParenImpCasts());
    if (const auto* md = dyn_cast<CXXMethodDecl>(&callee);
        md != nullptr && md->isStatic() && c.getNumArgs() == 0 && md->getIdentifier() != nullptr &&
        md->getName() == "quiet_NaN" &&
        md->getParent()->getQualifiedNameAsString() == "std::numeric_limits")
      nan = true;
    if (nan) {
      // A NaN made by 0.0 / 0.0 or the provers' __builtin_nan would be their
      // --nan-check's finding: a value chosen freely among the NaNs instead
      // (sign and payload open: [c.math] and IEEE 754 fix neither).
      std::string t = bt->getKind() == BuiltinType::Float ? "float" : "double";
      std::string v = "pork_nan" + std::to_string(++loops_);
      return Text("({ " + t + " " + v + " = " + nondet(t) + "; __CPROVER_assume(" + v + " != " + v + "); " + v +
                  "; })");
    }
  }
  bool infinity = builtin == Builtin::BI__builtin_inf || builtin == Builtin::BI__builtin_inff ||
                  builtin == Builtin::BI__builtin_huge_val || builtin == Builtin::BI__builtin_huge_valf;
  if (!infinity) {
    const auto* md = dyn_cast<CXXMethodDecl>(&callee);
    if (md == nullptr || !md->isStatic() || c.getNumArgs() != 0) return std::nullopt;
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(md->getParent());
    if (spec == nullptr || spec->getQualifiedNameAsString() != "std::numeric_limits" ||
        spec->getTemplateArgs().size() != 1 || spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
      return std::nullopt;
    QualType t = spec->getTemplateArgs()[0].getAsType();
    if (!t->isArithmeticType()) return std::nullopt;
  }
  Expr::EvalResult r;
  if (!c.EvaluateAsRValue(r, ctx_) || r.HasSideEffects) return std::nullopt;
  if (r.Val.isInt()) return intLiteral(r.Val.getInt(), c.getType());
  // float and double only: C has no literal pork writes for long double.
  const auto* bt = c.getType().getCanonicalType()->getAs<BuiltinType>();
  if (r.Val.isFloat() && !r.Val.getFloat().isNaN() && bt != nullptr &&
      (bt->getKind() == BuiltinType::Float || bt->getKind() == BuiltinType::Double))
    return floatLiteral(r.Val.getFloat(), c.getType());
  return std::nullopt;
}

// SLV-139: std::hash<T>::operator() of std's (T a scalar or a string,
// [unord.hash]) has no run-time error and the model needs no particular
// value: the argument is evaluated and the hash is an unknown size_t.
std::optional<Text> Translator::stdHashCall(const CallExpr& c, const FunctionDecl& callee, const Expr* object,
                                            unsigned first) {
  const auto* md = dyn_cast<CXXMethodDecl>(&callee);
  if (md == nullptr || object == nullptr || md->getOverloadedOperator() != OO_Call ||
      pork::library::projectDeclaration(*md) || c.getNumArgs() != first + 1)
    return std::nullopt;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      object->IgnoreParenImpCasts()->getType().getNonReferenceType()->getAsCXXRecordDecl());  // past a base (libstdc++)
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::hash" ||
      pork::library::projectDeclaration(*spec))
    return std::nullopt;
  auto t = cType(c.getType());
  if (!t) return Text(std::unexpected(t.error()));
  auto x = expr(c.getArg(first));
  if (!x) return x;
  return Text("({ " + discarded(c.getArg(first), *x) + "; " + nondet(*t) + "; })");
}

// A member function of a std class that Silver translates itself: the
// call c of md on object, its arguments from argument `first` on. none
// when md is none of those (the call is then a call of a contract).
std::optional<Text> Translator::stdMemberCall(const CallExpr& c, const CXXMethodDecl& member, const Expr* object,
                                              unsigned first) {
  const CXXMethodDecl* md = &member;
  // SLV-118: libstdc++ declares most members of std::shared_ptr in its bases.
  if (const Expr* so = object != nullptr ? object->IgnoreParenImpCasts() : nullptr;
      so != nullptr && sharedOwnerSpec(so->getType()) != nullptr)
    return sharedCall(c, *md, so, first);
  // SLV-121: the index of a bounds-checked operator[] or at().
  if (std::string m = memberName(*md); (m == "operator[]" || m == "at") && c.getNumArgs() == first + 1) {
    QualType owner = ctx_.getCanonicalTagType(md->getParent());
    if (stdArraySpec(owner) != nullptr || vectorSpec(md->getParent()) != nullptr ||
        inplaceVectorSpec(md->getParent()) != nullptr || dequeSpec(md->getParent()) != nullptr || stringSpec(md->getParent()) != nullptr ||
        silverSpanSpec(owner) != nullptr || viewSpec(owner) != nullptr)
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(c.getArg(first)->IgnoreParens()))
        checkedIndex_.insert(ic);
  }
  if (auto r = mdspanCall(c, *md, object, first)) return *r;  // SLV-239
  if (anyType(ctx_.getCanonicalTagType(md->getParent()))) {  // SLV-235
    if (memberName(*md) != "has_value" || c.getNumArgs() != first || isThis(object)) return std::nullopt;
    TRY(o, objectExpr(object));
    return Text(o + ".has");
  }
  if (errorCodeType(ctx_.getCanonicalTagType(md->getParent())))  // SLV-237
    if (auto r = errorCodeMember(c, *md, object, first)) return *r;
  if (const auto* spec = optionalSpec(md->getParent()))
    return optionalCall(c, *md, object, first, *spec);
  if (const auto* spec = expectedSpec(ctx_.getCanonicalTagType(md->getParent())))
    return expectedCall(c, *md, object, first, *spec);
  if (unexpectedSpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr) {
    if (memberName(*md) != "error" || c.getNumArgs() != first)
      return fail("std::unexpected::" + memberName(*md) + " is not supported");
    TRY(o, objectExpr(object));
    return "(" + o + ").e";
  }
  // SLV-158: whether a stop was requested, or could be, is an unknown
  // value at every query: another thread may request it at any time.
  if (md->getParent()->getQualifiedNameAsString() == "std::stop_token" && pork::library::systemDeclaration(*md)) {
    std::string m = memberName(*md);
    if (m == "stop_possible" && c.getNumArgs() == first) return "((_Bool)" + nondet("_Bool") + ")";
    // SLV-159: the thread notes that it saw a stop (stopSeen).
    // [stoptoken.mem]: a stop once requested stays requested, so on a
    // parameter of this function, one stop state while it runs, a query
    // after a true one is true (stopState).
    if (m == "stop_requested" && c.getNumArgs() == first) {
      const std::string seen = stopSeen();
      std::string now = nondet("_Bool");
      std::string keep;
      if (const auto* dr = dyn_cast_or_null<DeclRefExpr>(object != nullptr ? object->IgnoreParenImpCasts() : nullptr))
        if (const auto* p = dyn_cast<ParmVarDecl>(dr->getDecl()); p != nullptr && stopState(*p)) {
          now = varName(*p) + "__stopped | " + now;
          keep = varName(*p) + "__stopped = pork_stop; ";
        }
      return "({ _Bool pork_stop = " + now + "; " + keep + seen + " = " + seen + " | pork_stop; pork_stop; })";
    }
    return fail("std::stop_token::" + m + " is not supported");
  }
  if (tupleSpec(md->getParent()) != nullptr) return tupleCall(c, *md, object, first);
  if (uniqueSpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr) return uniqueCall(c, *md, object, first);
  if (indirectSpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr) return indirectCall(c, *md, object, first);
  if (const auto* spec = assocOfMember(*md, object)) {
    object = flatObject(*md, object);
    TRY(r, assocCall(c, *md, object, first, *spec));
    // SLV-182: a change of a followed unordered container makes its
    // bucket count any value again (rehash and reserve set it themselves).
    std::string m = memberName(*md);
    if (const VarDecl* state = bucketStateOf(object);
        state != nullptr && !md->isConst() && m != "rehash" && m != "reserve") {
      TRY(o, objectExpr(object));
      std::string bc = varName(*state) + "__bc";
      std::string havoc = bc + " = " + nondet("unsigned long") + "; __CPROVER_assume(" + bc + " >= " +
                          bucketLeast(o) + ");";
      if (md->getReturnType()->isVoidType()) return "({ " + r + "; " + havoc + " })";
      std::string v = "pork_br" + std::to_string(++loops_);
      if (md->getReturnType()->isReferenceType())
        return "(*({ __typeof__(" + r + ")* " + v + " = &(" + r + "); " + havoc + " " + v + "; }))";
      return "({ __typeof__(" + r + ") " + v + " = " + r + "; " + havoc + " " + v + "; })";
    }
    return r;
  }
  if (const auto* conv = dyn_cast<CXXConversionDecl>(md);
      conv != nullptr && stringSpec(md->getParent()) != nullptr && viewSpec(conv->getConversionType()) != nullptr)
    return viewFromString(conv->getConversionType(), object);
  if (const auto* spec = stringSpec(md->getParent())) {
    // SLV-259: the counting reads the size before the call changes it.
    TRY(r, stringCall(c, *md, object, first, *spec));
    TRY(counted, heapStringCall(c, memberName(*md), object, first, *spec));
    if (counted.empty()) return r;
    return "(" + counted + ", " + r + ")";
  }
  if (const auto* spec = vectorSpec(md->getParent())) {
    TRY(r, vectorCall(c, *md, object, first, *spec));
    // SLV-179: an insertion reallocates a followed vector exactly when
    // the new size is greater than its capacity ([vector.modifiers]),
    // which is then at least the new size; resize as the insertion.
    std::string m = memberName(*md);
    if (const VarDecl* followed = capacityFloorOf(object);
        followed != nullptr && (m == "push_back" || m == "emplace_back" || m == "resize")) {
      TRY(o, objectExpr(object));
      std::string cap = varName(*followed) + "__cap";
      std::string grow = "if (" + o + ".size > " + cap + ") { " + cap + " = " + nondet("unsigned long") +
                         "; __CPROVER_assume(" + cap + " >= " + o + ".size); }";
      if (md->getReturnType()->isVoidType()) return "({ " + r + "; " + grow + " })";
      std::string v = "pork_cr" + std::to_string(++loops_);
      if (md->getReturnType()->isReferenceType())
        return "(*({ __typeof__(" + r + ")* " + v + " = &(" + r + "); " + grow + " " + v + "; }))";
      return "({ __typeof__(" + r + ") " + v + " = " + r + "; " + grow + " " + v + "; })";
    }
    return r;
  }
  if (const auto* spec = inplaceVectorSpec(md->getParent()))  // SLV-147
    return vectorCall(c, *md, object, first, *spec);
  if (const auto* spec = dequeSpec(md->getParent()))
    return vectorCall(c, *md, object, first, *spec);
  if (const auto* spec = listSpec(md->getParent()))
    return vectorCall(c, *md, object, first, *spec);
  if (const auto* spec = priorityQueueSpec(md->getParent()))
    return priorityQueueCall(c, *md, object, first, *spec);
  if (adaptorSpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr)  // SLV-168
    return adaptorCall(c, *md, object, first);
  if (silverSpanSpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr)
    return spanCall(c, *md, object, first);
  if (viewSpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr) return viewCall(c, *md, object, first);
  if (const auto* spec = variantSpec(md->getParent()))
    return variantCall(c, *md, object, first, *spec);
  if (valarraySpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr) return valarrayCall(c, *md, object, first);
  if (stdArraySpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr)
    return arrayCall(c, *md, object, first);
  if (bitsetSpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr) return bitsetCall(c, *md, object, first);
  if (initListSpec(ctx_.getCanonicalTagType(md->getParent())) != nullptr) {  // SLV-187
    std::string m = memberName(*md);
    TRY(o, objectExpr(object));
    if (m == "size" && c.getNumArgs() == first) return "(" + o + ").size";
    if (m == "begin" && c.getNumArgs() == first) return "(" + o + ").data";
    if (m == "end" && c.getNumArgs() == first) return "((" + o + ").size ? (" + o + ").data + (" + o + ").size : (" + o + ").data)";
    return fail("std::initializer_list::" + m + " (not translated yet)");
  }
  return std::nullopt;
}

// [iterator.range], [range.prim.size], [range.prim.empty]: std::size(c),
// std::ssize(c) and std::empty(c), and the std::ranges objects of those
// names, are c.size() and c.empty() of a std container, ssize signed; of
// an array of the program's own, its length N. none for any other call.
std::optional<Text> Translator::sizeAccessCall(const CallExpr& c, const FunctionDecl& callee) {
  std::string name;
  const Expr* arg = nullptr;
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c)) {
    if (oc->getOperator() != OO_Call || oc->getNumArgs() != 2) return std::nullopt;
    const auto* dr = dyn_cast<DeclRefExpr>(oc->getArg(0)->IgnoreParenImpCasts());
    const auto* var = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (var == nullptr || var->getIdentifier() == nullptr || !library::rangesNamespace(var->getDeclContext()))
      return std::nullopt;
    name = var->getName().str();
    arg = oc->getArg(1);
  } else if (!isa<CXXMethodDecl>(callee) && callee.getIdentifier() != nullptr && c.getNumArgs() == 1 &&
             library::inStdNamespace(callee)) {
    name = callee.getName().str();
    arg = c.getArg(0);
  }
  if (arg == nullptr || (name != "size" && name != "ssize" && name != "empty")) return std::nullopt;
  QualType t = arg->getType().getNonReferenceType();
  TRY(ct, cType(c.getType()));
  if (const ConstantArrayType* at = ctx_.getAsConstantArrayType(t)) {
    TRY(a, expr(arg));
    std::string n = llvm::toString(at->getSize(), 10, false);
    if (name == "empty") return Text("((void)(" + a + "), " + std::string(at->getSize() == 0 ? "1" : "0") + ")");
    return Text("((void)(" + a + "), (" + ct + ")" + n + "ul)");
  }
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !library::inStdNamespace(*rd)) return std::nullopt;
  const std::string member = name == "ssize" ? "size" : name;
  const CXXMethodDecl* md = nullptr;
  for (const CXXMethodDecl* m : rd->methods())
    if (m->getIdentifier() != nullptr && m->getName() == member && m->getNumParams() == 0 && m->isConst() &&
        !m->isStatic())
      md = m;
  if (md == nullptr || !objectMember(md)) return std::nullopt;
  auto r = stdMemberCall(c, *md, arg, c.getNumArgs());
  if (!r) return std::nullopt;
  if (!*r) return r;
  return Text("((" + ct + ")" + **r + ")");
}

// call: the forms that are not calls of their callee in C: input that
// is new at each evaluation, contract macros, copies and builtins
// (nullopt: none of them).
std::optional<Text> Translator::callForm(const CallExpr& c) {
  // SLV-152: each evaluation reads new input, including a repeated
  // execution of the same expression. No state ties two reads together.
  if (const auto* m = dyn_cast_or_null<CXXMethodDecl>(c.getDirectCallee());
      m && localcheck::randomDevice(m->getParent()) && library::systemDeclaration(*m)) {
    const Expr* receiver = nullptr;
    if (const auto* op = dyn_cast<CXXOperatorCallExpr>(&c); op && op->getNumArgs() == 1)
      receiver = op->getArg(0);
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c); mc && mc->getNumArgs() == 0)
      receiver = mc->getImplicitObjectArgument();
    if (receiver && localcheck::randomDeviceReceiver(*m, *receiver)) {
      if (m->getOverloadedOperator() == OO_Call && ctx_.hasSameType(c.getType(), ctx_.UnsignedIntTy))
        return nondet("unsigned int");
      if (m->getNameAsString() == "entropy" && ctx_.hasSameType(c.getType(), ctx_.DoubleTy)) {
        std::string bits = "pork_entropy" + std::to_string(++loops_);
        std::string width = std::to_string(ctx_.getIntWidth(ctx_.UnsignedIntTy));
        return "({ double " + bits + " = " + nondet("double") + "; __CPROVER_assume(" + bits +
               " >= 0.0 && " + bits + " <= " + width + ".0); " + bits + "; })";
      }
    }
  }
  // SLV-75: the value of a release() call is translated only where it is
  // taken over at once (delete, std::unique_ptr).
  if (const FunctionDecl* callee = c.getDirectCallee();
      callee != nullptr && releasedField(*callee) != nullptr && !releaseConsumed_.contains(&c))
    return fail("result of '" + displayName(*callee) +
                "' other than deleted at once or taken over by a std::unique_ptr (not translated yet)");
  // The array protocol validates both exchanges and their source parameter.
  if (owning_detail::literalExchange(&c, true)) {
    const auto* member = dyn_cast<MemberExpr>(c.getArg(0)->IgnoreParenImpCasts());
    const auto* length = member ? dyn_cast<FieldDecl>(member->getMemberDecl()) : nullptr;
    const auto* method = dyn_cast<CXXMethodDecl>(&fd_);
    if (length && method && isPath(c.getArg(0)) &&
        llvm::any_of(method->getParent()->fields(), [length](const FieldDecl* f) {
          return arrayLength(*f) == length;
        })) {
      TRY(q, expr(c.getArg(0)));
      TRY(ct, cType(length->getType()));
      std::string tmp = "pork_length" + std::to_string(++loops_);
      return "({ " + ct + " " + tmp + " = " + q + "; " + q + " = 0; " + tmp + "; })";
    }
  }
  if (const Expr* a = activeArgument(&c)) return activeTest(*a);  // SLV-254
  if (oldValue(&c) != nullptr) {  // SLV-51: kopian från ingången
    auto it = olds_.find(&c);
    if (it == olds_.end()) return fail("PORK_OLD outside PORK_POST");
    return it->second;
  }
  if (proofCondition(&c)) return fail("PORK_PROVED_FOR inside the body");
  if (preCondition(&c) != nullptr) return fail("PORK_PRE inside the body");
  if (const Expr* inv = loopInvariant(&c)) {  // SLV-125: checked at the start of each round
    if (!firstInLoopBody(c)) return fail("PORK_LOOP_INVARIANT other than as the first statement of a loop body");
    auto t = checkedLoopInvariant(inv);
    if (!t) return t;
    return "__CPROVER_assert(" + *t + ", " + quoted("loop invariant: PORK_LOOP_INVARIANT holds at the start of every round") + ")";
  }
  if (auto r = stdFunctionCallExpr(c)) return *r;  // SLV-174
  if (const CXXMemberCallExpr* q = taskQuery(&c)) return taskMemberCall(*q);  // SLV-159
  if (auto r = byteCall(c)) return *r;  // STN-17, STN-39
  if (const Expr* a = moveArg(&c)) return expr(a);  // en kopia; x används inte igen (Stone)
  // STN-182: `__builtin_expect(e, c)` gives e.
  if (const FunctionDecl* f = c.getDirectCallee();
      f != nullptr && (f->getBuiltinID() == Builtin::BI__builtin_expect ||
                       f->getBuiltinID() == Builtin::BI__builtin_expect_with_probability)) {
    for (unsigned i = 1; i < c.getNumArgs(); ++i)
      if (c.getArg(i)->HasSideEffects(f->getASTContext())) return fail("__builtin_expect with side effects in its hint");
    TRY(e, expr(c.getArg(0)));
    return "(" + e + ")";
  }
  if (auto r = reverseIterCall(c)) return *r;  // SLV-48
  if (auto r = extremaCall(c)) return *r;
  if (auto r = arrayAdvance(c)) return *r;     // SLV-216
  if (auto r = iteratorCall(c)) return *r;
  if (const FunctionDecl* f = c.getDirectCallee();
      f != nullptr && f->getCanonicalDecl() == fd_.getCanonicalDecl() && c.getBeginLoc().isValid())
    openRound("the recursive call", lineOf(c.getBeginLoc()));
  return std::nullopt;
}

// call: std::gcd and std::lcm, with their preconditions.
std::optional<Text> Translator::gcdLcmCall(const CallExpr& c) {
  if (const auto* f = c.getDirectCallee(); f && c.getNumArgs() == 2 && library::systemDeclaration(*f)) {
    const std::string n = f->getQualifiedNameAsString();
    if (n == "std::gcd" || n == "std::lcm") {
      QualType t = c.getType().getCanonicalType();
      if (!t->isIntegerType() || ctx_.getTypeSize(t) > 64) return fail(n + " with this common type");
      const unsigned width = ctx_.getTypeSize(t);
      const auto limit = t->isSignedIntegerType() ? llvm::APInt::getSignedMaxValue(width) : llvm::APInt::getMaxValue(width);
      const std::string max = llvm::toString(limit, 10, false) + "ull";
      TRY(ct, cType(t));
      std::string k = std::to_string(++loops_), a = "pork_ma" + k, b = "pork_mb" + k;
      std::string code = "({ ";
      for (unsigned j = 0; j < 2; ++j) {
        const Expr* arg = c.getArg(j);
        TRY(v, expr(arg));
        TRY(at, cType(arg->getType().getCanonicalType().getUnqualifiedType()));
        std::string u = j ? b : a, raw = u + "_raw";
        // Take the magnitude in unsigned arithmetic, including INT_MIN.
        code += at + " " + raw + " = " + v + "; unsigned long long " + u + " = ";
        if (arg->getType()->isSignedIntegerType())
          code += raw + " < 0 ? (unsigned long long)(-(" + raw + " + 1)) + 1ull : ";
        code += "(unsigned long long)" + raw + "; __CPROVER_assert(" + u + " <= " + max + ", " +
                quoted("precondition of '" + n + "': magnitudes are representable") + "); ";
      }
      const std::string x = a + "_x", y = b + "_y", r = a + "_r";
      code += "unsigned long long " + x + " = " + a + ", " + y + " = " + b + "; while (" + y + " != 0) { "
              "unsigned long long " + r + " = " + x + " % " + y + "; " + x + " = " + y + "; " + y + " = " + r + "; } ";
      if (n == "std::lcm")
        code += "if (" + b + " != 0) { " + x + " = " + a + " / " + x + "; __CPROVER_assert(" + x + " <= " + max +
                " / " + b + ", " + quoted("precondition of 'std::lcm': result is representable") + "); " +
                x + " *= " + b + "; } else " + x + " = 0; ";
      return code + "(" + ct + ")" + x + "; })";
    }
  }
  return std::nullopt;
}

// call: a memberwise assignment (operator=).
std::optional<Text> Translator::assignmentCall(const CallExpr& c) {
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c); oc != nullptr && isMemberwiseAssign(*oc) &&
                                                        uniqueSpec(oc->getArg(0)->getType()) != nullptr)
    if (const auto* md = dyn_cast_or_null<CXXMethodDecl>(c.getDirectCallee()))  // SLV-77: förstör det gamla
      return uniqueCall(c, *md, oc->getArg(0), 1);
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c); oc != nullptr && isMemberwiseAssign(*oc) &&
                                                        sharedOwnerSpec(oc->getArg(0)->getType()) != nullptr)
    if (const auto* md = dyn_cast_or_null<CXXMethodDecl>(c.getDirectCallee()))  // SLV-118
      return sharedCall(c, *md, oc->getArg(0), 1);
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c); oc != nullptr && isMemberwiseAssign(*oc)) {
    if (userMove(oc->getArg(0)->getType()))  // SLV-76
      return fail("assignment of " + oc->getArg(0)->getType().getAsString() +
                  ", which contains a type with a user-provided copy or move constructor (not translated yet)");
    if (userAssign(oc->getArg(0)->getType()))  // SLV-40
      return fail("assignment of " + oc->getArg(0)->getType().getAsString() +
                  ", which runs a user-provided assignment operator of a member or base (not translated yet)");
    if (destroysOnAssign(oc->getArg(0)->getType()))
      return fail("assignment of " + oc->getArg(0)->getType().getAsString() +
                  ", which may run a user-provided destructor in a std member (not translated yet)");
    if (auto s = unionStore(oc->getArg(0), oc->getArg(1))) return *s;  // SLV-254
    TRY(l, expr(oc->getArg(0)));
    TRY(r, movedValue(oc->getArg(1)));
    return "(" + l + " = " + r + ")";
  }
  return std::nullopt;
}


// call: a call of a closure (operator() of a lambda).
std::optional<Text> Translator::closureCall(const CallExpr& c, const FunctionDecl* callee) {
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c); oc != nullptr && oc->getOperator() == OO_Call) {
    // STN-218: the closure as an explicit object parameter has no C form yet.
    if (const auto* md = dyn_cast<CXXMethodDecl>(callee);
        md != nullptr && md->getParent()->isLambda() && md->isExplicitObjectMemberFunction())
      return fail("lambda with an explicit object parameter");
    const auto* dr = dyn_cast<DeclRefExpr>(oc->getArg(0)->IgnoreParenImpCasts());
    const auto* var = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    // STN-147: [...] { ... }(args): fångsterna med värdena nu.
    const Expr* obj = oc->getArg(0)->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(obj)) obj = m->getSubExpr()->IgnoreImplicit();
    if (const auto* le = dyn_cast<LambdaExpr>(obj->IgnoreParens())) {
      const auto& op = llvm::cast<CXXMethodDecl>(*callee);
      std::vector<std::string> args;
      for (unsigned i = 1; i < oc->getNumArgs(); ++i) {
        TRY(a, argument(op, i - 1, oc->getArg(i)));
        args.push_back(a);
      }
      return lambdaCall(op, *le, nullptr, args);
    }
    if (var != nullptr && lambdaVars_.contains(var)) {
      const auto& op = llvm::cast<CXXMethodDecl>(*callee);
      std::vector<std::string> args;
      for (unsigned i = 1; i < oc->getNumArgs(); ++i) {
        TRY(a, argument(op, i - 1, oc->getArg(i)));
        args.push_back(a);
      }
      return lambdaCall(op, *lambdaVars_.at(var), var, args);
    }
    // A closure made from its type, `decltype(f){}(x)` or `F{}(x)` in a
    // template: only a lambda that captures nothing has a default
    // constructor, and the call is its function of the arguments alone.
    // Another closure object (one a call returns, a member) has no C form.
    if (const auto* md = dyn_cast<CXXMethodDecl>(callee); md != nullptr && md->getParent()->isLambda()) {
      const auto* made = dyn_cast<CXXTemporaryObjectExpr>(obj->IgnoreParens());
      if (made == nullptr || made->getNumArgs() != 0 || md->getParent()->capture_size() != 0)
        return fail("call of a lambda through a closure object other than the lambda expression, a local lambda "
                    "variable or an empty one made from its type");
      std::vector<std::string> args;
      for (unsigned i = 1; i < oc->getNumArgs(); ++i) {
        TRY(a, argument(*md, i - 1, oc->getArg(i)));
        args.push_back(a);
      }
      TRY(name, lambdaFunction(*md, nullptr));
      return name + "(" + llvm::join(args, ", ") + ")";
    }
  }
  return std::nullopt;
}

// call: the std library's functions that have a form of their own.
std::optional<Text> Translator::stdLibraryCall(const CallExpr& c, const FunctionDecl* callee) {
  if (pork::library::systemDeclaration(*callee))
    if (std::optional<std::string> why = destroysInStd(c, *callee)) return fail(*why);  // SLV-74
  if (pork::library::systemDeclaration(*callee)) {
    if (auto r = variantFunction(c, *callee)) return *r;
    if (auto r = chronoFunction(c, *callee)) return *r;  // SLV-232
    if (auto r = complexFunction(c, *callee)) return *r;  // SLV-236
    if (auto r = randomCall(c, *callee)) return *r;      // SLV-238
    // SLV-35: two std::allocator objects compare equal ([allocator.globals]).
    if (const OverloadedOperatorKind k = callee->getOverloadedOperator();
        (k == OO_EqualEqual || k == OO_ExclaimEqual) && c.getNumArgs() == 2) {
      const auto* l = c.getArg(0)->getType()->getAsCXXRecordDecl();
      const auto* r = c.getArg(1)->getType()->getAsCXXRecordDecl();
      if (l != nullptr && r != nullptr && isStdAllocator(*l) && isStdAllocator(*r)) {
        TRY(a, expr(c.getArg(0)));
        TRY(b, expr(c.getArg(1)));
        return "((void)(" + a + "), (void)(" + b + "), " + (k == OO_EqualEqual ? "1" : "0") + ")";
      }
    }
    if (auto r = optionalCompare(c, *callee)) return *r;
    if (auto r = expectedCompare(c)) return *r;
    if (auto r = vocabularyOrder(c)) return *r;
    if (auto r = orderingFunction(c)) return *r;
    if (auto r = stringFunction(c)) return *r;
    if (auto r = sequenceEquality(c)) return *r;
    if (auto r = viewFunction(c)) return *r;
    if (auto r = arrayFunction(c, *callee)) return *r;
    if (auto r = tupleFunction(c, *callee)) return *r;
    if (auto r = uniqueFunction(c, *callee)) return *r;
    if (auto r = sharedFunction(c, *callee)) return *r;  // SLV-118
    if (auto r = indirectFunction(c, *callee)) return *r;
    if (auto r = exchangeFunction(c, *callee)) return *r;
  }
  return std::nullopt;
}


// DIA-2: a library function whose call the translation wrote out as a
// model, not as a call of its contract (callTranslation's contract
// branch notes those in contractCalls_).
Text Translator::call(const CallExpr& c) {
  Text r = callTranslation(c);
  const FunctionDecl* callee = c.getDirectCallee();
  if (r && callee != nullptr && pork::library::systemDeclaration(*callee) && !contractCalls_.contains(&c))
    out_.comparison.libraryModels.insert(usrOf(*callee));
  return r;
}

Text Translator::callTranslation(const CallExpr& c) {
  if (calleeExit(c.getDirectCallee())) return fail("exceptional call outside a supported statement");
  // SLV-255: an x86 intrinsic, from its header body.
  if (intrinsicCall(c, ctx_)) {
    if (auto mem = memoryIntrinsic(c.getDirectCallee()->getName())) return mem->store ? vectorStore(c, *mem) : vectorLoad(c, *mem);
    return intrinsicInline(c);
  }
  if (auto r = callForm(c)) return *r;
  if (auto r = gcdLcmCall(c)) return *r;
  if (auto r = assignmentCall(c)) return *r;
  const FunctionDecl* callee = c.getDirectCallee();
  if (auto r = callee == nullptr ? functionPointerCall(c) : std::nullopt) return *r;  // SLV-160
  if (callee == nullptr) return fail("indirect call");
  if (auto r = limitsCall(c, *callee)) return *r;
  if (auto r = fromCharsCall(c, *callee)) return *r;
  if (auto r = toCharsCall(c, *callee)) return *r;
  if (auto r = formatCall(c, *callee)) return *r;
  if (auto r = sizeAccessCall(c, *callee)) return *r;
  if (auto r = closureCall(c, callee)) return *r;
  if (auto r = stdLibraryCall(c, callee)) return *r;

  const Expr* object = nullptr;
  unsigned first = 0;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c)) {
    object = mc->getImplicitObjectArgument();
    // SLV-147: the result of try_push_back or try_emplace_back is only
    // tested (STN-240): has_value() and its bool are whether it added.
    if (const auto* md = dyn_cast<CXXMethodDecl>(callee); md != nullptr && c.getNumArgs() == 0 &&
        (isa<CXXConversionDecl>(md) ? md->getReturnType()->isBooleanType()
                                    : md->getIdentifier() != nullptr && md->getName() == "has_value"))
      if (const auto* inner = dyn_cast<CXXMemberCallExpr>(object->IgnoreImplicit()))
        if (const CXXMethodDecl* im = inner->getMethodDecl();
            im != nullptr && im->getIdentifier() != nullptr &&
            (im->getName() == "try_push_back" || im->getName() == "try_emplace_back") &&
            inplaceVectorSpec(im->getParent()) != nullptr)
          return expr(inner);
  } else if (const auto* md = dyn_cast<CXXMethodDecl>(callee);
             md != nullptr && objectMember(md) && isa<CXXOperatorCallExpr>(&c)) {
    object = c.getArg(0);
    first = 1;
  } else if (const auto* sm = dyn_cast<CXXMethodDecl>(callee);
             sm != nullptr && sm->isStatic() && isa<CXXOperatorCallExpr>(&c)) {
    first = 1;  // STN-164: static operator(): argument 0 är objektet, ingen parameter
  }

  if (auto r = stdHashCall(c, *callee, object, first)) return *r;  // SLV-139
  // Ett dispatchande anrop får aldrig bindas till en av implementationerna
  // (t.ex. basens kropp om den råkar finnas i programmet).
  if (const auto* md = dyn_cast<CXXMethodDecl>(callee); md != nullptr && isDispatch(c, *md, object)) {
    if (auto known = knownDynamicCall(c, *md, object, first)) return *known;  // SLV-190
    TRY(owned, polymorphicReceiver(object));  // SLV-190: p->f() checks that p owns an object
    TRY(call, dispatchCall(c, *md, first));
    return owned.empty() ? call : "(" + owned + call + ")";
  }

  // STN-212, SLV-45: only the name outlives the temporary index.
  // Evaluate the polymorphic glvalue once before producing the text.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c)) {
    if (const auto* ctor = localcheck::typeIndexName(*mc)) {
      const auto* ti = llvm::cast<CXXTypeidExpr>(ctor->getArg(0)->IgnoreParens());
      TRY(text, libraryText("std::type_index name"));
      if (ti->isTypeOperand() || !ti->isPotentiallyEvaluated()) return text;
      const Expr* operand = ti->getExprOperand();
      if (!standardStream(operand).empty()) return text;
      TRY(value, expr(operand));
      return "(" + discarded(operand, value) + ", " + text + ")";
    }
  }
  // SLV-198: std::source_location::current() and its members.
  if (const auto* md = dyn_cast<CXXMethodDecl>(callee); md != nullptr && isSourceLocation(*md->getParent())) {
    const std::string m = memberName(*md);
    const unsigned nargs = c.getNumArgs() - first;
    if (m == "current" && md->isStatic()) return sourceLocationValue();
    if ((m == "line" || m == "column") && nargs == 0 && object != nullptr) {
      TRY(o, objectExpr(object));
      return "(" + o + ")." + m;
    }
    if ((m == "file_name" || m == "function_name") && nargs == 0 && object != nullptr) {
      TRY(o, expr(object));
      TRY(text, libraryText("std::source_location text"));
      return "((void)(" + o + "), " + text + ")";
    }
    return fail("std::source_location::" + m + " (not translated yet)");
  }
  // SLV-147: capacity(), max_size(), reserve(n) and shrink_to_fit() of a
  // std::inplace_vector are static members ([inplace.vector.overview]).
  if (const auto* md = dyn_cast<CXXMethodDecl>(callee); md != nullptr && md->isStatic())
    if (const auto* spec = inplaceVectorSpec(md->getParent()))
      if (auto cap = inplaceCapacity(*spec)) {
        const std::string m = memberName(*md);
        const std::string n = std::to_string(*cap) + "ul";
        const unsigned nargs = c.getNumArgs() - first;
        if ((m == "capacity" || m == "max_size") && nargs == 0) return "(" + n + ")";
        if (m == "shrink_to_fit" && nargs == 0) return std::string("((void)0)");
        if (m == "reserve" && nargs == 1) {
          TRY(k, expr(c.getArg(first)));
          return "({ unsigned long pork_ivr = (unsigned long)(" + k + "); __CPROVER_assert(pork_ivr <= " + n + ", " +
                 quoted("std::inplace_vector::reserve throws std::bad_alloc: n > capacity()") +
                 "); __CPROVER_assume(pork_ivr <= " + n + "); (void)pork_ivr; })";
        }
        return fail("std::inplace_vector::" + m + " (not translated yet)");
      }
  if (const auto* md = dyn_cast<CXXMethodDecl>(callee); md != nullptr && objectMember(md))
    if (auto r = stdMemberCall(c, *md, object, first)) return *r;

  std::string name;
  if (auto s = toStringCall(c, *callee)) return *s;  // SLV-169
  if (auto s = stoCall(c, *callee)) return *s;      // SLV-169
  if (auto s = filesystemQuery(c, *callee)) return *s;  // SLV-233
  if (auto s = anyCast(c, *callee)) return *s;          // SLV-235
  if (auto s = pathCall(c, *callee)) return *s;         // SLV-237
  if (isTrustedCallee(*callee)) {
    TRY(n, contractFor(*callee));
    name = n;
    contractCalls_.insert(&c);
  } else {
    name = cFunctionName(*callee);
    if (inContract_) out_.contractCallees.insert(usrOf(*callee));
    if (!callee->isDefined()) {  // definierad i en annan TU, eller betrodd via trust-filen
      externalCall(*callee, name);
      out_.contractUsrs.emplace(name, usrOf(*callee));
    }
  }

  std::string args;
  auto add = [&](const std::string& a) { args += (args.empty() ? "" : ", ") + a; };
  // SLV-46: base parts made for the object and the arguments.
  std::vector<BasePart> parts;
  struct Restore {
    std::vector<BasePart>*& slot;
    std::vector<BasePart>* old;
    ~Restore() { slot = old; }
  } restore{baseParts_, baseParts_};
  baseParts_ = &parts;
  if (object != nullptr) {
    const auto* md = llvm::cast<CXXMethodDecl>(callee);
    // SLV-164: a method of a CRTP base runs on the D object itself.
    if (const CXXRecordDecl* d = crtpDerived(*md)) {
      const Expr* o = object;
      for (;;) {
        const auto* bc = dyn_cast<ImplicitCastExpr>(o->IgnoreParens());
        if (bc == nullptr || (bc->getCastKind() != CK_UncheckedDerivedToBase && bc->getCastKind() != CK_DerivedToBase &&
                              bc->getCastKind() != CK_NoOp))
          break;
        o = bc->getSubExpr();
      }
      QualType ot = o->getType()->isPointerType() ? o->getType()->getPointeeType() : o->getType();
      const CXXRecordDecl* ord = ot->getAsCXXRecordDecl();
      bool selfIsD = isThis(o) && self_ != Self::none && isa<CXXMethodDecl>(fd_) &&
                     ctx_.hasSameType(selfTypeOf(llvm::cast<CXXMethodDecl>(fd_)), ctx_.getCanonicalTagType(d));
      if (isThis(o) ? !selfIsD : (ord == nullptr || ord->getCanonicalDecl() != d->getCanonicalDecl()))
        return fail("call of " + displayName(*md) + " on an object that is not seen to be a " + recordName(*d) +
                    " (CRTP, not translated yet)");
      object = o;
    }
    // `p->f()` on a pointer to the method's own class (not `this`, not a
    // pointer converted to a base, SLV-46): the pointer is the object's
    // address, so a method that takes its object as a value gets `*p`.
    bool ownPointer = false;
    if (object->getType()->isPointerType() && !isThis(object)) {
      const Expr* ob = object->IgnoreParens();
      while (const auto* ic = dyn_cast<ImplicitCastExpr>(ob)) {
        if (ic->getCastKind() == CK_DerivedToBase || ic->getCastKind() == CK_UncheckedDerivedToBase) break;
        if (ic->getCastKind() != CK_NoOp && ic->getCastKind() != CK_LValueToRValue) break;
        ob = ic->getSubExpr()->IgnoreParens();
      }
      // A pointer given by a call (`o->f()` through std::optional's or a
      // smart pointer's operator->) is translated as the object itself.
      const auto* ic = dyn_cast<ImplicitCastExpr>(ob);
      ownPointer = (ic == nullptr || (ic->getCastKind() != CK_DerivedToBase &&
                                      ic->getCastKind() != CK_UncheckedDerivedToBase)) &&
                   !isa<CXXStaticCastExpr>(object->IgnoreParens()) && !isa<CallExpr>(ob);
    }
    // SLV-164: `static_cast<D*>(this)->f()`: the cast is already the pointer.
    if (const auto* sc = dyn_cast<CXXStaticCastExpr>(object->IgnoreParens());
        (sc != nullptr && sc->getCastKind() == CK_BaseToDerived && object->getType()->isPointerType()) || ownPointer) {
      TRY(p, expr(object));
      add(constSelfPointer(*md) || !md->isConst() ? p : "(*" + p + ")");
    } else if (constSelfPointer(*md)) {  // SLV-59
      if (isThis(object)) {
        if (self_ == Self::none) return fail("'this' outside a method");
        add(selfPointer());
      } else {
        TRY(o, pointerArgument(ctx_.getLValueReferenceType(object->getType().withConst()), object));
        add(o);
      }
    } else if (md->isConst()) {
      if (isThis(object)) {
        if (self_ == Self::none) return fail("'this' outside a method");
        add(selfValue());
      } else {
        // The object of a const method is a value in C. An object converted
        // to a base (`Base::f()` or `f()` on `this` in a derived class, or
        // `c.Base::f()` on a const object, SLV-46), maybe through `Base`
        // before `const Base`, as a pointer or not: the method gets a copy
        // of the base part.
        const Expr* ob = object->IgnoreParens();
        for (const auto* nc = dyn_cast<ImplicitCastExpr>(ob); nc != nullptr && nc->getCastKind() == CK_NoOp;
             nc = dyn_cast<ImplicitCastExpr>(ob))
          ob = nc->getSubExpr()->IgnoreParens();
        const auto* bc = dyn_cast<ImplicitCastExpr>(ob);
        if (bc != nullptr && (object->getType()->isPointerType() || bc->isGLValue()) &&
            (bc->getCastKind() == CK_DerivedToBase || bc->getCastKind() == CK_UncheckedDerivedToBase)) {
          TRY(o, baseCopy(*bc, *bc->getSubExpr(), true, object->getType()->isPointerType()));
          add(o);
        } else {
          TRY(o, expr(object));
          add(o);
        }
      }
    } else if (const auto* bc = dyn_cast<ImplicitCastExpr>(strip(object));
               bc != nullptr && object->getType()->isPointerType() &&
               (bc->getCastKind() == CK_DerivedToBase || bc->getCastKind() == CK_UncheckedDerivedToBase)) {
      TRY(o, expr(object));  // SLV-46: `this` as a pointer to a base: the base part's address
      add(o);
    } else {
      TRY(o, address(object));
      add(o);
    }
  }
  // STN-175: std::cyl_bessel_j throws std::domain_error for nu < 0
  // or x < 0 (contracts/std.c). In a try block with a handler for it, the
  // arguments are computed once and the call jumps to the handler then.
  if (std::string tn = trustName(*callee); (tn == "std::cyl_bessel_j" || tn == "std::cyl_bessel_jf") &&
                                            object == nullptr && c.getNumArgs() == 2 && first == 0)
    if (std::optional<std::string> jump = catchJump("std::domain_error", nullptr)) {
      TRY(t0, cType(callee->getParamDecl(0)->getType()));
      TRY(t1, cType(callee->getParamDecl(1)->getType()));
      TRY(a0, expr(c.getArg(0)));
      TRY(a1, expr(c.getArg(1)));
      std::string k = std::to_string(++loops_);
      std::string n0 = "pork_bj0_" + k, n1 = "pork_bj1_" + k;
      return "({ " + t0 + " " + n0 + " = " + a0 + "; " + t1 + " " + n1 + " = " + a1 + "; if (" + n0 + " < 0 || " + n1 +
             " < 0) { " + *jump + " } " + name + "(" + n0 + ", " + n1 + "); })";
    }
  for (unsigned i = first; i < c.getNumArgs(); ++i) {
    unsigned pi = i - first;
    if (pi >= callee->getNumParams()) {
      if (std::string out = pork::cOutputName(*callee); !out.empty())  // SLV-108
        return fail("the return value of '" + out + "' (use the call as a statement on its own)");
      return fail("variadic call");
    }
    QualType pt = callee->getParamDecl(pi)->getType();
    const FunctionDecl* def = callee->getDefinition();
    if (const ParmVarDecl* open = pt->isFunctionPointerType() ? openParameterAt(*callee, pi) : nullptr)
      return fail("function pointer parameter '" + open->getNameAsString() + "' of '" + displayName(*callee) +
                  "' whose targets are not known (STN-234)" + openTargetsHint());
    if (pt->isFunctionPointerType() && def != nullptr && localFunctionPointer(*def->getParamDecl(pi))) {
      TRY(a, functionPointerArgument(*def->getParamDecl(pi), c.getArg(i)));  // SLV-173
      add(a);
    } else if (const ParmVarDecl* sp = stdFunctionParameterAt(*callee, pi)) {
      TRY(a, stdFunctionParamArgument(*sp, c.getArg(i)));  // SLV-241
      add(a);
    } else if (const StringLiteral* lit = stringLiteralArg(c.getArg(i), pt)) {
      add(cStringLiteral(*lit));
    } else if (viaPointer(pt, callee)) {
      TRY(a, pointerArgument(pt, c.getArg(i)));
      add(a);
    } else if (std::optional<Text> it = pt->isPointerType() ? arrayIterArgument(*callee, c.getArg(i)) : std::nullopt) {
      if (!*it) return std::unexpected(it->error());  // SLV-134
      add(**it);
    } else {
      TRY(a, expr(c.getArg(i)));
      add(a);
    }
  }
  // SLV-163: the call gives the address of the place it returns.
  const bool place = returnsPath(*callee) && !isTrustedCallee(*callee);
  if (parts.empty()) return place ? "(*" + name + "(" + args + "))" : name + "(" + args + ")";
  std::string before, after;
  for (const BasePart& b : parts) {
    before += b.before;
    after += b.after;
  }
  if (c.getType()->isVoidType()) return "({ " + before + name + "(" + args + "); " + after + "})";
  std::string r = "pork_br" + std::to_string(++loops_);
  std::string all = "({ " + before + "__typeof__(" + name + "(" + args + ")) " + r + " = " + name + "(" + args + "); " +
                    after + r + "; })";
  return place ? "(*" + all + ")" : all;
}

// Anrop till en egen konstruktor med objektet `self` (en pekare) först.
// Ett element i taget med en egen standardkonstruktor ([dcl.init.general]:
// elementen initieras i ordning från index 0).
Text Translator::constructEach(const CXXConstructExpr& c, const ConstantArrayType& at, const CXXConstructorDecl& ctor) {
  if (ctor.getMinRequiredArguments() != 0 || c.getNumArgs() != 0)
    return fail("array of " + recordName(*ctor.getParent()) + " built by a constructor with arguments");
  TRY(ct, cType(c.getType()));
  std::string k = std::to_string(++loops_);
  std::string t = "pork_ea" + k, i = "pork_ei" + k;
  std::string n = llvm::toString(at.getSize(), 10, false) + "ul";
  TRY(call, constructorCall(ctor, c, "&" + t + ".v[" + i + "]"));
  // Godtyckligt värde före konstruktorerna, aldrig oinitierat (cbmc 6.11.0).
  return "({ " + ct + " " + t + " = " + nondet(ct) + "; for (unsigned long " + i + " = 0; " + i + " < " + n + "; ++" +
         i + ") " + call + "; " + t + "; })";
}

Text Translator::constructorCall(const CXXConstructorDecl& ctor, const CXXConstructExpr& c, const std::string& self) {
  std::string name = cFunctionName(ctor);
  if (inContract_) out_.contractCallees.insert(usrOf(ctor));
  if (!ctor.isDefined()) {  // i en annan TU: Silver kopplar ihop via USR
    out_.externals[name] = std::string();
    out_.contracts.emplace(name, trustName(ctor));
  }
  std::string args = self;
  for (unsigned i = 0; i < c.getNumArgs(); ++i) {
    if (i >= ctor.getNumParams()) return fail("variadic constructor call");
    QualType pt = ctor.getParamDecl(i)->getType();
    if (const StringLiteral* lit = stringLiteralArg(c.getArg(i), pt)) {
      args += ", " + cStringLiteral(*lit);
    } else if (viaPointer(pt, &ctor)) {
      TRY(a, pointerArgument(pt, c.getArg(i)));
      args += ", " + a;
    } else {
      TRY(a, expr(c.getArg(i)));
      args += ", " + a;
    }
  }
  return name + "(" + args + ")";
}

// SLV-77: konstruktorn som std::make_unique<T>(args...) kör: new T(...) i
// den instansierade kroppen.
const CXXConstructExpr* Translator::makeUniqueConstruct(const FunctionDecl& callee) {
  struct Find : DynamicRecursiveASTVisitor {
    const CXXConstructExpr* found = nullptr;
    bool VisitCXXNewExpr(CXXNewExpr* n) override {
      if (found == nullptr) found = n->getConstructExpr();
      return true;
    }
  } find;
  if (const FunctionDecl* def = callee.getDefinition(); def != nullptr && def->hasBody())
    find.TraverseStmt(const_cast<Stmt*>(def->getBody()));
  return find.found;
}

// Anropet av T:s konstruktor med make_unique:s argument (de vidarebefordras
// i ordning): värdeparametrar med kontrollerad konvertering, referenser som
// i ett vanligt anrop men bara till samma typ.
Text Translator::makeUniqueCall(const CXXConstructorDecl& ctor, const CallExpr& c, const std::string& self) {
  if (c.getNumArgs() != ctor.getNumParams()) return fail("std::make_unique with default arguments (not translated yet)");
  std::string name = cFunctionName(ctor);
  if (inContract_) out_.contractCallees.insert(usrOf(ctor));
  if (!ctor.isDefined()) {
    out_.externals[name] = std::string();
    out_.contracts.emplace(name, trustName(ctor));
  }
  std::string args = self;
  for (unsigned i = 0; i < c.getNumArgs(); ++i) {
    QualType pt = ctor.getParamDecl(i)->getType();
    const Expr* a = c.getArg(i);
    if (pt->isReferenceType()) {
      if (!ctx_.hasSameUnqualifiedType(pt.getNonReferenceType(), a->getType().getNonReferenceType()))
        return fail("std::make_unique with an argument converted to a reference (not translated yet)");
      if (viaPointer(pt, &ctor)) {
        TRY(x, pointerArgument(pt, a));
        args += ", " + x;
      } else {
        TRY(x, expr(a));
        args += ", " + x;
      }
    } else {
      TRY(x, convertedTo(a, pt));
      args += ", " + x;
    }
  }
  return name + "(" + args + ")";
}

// SLV-39: initieringslistan som tilldelningar till self->f, i ordning.
Text Translator::ctorInits(const CXXConstructorDecl& ctor) {
  std::string out;
  for (const CXXCtorInitializer* init : ctor.inits()) {
    std::string at = lineOf(init->getSourceLocation());
    const Expr* e = init->getInit();
    if (init->isDelegatingInitializer()) {
      const auto* ce = dyn_cast<CXXConstructExpr>(e->IgnoreImplicit());
      if (ce == nullptr) return fail("delegating initializer");
      TRY(call, constructorCall(*ce->getConstructor(), *ce, "self"));
      out += at + call + ";\n";
      continue;
    }
    if (init->isBaseInitializer()) {
      // En bas utan fält bidrar inget till C-structen, men dess konstruktor
      // kan ha förvillkor och kod (SLV-92): bara en trivial eller implicit
      // standardkonstruktor utan egna baskonstruktorer hoppas över.
      const CXXRecordDecl* base = init->getBaseClass()->getAsCXXRecordDecl();
      if (base != nullptr && base->hasDefinition() && allFields(*base->getDefinition()).empty()) {
        const auto* ce = dyn_cast<CXXConstructExpr>(e->IgnoreImplicit());
        const CXXConstructorDecl* bc = ce == nullptr ? nullptr : ce->getConstructor();
        if (bc != nullptr && (bc->isTrivial() || (!bc->isUserProvided() && bc->isDefaultConstructor() &&
                                                  !baseConstructorProblem(*base->getDefinition()))))
          continue;
      }
      TRY(part, baseInit(*init, ctor));
      out += at + part + "\n";
      continue;
    }
    // STN-268: `i(a)` of an anonymous union member: the union, with i active.
    if (const IndirectFieldDecl* ind = init->getIndirectMember(); ind != nullptr && ind->getChainingSize() == 2) {
      const auto* anon = dyn_cast<FieldDecl>(ind->chain()[0]);
      const auto* member = dyn_cast<FieldDecl>(ind->chain()[1]);
      const RecordDecl* u = anon != nullptr ? programUnion(anon->getType()) : nullptr;
      if (u == nullptr || member == nullptr) return fail("member initializer of an anonymous member");
      TRY(x, fieldInit(*member, e));
      TRY(v, unionValue(*u, *member, x));
      out += at + "self->" + cField(*anon) + " = " + v + ";\n";
      continue;
    }
    const FieldDecl* f = init->getMember();
    if (f == nullptr) return fail("member initializer");
    std::string field = "self->" + cField(*f);
    if (f->getType()->isReferenceType()) {
      const auto* ref = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
      const auto* p = ref == nullptr ? nullptr : dyn_cast<ParmVarDecl>(ref->getDecl());
      if (p == nullptr) return fail("reference field '" + cField(*f) + "'");
      if (!pointers_.contains(p))
        return fail("reference field '" + cField(*f) + "' bound to a const reference parameter");
      out += at + field + " = " + varName(*p, p->getFunctionScopeIndex()) + ";\n";
      continue;
    }
    TRY(x, fieldInit(*f, e));
    out += at + field + " = " + x + ";\n";
  }
  return out;
}

// SLV-46: a base initializer. The C struct is flat (allFields), so the
// base part is built as a B of its own, by B's constructor or B's default
// value, and its fields are copied into self. While B's constructor runs the
// object is a B ([class.cdtor]): its virtual calls go to B's own functions,
// as in the translation of B's constructor, and the derived part does not
// exist yet, so the B of its own is the same program. A virtual base is not
// translated.
Text Translator::baseInit(const CXXCtorInitializer& init, const CXXConstructorDecl& ctor) {
  const CXXRecordDecl* base = init.getBaseClass()->getAsCXXRecordDecl();
  if (base == nullptr || !base->hasDefinition()) return fail("base initializer of an incomplete class");
  base = base->getDefinition();
  if (init.isBaseVirtual()) return fail("virtual base class " + recordName(*base) + " (not translated yet)");
  TRY(bt, cType(ctx_.getCanonicalTagType(base)));
  std::string t = "pork_bi" + std::to_string(++loops_);
  std::string build;
  const Expr* e = init.getInit()->IgnoreImplicit();
  if (const auto* inherited = dyn_cast<CXXInheritedCtorInitExpr>(e)) {
    // `using B::B;`: B's constructor with this constructor's parameters.
    const CXXConstructorDecl* bc = inherited->getConstructor();
    if (bc->getNumParams() != ctor.getNumParams())
      return fail("inheriting constructor whose parameters are not those of " + displayName(*bc));
    std::string args = "&" + t;
    for (unsigned i = 0; i < bc->getNumParams(); ++i) {
      const ParmVarDecl* p = ctor.getParamDecl(i);
      if (p->getType()->isReferenceType())
        return fail("inheriting constructor with a reference parameter (not translated yet)");
      args += ", " + varName(*p, i);
    }
    std::string name = cFunctionName(*bc);
    if (inContract_) out_.contractCallees.insert(usrOf(*bc));
    if (!bc->isDefined()) {
      out_.externals[name] = std::string();
      out_.contracts.emplace(name, trustName(*bc));
    }
    build = bt + " " + t + "; " + name + "(" + args + ");";
  } else if (const auto* ce = dyn_cast<CXXConstructExpr>(e)) {
    const CXXConstructorDecl* bc = ce->getConstructor();
    if (bc->isUserProvided()) {
      TRY(call, constructorCall(*bc, *ce, "&" + t));
      build = bt + " " + t + "; " + call + ";";
    } else if (bc->isDefaultConstructor()) {
      // `: B()` value-initializes (zero first), a base left out of the list
      // default-initializes.
      TRY(v, ce->requiresZeroInitialization() ? valueInit(ctx_.getCanonicalTagType(base)) : defaultValue(*base));
      build = bt + " " + t + " = " + v + ";";
    } else {
      return fail("implicit copy or move of the base class " + recordName(*base) + " (not translated yet)");
    }
  } else {
    return fail("base initializer (not translated yet)");
  }
  std::string back;
  for (const FieldDecl* f : allFields(*base)) {
    std::string n = cField(*f);
    back += " self->" + n + " = " + t + "." + n + ";";
  }
  return "{ " + build + back + " }";
}

// DIA-2: a library constructor is always written out as a model, and so
// is a library object it takes as a default argument (the allocator of
// std::string s = "abc"), which the model does not keep.
Text Translator::construct(const CXXConstructExpr& c) {
  Text r = constructTranslation(c);
  if (!r || c.getConstructor() == nullptr || !pork::library::systemDeclaration(*c.getConstructor())) return r;
  out_.comparison.libraryModels.insert(usrOf(*c.getConstructor()));
  for (const Expr* a : c.arguments())
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(a))
      if (const auto* inner = dyn_cast<CXXConstructExpr>(d->getExpr()->IgnoreImplicit());
          inner != nullptr && inner->getConstructor() != nullptr &&
          pork::library::systemDeclaration(*inner->getConstructor()))
        out_.comparison.libraryModels.insert(usrOf(*inner->getConstructor()));
  return r;
}

Text Translator::constructTranslation(const CXXConstructExpr& c) {
  const CXXConstructorDecl* ctor = c.getConstructor();
  if (const ConstantArrayType* at = ctx_.getAsConstantArrayType(c.getType())) {
    // `D d[3];` med implicit standardkonstruktor: fältinitierarna i varje
    // element; med en egen: konstruktorn för varje element i tur och ordning.
    if (ctor->isUserProvided() && ctor->isDefaultConstructor() && pork::library::projectDeclaration(*ctor))
      return constructEach(c, *at, *ctor);
    if (ctor->isUserProvided() || !ctor->isDefaultConstructor() || pork::library::systemDeclaration(*ctor))
      return fail("array of " + recordName(*ctor->getParent()) + " built by a constructor (not translated yet)");
    std::uint64_t n = at->getSize().getZExtValue();
    if (n > 4096) return fail("array initializer with more than 4096 elements");
    TRY(ct, cType(c.getType()));
    TRY(one, defaultValue(*ctor->getParent()));
    std::string parts;
    for (std::uint64_t k = 0; k < n; ++k) parts += (k == 0 ? "" : ", ") + one;
    return "(" + ct + "){{" + parts + "}}";
  }
  if (const auto* spec = optionalSpec(ctor->getParent()); spec != nullptr && !ctor->isCopyOrMoveConstructor())
    return optionalConstruct(c, *spec);
  if (const auto* spec = expectedSpec(c.getType()); spec != nullptr && !ctor->isCopyOrMoveConstructor())
    return expectedConstruct(c, *spec);
  if (const auto* spec = unexpectedSpec(c.getType()); spec != nullptr && !ctor->isCopyOrMoveConstructor())
    return unexpectedConstruct(c, *spec);
  if (const auto* spec = tupleSpec(ctor->getParent())) return tupleConstruct(c, *spec);
  if (uniqueSpec(c.getType()) != nullptr) return uniqueConstruct(c);
  if (durationSpec(c.getType()) != nullptr || timePointSpec(c.getType()) != nullptr) return chronoConstruct(c);
  if (complexSpec(c.getType()) != nullptr) return complexConstruct(c);  // SLV-236
  if (errorCodeType(c.getType())) {  // SLV-237: error_code() is 0
    TRY(et, cType(c.getType()));
    if (c.getNumArgs() == 0) return "((" + et + "){ 0 })";
    if (ctor->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
    return fail("std::error_code constructor (not translated yet)");
  }
  if (auto r = randomConstruct(c)) return *r;  // SLV-238
  if (auto r = mdspanConstruct(c)) return *r;  // SLV-239
  if (sharedOwnerSpec(c.getType()) != nullptr) return sharedConstruct(c);  // SLV-118
  // SLV-184, [bitset.cons]: bitset() has every bit 0, bitset(val) bit k of
  // val at position k (0 past the width of unsigned long long).
  if (bitsetSpec(c.getType()) != nullptr && ownedArray(c.getType()) != nullptr && !ctor->isCopyOrMoveConstructor()) {
    TRY(ct, cType(c.getType()));
    std::string n = std::to_string(ownedArray(c.getType())->getSize().getZExtValue()) + "ul";
    if (c.getNumArgs() == 0) return "((" + ct + "){0})";
    if (c.getNumArgs() == 1 && c.getArg(0)->getType()->isIntegerType()) {
      TRY(x, expr(c.getArg(0)));
      std::string w = std::to_string(ctx_.getTypeSize(ctx_.UnsignedLongLongTy)) + "ul";
      std::string k = "pork_bk" + std::to_string(++loops_);
      return "({ unsigned long long pork_bx = (unsigned long long)(" + x + "); " + ct + " pork_bn; for (unsigned long " +
             k + " = 0; " + k + " < " + n + "; ++" + k + ") pork_bn.v[" + k + "] = " + k + " < " + w +
             " ? (_Bool)((pork_bx >> " + k + ") & 1ull) : 0; pork_bn; })";
    }
    return fail("std::bitset built from a string (not translated yet)");
  }
  if (const auto* spec = valarraySpec(c.getType())) return valarrayConstruct(c, *spec);  // SLV-185
  if (indirectSpec(c.getType()) != nullptr) return indirectConstruct(c);
  // std::array<P, N> a; med P en klass: P:s standardkonstruktor för varje
  // element (den egna i tur och ordning, annars fältinitierarna).
  if (const ConstantArrayType* at = ownedArray(c.getType());
      at != nullptr && stdArraySpec(c.getType()) != nullptr && c.getNumArgs() == 0 && ctor->isDefaultConstructor() &&
      !ctor->isUserProvided()) {
    // SLV-79: there are no elements to initialise, just the C placeholder.
    if (at->getSize() == 0 && ctor->isTrivial() && pork::library::systemDeclaration(*ctor))
      return zero(c.getType());
    const CXXRecordDecl* el = at->getElementType()->getAsCXXRecordDecl();
    if (el != nullptr && el->hasDefinition() && pork::library::projectDeclaration(*el)) {
      for (const CXXConstructorDecl* ec : el->getDefinition()->ctors())
        if (ec->isDefaultConstructor() && ec->isUserProvided()) return constructEach(c, *at, *ec);
      TRY(ct, cType(c.getType()));
      TRY(one, defaultValue(*el->getDefinition()));
      std::string parts;
      for (std::uint64_t k = 0; k < at->getSize().getZExtValue() && k < 4096; ++k)
        parts += (k == 0 ? "" : ", ") + one;
      return "(" + ct + "){{" + parts + "}}";
    }
  }
  if (const auto* spec = variantSpec(ctor->getParent())) {
    if (ctor->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
    if (c.getNumArgs() == 0) return variantDefault(*spec);
    // [variant.ctor]: the alternative a constructor makes. In_place_index_t<I>
    // and in_place_type_t<T> name it; the converting constructor's own
    // initializers pass in_place_index<j> for the alternative overload
    // resolution chose (libstdc++).
    std::vector<QualType> alts = variantAlternatives(*spec);
    auto tagIndex = [&](QualType t) -> std::optional<std::size_t> {
      const auto* ts = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
          t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
      if (ts == nullptr || !library::inStdNamespace(*ts) || ts->getTemplateArgs().size() != 1) return std::nullopt;
      const TemplateArgument& a = ts->getTemplateArgs()[0];
      if (ts->getName() == "in_place_index_t" && a.getKind() == TemplateArgument::Integral &&
          a.getAsIntegral().getZExtValue() < alts.size())
        return a.getAsIntegral().getZExtValue();
      if (ts->getName() == "in_place_type_t" && a.getKind() == TemplateArgument::Type)
        if (auto k = altIndex(*spec, a.getAsType())) return *k;
      return std::nullopt;
    };
    // The value for alternative k: of its own type, or arithmetic to an
    // arithmetic (not enumeration) alternative, converted as in C (SLV-71).
    auto valueFor = [&](std::size_t k, const Expr* arg) -> Text {
      QualType from = arg->getType().getNonReferenceType();
      QualType to = alts[k];
      bool arithmetic = from->isArithmeticType() && to->isArithmeticType() && !to->isEnumeralType() &&
                        !from->isEnumeralType();
      if (!ctx_.hasSameUnqualifiedType(from, to) && !arithmetic)
        return fail("constructor of " + recordName(*spec) + " with a value of another type (not translated yet)");
      TRY(x, expr(arg));
      if (ctx_.hasSameUnqualifiedType(from, to)) return x;
      TRY(t, cType(to));
      return "((" + t + ")" + x + ")";
    };
    if (c.getNumArgs() == 2)
      if (auto k = tagIndex(c.getArg(0)->getType())) {
        TRY(x, valueFor(*k, c.getArg(1)));
        return variantOf(*spec, *k, x);
      }
    if (c.getNumArgs() == 1) {
      if (auto k = altIndex(*spec, c.getArg(0)->getType())) {
        TRY(x, expr(c.getArg(0)));
        return variantOf(*spec, *k, x);
      }
      std::optional<std::size_t> chosen;
      for (const CXXCtorInitializer* init : ctor->inits()) {
        const auto* ce = dyn_cast_or_null<CXXConstructExpr>(init->getInit() != nullptr ? init->getInit()->IgnoreImplicit() : nullptr);
        if (ce == nullptr) continue;
        for (const Expr* a : ce->arguments())
          if (auto k = tagIndex(a->getType())) chosen = k;
      }
      if (!chosen) return fail("constructor of " + recordName(*spec) + " with this value (not translated yet)");
      TRY(x, valueFor(*chosen, c.getArg(0)));
      return variantOf(*spec, *chosen, x);
    }
    return fail("constructor of " + recordName(*spec));
  }
  if (viewSpec(c.getType()) != nullptr) return viewConstruct(c);
  // SLV-187: an empty std::initializer_list (`f({})`), or a copy of one as
  // an argument, which shares its array as in C++.
  if (initListSpec(c.getType()) != nullptr) {
    TRY(ct, cType(c.getType().getUnqualifiedType()));
    if (c.getNumArgs() == 0) return "((" + ct + "){0ul, 0})";
    if (ctor->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
    return fail("constructor of " + recordName(*initListSpec(c.getType())));
  }
  if (silverSpanSpec(c.getType()) != nullptr) {
    if (const Expr* src = spanSource(&c, ctx_)) return spanFrom(c.getType(), src);
    // a span from a std::vector or std::string that is a path points into
    // its data (also std::span<T>, whose writes then change the vector), and a span
    // parameter or local becomes a span of const elements or of dynamic
    // extent with the same data.
    if (c.getNumArgs() == 1) {
      const auto* to = silverSpanSpec(c.getType());
      const Expr* src = c.getArg(0)->IgnoreParenImpCasts();
      // A std::string is a std::vector of char (SLV-35): the span covers
      // its size() characters, not the '\0' after them.
      bool chars = stringSpec(src->getType()) != nullptr &&
                   ctx_.hasSameUnqualifiedType(spanElement(*to), ctx_.CharTy);
      if ((isStdVectorOf(src->getType(), spanElement(*to), ctx_) || chars) && isPath(src) && !spanExtent(*to)) {
        TRY(t, cType(c.getType()));
        TRY(v, expr(src));
        return "((" + t + "){" + v + ".size, " + v + ".data})";
      }
      const Expr* arg = c.getArg(0);
      if (const auto* from = silverSpanSpec(arg->getType());
          from != nullptr && (silverSpanParam(arg) != nullptr || silverSpanLocal(arg) != nullptr) &&
          ctx_.hasSameUnqualifiedType(spanElement(*from), spanElement(*to)) && (writableSpan(*from) || !writableSpan(*to)) &&
          (!spanExtent(*to) || spanExtent(*to) == spanExtent(*from))) {
        if (ctx_.hasSameUnqualifiedType(arg->getType(), c.getType())) return expr(arg);
        TRY(t, cType(c.getType()));
        TRY(v, expr(arg));
        return "((" + t + "){" + v + ".size, " + v + ".data})";
      }
    }
    // SLV-96: kopia av en annan lokal span (`u = t`), till samma typ eller
    // till dynamisk storlek. Källan skapades bara på sätten i SLV-96, så
    // size <= gränsen gäller också för kopian, och Stone håller det den
    // pekar in i vid liv.
    if (c.getNumArgs() == 1 && silverSpanLocal(c.getArg(0)) != nullptr) {
      const Expr* src = c.getArg(0);
      const auto* from = silverSpanSpec(src->getType());
      const auto* to = silverSpanSpec(c.getType());
      if (ctx_.hasSameUnqualifiedType(src->getType(), c.getType())) return expr(src);
      if (!spanExtent(*to) && ctx_.hasSameUnqualifiedType(spanElement(*from), spanElement(*to))) {
        TRY(t, cType(c.getType()));
        TRY(v, expr(src));
        return "((" + t + "){" + v + ".size, " + v + ".data})";
      }
    }
    // En standardkonstruerad span med dynamisk storlek är tom ([span.cons]/2).
    if (c.getNumArgs() == 0 && !spanExtent(*silverSpanSpec(c.getType()))) {
      TRY(t, cType(c.getType()));
      return "((" + t + "){0ul, 0})";
    }
    if (c.getNumArgs() == 1) {
      // SLV-68: från en ägd array (T[N] eller std::array<T, N>, en väg) pekar
      // spanen in i arrayens struct. N > --vector-bound avvisas: den anropade
      // funktionens bevis antar size <= gränsen.
      const Expr* src = c.getArg(0)->IgnoreParenImpCasts();
      if (const ConstantArrayType* at = ownedArray(src->getType());
          at != nullptr && isPath(src) &&
          ctx_.hasSameUnqualifiedType(at->getElementType(), spanElement(*silverSpanSpec(c.getType())))) {
        uint64_t n = at->getSize().getZExtValue();
        const FunctionDecl* withoutPost = nullptr;
        if (n > capacity() && !largeSpanArgument(c, withoutPost))
          return fail("std::span from an array of " + std::to_string(n) +
                      " elements above --vector-bound + --vector-growth" +
                      (withoutPost != nullptr ? " (with PORK_POST, '" + withoutPost->getNameAsString() +
                                                    "' would take it by its contract, SLV-68)"
                                              : std::string()));
        TRY(t, cType(c.getType()));
        TRY(a, expr(src));
        return "((" + t + "){" + std::to_string(n) + "ul, (" + a + ").v})";
      }
    }
    return fail("constructor of " + recordName(*ctor->getParent()));
  }
  // SLV-35: a std::allocator<T> has one value, also when converted from
  // another std::allocator<U> ([default.allocator]).
  if (const CXXRecordDecl* rd = c.getType()->getAsCXXRecordDecl(); rd != nullptr && isStdAllocator(*rd)) {
    for (const Expr* a : c.arguments())
      if (!isa<CXXDefaultArgExpr>(a) && !a->isGLValue() && !isa<DeclRefExpr>(a->IgnoreParenImpCasts()))
        return fail("constructor of " + recordName(*rd) + " from an expression (not translated yet)");
    return zero(c.getType());
  }
  // SLV-58: a std::map, std::set or unordered container from nothing (the
  // comparison, hash, equality, bucket count and allocator as default
  // arguments) is empty: no slot used, size 0.
  if (assocSpec(c.getType()) != nullptr) {
    if (ctor->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
    bool defaults = true;
    for (const Expr* a : c.arguments()) defaults = defaults && isa<CXXDefaultArgExpr>(a);
    if (defaults) return zero(c.getType());
    if (std::optional<Text> listed = assocListConstruct(c)) return *listed;
    return fail("constructor of " + recordName(*ctor->getParent()) + " with arguments (not translated yet)");
  }
  if (adaptorSpec(c.getType()) != nullptr) {  // SLV-168
    if (ctor->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
    bool defaults = true;
    for (const Expr* a : c.arguments()) defaults = defaults && isa<CXXDefaultArgExpr>(a);
    if (defaults) return zero(c.getType());
    return fail(recordName(*ctor->getParent()) + " constructor with arguments (not translated yet)");
  }
  if (priorityQueueSpec(ctor->getParent()) != nullptr) {
    if (ctor->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
    // Utan argument (jämföraren och behållaren som standardargument): tom.
    bool defaults = true;
    for (const Expr* a : c.arguments()) defaults = defaults && isa<CXXDefaultArgExpr>(a);
    if (defaults) return zero(c.getType());
    return fail("std::priority_queue constructor with arguments (not translated yet)");
  }
  if (const auto* spec = sequenceSpec(ctor->getParent())) {
    if (ctor->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
    if (c.getNumArgs() == 0) return zero(c.getType());
    // std::string(v) med en vy (SLV-45).
    if (stringSpec(spec) != nullptr && c.getNumArgs() >= 1 && viewSpec(c.getArg(0)->getType()) != nullptr &&
        (c.getNumArgs() == 1 || isa<CXXDefaultArgExpr>(c.getArg(1))))
      return stringFromView(c.getType(), c.getArg(0));
    // SLV-135: std::string(b.data(), r.ptr) after std::to_chars into b.
    if (stringSpec(spec) != nullptr)
      if (std::optional<Text> written = toCharsString(c)) return *written;
    // SLV-47: basic_string(n, c) och vector(n, x): n kopior; vector(n): n
    // värdeinitierade element. Allokatorn som standardargument.
    if (std::optional<Text> filled = countConstruct(c, *spec)) return *filled;
    // vector{a, b, c} och string{'a', 'b'}: initializer_list-konstruktorn.
    if (std::optional<Text> listed = listConstruct(c, *spec)) return *listed;
    // T(first, last) is a range inserted into an empty sequence
    // ([sequence.reqmts]); the allocator as a default argument.
    if ((c.getNumArgs() == 2 || (c.getNumArgs() == 3 && isa<CXXDefaultArgExpr>(c.getArg(2)))) &&
        !isa<CXXDefaultArgExpr>(c.getArg(1)) && !c.getArg(0)->getType()->isIntegerType() &&
        ctx_.hasSameUnqualifiedType(c.getArg(0)->getType(), c.getArg(1)->getType())) {
      TRY(ct, cType(c.getType()));
      TRY(z, zero(c.getType()));
      std::string t = "pork_rc" + std::to_string(++loops_);
      TRY(ins, rangeInsert(t, *spec, sequenceName(*spec), ctor->getNameAsString(), "0ul", c.getArg(0), c.getArg(1)));
      return "({ " + ct + " " + t + " = " + z + "; (void)" + ins + "; " + t + "; })";
    }
    // std::string s = "abc" (och en temporär till const std::string&).
    if (stringSpec(spec) != nullptr && c.getNumArgs() >= 1 && ctor->getNumParams() >= 1)
      if (const StringLiteral* lit = stringLiteralArg(c.getArg(0), ctor->getParamDecl(0)->getType()))
        if (c.getNumArgs() == 1 || isa<CXXDefaultArgExpr>(c.getArg(1))) {
          TRY(value, stringLiteral(*spec, *lit));
          return heapStringBuilt(c, *spec, *lit, value);
        }
    // SLV-45: std::string(lit, n), the allocator as a default argument.
    if (stringSpec(spec) != nullptr && c.getNumArgs() >= 2 && ctor->getNumParams() >= 2 &&
        c.getArg(1)->getType()->isIntegerType() && !isa<CXXDefaultArgExpr>(c.getArg(1)) &&
        (c.getNumArgs() == 2 || isa<CXXDefaultArgExpr>(c.getArg(2))) &&
        isConstCharPointer(ctor->getParamDecl(0)->getType()) && ctor->getParamDecl(1)->getType()->isIntegerType())
      if (const StringLiteral* lit = stringLiteralArg(c.getArg(0), ctor->getParamDecl(0)->getType()))
        return countedLiteral(c.getType(), *lit, c.getArg(1), false);
    // SLV-45: std::string(p) with p a `const char*`: the C string it points at.
    if (stringSpec(spec) != nullptr && c.getNumArgs() >= 1 && ctor->getNumParams() >= 1 &&
        cStringPointer(ctor->getParamDecl(0)->getType()) && (c.getNumArgs() == 1 || isa<CXXDefaultArgExpr>(c.getArg(1))))
      return stringArg(*spec, c.getArg(0));
    return fail("constructor of " + recordName(*ctor->getParent()));
  }
  if (ctor->isCopyOrMoveConstructor() && (ctor->isTrivial() || !ctor->isUserProvided()) &&
      c.getNumArgs() == 1) {
    if (userMove(c.getType()))  // SLV-76, SLV-40: den implicita flytten kör en egen
      return fail("implicit copy or move of " + c.getType().getAsString() +
                  ", which runs a user-provided copy or move constructor (not translated yet)");
    return movedValue(c.getArg(0));
  }
  // SLV-39: egen konstruktor -> en temporär som konstruktorn fyller i
  // (SLV-76: också en egen flyttkonstruktor; källan skickas som pekare).
  if (ctor->isUserProvided() && (!ctor->isCopyOrMoveConstructor() || ctor->isMoveConstructor() || ctor->isCopyConstructor()) &&
      pork::library::projectDeclaration(*ctor)) {
    TRY(ct, cType(c.getType()));
    std::string tmp = "pork_c" + std::to_string(++loops_);
    TRY(call, constructorCall(*ctor, c, "&" + tmp));
    // Godtyckligt värde före konstruktorn, aldrig oinitierat (cbmc 6.11.0).
    return "({ " + ct + " " + tmp + " = " + nondet(ct) + "; " + call + "; " + tmp + "; })";
  }
  // SLV-87: värdeinitiering nollställer och kör sedan den implicita
  // konstruktorn (standardinitierarna): nollor bara när den är trivial.
  if (c.getNumArgs() == 0 && c.requiresZeroInitialization())
    return ctor->isTrivial() ? zero(c.getType()) : valueInit(c.getType());
  // STN-17: `P p;` med trivial standardkonstruktor är obestämd; Stone
  // har krävt att varje fält skrivs innan det läses. Godtyckligt värde, aldrig
  // ett oinitierat objekt i C (cbmc: falska motexempel vid unionkopior).
  // The same for a std::array (STN-17: Stone has required a call that fills
  // it, `a.fill(v)`, before any read).
  const auto* arraySpec = dyn_cast<ClassTemplateSpecializationDecl>(ctor->getParent());
  bool stdArray = arraySpec != nullptr && arraySpec->getName() == "array" &&
                  library::stdContext(*arraySpec->getDeclContext());
  if (ctor->isDefaultConstructor() && ctor->isTrivial() && !ctor->getParent()->field_empty() &&
      (pork::library::projectDeclaration(*ctor) || stdArray)) {
    TRY(ct, cType(ctx_.getCanonicalTagType(ctor->getParent())));
    return nondet(ct);
  }
  if (ctor->isDefaultConstructor() && !ctor->isUserProvided() && pork::library::projectDeclaration(*ctor))
    return defaultValue(*ctor->getParent());
  return fail("constructor of " + recordName(*ctor->getParent()));
}

// T x; med implicit standardkonstruktor: fältinitierarna (Stone har krävt
// att varje fält har en, är en sådan klass, eller en betrodd typ som
// optional/vector, vars standardvärde är tomt).
Text Translator::defaultValue(const CXXRecordDecl& rd) {
  if (const RecordDecl* u = programUnion(ctx_.getCanonicalTagType(&rd))) return unionDefault(*u);  // SLV-254
  if (auto p = baseConstructorProblem(rd)) return fail(*p);
  TRY(ct, cType(ctx_.getCanonicalTagType(&rd)));
  // SLV-87: designerat, i structens ordning (basernas fält först).
  std::string parts;
  std::vector<std::pair<std::string, std::string>> fields;
  bool self = std::ranges::any_of(allFields(rd), [](const FieldDecl* f) {
    return f->hasInClassInitializer() && readsThis(f->getInClassInitializer());
  });
  std::optional<SelfAsObject> object;
  if (self) object.emplace(*this);
  for (const FieldDecl* f : allFields(rd)) {
    std::string v;
    if (f->hasInClassInitializer()) {
      TRY(x, fieldInit(*f, f->getInClassInitializer()));
      v = x;
    } else if (optionalSpec(f->getType()) || sequenceSpec(f->getType()) || viewSpec(f->getType())) {
      TRY(z, zero(f->getType()));
      v = z;
    } else if (const auto* spec = variantSpec(f->getType())) {
      TRY(x, variantDefault(*spec));
      v = x;
    } else if (indirectSpec(f->getType()) != nullptr) {  // SLV-148: [indirect.ctor] T()
      TRY(x, valueInit(f->getType()));
      v = x;
    } else if (const CXXRecordDecl* sub = f->getType()->getAsCXXRecordDecl(); sub != nullptr && sub->hasDefinition()) {
      TRY(x, defaultValue(*sub->getDefinition()));
      v = x;
    } else {
      return fail("field '" + cField(*f) + "' of " + recordName(rd) + " without an initializer");
    }
    parts += (parts.empty() ? "." : ", .") + cField(*f) + " = " + v;
    fields.emplace_back(cField(*f), v);
  }
  if (self) return fieldByField(ct, fields);
  if (parts.empty()) return "(" + ct + "){0}";
  return "(" + ct + "){" + parts + "}";
}

bool Translator::readsThis(const Stmt* s) {
  if (s == nullptr) return false;
  if (isa<CXXThisExpr>(s)) return true;
  if (const auto* d = dyn_cast<CXXDefaultInitExpr>(s)) return readsThis(d->getExpr());
  return std::ranges::any_of(s->children(), [](const Stmt* c) { return readsThis(c); });
}

// STN-104: `struct S { int a = 1; int b = a + 1; }`: C cannot name a
// compound literal inside itself, so the object is a local `pork_new` that
// the fields are assigned to in order (it starts as zeros, never
// uninitialized). Objects built inside such an initializer get their own
// block, so an inner `pork_new` belongs to the inner object.
Text Translator::fieldByField(const std::string& ct, const std::vector<std::pair<std::string, std::string>>& fields) {
  std::string n = newObject;
  std::string out = "({ " + ct + " " + n + " = (" + ct + "){0}; ";
  for (const auto& [name, value] : fields) out += n + "." + name + " = " + value + "; ";
  return out + n + "; })";
}

Text Translator::initList(const InitListExpr& il) {
  if (il.isTransparent()) return expr(il.getInit(0));
  if (auto u = unionList(il)) return *u;  // SLV-254
  std::vector<const Expr*> inits(il.inits().begin(), il.inits().end());
  return aggregateInit(il.getType(), inits, il.hasArrayFiller() ? il.getArrayFiller() : nullptr);
}

// SLV-102: `Label("tag")`, `int a[3](1, 2)` ([dcl.init.general]/16.6.2.2):
// samma fält som `Label{"tag"}`. Clang fyller i de utelämnade fälten
// (standardinitierare eller värdeinitiering) som i listan. Skillnaderna
// (narrowing tillåts, en temporär får inte längre livstid) syns inte i C:
// konverteringarna står i trädet, och referensfält avböjs som för listan.
Text Translator::parenListInit(const CXXParenListInitExpr& pl) {
  QualType t = pl.getType();
  if (t->isUnionType())
    return fail("aggregate initialisation with parentheses of a union " + quotedSource(pl.getSourceRange()) + " at " +
                where(pl.getBeginLoc()) + " (not translated yet)");
  std::vector<const Expr*> inits(pl.getInitExprs().begin(), pl.getInitExprs().end());
  return aggregateInit(t, inits, pl.getArrayFiller());
}

// Ett aggregat av typen t från dess initierare (InitListExpr eller
// CXXParenListInitExpr): för en array elementen och fyllnaden, för en
// klass alla fält i ordning.
Text Translator::aggregateInit(QualType t, const std::vector<const Expr*>& inits, const Expr* filler) {
  unsigned count = static_cast<unsigned>(inits.size());
  // std::array<T, N>{...}: listan för det enda fältet (T[N]) är structen.
  if (stdArraySpec(t) != nullptr && ownedArray(t) != nullptr) {
    // SLV-79: std::array<T, 0>{}: fältet är en tom struct i libstdc++ (inga element att initiera).
    if (count == 0 || ownedArray(t)->getSize() == 0) return zero(t);
    if (count != 1) return fail("initializer list of " + t.getAsString());
    return expr(inits[0]);
  }
  if (const ConstantArrayType* at = ctx_.getAsConstantArrayType(t)) {
    // SLV-44: `{1, 2}` för int[3]. Saknade element är fyllnaden; är den
    // värdeinitiering räcker C:s egen nollfyllnad.
    TRY(ct, cType(t));
    std::uint64_t n = at->getSize().getZExtValue();
    bool zeroFill = filler == nullptr || isa<ImplicitValueInitExpr>(filler);
    std::string parts;
    bool observed = observedPointee(at->getElementType());  // SLV-201: `{&a, &b}` for `const T *p[2]`
    for (std::uint64_t k = 0; k < n; ++k) {
      if (k >= count && zeroFill) break;
      if (k >= 4096) return fail("array initializer with more than 4096 elements");
      TRY(x, observed ? observedPointerValue("element", k < count ? inits[k] : filler)
                      : expr(k < count ? inits[k] : filler));
      parts += (parts.empty() ? "" : ", ") + x;
    }
    if (parts.empty()) return "(" + ct + "){0}";
    return "(" + ct + "){{" + parts + "}}";
  }
  // SLV-200: a struct of C. The list has the fields in order (designators
  // resolved by clang); those it leaves out are zero, as C's own list.
  if (const RecordDecl* c = t.getCanonicalType()->getAsRecordDecl();
      c != nullptr && !isa<CXXRecordDecl>(c) && !c->isUnion()) {
    TRY(ct, cType(t));
    std::string parts;
    for (const Expr* init : inits) {
      TRY(x, expr(init));
      parts += (parts.empty() ? "" : ", ") + x;
    }
    if (parts.empty()) return "(" + ct + "){0}";
    return "(" + ct + "){" + parts + "}";
  }
  if (t.getCanonicalType()->getAsCXXRecordDecl() == nullptr) {
    if (count == 0) return zero(t);
    return expr(inits[0]);
  }
  TRY(ct, cType(t));
  if (count == 0) return "(" + ct + "){0}";
  // Den platta C-structen (allFields) har basens fält först, men listan har
  // basen som ett eget element: positionerna skulle inte stämma (SLV-2).
  if (t.getCanonicalType()->getAsCXXRecordDecl()->getNumBases() != 0)
    return fail("initializer list of a class with base classes (not translated yet)");
  std::string parts;
  std::vector<const FieldDecl*> fs(t.getCanonicalType()->getAsCXXRecordDecl()->field_begin(),
                                   t.getCanonicalType()->getAsCXXRecordDecl()->field_end());
  // STN-158: ett referensfält är en pekare i C-structen, och listan binder
  // det till ett objekt (inte ett värde). SLV-162: bound to a variable whose
  // C object is the C++ object (a local, a value parameter, a T& parameter).
  for (std::size_t k = 0; k < fs.size(); ++k)
    if (fs[k]->getType()->isReferenceType() && (k >= inits.size() || !refFieldTarget(inits[k])))
      return fail("initializer list of a class with a reference field bound to something other than a local, "
                  "a value parameter or a T& parameter (not translated yet)");
  // STN-104: a default member initializer in the list that reads an earlier
  // field (fieldByField). An explicit initializer is the caller's expression,
  // and `this` in it is the caller's object, not the new one.
  bool self = inits.size() <= fs.size() && std::ranges::any_of(inits, [](const Expr* e) {
    return isa<CXXDefaultInitExpr>(e->IgnoreImplicit()) && readsThis(e);
  });
  std::vector<std::pair<std::string, std::string>> fields;
  for (std::size_t k = 0; k < inits.size(); ++k) {
    std::optional<SelfAsObject> object;
    if (self && isa<CXXDefaultInitExpr>(inits[k]->IgnoreImplicit())) object.emplace(*this);
    std::string x;
    if (k < fs.size() && fs[k]->getType()->isReferenceType()) {  // SLV-162
      TRY(v, address(refFieldTarget(inits[k])));
      x = v;
    } else if (k < fs.size() && (unusedPointer(fs[k]) || observedPointer(fs[k]))) {  // SLV-117, SLV-201
      TRY(v, fieldInit(*fs[k], inits[k]));
      x = v;
    } else {
      TRY(v, expr(inits[k]));
      x = v;
    }
    parts += (parts.empty() ? "" : ", ") + x;
    if (self) fields.emplace_back(fs[k]->getNameAsString(), x);
  }
  if (self) return fieldByField(ct, fields);
  return "(" + ct + "){" + parts + "}";
}

}  // namespace pork::ctranslate
