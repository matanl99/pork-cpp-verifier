// SLV-254: a scalar union of the program (STN-268). Its C struct keeps the
// active member next to the members:
//   struct u_U { unsigned char pork_active; union { T0 m0; T1 m1; } v; };
// Initialisation and a store to a whole member set pork_active; a read, a
// read-modify-write and a binding of a member or a part check it, and so
// does a store to a part. A copy carries both.
// In C (c11, c23) another member may be read: the struct also keeps which
// bytes are written (C11 6.2.6.1p6-7), and a byte view of the union:
//   struct u_U { unsigned char pork_active; unsigned char pork_written[N];
//                union { T0 m0; T1 m1; unsigned char pork_bytes[N]; } v; };
// A whole store writes exactly the member's value bytes; a store to a part
// writes that part's (and makes its member active, with only those bytes
// if it was not); a read needs every byte it reads written, and a _Bool
// read a 0 or a 1. An access in C goes through a pointer to the union that
// the read, the store or the update holding it names (cUnionSlot_).
#include "LibraryOrigin.hpp"
#include "LocalCheck.hpp"
#include "PorkHeader.hpp"
#include "Translator.hpp"

#include "clang/AST/RecordLayout.h"

using namespace clang;

namespace pork::ctranslate {

const RecordDecl* Translator::programUnion(QualType t) const {
  const RecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsRecordDecl();
  if (rd == nullptr || !rd->isUnion()) return nullptr;
  rd = rd->getDefinition();
  if (rd == nullptr || pork::library::systemDeclaration(*rd)) return nullptr;
  return rd;
}

// The union of the program whose member `u.m` or `p->m` names.
const RecordDecl* Translator::unionOf(const MemberExpr& m) const {
  QualType t = m.getBase()->getType();
  if (m.isArrow()) t = t->getPointeeType();
  return t.isNull() ? nullptr : programUnion(t);
}

Text Translator::unionStruct(const RecordDecl& rd) {
  std::string shown;
  if (const auto* c = dyn_cast<CXXRecordDecl>(&rd)) shown = recordName(*c);
  else if (const TypedefNameDecl* td = rd.getTypedefNameForAnonDecl()) shown = td->getNameAsString();
  else shown = rd.getNameAsString();
  std::string name = "struct u_" + ident(shown.empty() ? "anonymous" : shown) + "_" + hash8(usrOf(rd));
  if (types_.contains(name)) return name;
  std::string members;
  for (const FieldDecl* f : rd.fields()) {
    TRY(t, cType(f->getType()));
    members += "    " + t + " " + f->getNameAsString() + ";\n";
  }
  std::string written;
  if (cUnion(rd)) {
    for (const FieldDecl* f : rd.fields())
      if (!valueBytes(f->getType()))
        return fail("union " + shown + " with member '" + f->getNameAsString() + "' of type " +
                    f->getType().getAsString() + " (its bytes are not modelled)");
    std::string n = std::to_string(unionSize(rd));
    written = "  unsigned char pork_written[" + n + "];\n";
    members += "    unsigned char pork_bytes[" + n + "];\n";
  }
  if (!types_.insert(name).second) return name;
  out_.decls.emplace_back(name, name + " {\n  unsigned char pork_active;\n" + written + "  union {\n" + members +
                                    "  } v;\n};\n");
  return name;
}

// The access `u.m` (or `p->m`) of a union of the program that `e` is, or
// that `e` stores to a part of: `e` itself for a store to the whole member.
const MemberExpr* Translator::unionAccess(const Expr* e) const {
  e = e->IgnoreParens();
  while (true) {
    if (const auto* m = dyn_cast<MemberExpr>(e)) {
      if (unionOf(*m) != nullptr && isa<FieldDecl>(m->getMemberDecl())) return m;
      if (m->isArrow()) return nullptr;
      e = m->getBase()->IgnoreParens();
    } else if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
      const Expr* base = a->getBase()->IgnoreParenImpCasts();
      if (!base->getType()->isArrayType()) return nullptr;
      e = base;
    } else if (const auto* o = dyn_cast<CXXOperatorCallExpr>(e);
               o != nullptr && o->getOperator() == OO_Subscript && ownedArray(o->getArg(0)->getType()) != nullptr) {
      e = o->getArg(0)->IgnoreParenImpCasts();
    } else if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_NoOp) {
      e = c->getSubExpr()->IgnoreParens();
    } else {
      return nullptr;
    }
  }
}

