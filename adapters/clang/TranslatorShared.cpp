// The translation to C of a local std::shared_ptr and std::weak_ptr (SLV-118).
#include "LibraryOrigin.hpp"
#include "Translator.hpp"

#include <functional>

using namespace clang;

namespace pork::ctranslate {

// SLV-118: std::shared_ptr<T> or std::weak_ptr<T>.
const ClassTemplateSpecializationDecl* Translator::sharedOwnerSpec(QualType t) {
  if (t.isNull()) return nullptr;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || !library::inStdNamespace(*spec) || spec->getTemplateArgs().size() != 1 ||
      spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return nullptr;
  return spec->getName() == "shared_ptr" || spec->getName() == "weak_ptr" ? spec : nullptr;
}

QualType Translator::sharedPointee(const ClassTemplateSpecializationDecl& spec) {
  return spec.getTemplateArgs()[0].getAsType();
}

// Why a local owner of T is not translated, or nothing. The model is a C
// pointer that is never freed: T's destruction shall run no code of the
// program, and T shall be no array, no polymorphic class and hold no shared
// owner itself.
std::optional<std::string> Translator::sharedOwnerProblem(QualType t) {
  t = t.getCanonicalType();
  if (t->isArrayType()) return "std::shared_ptr to an array (not translated yet)";
  if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition() &&
                                                       rd->getDefinition()->isPolymorphic())
    return "std::shared_ptr to a polymorphic class (not translated yet)";
  if (destroys(t)) return "std::shared_ptr to " + t.getAsString() + ", whose destruction runs a user-provided "
                          "destructor (not translated yet)";
  if (holdsShared(t)) return "std::shared_ptr to " + t.getAsString() + ", which holds a shared owner (not translated yet)";
  return std::nullopt;
}

// A plain shared owner that a local may be: std::shared_ptr<T> or
// std::weak_ptr<T> itself (not inside another type) with a T the model takes.
bool Translator::plainShared(QualType t) {
  const auto* spec = sharedOwnerSpec(t);
  return spec != nullptr && !sharedOwnerProblem(sharedPointee(*spec));
}

// A type through which a shared owner would be in the model other than as a
// local: a shared owner, or an array or std type over one (std::vector,
// std::optional ...). A class of the program has its shared owners as SLV-118
// placeholders, so it exposes none.
bool Translator::exposesShared(QualType t) {
  t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
  while (const auto* at = ctx_.getAsArrayType(t)) t = at->getElementType().getCanonicalType();
  if (sharedOwnerSpec(t) != nullptr) return true;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !pork::library::systemDeclaration(*rd)) return false;
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
    for (QualType a : typeArguments(*spec))
      if (exposesShared(a)) return true;
  return false;
}

// `{T *p}`: null, or the object std::make_shared made. Copies share it.
Text Translator::sharedStruct(const ClassTemplateSpecializationDecl& spec) {
  QualType t = sharedPointee(spec);
  if (auto why = sharedOwnerProblem(t)) return fail(*why);
  std::string name = std::string("struct ") + (spec.getName() == "weak_ptr" ? "wk_" : "sh_") +
                     ident(recordName(spec)) + "_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  TRY(vt, cType(t.getUnqualifiedType()));
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n  " + vt + " *p;\n};\n");
  return name;
}

std::string Translator::sharedDeref(const std::string& o, const std::string& member) {
  return "(*(__CPROVER_assert(" + o + ".p != 0, " +
         quoted("precondition of 'std::shared_ptr::" + member + "': get() != nullptr") + "), " + o + ".p))";
}

// The owner x as a value of the owner type ct: a move out of a path empties
// the path (hasUniqueParts, clearMoved); another type (adding const) takes
// the same pointer.
Text Translator::sharedFrom(const Expr* x, const std::string& ct, QualType to) {
  if (sharedOwnerSpec(x->getType()) == nullptr) return fail("std::shared_ptr from " + x->getType().getAsString());
  if (ctx_.hasSameType(x->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType(),
                       to.getNonReferenceType().getCanonicalType().getUnqualifiedType()))
    return movedValue(x);
  TRY(v, movedValue(x));
  return "((" + ct + "){(" + v + ").p})";
}

Text Translator::sharedConstruct(const CXXConstructExpr& c) {
  std::vector<const Expr*> args;
  for (const Expr* a : c.arguments())
    if (!isa<CXXDefaultArgExpr>(a)) args.push_back(a);
  TRY(ct, cType(c.getType()));
  if (args.empty() || (args.size() == 1 && args[0]->getType()->isNullPtrType())) return "((" + ct + "){0})";
  const auto* to = sharedOwnerSpec(c.getType());
  const auto* from = args.size() == 1 ? sharedOwnerSpec(args[0]->getType()) : nullptr;
  // A std::shared_ptr from a std::weak_ptr throws std::bad_weak_ptr when it
  // has expired, which the model does not follow.
  if (from != nullptr && !(to->getName() == "shared_ptr" && from->getName() == "weak_ptr"))
    return sharedFrom(args[0], ct, c.getType());
  return fail("constructor of " + recordName(*to) + " (not translated yet)");
}