// `u = e` to the whole member u.m (SLV-254 (a)): e first, then m is active.
// Nothing for another store; a store to a part of a member is marked for
// unionMember (SLV-254 (b)).
std::optional<Text> Translator::unionStore(const Expr* lhs, const Expr* rhs) {
  const MemberExpr* m = unionAccess(lhs);
  if (m == nullptr) return std::nullopt;
  if (cUnion(*unionOf(*m))) return cUnionStore(*m, lhs, rhs);
  if (m != lhs->IgnoreParens()) {
    partStores_.insert(m);
    return std::nullopt;
  }
  const auto* f = cast<FieldDecl>(m->getMemberDecl());
  TRY(r, expr(rhs));
  TRY(ct, cType(f->getType()));
  TRY(b, expr(m->getBase()));
  std::string n = std::to_string(++loops_), v = "pork_us" + n, p = "pork_u" + n;
  std::string object = m->isArrow() ? "(*" + b + ")" : b;
  return "(*({ " + ct + " " + v + " = " + r + "; __typeof__(" + object + ") *" + p + " = &" + object + "; " + p +
         "->pork_active = " + std::to_string(f->getFieldIndex()) + "; " + p + "->v." + f->getNameAsString() + " = " +
         v + "; &" + p + "->v." + f->getNameAsString() + "; }))";
}

// u.m read, read and written, bound, or a part of it stored to: m shall be
// the active member (SLV-254 (b) to (e)).
std::optional<Text> Translator::unionMember(const MemberExpr& m) {
  const RecordDecl* u = unionOf(m);
  const auto* f = dyn_cast<FieldDecl>(m.getMemberDecl());
  if (u == nullptr || f == nullptr) return std::nullopt;
  if (cUnion(*u)) return cUnionMember(m);
  TRY(b, expr(m.getBase()));
  std::string object = m.isArrow() ? "(*" + b + ")" : b;
  const bool store = partStores_.contains(&m);
  std::string n = std::to_string(++loops_), p = "pork_u" + n;
  std::string checks;
  for (const FieldDecl* other : u->fields()) {
    if (other == f) continue;
    checks += check(p + "->pork_active != " + std::to_string(other->getFieldIndex()),
                    std::string(store ? "store to part of" : "read of") + " union member '" + f->getNameAsString() +
                        "' while '" + other->getNameAsString() + "' is active") +
              "; ";
  }
  std::string access = p + "->v." + f->getNameAsString();
  if (!m.isArrow() && m.getBase()->isPRValue()) {  // a union result: its value
    TRY(ct, cType(m.getBase()->getType()));
    return "({ " + ct + " " + p + "_v = " + object + "; " + ct + " *" + p + " = &" + p + "_v; " + checks + access +
           "; })";
  }
  return "(*({ __typeof__(" + object + ") *" + p + " = &" + object + "; " + checks + "&" + access + "; }))";
}

// A value of the union: the member f active, its value v.
Text Translator::unionValue(const RecordDecl& u, const FieldDecl& f, const std::string& v) {
  TRY(ct, unionStruct(u));
  std::string written;
  if (cUnion(u)) {  // SLV-254 (f): exactly the member's value bytes
    std::vector<bool> mask(unionSize(u), false);
    for (unsigned b : *valueBytes(f.getType())) mask[b] = true;
    for (std::size_t k = 0; k < mask.size(); ++k) written += (k == 0 ? "" : ", ") + std::string(mask[k] ? "1" : "0");
    written = ", .pork_written = {" + written + "}";
  }
  return "((" + ct + "){.pork_active = " + std::to_string(f.getFieldIndex()) + written + ", .v = {." +
         f.getNameAsString() + " = " + v + "}})";
}

// `U{}`, `U()`, a field without initializer: the member with a default
// member initializer, else the first, value-initialised ([dcl.init.general]).
Text Translator::unionDefault(const RecordDecl& u) {
  for (const FieldDecl* f : u.fields())
    if (f->hasInClassInitializer()) {
      TRY(v, expr(f->getInClassInitializer()));
      return unionValue(u, *f, v);
    }
  if (u.field_empty()) return fail("empty union");
  const FieldDecl* first = *u.field_begin();
  TRY(v, cUnion(u) ? cZero(first->getType()) : valueInit(first->getType()));
  return unionValue(u, *first, v);
}

// `{...}` of a union: the member clang names, from its initializer.
std::optional<Text> Translator::unionList(const InitListExpr& il) {
  const RecordDecl* u = programUnion(il.getType());
  if (u == nullptr) return std::nullopt;
  const FieldDecl* f = il.getInitializedFieldInUnion();
  if (f == nullptr || il.getNumInits() == 0) return unionDefault(*u);
  const Expr* init = il.getInit(0);
  std::string v;
  if (isa<ImplicitValueInitExpr>(init)) {
    TRY(x, cUnion(*u) ? cZero(f->getType()) : valueInit(f->getType()));
    v = x;
  } else {
    TRY(x, expr(init));
    v = x;
  }
  return unionValue(*u, *f, v);
}

// An input: any member active, with a valid value of its type (SLV-22).
std::string Translator::unionValid(const RecordDecl& u, const std::string& path, const InputStorage& storage) {
  std::size_t count = 0;
  std::string inner;
  for (const FieldDecl* f : u.fields()) {
    ++count;
    std::string valid = assumeValid(f->getType(), path + ".v." + f->getNameAsString(), storage);
    if (cUnion(u)) {  // SLV-254 (m): every byte of the active member written
      std::vector<bool> mask(unionSize(u), false);
      if (auto bytes = valueBytes(f->getType()))
        for (unsigned b : *bytes) mask[b] = true;
      for (std::size_t k = 0; k < mask.size(); ++k)
        valid = "    " + path + ".pork_written[" + std::to_string(k) + "] = " + (mask[k] ? "1" : "0") + ";\n" + valid;
    }
    if (!valid.empty())
      inner += "  if (" + path + ".pork_active == " + std::to_string(f->getFieldIndex()) + ") {\n" + valid + "  }\n";
  }
  return "  __CPROVER_assume(" + path + ".pork_active < " + std::to_string(count) + ");\n" + inner;
}

// PORK_ACTIVE(u.m): m is u's active member. A contract only: in the
// program the macro is true.
Text Translator::activeTest(const Expr& member) {
  const auto* m = dyn_cast<MemberExpr>(&member);
  const RecordDecl* u = m != nullptr ? unionOf(*m) : nullptr;
  if (u == nullptr) return fail("PORK_ACTIVE of something other than a member of a scalar union");
  if (!inContract_ && !hasAnnotation(fd_, Annotation::invariant)) return fail("PORK_ACTIVE outside a contract");
  TRY(b, expr(m->getBase()));
  std::string object = m->isArrow() ? "(*" + b + ")" : b;
  return "((" + object + ").pork_active == " + std::to_string(cast<FieldDecl>(m->getMemberDecl())->getFieldIndex()) +
         ")";
}

bool Translator::cUnion(const RecordDecl& u) const { return !isa<CXXRecordDecl>(u); }

std::size_t Translator::unionSize(const RecordDecl& u) const {
  return static_cast<std::size_t>(ctx_.getTypeSizeInChars(ctx_.getCanonicalTagType(&u)).getQuantity());
}

// The bytes of a value of t that hold its value, not padding, from its
// start; nothing for a type whose bytes are not modelled (long double has
// padding inside the value's size on x86-64).
std::optional<std::vector<unsigned>> Translator::valueBytes(QualType t) const {
  t = t.getCanonicalType().getUnqualifiedType();
  if (t->isSpecificBuiltinType(BuiltinType::LongDouble)) return std::nullopt;
  if (t->isIntegerType() || t->isRealFloatingType() || t->isEnumeralType()) {
    std::vector<unsigned> out(static_cast<std::size_t>(ctx_.getTypeSizeInChars(t).getQuantity()));
    for (std::size_t k = 0; k < out.size(); ++k) out[k] = static_cast<unsigned>(k);
    return out;
  }
  if (const auto* at = ctx_.getAsConstantArrayType(t)) {
    auto element = valueBytes(at->getElementType());
    if (!element) return std::nullopt;
    auto size = static_cast<unsigned>(ctx_.getTypeSizeInChars(at->getElementType()).getQuantity());
    std::vector<unsigned> out;
    for (std::uint64_t k = 0; k < at->getSize().getZExtValue(); ++k)
      for (unsigned b : *element) out.push_back(static_cast<unsigned>(k) * size + b);
    return out;
  }
  if (const RecordDecl* rd = t->getAsRecordDecl(); rd != nullptr && !rd->isUnion() && rd->getDefinition() != nullptr) {
    const ASTRecordLayout& layout = ctx_.getASTRecordLayout(rd->getDefinition());
    std::vector<unsigned> out;
    for (const FieldDecl* f : rd->getDefinition()->fields()) {
      if (f->isBitField()) return std::nullopt;
      auto inner = valueBytes(f->getType());
      if (!inner) return std::nullopt;
      auto at = static_cast<unsigned>(layout.getFieldOffset(f->getFieldIndex()) / 8);
      for (unsigned b : *inner) out.push_back(at + b);
    }
    return out;
  }
  return std::nullopt;
}