Text Translator::sharedCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
  const auto* spec = sharedOwnerSpec(object->getType());
  const bool weak = spec->getName() == "weak_ptr";
  const std::string kind = weak ? "std::weak_ptr::" : "std::shared_ptr::";
  std::string member = memberName(md);
  unsigned nargs = c.getNumArgs() - first;
  TRY(o, objectExpr(object));
  if (!weak && member == "operator bool" && nargs == 0) return "((" + o + ").p != 0)";
  if (!isPath(object)) return fail(kind + member + " on a temporary");
  if (!weak && (member == "operator*" || member == "operator->") && nargs == 0) return sharedDeref(o, member);
  if (!weak && member == "get" && nargs == 0) return "(" + o + ").p";
  if (member == "reset" && nargs == 0) return "(" + o + ".p = 0, (void)0)";
  if (member == "swap" && nargs == 1) return swapPaths(object, c.getArg(first)->IgnoreParenImpCasts(), kind + "swap");
  if (member == "operator=" && nargs == 1) {
    const Expr* a = c.getArg(first);
    if (a->getType()->isNullPtrType()) return "(" + o + ".p = 0, " + o + ")";
    QualType ot = object->getType().getNonReferenceType().getUnqualifiedType();
    TRY(oct, cType(ot));
    const auto* from = sharedOwnerSpec(a->getType());
    if (from == nullptr || (!weak && from->getName() == "weak_ptr"))
      return fail(kind + "operator= from " + a->getType().getAsString() + " (not translated yet)");
    TRY(x, sharedFrom(a, oct, ot));
    return "(" + o + " = " + x + ")";
  }
  // [util.smartptr.weak.obs]: lock() gives an empty owner once the object
  // has expired, and expired() says whether it has. Every owner is a local
  // of this function (no parameter, field or return holds one), so the
  // object lives while a local owner in scope still holds it.
  if (weak && (member == "lock" || member == "expired") && nargs == 0) {
    TRY(alive, sharedAlive(c, o, sharedPointee(*spec)));
    if (member == "expired") return "(!" + alive + ")";
    TRY(rt, cType(c.getType().getNonReferenceType().getUnqualifiedType()));
    return "((" + rt + "){" + alive + " ? (" + o + ").p : 0})";
  }
  return fail(kind + member + " (not translated yet)");
}

// Whether the object the std::weak_ptr w (C text) watches still has an owner
// at the call c: one of the local std::shared_ptr variables over the same T
// that are in scope there holds it. A shared owner made as a temporary in the
// same full-expression is not followed, so that call is not translated.
Text Translator::sharedAlive(const CallExpr& c, const std::string& w, QualType pointee) {
  const Stmt* full = &c;
  for (;;) {
    DynTypedNodeList ps = ctx_.getParents(*full);
    if (ps.size() != 1 || ps[0].get<Expr>() == nullptr) break;
    full = ps[0].get<Expr>();
  }
  bool temporary = false;
  // c's own result is no other owner: a temporary that contains c.
  std::function<bool(const Stmt*)> holdsC = [&](const Stmt* st) {
    if (st == &c) return true;
    for (const Stmt* k : st->children())
      if (k != nullptr && holdsC(k)) return true;
    return false;
  };
  std::function<void(const Stmt*)> look = [&](const Stmt* st) {
    if (st == nullptr || temporary) return;
    if (const auto* e = dyn_cast<Expr>(st); e != nullptr && !holdsC(e) &&
                                            (isa<MaterializeTemporaryExpr>(e) || isa<CXXBindTemporaryExpr>(e)) &&
                                            sharedOwnerSpec(e->getType()) != nullptr &&
                                            sharedOwnerSpec(e->getType())->getName() == "shared_ptr")
      temporary = true;
    for (const Stmt* k : st->children()) look(k);
  };
  look(full);
  if (temporary)
    return fail("std::weak_ptr::lock or expired with a std::shared_ptr temporary in the same expression "
                "(not translated yet)");
  // A local is in scope at c when the statement that declares it (or the
  // if, for, while or switch whose condition or init declares it) contains c
  // and the declaration comes first.
  auto inScope = [&](const VarDecl& v) {
    const Stmt* at = nullptr;
    for (DynTypedNodeList ps = ctx_.getParents(v); ps.size() == 1;) {
      if (const auto* ds = ps[0].get<DeclStmt>()) {
        DynTypedNodeList up = ctx_.getParents(*ds);
        at = up.size() == 1 ? up[0].get<Stmt>() : nullptr;
        break;
      }
      if (const auto* st = ps[0].get<Stmt>()) {  // a condition variable
        at = st;
        break;
      }
      break;
    }
    // The whole declaration comes first: not the owner c initializes.
    if (at == nullptr || !ctx_.getSourceManager().isBeforeInTranslationUnit(v.getSourceRange().getEnd(), c.getBeginLoc()))
      return false;
    // Up from c, also past the declaration an initializer belongs to.
    DynTypedNode n = DynTypedNode::create(static_cast<const Stmt&>(c));
    for (;;) {
      if (n.get<Stmt>() == at) return true;
      DynTypedNodeList ps = ctx_.getParents(n);
      if (ps.size() != 1) return false;
      n = ps[0];
      if (n.get<Stmt>() == nullptr && n.get<Decl>() == nullptr) return false;
    }
  };
  std::string any;
  std::function<void(const Stmt*)> owners = [&](const Stmt* st) {
    if (st == nullptr) return;
    if (isa<LambdaExpr>(st)) return;
    if (const auto* ds = dyn_cast<DeclStmt>(st))
      for (const Decl* d : ds->decls())
        if (const auto* v = dyn_cast<VarDecl>(d)) {
          const auto* vs = sharedOwnerSpec(v->getType());
          if (vs != nullptr && vs->getName() == "shared_ptr" && !v->getType()->isReferenceType() &&
              ctx_.hasSameType(sharedPointee(*vs).getCanonicalType().getUnqualifiedType(),
                               pointee.getCanonicalType().getUnqualifiedType()) &&
              inScope(*v))
            any += " || " + varName(*v) + ".p == (" + w + ").p";
        }
    for (const Stmt* k : st->children()) owners(k);
  };
  owners(fd_.getBody());
  return "((" + w + ").p != 0 && (0" + any + "))";
}