// The bytes of t's _Bool parts, from its start.
std::vector<unsigned> Translator::boolBytes(QualType t) const {
  t = t.getCanonicalType().getUnqualifiedType();
  if (t->isBooleanType()) return {0};
  if (const auto* at = ctx_.getAsConstantArrayType(t)) {
    std::vector<unsigned> element = boolBytes(at->getElementType()), out;
    auto size = static_cast<unsigned>(ctx_.getTypeSizeInChars(at->getElementType()).getQuantity());
    for (std::uint64_t k = 0; k < at->getSize().getZExtValue() && !element.empty(); ++k)
      for (unsigned b : element) out.push_back(static_cast<unsigned>(k) * size + b);
    return out;
  }
  std::vector<unsigned> out;
  if (const RecordDecl* rd = t->getAsRecordDecl(); rd != nullptr && !rd->isUnion() && rd->getDefinition() != nullptr) {
    const ASTRecordLayout& layout = ctx_.getASTRecordLayout(rd->getDefinition());
    for (const FieldDecl* f : rd->getDefinition()->fields()) {
      auto at = static_cast<unsigned>(layout.getFieldOffset(f->getFieldIndex()) / 8);
      for (unsigned b : boolBytes(f->getType())) out.push_back(at + b);
    }
  }
  return out;
}

// The zero of a C type, as `= {0}` gives it.
Text Translator::cZero(QualType t) {
  TRY(ct, cType(t));
  bool compound = t.getCanonicalType()->isRecordType() || t->isArrayType() || ownedArray(t) != nullptr;
  return compound ? "((" + ct + "){0})" : "((" + ct + ")0)";
}

// C: `u.m` (or `p->m`) inside a read, store or update that named its slot:
// the slot points to the union.
Text Translator::cUnionMember(const MemberExpr& m) {
  auto it = cUnionSlot_.find(&m);
  if (it == cUnionSlot_.end() || (!m.isArrow() && m.getBase()->isPRValue()))
    return fail("use of union member '" + m.getMemberDecl()->getNameAsString() + "' other than a read or a store");
  TRY(b, expr(m.getBase()));
  std::string object = m.isArrow() ? "(*" + b + ")" : b;
  return "(*({ " + it->second + " = &" + object + "; &" + it->second + "->v." + m.getMemberDecl()->getNameAsString() +
         "; }))";
}

// The start of a C access: a pointer pr to the place x (a member or a part
// of one) and its offset in the union, with the slot set.
std::expected<Translator::CUnionPlace, std::string> Translator::cUnionPlace(const MemberExpr& m, const Expr* x) {
  const RecordDecl* u = unionOf(m);
  CUnionPlace p;
  std::string n = std::to_string(++loops_);
  p.slot = "pork_u" + n;
  p.pointer = "pork_up" + n;
  p.offset = "pork_uo" + n;
  p.member = cast<FieldDecl>(m.getMemberDecl());
  auto bytes = valueBytes(x->getType());
  if (!bytes) return std::unexpected(fail("union member part of type " + x->getType().getAsString()).error());
  p.bytes = *bytes;
  p.bools = boolBytes(x->getType());
  p.size = unionSize(*u);
  p.members.assign(u->field_begin(), u->field_end());
  auto ct = unionStruct(*u);
  if (!ct) return std::unexpected(ct.error());
  auto rt = cType(x->getType());
  if (!rt) return std::unexpected(rt.error());
  cUnionSlot_[&m] = p.slot;
  auto lv = expr(x);
  cUnionSlot_.erase(&m);
  if (!lv) return std::unexpected(lv.error());
  p.type = *rt;
  p.setup = *ct + " *" + p.slot + "; " + *rt + " *" + p.pointer + " = &" + *lv + "; unsigned long " + p.offset +
            " = (unsigned long)((unsigned char *)" + p.pointer + " - (unsigned char *)&" + p.slot + "->v); ";
  return p;
}