// std::make_shared<T>(): a value-initialized T; make_shared<T>(x) with x a
// T (or a number for a number type): a copy, on the heap, never freed.
// ==/!= of an owner against nullptr or another owner compare the pointers.
std::optional<Text> Translator::sharedFunction(const CallExpr& c, const FunctionDecl& callee) {
  std::string n = callee.getQualifiedNameAsString();
  if (n == "std::make_shared" && sharedOwnerSpec(c.getType()) != nullptr) {
    QualType t = sharedPointee(*sharedOwnerSpec(c.getType())).getUnqualifiedType();
    auto ct = cType(c.getType());
    if (!ct) return Text(std::unexpected(ct.error()));
    auto vt = cType(t);
    if (!vt) return Text(std::unexpected(vt.error()));
    std::optional<Text> v;
    if (c.getNumArgs() == 0) {
      v = valueInit(t);
    } else if (c.getNumArgs() == 1) {
      QualType at = c.getArg(0)->getType().getNonReferenceType().getUnqualifiedType();
      if (ctx_.hasSameType(at.getCanonicalType(), t.getCanonicalType()) ||
          (t->isArithmeticType() && at->isArithmeticType()))
        v = optionalPayload(c.getArg(0), t);
    }
    if (!v) return Text(fail("std::make_shared with these arguments (not translated yet)"));
    if (!*v) return *v;
    std::string make = "pork_sh_new_" + ident(t.getAsString()) + "_" + hash8(t.getCanonicalType().getAsString());
    out_.decls.emplace_back("proto:malloc", "void *malloc(unsigned long);\n");
    out_.decls.emplace_back(make, "static " + *vt + " *" + make + "(" + *vt + " v)\n{\n  " + *vt + " *o = (" + *vt +
                                      " *)malloc(sizeof(" + *vt + "));\n  __CPROVER_assume(o != 0);\n  *o = v;\n  "
                                      "return o;\n}\n");
    return Text("((" + *ct + "){" + make + "(" + **v + ")})");
  }
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
  OverloadedOperatorKind op = oc->getOperator();
  if (op != OO_EqualEqual && op != OO_ExclaimEqual) return std::nullopt;
  const Expr* a = c.getArg(0);
  const Expr* b = c.getArg(1);
  if (sharedOwnerSpec(a->getType()) == nullptr) std::swap(a, b);
  const auto* as = sharedOwnerSpec(a->getType());
  if (as == nullptr || as->getName() != "shared_ptr") return std::nullopt;
  auto x = expr(a);
  if (!x) return x;
  std::string other = "0";
  if (!b->getType()->isNullPtrType()) {
    const auto* bs = sharedOwnerSpec(b->getType());
    if (bs == nullptr || bs->getName() != "shared_ptr")
      return Text(fail("comparison of a std::shared_ptr with " + b->getType().getAsString() + " (not translated yet)"));
    auto y = expr(b);
    if (!y) return y;
    other = "(" + *y + ").p";
  }
  return Text("((" + *x + ").p " + (op == OO_EqualEqual ? "==" : "!=") + " " + other + ")");
}

}  // namespace pork::ctranslate