// SLV-254 (h), (i): the bytes a read of the place reads are written, and a
// _Bool among them is 0 or 1.
std::string Translator::cUnionReadChecks(const CUnionPlace& p) {
  std::string cond;
  for (unsigned b : p.bytes)
    cond += (cond.empty() ? "" : " && ") + p.slot + "->pork_written[" + p.offset + " + " + std::to_string(b) + "ul]";
  std::string out;
  if (!cond.empty())
    for (const FieldDecl* n : p.members)
      out += check(p.slot + "->pork_active != " + std::to_string(n->getFieldIndex()) + " || (" + cond + ")",
                   "read of union member '" + p.member->getNameAsString() + "' reads bytes the active member '" +
                       n->getNameAsString() + "' does not write") +
             "; ";
  for (unsigned b : p.bools)
    out += check(p.slot + "->v.pork_bytes[" + p.offset + " + " + std::to_string(b) + "ul] <= 1",
                 "union member read gives an invalid _Bool") +
           "; ";
  return out;
}

// SLV-254 (f), (g): the bytes a store to the place writes; a store to the
// whole member, or to a part of a member that is not active, writes only
// them.
std::string Translator::cUnionWrites(const CUnionPlace& p, bool whole) {
  std::string k = std::to_string(p.member->getFieldIndex()), clear;
  for (std::size_t b = 0; b < p.size; ++b) clear += p.slot + "->pork_written[" + std::to_string(b) + "] = 0; ";
  std::string out = whole ? p.slot + "->pork_active = " + k + "; " + clear
                          : "if (" + p.slot + "->pork_active != " + k + ") { " + p.slot + "->pork_active = " + k +
                                "; " + clear + "} ";
  for (unsigned b : p.bytes) out += p.slot + "->pork_written[" + p.offset + " + " + std::to_string(b) + "ul] = 1; ";
  return out;
}

// C: a read of a member or a part (an lvalue-to-rvalue conversion).
std::optional<Text> Translator::cUnionRead(const CastExpr& c) {
  if (c.getCastKind() != CK_LValueToRValue) return std::nullopt;
  const MemberExpr* m = unionAccess(c.getSubExpr());
  if (m == nullptr || !cUnion(*unionOf(*m))) return std::nullopt;
  auto p = cUnionPlace(*m, c.getSubExpr());
  if (!p) return std::unexpected(p.error());
  return "({ " + p->setup + cUnionReadChecks(*p) + "*" + p->pointer + "; })";
}

// C: `x = e` to a member or a part.
Text Translator::cUnionStore(const MemberExpr& m, const Expr* lhs, const Expr* rhs) {
  TRY(r, expr(rhs));
  auto p = cUnionPlace(m, lhs);
  if (!p) return std::unexpected(p.error());
  std::string v = p->pointer + "_v";
  return "(*({ " + p->type + " " + v + " = " + r + "; " + p->setup +
         cUnionWrites(*p, &m == lhs->IgnoreParens()) + "*" + p->pointer + " = " + v + "; " + p->pointer + "; }))";
}

// C: `x op= e`, `++x`, `x--` on a member or a part: the read, then the
// store (SLV-254 (k)). The operation is translated as any, on *pr.
std::optional<Text> Translator::cUnionUpdate(const Expr* e) {
  const Expr* x = nullptr;
  if (const auto* b = dyn_cast<CompoundAssignOperator>(e)) x = b->getLHS();
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->isIncrementDecrementOp()) x = u->getSubExpr();
  if (x == nullptr || updating_.contains(e)) return std::nullopt;
  const MemberExpr* m = unionAccess(x);
  if (m == nullptr || !cUnion(*unionOf(*m))) return std::nullopt;
  auto p = cUnionPlace(*m, x);
  if (!p) return std::unexpected(p.error());
  updating_.insert(e);
  exprOverrides_[x] = "(*" + p->pointer + ")";
  exprOverrides_[x->IgnoreParens()] = "(*" + p->pointer + ")";
  auto op = expr(e);
  exprOverrides_.erase(x);
  exprOverrides_.erase(x->IgnoreParens());
  updating_.erase(e);
  if (!op) return op;
  std::string v = p->pointer + "_r";
  return "({ " + p->setup + cUnionReadChecks(*p) + "__typeof__(" + *op + ") " + v + " = " + *op + "; " +
         cUnionWrites(*p, m == x->IgnoreParens()) + v + "; })";
}

}  // namespace pork::ctranslate
