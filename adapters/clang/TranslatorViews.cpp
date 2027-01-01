// The translation to C: std::string_view, vector elements, priority_queue, variant, lambdas.
#include "LibraryOrigin.hpp"
#include "VectorSwap.hpp"
#include "Translator.hpp"
#include "FunctionPointer.hpp"
#include "Lookup.hpp"

using namespace clang;

namespace pork::ctranslate {

// --- std::string_view (SLV-45) -----------------------------------------------
// { size, const char* data }, som en span<const char>. size <= N gäller
// alltid: en vy kommer från en sträng (size <= N), en literal som
// kontrolleras vid skapandet, en del av en annan vy eller testramen.
Text Translator::viewStruct(const ClassTemplateSpecializationDecl& spec) {
  std::string name = "struct p_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n  const char *data;\n};\n");
  std::string h = optionalHelper(name);
  out_.decls.emplace_back(h + "__eq", "static _Bool " + h + "__eq(" + name + " a, " + name + " b)\n{\n" +
                                          "  if (a.size != b.size) return 0;\n  for (unsigned long i = 0; i < a.size && i < " +
                                          bound() + "; ++i)\n    if (a.data[i] != b.data[i]) return 0;\n  return 1;\n}\n");
  return name;
}

std::string Translator::viewMessage(const std::string& op, const std::string& cond) {
  return "precondition of 'std::string_view::" + op + "': " + cond;
}

// "abc" som vy: tecknen fram till första NUL (konstruktorn tar const char*
// och räknar med traits::length) i en statisk array, som i C++ lever hela
// programmet. Längre än N: ett fynd, och bara de första N tecknen.
Text Translator::viewLiteral(QualType viewType, const StringLiteral& lit) {
  TRY(name, cType(viewType));
  llvm::StringRef bytes = lit.getBytes();
  bytes = bytes.take_until([](char ch) { return ch == '\0'; });
  std::size_t n = std::min<std::size_t>(bytes.size(), capacity());
  std::string data;
  for (std::size_t i = 0; i < n; ++i) data += std::to_string(static_cast<int>(static_cast<signed char>(bytes[i]))) + ", ";
  std::string array = "pork_lit_" + hash8(bytes.take_front(n).str()) + "_" + std::to_string(n);
  out_.decls.emplace_back(array, "static const char " + array + "[] = {" + data + "0};\n");
  std::string value = "((" + name + "){" + std::to_string(n) + "ul, " + array + "})";
  if (bytes.size() <= capacity()) return value;
  return "(PORK_LIMIT(0, " +
         quoted("std::string_view longer than " + std::to_string(capacity()) +
                " characters (raise --vector-growth)") +
         "), " + value + ")";
}

// SLV-45: std::string_view(lit, n) and std::string(lit, n) with an
// ordinary string literal ([string.view.cons], [string.cons]): the first n
// characters of the literal's array, which holds its characters, a '\0' after
// each embedded one included, and the closing '\0'. [lit, lit + n) shall be
// a valid range: n <= the array's size, else a finding. The view points at
// the array (static storage); the string copies the characters. More than
// N + G characters is a finding (raise --vector-growth).
Text Translator::countedLiteral(QualType type, const StringLiteral& lit, const Expr* count, bool view) {
  TRY(name, cType(type));
  TRY(n, expr(count));
  std::string bytes = lit.getBytes().str();
  bytes.push_back('\0');
  std::string data;
  for (char ch : bytes) data += std::to_string(static_cast<int>(static_cast<signed char>(ch))) + ", ";
  std::string array = "pork_litn_" + hash8(bytes) + "_" + std::to_string(bytes.size());
  if (std::ranges::none_of(out_.decls, [&](const auto& d) { return d.first == array; }))
    out_.decls.emplace_back(array, "static const char " + array + "[] = {" + data + "};\n");
  std::string k = std::to_string(++loops_), m = "pork_ln" + k;
  std::string what = view ? "std::string_view" : "std::string";
  std::string pre = view ? viewMessage("basic_string_view", "[s, s + count) is a valid range")
                         : "precondition of 'std::string': [s, s + count) is a valid range";
  std::string head = "({ unsigned long " + m + " = (unsigned long)(" + n + "); __CPROVER_assert(" + m +
                     " <= " + std::to_string(bytes.size()) + "ul, " + quoted(pre) + "); PORK_LIMIT(" + m +
                     " <= " + std::to_string(capacity()) + "ul, " +
                     quoted(what + " longer than " + std::to_string(capacity()) +
                            " characters (raise --vector-growth)") +
                     "); ";
  if (view) return head + "(" + name + "){" + m + ", " + array + "}; })";
  TRY(z, zero(type));
  std::string t = "pork_ls" + k;
  return head + name + " " + t + " = " + z + "; for (unsigned long i = 0; i < " + m + " && i < " +
         std::to_string(capacity()) + "ul; ++i) " + t + ".data[i] = " + array + "[i]; " + t + ".size = " + m +
         "; " + t + "; })";
}

// Varför en vy in i e (en std::string som är en väg) skulle peka på en
// kopia i C, eller nullopt. `const T&`-parametrar och *this i en const-metod
// är värden i C; en lokal const-referens kan vara en kopia (SLV-42).
std::optional<std::string> Translator::viewSourceProblem(const Expr* e) const {
  for (;;) {
    e = strip(e);
    if (const auto* c = dyn_cast<ImplicitCastExpr>(e);
        c != nullptr && (c->getCastKind() == CK_LValueToRValue || c->getCastKind() == CK_NoOp ||
                         c->getCastKind() == CK_UncheckedDerivedToBase || c->getCastKind() == CK_DerivedToBase)) {
      e = c->getSubExpr();
      continue;
    }
    if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
      const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
      if (vd == nullptr || !vd->hasLocalStorage()) return "std::string_view into a variable with static storage";
      if (const auto* ref = vd->getType()->getAs<ReferenceType>()) {
        if (pointers_.contains(vd)) return std::nullopt;
        if (isa<ParmVarDecl>(vd) && ref->getPointeeType().isConstQualified())
          return "std::string_view into a const std::string& parameter";
        // A local const reference that is a value in C (a copy of a call's
        // result, SLV-42, of a base part, SLV-46, or an extended temporary):
        // the copy has the same characters for as long as the view is used,
        // since Stone keeps the original from changing while the view
        // borrows it; a view used after the copy's scope reads a dead object,
        // a finding.
        if (ref->getPointeeType().isConstQualified() && viewStaysWithCopy(*vd)) return std::nullopt;
        return "std::string_view into a local const reference";
      }
      return std::nullopt;
    }
    if (isa<CXXThisExpr>(e)) {
      if (selfIsPointer()) return std::nullopt;
      return "std::string_view into *this of a const method";
    }
    if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_Deref) {
      e = u->getSubExpr();
      continue;
    }
    if (const auto* m = dyn_cast<MemberExpr>(e)) {
      const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
      if (f == nullptr) return "std::string_view into this expression";
      if (f->getType()->isReferenceType()) return std::nullopt;  // en pekare i C (kontextreferens)
      e = m->getBase();
      continue;
    }
    if (const auto* c = dyn_cast<CXXMemberCallExpr>(e)) {  // v[i], front(), value(): elementet i objektet
      e = c->getImplicitObjectArgument();
      continue;
    }
    if (const auto* c = dyn_cast<CXXOperatorCallExpr>(e); c != nullptr && c->getNumArgs() >= 1 &&
                                                          (c->getOperator() == OO_Subscript || c->getOperator() == OO_Star)) {
      e = c->getArg(0);
      continue;
    }
    return "std::string_view into this expression";
  }
}

// Can a value of type t hold a view (a pointer, reference, std::span or
// std::basic_string_view, also in a field, element or type argument)?
static bool mayHoldView(QualType t, int depth = 0) {
  if (depth > 8) return true;
  t = t.getCanonicalType().getNonReferenceType();
  if (t->isReferenceType() || t->isPointerType() || t->isMemberPointerType()) return true;
  while (const ArrayType* at = t->getAsArrayTypeUnsafe()) t = at->getElementType().getCanonicalType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr) return false;
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd)) {
    std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    if (n == "std::basic_string_view" || n == "std::span") return true;
    if (n == "std::basic_string") return false;
    for (const TemplateArgument& a : spec->getTemplateArgs().asArray())
      if (a.getKind() == TemplateArgument::Type && mayHoldView(a.getAsType(), depth + 1)) return true;
  }
  if (!rd->hasDefinition()) return true;
  for (const CXXBaseSpecifier& b : rd->getDefinition()->bases())
    if (mayHoldView(b.getType(), depth + 1)) return true;
  for (const FieldDecl* f : rd->getDefinition()->fields())
    if (mayHoldView(f->getType(), depth + 1)) return true;
  return false;
}

// A view into the C copy that a local const reference `r` is (SLV-42,
// SLV-46) is the same program while the copy lives. It lives as long as
// the function when r is declared in the outermost block of the body, and
// a view into it cannot leave the function when nothing the function gives
// back may hold a view: the return value, what a non-const reference or
// pointer parameter refers to, and *this of a non-const member function.
bool Translator::viewStaysWithCopy(const VarDecl& r) const {
  const auto* body = dyn_cast_or_null<CompoundStmt>(fd_.getBody());
  if (body == nullptr) return false;
  bool outermost = false;
  for (const Stmt* s : body->body())
    if (const auto* ds = dyn_cast<DeclStmt>(s))
      for (const Decl* d : ds->decls()) outermost = outermost || d == &r;
  if (!outermost) return false;
  if (!fd_.getReturnType()->isVoidType() && mayHoldView(fd_.getReturnType())) return false;
  for (const ParmVarDecl* p : fd_.parameters()) {
    QualType t = p->getType();
    if ((t->isReferenceType() || t->isPointerType()) && !t->getPointeeType().isConstQualified() &&
        mayHoldView(t->getPointeeType()))
      return false;
  }
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && objectMember(md) && !md->isConst())
    if (mayHoldView(fd_.getASTContext().getCanonicalTagType(md->getParent()))) return false;
  return true;
}

// std::string -> std::string_view (operator basic_string_view): en vy in i
// strängens data. Strängen ska vara en väg vars lagring är densamma i C.
Text Translator::viewFromString(QualType viewType, const Expr* object) {
  if (!isPath(object)) return fail("std::string_view into a temporary std::string");
  if (auto why = viewSourceProblem(object)) return fail(*why);
  TRY(t, cType(viewType));
  TRY(o, expr(object));
  return "((" + t + "){" + o + ".size, " + o + ".data})";
}

Text Translator::viewConstruct(const CXXConstructExpr& c) {
  const CXXConstructorDecl* ctor = c.getConstructor();
  if (ctor->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
  if (c.getNumArgs() == 0) return zero(c.getType());
  if (c.getNumArgs() == 1 && ctor->getNumParams() == 1)
    if (const StringLiteral* lit = stringLiteralArg(c.getArg(0), ctor->getParamDecl(0)->getType()))
      return viewLiteral(c.getType(), *lit);
  if (c.getNumArgs() == 1 && ctor->getNumParams() == 1 && cStringPointer(ctor->getParamDecl(0)->getType()))
    return viewFromCString(c.getType(), c.getArg(0));
  if (c.getNumArgs() == 2 && ctor->getNumParams() == 2 && c.getArg(1)->getType()->isIntegerType())
    if (const StringLiteral* lit = stringLiteralArg(c.getArg(0), ctor->getParamDecl(0)->getType()))
      return countedLiteral(c.getType(), *lit, c.getArg(1), true);
  return fail("constructor of std::string_view");
}

// `const char*`: the type of a C string ([string.view.cons]).
bool Translator::cStringPointer(QualType t) const {
  if (!t->isPointerType()) return false;
  QualType pointee = t->getPointeeType();
  return pointee.isConstQualified() && ctx_.hasSameType(pointee.getUnqualifiedType(), ctx_.CharTy);
}

// std::string_view(p) with p a `const char*` ([string.view.cons]): the
// precondition is that [p, p + traits::length(p)) is a valid range, so p is
// not null and its characters up to the first '\0' are in its object. The
// length is counted up to the capacity: a read past the object is a finding
// (no '\0' in it), a longer string as well (raise --vector-growth).
Text Translator::viewFromCString(QualType viewType, const Expr* arg) {
  TRY(vt, cType(viewType));
  TRY(p, expr(arg));
  std::string k = std::to_string(++loops_);
  std::string q = "pork_cs" + k, n = "pork_cn" + k;
  return "({ const char *" + q + " = " + p + "; __CPROVER_assert(" + q + " != 0, " +
         quoted(viewMessage("basic_string_view", "s != nullptr")) + "); unsigned long " + n + " = 0; while (" + n +
         " < " + arrayCap() + " && " + q + "[" + n + "] != 0) ++" + n + "; PORK_LIMIT(" + n + " < " + arrayCap() +
         ", " + quoted("std::string_view longer than " + std::to_string(capacity() - 1) +
                       " characters (raise --vector-growth)") +
         "); (" + vt + "){" + n + ", " + q + "}; })";
}

// SLV-45: is the `const char*` parameter p the argument of a
// std::string_view(const char*) constructor in the body? Then the harness
// gives it a C string. So for a char array parameter (`const char (&)[N]`)
// read as one: Stone requires a C string of the caller (STN-170).
bool Translator::cStringParameter(const ParmVarDecl& p) const {
  const ConstantArrayType* at = ctx_.getAsConstantArrayType(p.getType().getNonReferenceType());
  if ((!cStringPointer(p.getType()) && (at == nullptr || !at->getElementType()->isCharType())) ||
      fd_.getBody() == nullptr)
    return false;
  bool found = false;
  auto isP = [&](const Expr* a) {
    const auto* d = dyn_cast<DeclRefExpr>(a->IgnoreParenImpCasts());
    return d != nullptr && d->getDecl() == &p;
  };
  std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
    if (s == nullptr || found) return;
    if (const auto* c = dyn_cast<CXXConstructExpr>(s); c != nullptr && c->getNumArgs() == 1 &&
                                                       viewSpec(c->getType()) != nullptr)
      if (isP(c->getArg(0))) found = true;
    // std::string(p), and p as an operand of a std::string's ==, !=, <,
    // +, += or = (stringArg)
    if (const auto* c = dyn_cast<CXXConstructExpr>(s); c != nullptr && c->getNumArgs() >= 1 &&
                                                       stringSpec(c->getType()) != nullptr && isP(c->getArg(0)))
      found = true;
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(s))
      for (const Expr* a : oc->arguments())
        if (isP(a) && std::ranges::any_of(oc->arguments(), [&](const Expr* o) { return stringSpec(o->getType()) != nullptr; }))
          found = true;
    for (const Stmt* k : s->children()) scan(k);
  };
  scan(fd_.getBody());
  return found;
}

// std::string(v): tecknen kopieras; längre än N är ett fynd (som +=).
Text Translator::stringFromView(QualType stringType, const Expr* view) {
  TRY(st, cType(stringType));
  TRY(vt, cType(view->getType().getNonReferenceType().getUnqualifiedType()));
  TRY(v, expr(view));
  TRY(z, zero(stringType));
  std::string k = std::to_string(++loops_);
  std::string fv = "pork_fv" + k, fs = "pork_fs" + k, fi = "pork_fi" + k;
  return "({ " + vt + " " + fv + " = " + v + "; " + st + " " + fs + " = " + z + "; PORK_LIMIT(" + fv +
         ".size <= " + bound() + ", " + quoted(vectorGrowMessage("std::string")) + "); for (unsigned long " + fi +
         " = 0; " + fi + " < " + fv + ".size && " + fi + " < " + bound() + "; ++" + fi + ") " + fs + ".data[" + fi +
         "] = " + fv + ".data[" + fi + "]; " + fs + ".size = " + fv + ".size <= " + bound() + " ? " + fv + ".size : " +
         bound() + "; " + fs + "; })";
}

// Metoder på en vy. Objektet utvärderas en gång (en temporär), utom där
// metoden ändrar vyn (remove_prefix/suffix, =): där är det en väg.
Text Translator::viewCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
  if (auto r = searchCall(c, md, object, first, nullptr)) return *r;
  std::string member = memberName(md);
  unsigned nargs = c.getNumArgs() - first;
  auto given = [&](unsigned i) { return i < nargs && !isa<CXXDefaultArgExpr>(c.getArg(first + i)); };
  // SLV-35: v.swap(w) exchanges what the two views view, data and length
  // ([string.view.modifiers]); the strings they view stay where they are.
  if (member == "swap" && nargs == 1) return swapPaths(object, c.getArg(first), "std::string_view::swap");
  // The view's own type: the object may be a pointer to it (o-> of a
  // std::optional, objectExpr).
  TRY(vt, cType(ctx_.getCanonicalTagType(md.getParent())));
  TRY(o, objectExpr(object));
  std::string k = std::to_string(++loops_);
  std::string w = "pork_vw" + k;
  if ((member == "size" || member == "length") && nargs == 0) return "(" + o + ").size";
  // SLV-35: max_size() is some value at least size() ([string.view.capacity]).
  if (member == "max_size" && nargs == 0)
    return "({ unsigned long " + w + " = " + nondet("unsigned long") + "; __CPROVER_assume(" + w + " >= (" + o +
           ").size); " + w + "; })";
  if (member == "empty" && nargs == 0) return "((" + o + ").size == 0)";
  if ((member == "operator[]" || member == "at" || member == "front" || member == "back") &&
      nargs == (member == "operator[]" || member == "at" ? 1u : 0u)) {
    std::string index = member == "front" ? "0ul" : member == "back" ? w + ".size - 1" : "";
    if (index.empty()) {
      TRY(i, expr(c.getArg(first)));
      index = "(unsigned long)(" + i + ")";
    }
    std::string i = "pork_vi" + k;
    std::string cond = member == "front" || member == "back" ? w + ".size > 0" : i + " < " + w + ".size";
    std::string msg = viewMessage(member, member == "front" || member == "back" ? "!empty()" : "index < size()");
    return "(*({ " + vt + " " + w + " = " + o + "; unsigned long " + i + " = " + index + "; " +
           check(cond, msg, member == "at" ? "std::out_of_range" : "") + "; &" + w + ".data[" + i + "]; }))";
  }
  if (member == "substr" && nargs <= 2) {
    std::string pos = "0ul";
    if (given(0)) {
      TRY(x, expr(c.getArg(first)));
      pos = "(unsigned long)(" + x + ")";
    }
    std::string pv = "pork_vp" + k, rv = "pork_vr" + k;
    std::string limit;
    if (given(1)) {
      TRY(x, expr(c.getArg(first + 1)));
      limit = "if ((unsigned long)(" + x + ") < " + rv + ") " + rv + " = (unsigned long)(" + x + "); ";
    }
    // pos > size() kastar std::out_of_range ([string.view.ops]): ett fynd (SLV-43).
    return "({ " + vt + " " + w + " = " + o + "; unsigned long " + pv + " = " + pos + "; __CPROVER_assert(" + pv +
           " <= " + w + ".size, " + quoted(viewMessage("substr", "pos <= size()")) + "); if (" + pv + " > " + w +
           ".size) " + pv + " = " + w + ".size; unsigned long " + rv + " = " + w + ".size - " + pv + "; " + limit +
           "(" + vt + "){" + rv + ", " + w + ".data + " + pv + "}; })";
  }
  if ((member == "remove_prefix" || member == "remove_suffix") && nargs == 1) {
    if (!isPath(object)) return fail("std::string_view::" + member + " on a temporary");
    TRY(x, expr(c.getArg(first)));
    std::string nv = "pork_vn" + k;
    std::string move = member == "remove_prefix" ? o + ".data = " + o + ".data + " + nv + "; " : "";
    return "({ unsigned long " + nv + " = (unsigned long)(" + x + "); __CPROVER_assert(" + nv + " <= " + o +
           ".size, " + quoted(viewMessage(member, "n <= size()")) + "); if (" + nv + " <= " + o + ".size) { " + move +
           o + ".size = " + o + ".size - " + nv + "; } })";
  }
  if (member == "operator=" && nargs == 1) {
    if (!isPath(object)) return fail("std::string_view::operator= on a temporary");
    TRY(x, expr(c.getArg(first)));
    return "(" + o + " = " + x + ")";
  }
  return fail("std::string_view::" + member + " is not supported");
}

// Fria funktioner på vyer: == och !=.
std::optional<Text> Translator::viewFunction(const CallExpr& c) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
  if (viewSpec(c.getArg(0)->getType()) == nullptr || viewSpec(c.getArg(1)->getType()) == nullptr) return std::nullopt;
  OverloadedOperatorKind op = oc->getOperator();
  bool order = op == OO_Less || op == OO_LessEqual || op == OO_Greater || op == OO_GreaterEqual || op == OO_Spaceship;
  if (op != OO_EqualEqual && op != OO_ExclaimEqual && !order) return std::nullopt;
  auto name = cType(c.getArg(0)->getType().getNonReferenceType().getUnqualifiedType());
  if (!name) return Text(std::unexpected(name.error()));
  auto x = expr(c.getArg(0));
  if (!x) return x;
  auto y = expr(c.getArg(1));
  if (!y) return y;
  if (order) return seqOrder(op, *name, *x, *y);
  return Text(std::string(op == OO_ExclaimEqual ? "!" : "") + optionalHelper(*name) + "__eq(" + *x + ", " + *y + ")");
}

// Statisk kontroll av modellens plats: en sekvens med ett konstant antal
// element större än platsen (--vector-bound + --vector-growth) kan aldrig
// byggas i modellen, så Silver avböjs utan bevisaren, med raden och den gräns
// som räcker. Ett antal som inte är konstant prövas av bevisaren som förut.
std::optional<std::string> Translator::tooLarge(const std::string& seq, std::uint64_t count, SourceLocation at) const {
  if (count <= capacity()) return std::nullopt;
  PresumedLoc p = sm_.getPresumedLoc(sm_.getExpansionLoc(at));
  std::string where = p.isValid() ? " at " + llvm::sys::path::filename(p.getFilename()).str() + ":" +
                                        std::to_string(p.getLine())
                                  : "";
  return std::string(kModelLimit) + seq + " of " + std::to_string(count) + " elements" + where +
         " is larger than the model (" + std::to_string(capacity()) + "; raise --vector-bound to " +
         std::to_string(count) + ")";
}

std::optional<std::string> Translator::tooLarge(const std::string& seq, const Expr* n) const {
  Expr::EvalResult r;
  if (n->isValueDependent() || !n->EvaluateAsInt(r, ctx_)) return std::nullopt;
  const llvm::APSInt& v = r.Val.getInt();
  if (v.isNegative() || v.getActiveBits() > 64) return std::nullopt;
  return tooLarge(seq, v.getZExtValue(), n->getExprLoc());
}

std::string Translator::vectorGrowMessage(const std::string& seq) const {
  return seq + " may grow beyond " + std::to_string(capacity()) + " elements (raise --vector-growth)";
}

std::string Translator::vectorMessage(const std::string& seq, const std::string& op) {
  if (op == "front" || op == "back") return "precondition of '" + seq + "::" + op + "': !empty()";
  return "precondition of '" + seq + "::" + op + "': index < size()";
}

// Elementets uttryck (o, i) -> (kontroll, o.data[i]) för v[i], at, front, back.
// `object` är objektets C-text, `path` om den får utvärderas två gånger.
Text Translator::vectorElement(const std::string& seq, const std::string& member, const std::string& o, bool path,
                   const std::string& index, const std::string& helper) {
  std::string cond, slot;
  if (member == "front" || member == "back") {
    cond = o + ".size > 0";
    slot = member == "front" ? "0" : o + ".size - 1";
  } else {
    cond = index + " < " + o + ".size";
    slot = index;
  }
  if (!path) {
    // Ett värde (t.ex. ett returvärde): en kopia, och kontrollen vid anropet
    // (inte i en hjälpfunktion), så att fyndet får källraden.
    std::string t = "pork_seq" + std::to_string(++loops_);
    std::string ix = "pork_seqi" + std::to_string(loops_);
    std::string decl = "struct " + helper + " " + t + " = " + o + "; ";
    if (member == "front" || member == "back") {
      cond = t + ".size > 0";
      slot = member == "front" ? "0" : t + ".size - 1";
    } else {
      decl += "unsigned long " + ix + " = " + index + "; ";
      cond = ix + " < " + t + ".size";
      slot = ix;
    }
    return "({ " + decl + check(cond, vectorMessage(seq, member), member == "at" ? "std::out_of_range" : "") + "; " +
           t + ".data[" + slot + "]; })";
  }
  // STN-20: ett index med en sidoeffekt (`v[i++]`) räknas ut en gång.
  if (index.find("/*pork_se") != std::string::npos) {
    std::string ix = "pork_seqi" + std::to_string(++loops_);
    return "(*({ unsigned long " + ix + " = " + index + "; " +
           check(ix + " < " + o + ".size", vectorMessage(seq, member), member == "at" ? "std::out_of_range" : "") +
           "; &" + o + ".data[" + ix + "]; }))";
  }
  return "(*(" + check(cond, vectorMessage(seq, member), member == "at" ? "std::out_of_range" : "") + ", &" + o +
         ".data[" + slot + "]))";
}

Text Translator::queueOrderLess(QualType t, const std::string& a, const std::string& b) {
  t = t.getCanonicalType().getUnqualifiedType();
  if (t->isIntegralOrEnumerationType()) return "(" + a + " < " + b + ")";
  if (const auto* spec = tupleSpec(t); spec != nullptr && spec->getName() == "pair") {
    std::vector<QualType> el = tupleElements(*spec);
    TRY(f, queueOrderLess(el[0], a + ".first", b + ".first"));
    TRY(r, queueOrderLess(el[0], b + ".first", a + ".first"));
    TRY(g, queueOrderLess(el[1], a + ".second", b + ".second"));
    return "(" + f + " || (!" + r + " && " + g + "))";
  }
  return fail("std::priority_queue of " + t.getAsString() +
              " (the model orders integers, enumerations and std::pair of them; not translated yet)");
}

std::expected<Translator::QueueOrder, std::string> Translator::queueOrder(const ClassTemplateSpecializationDecl& spec) {
  const TemplateArgumentList& args = spec.getTemplateArgs();
  QualType element = args[0].getAsType();
  if (vectorSpec(args[1].getAsType()) == nullptr)
    return std::unexpected("std::priority_queue over " + args[1].getAsType().getAsString() +
                           " (the model is over std::vector; not translated yet)");
  QualType cmp = args[2].getAsType().getCanonicalType();
  const CXXRecordDecl* rd = cmp->getAsCXXRecordDecl();
  std::string name = rd != nullptr ? rd->getQualifiedNameAsString() : "";
  std::string shown = rd != nullptr ? recordName(*rd) : cmp.getAsString();
  if (name == "std::less" || name == "std::ranges::less") return QueueOrder{element, false};
  if (name == "std::greater" || name == "std::ranges::greater") return QueueOrder{element, true};
  // [alg.sorting]: jämföraren ska vara en strikt svag ordning; <=, >=, == och
  // != är inte det (a <= a är sant), så kön är odefinierad.
  for (const char* bad : {"less_equal", "greater_equal", "equal_to", "not_equal_to"})
    if (name == std::string("std::") + bad || name == std::string("std::ranges::") + bad)
      return std::unexpected("std::priority_queue with the comparator " + shown +
                             ", which is not a strict weak ordering ([alg.sorting])");
  return std::unexpected("std::priority_queue with the comparator " + shown +
                         " (the model knows std::less and std::greater; not translated yet)");
}

Text Translator::priorityQueueStruct(const ClassTemplateSpecializationDecl& spec) {
  auto order = queueOrder(spec);
  if (!order) return fail(order.error());
  TRY(name, cType(spec.getTemplateArgs()[1].getAsType()));
  std::string h = optionalHelper(name);
  if (types_.contains(h + "__best")) return name;
  types_.insert(h + "__best");
  out_.assumptions.insert("std::priority_queue size <= " + std::to_string(options_.vectorBound));
  TRY(et, cType(order->element));
  // Index för ett största element: det första b där inget senare är större.
  TRY(lt, order->greater ? queueOrderLess(order->element, "o->data[i]", "o->data[b]")
                         : queueOrderLess(order->element, "o->data[b]", "o->data[i]"));
  out_.decls.emplace_back(h + "__best", "static unsigned long " + h + "__best(const " + name +
                                            "* o)\n{\n  unsigned long b = 0;\n  for (unsigned long i = 1; i < o->size && i < " +
                                            bound() + "; ++i)\n    if (" + lt + ") b = i;\n  return b;\n}\n");
  return name;
}

Text Translator::priorityQueueCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                       const ClassTemplateSpecializationDecl& spec) {
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  std::string h = optionalHelper(name);
  std::string member = memberName(md);
  const std::string q = "std::priority_queue";
  QualType vt = spec.getTemplateArgs()[0].getAsType();
  if (isThis(object)) return fail(q + " as 'this'");
  TRY(o, objectExpr(object));
  unsigned nargs = c.getNumArgs() - first;
  if (member == "size" && nargs == 0) return o + ".size";
  if (member == "empty" && nargs == 0) return "(" + o + ".size == 0)";
  if (!isPath(object)) return fail(q + "::" + member + " on a temporary");
  if (member == "swap" && nargs == 1) return swapPaths(object, c.getArg(first), q + "::swap");  // SLV-177
  std::string nonEmpty = "__CPROVER_assert(" + o + ".size > 0, " + quoted("precondition of '" + q + "::" + member + "': !empty()") + ")";
  if (member == "top" && nargs == 0) return "(*({ " + nonEmpty + "; &" + o + ".data[" + h + "__best(&" + o + ")]; }))";
  if (member == "pop" && nargs == 0)
    return "({ " + nonEmpty + "; " + o + ".data[" + h + "__best(&" + o + ")] = " + o + ".data[" + o + ".size - 1]; " + o +
           ".size = " + o + ".size - 1; (void)0; })";
  std::string x;
  // SLV-183, [priqueue.members]: push_range(rg) appends rg to the
  // container and restores the heap: in the model (unordered, top is the
  // best element) every element of rg is pushed. rg is a sequence, a
  // std::array or a span, another object.
  if (member == "push_range" && nargs == 1) {
    TRY(ins, rangeInsert(o, spec, q, member, o + ".size", c.getArg(first), nullptr));
    return "((void)" + ins + ")";
  }
  if (member == "push" && nargs == 1) {
    TRY(v, optionalPayload(c.getArg(first), vt));
    x = v;
  } else if (member == "emplace" && nargs == 1 &&
             (ctx_.hasSameType(c.getArg(first)->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType(),
                               vt.getCanonicalType()) ||
              (c.getArg(first)->getType()->isArithmeticType() && vt->isArithmeticType() && !vt->isEnumeralType()))) {
    TRY(v, optionalPayload(c.getArg(first), vt));
    x = v;
  } else if (const auto* pair = tupleSpec(vt); member == "emplace" && nargs == 2 && pair != nullptr &&
                                               pair->getName() == "pair") {
    // emplace(a, b) för ett std::pair: pair(a, b), med konverteringarna (SLV-71).
    std::vector<QualType> el = tupleElements(*pair);
    TRY(ct, cType(vt));
    TRY(a, convertedTo(c.getArg(first), el[0]));
    TRY(b, convertedTo(c.getArg(first + 1), el[1]));
    x = "(" + ct + "){" + a + ", " + b + "}";
  } else {
    return fail(q + "::" + member + " with these arguments (not translated yet)");
  }
  return "(PORK_LIMIT(" + o + ".size < " + bound() + ", " + quoted(vectorGrowMessage(q)) + "), " + o + ".data[" +
         o + ".size] = " + x + ", " + o + ".size = " + o + ".size + 1)";
}

// SLV-168: std::stack and std::queue are their container ([stack.defn],
// [queue.defn]): push is push_back; a stack's top and pop are back and
// pop_back, a queue's front, back and pop are front, back and pop_front.
// top, front, back and pop require !empty() (they call the container's
// back, front, pop_back and pop_front, [sequence.reqmts]).
Text Translator::adaptorCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
  const auto* spec = adaptorSpec(ctx_.getCanonicalTagType(md.getParent()));
  const bool stack = spec->getSpecializedTemplate()->getName() == "stack";
  const std::string q = stack ? "std::stack" : "std::queue";
  const auto* seq = sequenceSpec(spec->getTemplateArgs()[1].getAsType());
  TRY(name, cType(ctx_.getCanonicalTagType(seq)));
  std::string member = memberName(md);
  unsigned nargs = c.getNumArgs() - first;
  if (isThis(object)) return fail(q + " as 'this'");
  TRY(o, objectExpr(object));
  if (member == "size" && nargs == 0) return o + ".size";
  if (member == "empty" && nargs == 0) return "(" + o + ".size == 0)";
  if (!isPath(object)) return fail(q + "::" + member + " on a temporary");
  if (member == "swap" && nargs == 1) return swapPaths(object, c.getArg(first), q + "::swap");  // SLV-177
  std::string nonEmpty =
      "__CPROVER_assert(" + o + ".size > 0, " + quoted("precondition of '" + q + "::" + member + "': !empty()") + ")";
  std::string last = "(" + o + ".size > 0 ? " + o + ".size - 1 : 0ul)";
  if (((stack && member == "top") || (!stack && member == "back")) && nargs == 0)
    return "(*({ " + nonEmpty + "; &" + o + ".data[" + last + "]; }))";
  if (!stack && member == "front" && nargs == 0) return "(*({ " + nonEmpty + "; &" + o + ".data[0]; }))";
  if (member == "pop" && nargs == 0) {
    if (stack) return "({ " + nonEmpty + "; if (" + o + ".size > 0) " + o + ".size = " + o + ".size - 1; })";
    std::string i = "pork_qi" + std::to_string(++loops_);
    return "({ " + nonEmpty + "; if (" + o + ".size > 0) { for (unsigned long " + i + " = 1; " + i + " < " + o +
           ".size && " + i + " < " + bound() + "; ++" + i + ") " + o + ".data[" + i + " - 1] = " + o + ".data[" + i +
           "]; " + o + ".size = " + o + ".size - 1; } })";
  }
  QualType vt = optionalValue(*seq);
  // SLV-183, [stack.mod], [queue.mod]: push_range(rg) is the container's
  // append_range(rg).
  if (member == "push_range" && nargs == 1) {
    TRY(ins, rangeInsert(o, *seq, q, member, o + ".size", c.getArg(first), nullptr));
    return "((void)" + ins + ")";
  }
  if ((member == "push" && nargs == 1) ||
      (member == "emplace" && nargs == 1 &&
       ctx_.hasSameType(c.getArg(first)->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType(),
                        vt.getCanonicalType()))) {
    TRY(x, optionalPayload(c.getArg(first), vt));
    std::string r = "(PORK_LIMIT(" + o + ".size < " + bound() + ", " + quoted(vectorGrowMessage(q)) + "), " + o +
                    ".data[" + o + ".size] = " + x + ", " + o + ".size = " + o + ".size + 1)";
    return member == "emplace" ? "(" + r + ", " + o + ".data[" + o + ".size - 1])" : r;
  }
  return fail(q + "::" + member + " (not translated yet)");
}

// SLV-147, [inplace.vector.modifiers], [inplace.vector.capacity]: past its
// capacity N, push_back, emplace_back, insert, resize and assign throw
// std::bad_alloc (reserve too, a static member: see the call), and unchecked_push_back and unchecked_emplace_back
// have the precondition size() < N. The common forms are checked here with
// that text, and the path ends there (the model would write past data[N]);
// every other way the model grows writes past data[N], which the prover
// reports too.
Text Translator::inplaceCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                             const ClassTemplateSpecializationDecl& spec, std::uint64_t cap) {
  const std::string q = "std::inplace_vector";
  const std::string member = memberName(md);
  const std::string n = std::to_string(cap) + "ul";
  const unsigned nargs = c.getNumArgs() - first;
  // try_push_back and try_emplace_back add the element when there is room,
  // and are true then ([inplace.vector.modifiers]); their result is only
  // tested (STN-240), so it is that truth value, an int.
  if (member == "try_push_back" || member == "try_emplace_back") {
    if (!isPath(object)) return fail(q + "::" + member + " on a temporary");
    // The arguments are evaluated also when the vector is full; the model
    // adds (and evaluates them) only when there is room. So they are
    // variables, members or literals, which evaluate to nothing more.
    for (unsigned k = first; k < c.getNumArgs(); ++k) {
      const Expr* a = c.getArg(k)->IgnoreImplicit()->IgnoreParenImpCasts();
      if (!isPath(a) && !isa<IntegerLiteral, FloatingLiteral, CharacterLiteral, CXXBoolLiteralExpr>(a))
        return fail(q + "::" + member + " with an argument that is computed (not translated yet)");
    }
    TRY(o, objectExpr(object));
    const std::string as = member.substr(std::string("try_").size());
    TRY(r, vectorCall(c, md, object, first, spec, &as));
    return "(" + o + ".size < " + n + " ? ((void)(" + r + "), 1) : 0)";
  }
  if (member.starts_with("try_")) return fail(q + "::" + member + " (not translated yet)");
  if (member == "operator=" && nargs == 1 &&
      !ctx_.hasSameType(c.getArg(first)->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType(),
                        ctx_.getCanonicalTagType(&spec)))
    return fail(q + "::operator= from another type (not translated yet)");
  const bool unchecked = member.starts_with("unchecked_");
  const std::string as = unchecked ? member.substr(std::string("unchecked_").size()) : member;
  std::string guard;
  if (isPath(object) && (as == "push_back" || as == "emplace_back")) {
    TRY(o, objectExpr(object));
    std::string why = unchecked ? "precondition of '" + q + "::" + member + "': size() < capacity()"
                                : q + "::" + member + " throws std::bad_alloc: size() == capacity()";
    guard = "__CPROVER_assert(" + o + ".size < " + n + ", " + quoted(why) + "), __CPROVER_assume(" + o + ".size < " + n + ")";
  } else if (isPath(object) && nargs >= 1 && (as == "resize" || as == "assign") &&
             c.getArg(first)->getType()->isIntegerType() && !c.getArg(first)->HasSideEffects(ctx_)) {
    TRY(k, expr(c.getArg(first)));
    guard = "__CPROVER_assert((unsigned long)(" + k + ") <= " + n + ", " +
            quoted(q + "::" + member + " throws std::bad_alloc: n > capacity()") + "), __CPROVER_assume((unsigned long)(" +
            k + ") <= " + n + ")";
  }
  TRY(r, vectorCall(c, md, object, first, spec, &as));
  if (guard.empty()) return r;
  if (as == "emplace_back") return "(*(" + guard + ", &" + r + "))";  // the new element, an lvalue
  return "(" + guard + ", " + r + ")";
}

// SLV-192: only an append inside a loop body, not an unrelated loop
// elsewhere in the function or the initializer of a for statement.
static bool inLoopBody(const CallExpr& call, ASTContext& ctx) {
  const Stmt* child = &call;
  while (child) {
    auto parents = ctx.getParents(*child);
    if (parents.size() != 1) return false;
    // A local initializer reaches the body through VarDecl and
    // DeclStmt. Keep the statement so a for initializer stays outside.
    if (const auto* var = parents[0].get<VarDecl>()) {
      auto declarations = ctx.getParents(*var);
      if (declarations.size() != 1) return false;
      child = declarations[0].get<DeclStmt>();
      continue;
    }
    const auto* parent = parents[0].get<Stmt>();
    if (!parent || isa<LambdaExpr>(parent)) return false;
    if (const auto* loop = dyn_cast<ForStmt>(parent); loop && loop->getBody() == child) return true;
    if (const auto* loop = dyn_cast<CXXForRangeStmt>(parent); loop && loop->getBody() == child) return true;
    if (const auto* loop = dyn_cast<WhileStmt>(parent); loop && loop->getBody() == child) return true;
    if (const auto* loop = dyn_cast<DoStmt>(parent); loop && loop->getBody() == child) return true;
    child = parent;
  }
  return false;
}

// SLV-259: the model's call, after the counting of its heap in a heap
// query, which reads the size before the call changes it.
Text Translator::vectorCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                            const ClassTemplateSpecializationDecl& spec, const std::string* as) {
  TRY(r, vectorCallModel(c, md, object, first, spec, as));
  const std::string member = as != nullptr ? *as : memberName(md);
  TRY(counted, heapVectorCall(c, member, object, first, spec));
  if (counted.empty()) return r;
  if (member == "emplace_back") return "(*(" + counted + ", &" + r + "))";  // the new element, an lvalue
  return "(" + counted + ", " + r + ")";
}

Text Translator::vectorCallModel(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                                 const ClassTemplateSpecializationDecl& spec, const std::string* as) {
  if (as == nullptr)
    if (auto cap = inplaceCapacity(spec)) return inplaceCall(c, md, object, first, spec, *cap);
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  std::string h = optionalHelper(name);
  std::string member = as != nullptr ? *as : memberName(md);
  const std::string seq = sequenceName(spec);
  if (isThis(object)) return fail(seq + " as 'this'");
  TRY(o, objectExpr(object));
  bool path = isPath(object);
  unsigned nargs = c.getNumArgs() - first;
  if ((member == "push_back" || member == "emplace_back") && inLoopBody(c, ctx_))
    noteModelCost(c.getExprLoc(), seq + "::" + member + " in a loop");
  // SLV-74: a std::vector over an owner: element access, size, and adding
  // a moved element by the owner's move constructor; nothing else yet.
  if (vectorOwner(optionalValue(spec))) {
    if ((member == "push_back" || member == "emplace_back") && nargs == 1 && path) {
      TRY(x, ownerMovedIn(c.getArg(first), optionalValue(spec), seq));
      std::string add = "PORK_LIMIT(" + o + ".size < " + bound() + ", " + quoted(vectorGrowMessage(seq)) + "), " + o +
                        ".data[" + o + ".size] = " + x + ", " + o + ".size = " + o + ".size + 1";
      // emplace_back returns the new element ([sequence.reqmts]).
      if (member == "emplace_back") return "(*(" + add + ", &" + o + ".data[" + o + ".size - 1]))";
      return "(" + add + ")";
    }
    if (member != "size" && member != "empty" && member != "front" && member != "back" && member != "operator[]" &&
        member != "at")
      return fail(seq + "::" + member + " over an owner class (not translated yet)");
  }
  if (member == "size" && nargs == 0) return o + ".size";
  if (member == "empty" && nargs == 0) return "(" + o + ".size == 0)";
  if ((member == "front" || member == "back") && nargs == 0) return vectorElement(seq, member, o, path, "", h);
  if ((member == "operator[]" || member == "at") && nargs == 1) {
    TRY(i, expr(c.getArg(first)));
    // A direct byte load can be overapproximated by a fresh value. Keep
    // the index expression and the vector precondition. Do not abstract
    // lvalues, reference bindings, writes or a side-effecting subscript.
    if (options_.sliceInduction && path && seq == "std::vector" && member == "operator[]" &&
        ctx_.hasSameUnqualifiedType(optionalValue(spec), ctx_.UnsignedCharTy) &&
        isa<DeclRefExpr, MemberExpr, BinaryOperator>(c.getArg(first)->IgnoreParenImpCasts()) &&
        ctx_.hasSameUnqualifiedType(c.getArg(first)->IgnoreParenImpCasts()->getType(), ctx_.getSizeType()) &&
        !c.getArg(first)->HasSideEffects(ctx_) && !object->HasSideEffects(ctx_)) {
      const auto* p = modelBParam(object->IgnoreParenImpCasts());
      auto parents = ctx_.getParents(c);
      const auto* conv = parents.size() == 1 ? parents[0].get<ImplicitCastExpr>() : nullptr;
      if (p && p->getType().getNonReferenceType().isConstQualified() &&
          conv && conv->getCastKind() == CK_LValueToRValue) {
        const auto macro = "PORK_BYTE_" + out_.name;
        out_.decls.emplace_back(macro, "#ifdef PORK_SLICE_" + out_.name + "\n#define " + macro +
            "(v) " + nondet("unsigned char") + "\n#else\n#define " + macro + "(v) (v)\n#endif\n");
        out_.sliceB = true;
        return "(" + check("(" + i + ") < " + o + ".size", vectorMessage(seq, member), "") +
               ", " + macro + "(" + o + ".data[(" + i + ")]))";
      }
    }
    return vectorElement(seq, member, o, path, "(" + i + ")", h);
  }
  if (!path) return fail(seq + "::" + member + " on a temporary");
  // SLV-177 exchanges values, not the storage behind a saved iterator.
  if (member == "swap" && library::vectorSwapWithLoan(c)) return fail("vector swap with a saved element");
  if (member == "swap" && nargs == 1) return swapPaths(object, c.getArg(first), seq + "::swap");
  // SLV-159: push_back(std::async(...)) or emplace_back(f, args...) on a
  // vector of tasks: the task runs here, and the element is its result.
  if (auto it = vectorTasks_.find(&c); it != vectorTasks_.end()) {
    TRY(x, taskElement(it->second));
    return "(PORK_LIMIT(" + o + ".size < " + bound() + ", " + quoted(vectorGrowMessage(seq)) + "), " + o +
           ".data[" + o + ".size] = " + x + ", " + o + ".size = " + o + ".size + 1)";
  }
  if (member == "push_back" && nargs == 1) {
    TRY(x, optionalPayload(c.getArg(first), optionalValue(spec)));
    return "(PORK_LIMIT(" + o + ".size < " + bound() + ", " + quoted(vectorGrowMessage(seq)) + "), " + o +
           ".data[" + o + ".size] = " + x + ", " + o + ".size = " + o + ".size + 1)";
  }
  // std::deque::push_front(x) and emplace_front(x) (one argument of
  // the element type): the elements move one place towards the end, then
  // x is the first; pop_front() requires !empty() and moves them back.
  const bool list = listSpec(ctx_.getCanonicalTagType(&spec)) != nullptr;
  if (list && (member == "operator[]" || member == "at" || member == "data" || member == "reserve" ||
               member == "capacity"))
    return fail(seq + "::" + member + " is not supported");
  if (list && (member == "push_front" || member == "emplace_front" || member == "pop_front"))
    if (auto why = listMoves(object, &c, seq, member)) return fail(*why);
  if (list && (member == "sort" || member == "reverse" || member == "remove" || member == "unique" ||
               member == "splice" || member == "merge"))
    return listOperation(c, object, first, spec, o, seq, member);
  if (dequeSpec(ctx_.getCanonicalTagType(&spec)) != nullptr || list) {
    std::string k = std::to_string(++loops_);
    std::string i = "pork_di" + k, x = "pork_dx" + k;
    if ((member == "push_front" || member == "emplace_front") && nargs == 1) {
      // A reference or pointer to an element stays valid across push_front
      // ([deque.modifiers]/1) and Stone allows it, but the model moves the
      // elements: it would see the new first element in its place.
      if (elementHeld(object))
        return fail(seq + "::" + member + " while a reference or pointer to an element is held (not translated yet)");
      TRY(ct, cType(optionalValue(spec)));
      TRY(v, optionalPayload(c.getArg(first), optionalValue(spec)));
      // The value first: x may be an element of the deque ([sequence.reqmts]).
      return "({ " + ct + " " + x + " = " + v + "; PORK_LIMIT(" + o + ".size < " + bound() + ", " +
             quoted(vectorGrowMessage(seq)) + "); if (" + o + ".size < " + bound() + ") { for (unsigned long " + i +
             " = " + bound() + " - 1; " + i + " > 0; --" + i + ") if (" + i + " <= " + o + ".size) " + o + ".data[" +
             i + "] = " + o + ".data[" + i + " - 1]; " + o + ".data[0] = " + x + "; " + o + ".size = " + o + ".size + 1; } })";
    }
    if (member == "pop_front" && nargs == 0)
      return "({ __CPROVER_assert(" + o + ".size > 0, " +
             quoted("precondition of '" + seq + "::pop_front': !empty()") + "); if (" + o +
             ".size > 0) { for (unsigned long " + i + " = 1; " + i + " < " + o + ".size; ++" + i + ") " + o +
             ".data[" + i + " - 1] = " + o + ".data[" + i + "]; " + o + ".size = " + o + ".size - 1; } })";
  }
  if (member == "assign" && nargs == 1 && path && initListSpec(c.getArg(first)->getType())) {
    TRY(ins, rangeInsert(o, spec, seq, "assign_range", "0ul", c.getArg(first), nullptr));
    return "((void)" + ins + ")";
  }
  if (member == "assign" && nargs == 2 && c.getArg(first)->getType()->isIntegerType()) {
    if (auto big = tooLarge(seq, c.getArg(first))) return fail(*big);
    TRY(n, expr(c.getArg(first)));
    TRY(x, optionalPayload(c.getArg(first + 1), optionalValue(spec)));
    std::string count = "(unsigned long)(" + n + ")";
    return "(PORK_LIMIT(" + count + " <= " + bound() + ", " + quoted(vectorGrowMessage(seq)) + "), " + h +
           "__assign(&" + o + ", " + count + ", " + x + "))";
  }
  // assign(first, last) is clear() then insert(begin(), first,
  // last) ([sequence.reqmts]); the range is not one of o (Stone, and
  // rangeInsert declines a range of o).
  if (member == "assign" && nargs == 2 && !c.getArg(first)->getType()->isIntegerType() && path) {
    TRY(ins, rangeInsert(o, spec, seq, member, "0ul", c.getArg(first), c.getArg(first + 1)));
    return "(" + o + ".size = 0, (void)" + ins + ")";
  }
  // SLV-183, [sequence.reqmts]: append_range(rg) inserts rg at end(),
  // prepend_range(rg) at begin(), assign_range(rg) replaces the elements.
  if ((member == "append_range" || member == "prepend_range" || member == "assign_range") && nargs == 1) {
    if (member == "prepend_range" && seq == "std::vector") return fail(seq + "::prepend_range does not exist");
    TRY(ins, rangeInsert(o, spec, seq, member, member == "append_range" ? o + ".size" : "0ul", c.getArg(first),
                         nullptr));
    return "((void)" + ins + ")";
  }
  // resize(n) och resize(n, x).
  if (member == "resize" && (nargs == 1 || nargs == 2)) {
    if (auto big = tooLarge(seq, c.getArg(first))) return fail(*big);
    TRY(n, expr(c.getArg(first)));
    std::string x;
    if (nargs == 2) {
      TRY(v, optionalPayload(c.getArg(first + 1), optionalValue(spec)));
      x = v;
    } else {
      TRY(v, valueInit(optionalValue(spec)));
      x = v;
    }
    std::string count = "(unsigned long)(" + n + ")";
    return "(PORK_LIMIT(" + count + " <= " + bound() + ", " + quoted(vectorGrowMessage(seq)) + "), " + h +
           "__resize(&" + o + ", " + count + ", " + x + "))";
  }
  // emplace_back: elementet byggs ur argumenten. Inga argument (värde-
  // initierat), ett av elementets egen typ, ett aritmetiskt argument till ett
  // aritmetiskt element (konverteringen sker inne i std, kontrolleras som
  // SLV-71), eller en strängliteral till ett std::string-element; annat avböjs.
  // Resultatet är referensen till det nya elementet.
  if (member == "emplace_back" && nargs <= 1) {
    QualType vt = optionalValue(spec);
    std::string x;
    if (nargs == 0) {
      TRY(v, valueInit(vt));
      x = v;
    } else {
      const Expr* arg = c.getArg(first);
      const auto* lit = dyn_cast<StringLiteral>(arg->IgnoreParenImpCasts());
      const ClassTemplateSpecializationDecl* str = stringSpec(vt);
      if (lit != nullptr && lit->isOrdinary() && str != nullptr) {
        TRY(v, stringLiteral(*str, *lit));
        x = v;
      } else if (QualType at = arg->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
                 ctx_.hasSameType(at, vt.getCanonicalType()) ||
                 (at->isArithmeticType() && vt->isArithmeticType() && !vt->isEnumeralType())) {
        TRY(v, optionalPayload(arg, vt));
        x = v;
      } else {
        return fail(seq + "::emplace_back with an argument of type " + arg->getType().getAsString());
      }
    }
    return "(*(PORK_LIMIT(" + o + ".size < " + bound() + ", " + quoted(vectorGrowMessage(seq)) + "), " + o +
           ".data[" + o + ".size] = " + x + ", " + o + ".size = " + o + ".size + 1, &" + o + ".data[" + o +
           ".size - 1]))";
  }
  // reserve(n) ändrar varken storlek eller element; bara n utvärderas.
  // (length_error för n > max_size() modelleras inte, som bad_alloc.)
  // SLV-179: on a vector whose capacity is followed (a variable of its
  // own, `<name>__cap`), reserve(n) reallocates exactly when n is greater
  // than the capacity, which is then at least n ([vector.capacity]).
  const VarDecl* followed = inplaceCapacity(spec) ? nullptr : capacityFloorOf(object);
  const std::string cap = followed != nullptr ? varName(*followed) + "__cap" : std::string();
  if (member == "reserve" && nargs == 1) {
    TRY(n, expr(c.getArg(first)));
    if (followed == nullptr) return discarded(c.getArg(first), n);
    std::string r = "pork_rv" + std::to_string(++loops_);
    return "({ unsigned long " + r + " = (unsigned long)(" + n + "); if (" + r + " > " + cap + ") { " + cap + " = " +
           nondet("unsigned long") + "; __CPROVER_assume(" + cap + " >= " + r + " && " + cap + " >= " + o +
           ".size); } (void)0; })";
  }
  // SLV-179: capacity() of a followed vector is its variable; of another
  // any value at least size(). max_size() is any value at least size(),
  // the same for every call of a type; shrink_to_fit() is a non-binding
  // request that keeps the elements ([vector.capacity], [deque.capacity]).
  const bool vector = seq == "std::vector" && !inplaceCapacity(spec);
  if (member == "capacity" && vector && followed != nullptr) {
    if (nargs != 0) return fail(seq + "::" + member + " with arguments");
    return "(" + cap + ")";
  }
  if ((member == "capacity" && vector) || member == "max_size") {
    if (nargs != 0) return fail(seq + "::" + member + " with arguments");
    std::string k = "pork_cp" + std::to_string(++loops_);
    std::string least = "(" + k + " >= " + o + ".size)";
    return "({ unsigned long " + k + " = " + nondet("unsigned long") + "; __CPROVER_assume" + least + "; " + k + "; })";
  }
  if (member == "shrink_to_fit" && nargs == 0 && !list) {
    if (followed == nullptr) return std::string("((void)0)");
    return "({ " + cap + " = " + nondet("unsigned long") + "; __CPROVER_assume(" + cap + " >= " + o + ".size); (void)0; })";
  }
  if (member == "pop_back" && nargs == 0)
    return "(__CPROVER_assert(" + o + ".size > 0, " + quoted("precondition of '" + seq + "::pop_back': !empty()") + "), " +
           o + ".size = " + o + ".size - 1)";
  if (member == "clear" && nargs == 0) return "(" + o + ".size = 0)";
  if (member == "operator=" && nargs == 1 && sequenceSpec(c.getArg(first)->getType())) {
    TRY(x, expr(c.getArg(first)));
    return "(" + o + " = " + x + ")";
  }
  return fail(seq + "::" + member + " is not supported");
}

// SLV-179: is vd a std::vector whose capacity is followed (a local, not a
// reference, or a parameter)? Every use is the object of a member call
// whose change of the capacity the model knows (reads, access, iterators,
// push_back, emplace_back, pop_back, clear, resize, reserve,
// shrink_to_fit), the object of operator[], or a read as a const value (a
// copy, a const reference parameter), outside any lambda. Anything else
// (insert, erase, assign, swap, operator=, a move, a non-const reference,
// std::swap) leaves capacity() only at least size() at each call.
bool Translator::capacityFloor(const VarDecl& vd) {
  if (auto it = capacityFloors_.find(&vd); it != capacityFloors_.end()) return it->second;
  bool& ok = capacityFloors_[&vd];
  ok = false;
  const auto* spec = sequenceSpec(vd.getType());
  if (spec == nullptr || sequenceName(*spec) != "std::vector" || inplaceCapacity(*spec)) return false;
  if (!vd.hasLocalStorage() || (!isa<ParmVarDecl>(vd) && vd.getType()->isReferenceType()) || fd_.getBody() == nullptr ||
      tasks_.contains(&vd) || taskVectors_.contains(&vd) || taskVectorSpec(vd.getType()) != nullptr)
    return false;
  bool good = true, any = false;
  auto constRead = [&](const Stmt* use) {
    // a copy of vd, or vd bound to a const reference or a by-value parameter
    const Stmt* at = use;
    for (;;) {
      auto ps = ctx_.getParents(*at);
      if (ps.size() != 1) return false;
      const Stmt* p = ps[0].get<Stmt>();
      if (p == nullptr) {
        const auto* v = ps[0].get<VarDecl>();  // `auto w = v;`, `const auto& r = v;`
        if (v == nullptr) return false;
        QualType t = v->getType();
        return !t->isReferenceType() || t.getNonReferenceType().isConstQualified();
      }
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(p); ic != nullptr && ic->getCastKind() == CK_NoOp &&
                                                          ic->getType().isConstQualified()) {
        at = p;
        continue;
      }
      if (isa<ParenExpr>(p)) {
        at = p;
        continue;
      }
      if (const auto* ce = dyn_cast<CXXConstructExpr>(p))
        return ce->getConstructor() != nullptr && ce->getConstructor()->isCopyConstructor();
      if (const auto* call = dyn_cast<CallExpr>(p)) {
        const FunctionDecl* f = call->getDirectCallee();
        if (f == nullptr) return false;
        unsigned shift = isa<CXXOperatorCallExpr>(call) && isa<CXXMethodDecl>(f) ? 1 : 0;
        for (unsigned i = 0; i < call->getNumArgs(); ++i)
          if (call->getArg(i) == at) {
            if (i < shift || i - shift >= f->getNumParams()) return false;
            QualType pt = f->getParamDecl(i - shift)->getType();
            return !pt->isReferenceType() || pt.getNonReferenceType().isConstQualified();
          }
        return false;
      }
      return false;
    }
  };
  std::function<void(const Stmt*, bool)> scan = [&](const Stmt* s, bool inLambda) {
    if (s == nullptr || !good) return;
    if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && dr->getDecl() == &vd) {
      any = true;
      if (inLambda) {
        good = false;
        return;
      }
      const Stmt* child = nullptr;
      const Stmt* p = streamUseParent(dr, &child);
      if (const auto* mc = dyn_cast_or_null<CXXMemberCallExpr>(p); mc != nullptr && mc->getMethodDecl() != nullptr) {
        static const std::set<std::string> known{"size",    "empty",     "capacity", "max_size",      "reserve",
                                                 "shrink_to_fit", "push_back", "emplace_back", "pop_back", "clear",
                                                 "resize",  "at",        "front",    "back",          "data",
                                                 "begin",   "end",       "cbegin",   "cend",          "rbegin",
                                                 "rend",    "crbegin",   "crend",    "get_allocator"};
        if (!known.contains(mc->getMethodDecl()->getNameAsString())) good = false;
        return;
      }
      if (const auto* oc = dyn_cast_or_null<CXXOperatorCallExpr>(p);
          oc != nullptr && oc->getOperator() == OO_Subscript && oc->getNumArgs() == 2 &&
          oc->getArg(0)->IgnoreParenImpCasts() == dr)
        return;
      if (!constRead(dr)) good = false;
      return;
    }
    bool lambda = isa<LambdaExpr>(s);
    for (const Stmt* c : s->children()) scan(c, inLambda || lambda);
  };
  scan(fd_.getBody(), false);
  ok = good && any;
  return ok;
}

// The vector whose least capacity a member call on object reads or sets.
const VarDecl* Translator::capacityFloorOf(const Expr* object) {
  const auto* dr = dyn_cast<DeclRefExpr>(object->IgnoreParenImpCasts());
  if (dr == nullptr) return nullptr;
  const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
  if (vd == nullptr || !capacityFloor(*vd)) return nullptr;
  return vd;
}

// --- std::variant<A, B, ...> -------------------------------------------------
Text Translator::variantStruct(const ClassTemplateSpecializationDecl& spec) {
  std::string name = "struct x_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  std::string members;
  std::vector<QualType> alts = variantAlternatives(spec);
  for (std::size_t k = 0; k < alts.size(); ++k) {
    TRY(at, cType(alts[k]));
    members += "    " + at + " a" + std::to_string(k) + ";\n";
  }
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n  unsigned long index;\n  union {\n" + members + "  } u;\n};\n");
  return name;
}

// Alternativets nummer, eller fel om typen inte finns exakt en gång.
std::expected<std::size_t, std::string> Translator::altIndex(const ClassTemplateSpecializationDecl& spec, QualType t) {
  std::vector<QualType> alts = variantAlternatives(spec);
  std::optional<std::size_t> found;
  for (std::size_t k = 0; k < alts.size(); ++k)
    if (ctx_.hasSameUnqualifiedType(alts[k], t.getNonReferenceType())) {
      if (found) return fail("std::variant with " + t.getAsString() + " more than once");
      found = k;
    }
  if (!found) return fail(t.getAsString() + " as an alternative of " + recordName(spec));
  return *found;
}

Text Translator::variantOf(const ClassTemplateSpecializationDecl& spec, std::size_t k, const std::string& value) {
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  return "(" + name + "){" + std::to_string(k) + "ul, {.a" + std::to_string(k) + " = " + value + "}}";
}

// Standardvärdet: första alternativet, värdeinitierat.
Text Translator::variantDefault(const ClassTemplateSpecializationDecl& spec) {
  QualType a0 = variantAlternatives(spec).front();
  std::string v;
  if (const CXXRecordDecl* rd = a0->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition() &&
                                                           pork::library::projectDeclaration(*rd)) {
    TRY(x, defaultValue(*rd->getDefinition()));
    v = x;
  } else {
    TRY(x, zero(a0));
    v = x;
  }
  return variantOf(spec, 0, v);
}

// Alternativ k i v (en väg): ett lvalue med kontroll att k är aktivt.
// [variant.get]: std::get throws std::bad_variant_access when v holds
// another alternative, which an enclosing handler may catch (SLV-43).
std::string Translator::variantAlt(const std::string& v, std::size_t k, const std::string& what) {
  return "(*(" + check(v + ".index == " + std::to_string(k) + "ul", what + " throws std::bad_variant_access: !holds_alternative",
                       "std::bad_variant_access") +
         ", &" + v + ".u.a" + std::to_string(k) + "))";
}

// [variant.get]: std::get_if<T>(&v) and std::get_if<I>(&v) are null
// exactly when v does not hold that alternative, so as a test (against
// nullptr, or as a bool) they are holds_alternative. The pointer itself
// is not translated.
std::optional<Text> Translator::getIfTest(const Expr* e) {
  const auto* c = dyn_cast<CallExpr>(e->IgnoreParenImpCasts());
  const FunctionDecl* callee = c != nullptr ? c->getDirectCallee() : nullptr;
  if (callee == nullptr || c->getNumArgs() != 1 || callee->getQualifiedNameAsString() != "std::get_if")
    return std::nullopt;
  const auto* addr = dyn_cast<UnaryOperator>(c->getArg(0)->IgnoreParenImpCasts());
  if (addr == nullptr || addr->getOpcode() != UO_AddrOf) return std::nullopt;
  const Expr* object = addr->getSubExpr();
  const auto* spec = variantSpec(object->getType());
  const TemplateArgumentList* targs = callee->getTemplateSpecializationArgs();
  if (spec == nullptr || targs == nullptr || targs->size() < 1) return std::nullopt;
  std::size_t k = 0;
  if (targs->get(0).getKind() == TemplateArgument::Type) {
    auto at = altIndex(*spec, targs->get(0).getAsType());
    if (!at) return Text(std::unexpected(at.error()));
    k = *at;
  } else if (targs->get(0).getKind() == TemplateArgument::Integral) {
    k = targs->get(0).getAsIntegral().getZExtValue();
    if (k >= variantAlternatives(*spec).size()) return std::nullopt;
  } else {
    return std::nullopt;
  }
  TRY(v, expr(object));
  return Text("(" + v + ".index == " + std::to_string(k) + "ul)");
}

// Fria funktioner för std::variant: holds_alternative, get, visit.
std::optional<Text> Translator::variantFunction(const CallExpr& c, const FunctionDecl& callee) {
  std::string name = callee.getQualifiedNameAsString();
  if (name == "std::visit") return visit(c);
  if (name != "std::holds_alternative" && name != "std::get") return std::nullopt;
  if (c.getNumArgs() != 1) return std::nullopt;
  const Expr* object = c.getArg(0);
  const auto* spec = variantSpec(object->getType());
  if (spec == nullptr) return std::nullopt;
  QualType alt;
  if (name == "std::holds_alternative") {
    const TemplateArgumentList* targs = callee.getTemplateSpecializationArgs();
    if (targs == nullptr || targs->size() < 1 || targs->get(0).getKind() != TemplateArgument::Type)
      return fail("std::holds_alternative without a type");
    alt = targs->get(0).getAsType();
  } else {
    alt = callee.getReturnType().getNonReferenceType();
  }
  auto k = altIndex(*spec, alt);
  if (!k) return std::unexpected(k.error());
  TRY(v, expr(object));
  if (name == "std::holds_alternative") return Text("(" + v + ".index == " + std::to_string(*k) + "ul)");
  if (!isPath(object)) return fail("std::get on a temporary");
  return Text(variantAlt(v, *k, "std::get"));
}

Text Translator::variantCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                 const ClassTemplateSpecializationDecl& spec) {
  std::string member = memberName(md);
  if (isThis(object)) return fail("std::variant as 'this'");
  TRY(o, objectExpr(object));
  unsigned nargs = c.getNumArgs() - first;
  if (member == "index" && nargs == 0) return o + ".index";
  if (member == "operator=" && nargs == 1 && isPath(object)) {
    const Expr* arg = c.getArg(first);
    TRY(x, expr(arg));
    if (variantSpec(arg->getType())) return "(" + o + " = " + x + ")";
    auto k = altIndex(spec, arg->getType());
    if (!k) return std::unexpected(k.error());
    TRY(v, variantOf(spec, *k, x));
    return "(" + o + " = " + v + ")";
  }
  // [variant.mod]: emplace<T>(x) and emplace<I>(x) destroy the value and
  // make x alternative T (or I); the result is the new value, an lvalue.
  // Only an argument of the alternative's own type.
  if (member == "emplace" && nargs == 1 && isPath(object, true)) {
    const TemplateArgumentList* targs = md.getTemplateSpecializationArgs();
    std::vector<QualType> alts = variantAlternatives(spec);
    std::optional<std::size_t> k;
    if (targs != nullptr && targs->size() >= 1 && targs->get(0).getKind() == TemplateArgument::Type) {
      auto at = altIndex(spec, targs->get(0).getAsType());
      if (!at) return std::unexpected(at.error());
      k = *at;
    } else if (targs != nullptr && targs->size() >= 1 && targs->get(0).getKind() == TemplateArgument::Integral &&
               targs->get(0).getAsIntegral().getZExtValue() < alts.size()) {
      k = targs->get(0).getAsIntegral().getZExtValue();
    }
    const Expr* arg = c.getArg(first);
    if (!k || !ctx_.hasSameUnqualifiedType(alts[*k], arg->getType().getNonReferenceType()))
      return fail("std::variant::emplace with these arguments (not translated yet)");
    TRY(x, expr(arg));
    TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
    TRY(v, variantOf(spec, *k, x));
    // The object once, before the write (as std::optional::emplace).
    std::string t = "pork_em" + std::to_string(++loops_);
    return "(*({ " + name + " *" + t + " = &(" + o + "); *" + t + " = " + v + "; &" + t + "->u.a" +
           std::to_string(*k) + "; }))";
  }
  // [variant.status]: valueless_by_exception() is true only after a
  // construction of an alternative threw while v was changed. Making a
  // scalar cannot throw, so with scalar alternatives it is false. A trivially
  // copyable class is not enough: another constructor of it may throw in
  // emplace ([variant.mod]).
  if (member == "valueless_by_exception" && nargs == 0) {
    for (QualType a : variantAlternatives(spec))
      if (!a->isScalarType())
        return fail("std::variant::valueless_by_exception with an alternative that is not a scalar");
    return "((void)(" + o + "), 0)";
  }
  // [variant.swap]: v.swap(w) exchanges the two, as std::swap(v, w).
  if (member == "swap" && nargs == 1) return swapPaths(object, c.getArg(first), "std::variant::swap");
  return fail("std::variant::" + member + " is not supported");
}

// o == x, o != x, o == p för std::optional (fria operatorer i <optional>).
std::optional<Text> Translator::optionalCompare(const CallExpr& c, const FunctionDecl& callee) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
  OverloadedOperatorKind op = oc->getOperator();
  if (op != OO_EqualEqual && op != OO_ExclaimEqual) return std::nullopt;
  const Expr* a = c.getArg(0);
  const Expr* b = c.getArg(1);
  bool ao = optionalSpec(a->getType()) != nullptr, bo = optionalSpec(b->getType()) != nullptr;
  if (!ao && !bo) return std::nullopt;
  if (isNullopt(a->getType()) || isNullopt(b->getType())) {
    const Expr* o = ao ? a : b;
    TRY(x, expr(o));
    return Text(op == OO_EqualEqual ? "(!" + x + ".has)" : x + ".has");
  }
  TRY(x, expr(a));
  TRY(y, expr(b));
  (void)callee;
  QualType tl = (ao ? optionalValue(*optionalSpec(a->getType())) : a->getType().getNonReferenceType())
                    .getCanonicalType()
                    .getUnqualifiedType();
  QualType tr = (bo ? optionalValue(*optionalSpec(b->getType())) : b->getType().getNonReferenceType())
                    .getCanonicalType()
                    .getUnqualifiedType();
  // [optional.comp.with.t], [optional.relops]: the values compare with
  // `*x == *y` or `*x == v`. For a class that is the program's operator==
  // of two such values (SLV-139, as for a container's key): the values in
  // locals, since the call takes lvalues. Other classes are not translated.
  if (tl->getAsCXXRecordDecl() != nullptr || tr->getAsCXXRecordDecl() != nullptr) {
    if (!ctx_.hasSameType(tl, tr) || (stringSpec(tl) == nullptr && keyEqualOperator(tl) == nullptr))
      return fail("std::optional comparison of structs");
    TRY(lt, cType(a->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType()));
    TRY(rt, cType(b->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType()));
    std::string n = std::to_string(++loops_);
    std::string l = "pork_ol" + n, r = "pork_or" + n;
    std::string lv = ao ? l + ".v" : l, rv = bo ? r + ".v" : r;
    TRY(same, keyEq(tl, lv, rv));
    std::string has = ao && bo ? "(" + l + ".has == " + r + ".has && (!" + l + ".has || " + same + "))"
                      : ao     ? "(" + l + ".has && " + same + ")"
                               : "(" + r + ".has && " + same + ")";
    std::string eq = "({ " + lt + " " + l + " = " + x + "; " + rt + " " + r + " = " + y + "; " + has + "; })";
    return Text(op == OO_EqualEqual ? eq : "(!" + eq + ")");
  }
  std::string eq;
  if (ao && bo) {
    eq = "(" + x + ".has == " + y + ".has && (!" + x + ".has || " + x + ".v == " + y + ".v))";
  } else if (ao) {
    eq = "(" + x + ".has && " + x + ".v == " + y + ")";
  } else {
    eq = "(" + y + ".has && " + y + ".v == " + x + ")";
  }
  return Text(op == OO_EqualEqual ? eq : "(!" + eq + ")");
}

// [optional.relops], [optional.nullops], [optional.comp.with.t]: <, >, <=
// and >= of a std::optional with another, with std::nullopt or with a
// value; an empty optional is less than any value. [variant.relops]: the
// six comparisons of two std::variant of the same type: by index, then by
// the held alternatives. Scalar values and alternatives only.
std::optional<Text> Translator::vocabularyOrder(const CallExpr& c) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
  return vocabularyOrder(oc->getOperator(), c.getArg(0), c.getArg(1));
}

// `o > std::nullopt` and the like, rewritten from operator<=>.
std::optional<Text> Translator::vocabularyOrder(const CXXRewrittenBinaryOperator& rw) {
  OverloadedOperatorKind op = BinaryOperator::getOverloadedOperator(rw.getOpcode());
  return vocabularyOrder(op, rw.getLHS(), rw.getRHS());
}

std::optional<Text> Translator::vocabularyOrder(OverloadedOperatorKind op, const Expr* a, const Expr* b) {
  const char* sym = op == OO_Less ? "<" : op == OO_Greater ? ">" : op == OO_LessEqual ? "<=" :
                    op == OO_GreaterEqual ? ">=" : op == OO_EqualEqual ? "==" : op == OO_ExclaimEqual ? "!=" : nullptr;
  if (sym == nullptr) return std::nullopt;
  const std::string k = std::to_string(++loops_);
  const std::string l = "pork_ol" + k, r = "pork_or" + k;
  // Two variants.
  if (const auto* vs = variantSpec(a->getType()); vs != nullptr && variantSpec(b->getType()) == vs) {
    std::vector<QualType> alts = variantAlternatives(*vs);
    for (QualType t : alts)
      if (!t->isScalarType()) return Text(fail("std::variant comparison of class alternatives (not translated yet)"));
    TRY(vt, cType(ctx_.getCanonicalTagType(vs)));
    TRY(x, expr(a));
    TRY(y, expr(b));
    std::string held = "0";
    for (std::size_t i = alts.size(); i-- > 0;) {
      std::string n = std::to_string(i);
      held = "(" + l + ".index == " + n + "ul ? " + l + ".u.a" + n + " " + sym + " " + r + ".u.a" + n + " : " +
             held + ")";
    }
    // Different indexes: the order of the indexes ([variant.relops]).
    return Text("({ " + vt + " " + l + " = " + x + "; " + vt + " " + r + " = " + y + "; " + l + ".index != " + r +
                ".index ? (" + l + ".index " + sym + " " + r + ".index) : " + held + "; })");
  }
  if (op == OO_EqualEqual || op == OO_ExclaimEqual) return std::nullopt;  // optionalCompare
  const auto* as = optionalSpec(a->getType());
  const auto* bs = optionalSpec(b->getType());
  if (as == nullptr && bs == nullptr) return std::nullopt;
  for (const auto* sp : {as, bs})
    if (sp != nullptr && !optionalValue(*sp)->isScalarType())
      return Text(fail("std::optional comparison of class values (not translated yet)"));
  const bool an = isNullopt(a->getType()), bn = isNullopt(b->getType());
  if ((as == nullptr && !an && !a->getType().getNonReferenceType()->isScalarType()) ||
      (bs == nullptr && !bn && !b->getType().getNonReferenceType()->isScalarType()))
    return Text(fail("std::optional comparison with a class value (not translated yet)"));
  std::string decl;
  // std::nullopt has no value to read: an empty side.
  auto side = [&](const Expr* e, const ClassTemplateSpecializationDecl* sp, bool null,
                  const std::string& name) -> Text {
    if (null) return std::string("0");  // has
    TRY(text, expr(e));
    TRY(t, cType(e->getType().getNonReferenceType().getUnqualifiedType()));
    decl += t + " " + name + " = " + text + "; ";
    return sp != nullptr ? name + ".has" : std::string("1");
  };
  TRY(lh, side(a, as, an, l));
  TRY(rh, side(b, bs, bn, r));
  const std::string lv = as != nullptr ? l + ".v" : l, rv = bs != nullptr ? r + ".v" : r;
  // An empty side is less than any value; two empty sides are equal.
  std::string both = an || bn ? "0" : lv + " " + sym + " " + rv;
  bool emptyLeftHolds = op == OO_Less || op == OO_LessEqual;   // nothing < something
  bool emptyRightHolds = op == OO_Greater || op == OO_GreaterEqual;
  bool bothEmptyHolds = op == OO_LessEqual || op == OO_GreaterEqual;
  std::string body = "!" + lh + " && !" + rh + " ? " + (bothEmptyHolds ? "1" : "0") + " : !" + lh + " ? " +
                     (emptyLeftHolds ? "1" : "0") + " : !" + rh + " ? " + (emptyRightHolds ? "1" : "0") + " : (" +
                     both + ")";
  return Text("({ " + decl + "(" + body + "); })");
}

// --- Lambdor ---------------------------------------------------------------
// En instans av operator() blir en C-funktion: fångster med referens som
// pekare, kopior som värden, sedan parametrarna.
Text Translator::lambdaFunction(const CXXMethodDecl& op, const LambdaExpr* le, bool generatorState) {
  const CXXRecordDecl& closure = *op.getParent();
  // STN-218: the closure as an explicit object parameter has no C form yet.
  if (op.isExplicitObjectMemberFunction()) return fail("lambda with an explicit object parameter");
  if (capturesStarThis(closure)) return fail(starThisReason);
  if (auto it = lambdaNames_.find(&op); it != lambdaNames_.end()) return it->second;
  std::string name = out_.name + "__l" + std::to_string(lambdaNames_.size());
  lambdaNames_[&op] = name;

  auto savedPointers = pointers_;
  auto savedNullables = nullables_;
  Self savedSelf = self_;
  const FunctionDecl* savedReturnOf = std::exchange(returnOf_, &op);
  std::string savedPost = std::exchange(postCheck_, std::string());
  // SLV-74: lambdakroppen är en egen funktion: dess return förstör inte den
  // omgivande funktionens lokaler.
  auto savedScopes = std::exchange(scopes_, {});
  auto savedBreak = std::exchange(breakDepth_, {});
  auto savedContinue = std::exchange(continueDepth_, {});
  // STN-175: a check in the lambda throws out of the lambda, which is a
  // call: it stays an assertion (catchJump finds no try block).
  auto savedTries = std::exchange(tries_, {});
  auto savedHandler = std::exchange(handlerDepth_, 0u);
  auto savedCaught = std::exchange(caught_, {});  // a capture of e is not translated
  // SLV-18: a postcondition names a value parameter by its entry copy
  // (pork_old_n); in the lambda's own function a capture is a parameter of
  // its own, which the call passes that copy.
  auto savedOverrides = std::exchange(overrides_, {});
  pointers_.clear();
  nullables_.clear();
  self_ = Self::none;
  auto restore = [&] {
    pointers_ = savedPointers;
    nullables_ = savedNullables;
    self_ = savedSelf;
    returnOf_ = savedReturnOf;
    postCheck_ = savedPost;
    scopes_ = std::move(savedScopes);
    breakDepth_ = std::move(savedBreak);
    continueDepth_ = std::move(savedContinue);
    tries_ = std::move(savedTries);
    handlerDepth_ = savedHandler;
    caught_ = std::move(savedCaught);
    overrides_ = std::move(savedOverrides);
  };

  auto build = [&]() -> Text {
    std::string params;
    auto add = [&](const std::string& p) { params += (params.empty() ? "" : ", ") + p; };
    for (const LambdaCapture& cap : closure.captures()) {
      const auto* vd = llvm::cast<VarDecl>(cap.getCapturedVar());
      TRY(ct, cType(vd->getType().getNonReferenceType()));
      // Each generator call updates a private copy of its capture state.
      bool byRef = generatorState || cap.getCaptureKind() == LCK_ByRef;
      if (byRef) pointers_.insert(vd);
      add(ct + (byRef ? " *" : " ") + varName(*vd));
    }
    for (unsigned i = 0; i < op.getNumParams(); ++i) {
      const ParmVarDecl* p = op.getParamDecl(i);
      QualType t = p->getType();
      bool pointer = viaPointer(t, &op);
      if (const auto* ref = t->getAs<ReferenceType>()) t = ref->getPointeeType();
      TRY(ct, cType(t));
      if (pointer) pointers_.insert(p);
      add(ct + (pointer ? " *" : " ") + varName(*p, i));
    }
    std::string ret = "void";
    if (!op.getReturnType()->isVoidType()) {
      TRY(r, cType(op.getReturnType()));
      ret = r;
    }
    const auto* body = dyn_cast_or_null<CompoundStmt>(op.getBody());
    if (body == nullptr) return fail("a lambda whose body is not a block");
    for (const Stmt* s : body->body())
      if (preCondition(s) != nullptr) return fail("PORK_PRE in a lambda");
    const std::size_t firstReach = out_.reach.size();
    TRY(b, stmt(body));
    const std::string def = lineOf(le != nullptr ? le->getBeginLoc() : closure.getBeginLoc()) + "static " + ret +
                            " " + name + "(" + (params.empty() ? "void" : params) + ")\n" + b;
    lambdaDefs_ += def;
    lambdaDefList_.emplace_back(name, def);
    // SLV-52: a lambda that captures nothing and takes scalars is a function
    // of its arguments alone: it can be proved for every argument.
    bool probe = closure.capture_size() == 0 && out_.reach.size() > firstReach;
    std::string decls, args;
    for (unsigned i = 0; probe && i < op.getNumParams(); ++i) {
      const ParmVarDecl* p = op.getParamDecl(i);
      QualType t = p->getType();
      if (t->isReferenceType() && !t.getNonReferenceType().isConstQualified()) probe = false;
      t = t.getNonReferenceType().getUnqualifiedType().getCanonicalType();
      if (!t->isIntegralOrEnumerationType() && !t->isRealFloatingType()) probe = false;
      if (!probe) break;
      auto ct = cType(t);
      if (!ct) { probe = false; break; }
      std::string v = name + "__a" + std::to_string(i);
      decls += "  " + *ct + " " + v + " = " + nondet(*ct) + ";\n";
      args += std::string(args.empty() ? "" : ", ") + (viaPointer(p->getType(), &op) ? "&" + v : v);
    }
    if (probe) {
      lambdaProbes_ += "  {\n" + decls + "  (void)" + name + "(" + args + ");\n  }\n";
      for (std::size_t k = firstReach; k < out_.reach.size(); ++k) out_.lambdaReach.insert(k);
    }
    return name;
  };
  Text r = build();
  restore();
  return r;
}

// Argument för fångsterna vid ett anrop. `snapshot`: kopiorna som togs när
// lambdavariabeln skapades (namn), annars värdet nu.
std::string Translator::captureArgs(const LambdaExpr& le, const VarDecl* lambdaVar) {
  std::string args;
  for (const LambdaCapture& cap : le.captures()) {
    const auto* vd = llvm::cast<VarDecl>(cap.getCapturedVar());
    std::string n = varName(*vd);
    std::string a;
    // SLV-18: in a postcondition a value parameter is its entry copy
    // (pork_old_n) and the result has its own name: the capture takes it.
    if (auto it = overrides_.find(vd); it != overrides_.end() && lambdaVar == nullptr)
      a = cap.getCaptureKind() == LCK_ByRef ? "&(" + it->second + ")" : it->second;
    else if (cap.getCaptureKind() == LCK_ByRef)
      a = pointers_.contains(vd) ? n : "&" + n;
    else if (lambdaVar != nullptr)
      a = varName(*lambdaVar) + "__" + n;
    else
      a = pointers_.contains(vd) ? "(*" + n + ")" : n;
    args += (args.empty() ? "" : ", ") + a;
  }
  return args;
}

Text Translator::lambdaCall(const CXXMethodDecl& op, const LambdaExpr& le, const VarDecl* lambdaVar,
                const std::vector<std::string>& args) {
  if (capturesStarThis(*le.getLambdaClass())) return fail(starThisReason);
  // STN-219: an init capture's value is taken where the lambda is made; only
  // a local lambda variable keeps it (a lambda argument would evaluate the
  // initializer at every call).
  if (lambdaVar == nullptr)
    for (const LambdaCapture& cap : le.captures()) {
      const auto* vd = dyn_cast<VarDecl>(cap.getCapturedVar());
      if (vd != nullptr && vd->isInitCapture()) return fail("lambda init capture outside a local lambda variable");
      // SLV-40: the copy of the capture runs a user-provided constructor.
      if (vd != nullptr && cap.getCaptureKind() == LCK_ByCopy && userMove(vd->getType()))
        return fail("lambda capture by copy of " + vd->getType().getAsString() +
                    ", which runs a user-provided copy constructor, outside a local lambda variable");
    }
  TRY(name, lambdaFunction(op, &le));
  std::string all = captureArgs(le, lambdaVar);
  for (const std::string& a : args) all += (all.empty() ? "" : ", ") + a;
  return name + "(" + all + ")";
}

// The C call of a lambda argument f (a lambda, or a local lambda variable)
// with one argument `arg`, an lvalue, for a parameter of type param, or
// with none when param is null.
Text Translator::lambdaArgCall(const Expr* f, QualType param, const std::string& arg, const std::string& what) {
  const Expr* p = f;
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
    if (var == nullptr || !lambdaVars_.contains(var)) return fail(what + " without a lambda");
    le = lambdaVars_.at(var);
  }
  if (param.isNull()) {
    const CXXMethodDecl* op = le->getCallOperator();
    if (op->getDescribedFunctionTemplate() != nullptr || op->getNumParams() != 0)
      return fail("no lambda call operator without parameters for " + what);
    return lambdaCall(*op, *le, var, {});
  }
  const CXXMethodDecl* op = callOperatorFor(*le, param);
  if (op == nullptr || op->getNumParams() != 1) return fail("no lambda call operator for " + param.getAsString());
  return lambdaCall(*op, *le, var, {viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + arg : arg});
}

// [optional.monadic], [expected.object.monadic], [expected.void.monadic]:
// and_then, transform and or_else of a std::optional; and_then, transform,
// or_else, transform_error and error_or of a std::expected. Each looks at
// whether the object holds a value and calls f with the value or the error,
// or with nothing for a void value or optional's or_else; the result's
// type is the call's.
Text Translator::monadicCall(const CallExpr& c, const std::string& member, const Expr* object, unsigned first,
                             bool expected) {
  const std::string what = (expected ? "std::expected::" : "std::optional::") + member;
  if (c.getNumArgs() != first + 1) return fail(what + " with these arguments");
  const Expr* f = c.getArg(first);
  QualType ot = object->getType().getNonReferenceType().getUnqualifiedType();
  TRY(tt, cType(ot));
  TRY(o, expr(object));
  TRY(rt, cType(c.getType().getUnqualifiedType()));
  const std::string t = "pork_mo" + std::to_string(++loops_);
  QualType value = expected ? expectedValue(*expectedSpec(ot)) : optionalValue(*optionalSpec(ot));
  QualType rvalue;
  if (const auto* rs = expectedSpec(c.getType())) rvalue = expectedValue(*rs);
  else if (const auto* os = optionalSpec(c.getType())) rvalue = optionalValue(*os);
  const bool voidValue = value->isVoidType();
  auto withValue = [&]() -> Text {
    return voidValue ? lambdaArgCall(f, QualType(), "", what) : lambdaArgCall(f, value, t + ".v", what);
  };
  // The value kept, in the result type (or_else, transform_error).
  const std::string kept = expected ? (voidValue ? "(" + rt + "){.has = 1}" : "(" + rt + "){.has = 1, .v = " + t + ".v}")
                                    : t;
  const std::string error = "(" + rt + "){.has = 0, .e = " + t + ".e}";
  std::string body;
  if (member == "and_then") {
    TRY(call, withValue());
    body = t + ".has ? " + call + " : " + (expected ? error : "(" + rt + "){0}");
  } else if (member == "transform") {
    TRY(call, withValue());
    if (expected && !rvalue.isNull() && rvalue->isVoidType())
      body = t + ".has ? ((void)" + call + ", (" + rt + "){.has = 1}) : " + error;
    else if (expected)
      body = t + ".has ? (" + rt + "){.has = 1, .v = " + call + "} : " + error;
    else
      body = t + ".has ? (" + rt + "){1, " + call + "} : (" + rt + "){0}";
  } else if (member == "or_else") {
    if (expected) {
      TRY(call, lambdaArgCall(f, expectedError(*expectedSpec(ot)), t + ".e", what));
      body = t + ".has ? " + kept + " : " + call;
    } else {
      TRY(call, lambdaArgCall(f, QualType(), "", what));
      body = t + ".has ? " + kept + " : " + call;
    }
  } else if (member == "transform_error" && expected) {
    TRY(call, lambdaArgCall(f, expectedError(*expectedSpec(ot)), t + ".e", what));
    body = t + ".has ? " + kept + " : (" + rt + "){.has = 0, .e = " + call + "}";
  } else if (member == "error_or" && expected) {
    TRY(d, convertedTo(f, expectedError(*expectedSpec(ot))));
    body = t + ".has ? " + d + " : " + t + ".e";
  } else {
    return fail(what + " is not supported");
  }
  return "({ " + tt + " " + t + " = " + o + "; " + body + "; })";
}

// Ett argument till en lambda/funktion: adress för T&, annars värdet.
Text Translator::argument(const FunctionDecl& callee, unsigned i, const Expr* arg) {
  if (const ParmVarDecl* open = i < callee.getNumParams() && callee.getParamDecl(i)->getType()->isFunctionPointerType()
                                    ? openParameterAt(callee, i)
                                    : nullptr)
    return fail("function pointer parameter '" + open->getNameAsString() + "' of '" + displayName(callee) +
                "' whose targets are not known (STN-234)");
  // SLV-173: to a function pointer parameter (STN-223): the index of the
  // target among the parameter's targets.
  if (const FunctionDecl* def = callee.getDefinition(); def != nullptr && i < def->getNumParams() &&
                                                         def->getParamDecl(i)->getType()->isFunctionPointerType() &&
                                                         localFunctionPointer(*def->getParamDecl(i)))
    return functionPointerArgument(*def->getParamDecl(i), arg);
  if (const ParmVarDecl* sp = stdFunctionParameterAt(callee, i)) return stdFunctionParamArgument(*sp, arg);  // SLV-241
  if (i < callee.getNumParams() && viaPointer(callee.getParamDecl(i)->getType(), &callee))
    return pointerArgument(callee.getParamDecl(i)->getType(), arg);
  if (i < callee.getNumParams() && callee.getParamDecl(i)->getType()->isPointerType())
    if (auto t = arrayIterArgument(callee, arg)) return *t;  // SLV-134
  return expr(arg);
}

// Samma typ, eller heltal till ett unsigned heltal (definierad
// konvertering, [conv.integral]: char till std::uint8_t).
bool Translator::convertible(QualType from, QualType to) const {
  from = from.getCanonicalType().getUnqualifiedType();
  to = to.getCanonicalType().getUnqualifiedType();
  if (ctx_.hasSameType(from, to)) return true;
  return from->isIntegerType() && !from->isBooleanType() && to->isUnsignedIntegerType() && !to->isBooleanType();
}

// `s.begin(), s.end()` på samma span (en stabil väg): spannet, annars nullptr.
const Expr* Translator::wholeSpan(const Expr* first, const Expr* last) const {
  auto call = [&](const Expr* e, llvm::StringRef name) -> const Expr* {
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
        memberName(*mc->getMethodDecl()) != name)
      return nullptr;
    const Expr* object = mc->getImplicitObjectArgument();
    if (silverSpanSpec(object->getType().getNonReferenceType()) == nullptr || !stablePath(object)) return nullptr;
    return object;
  };
  const Expr* a = call(first, "begin");
  const Expr* b = call(last, "end");
  if (a == nullptr || b == nullptr) return nullptr;
  const auto* da = dyn_cast<DeclRefExpr>(strip(a));
  const auto* db = dyn_cast<DeclRefExpr>(strip(b));
  if (da == nullptr || db == nullptr || da->getDecl() != db->getDecl()) return nullptr;  // samma span-variabel
  return a;
}

// does the function declare a local reference or pointer whose
// initializer names the variable or field of object (`int& r = d[0];`)?
// Then it may still refer to an element of the container.
bool Translator::elementHeld(const Expr* object) const {
  std::set<const ValueDecl*> roots;
  std::function<void(const Stmt*, std::set<const ValueDecl*>&)> names = [&](const Stmt* st,
                                                                          std::set<const ValueDecl*>& out) {
    if (st == nullptr) return;
    if (const auto* d = dyn_cast<DeclRefExpr>(st)) out.insert(d->getDecl());
    if (const auto* m = dyn_cast<MemberExpr>(st)) out.insert(m->getMemberDecl());
    if (isa<CXXThisExpr>(st)) out.insert(nullptr);
    for (const Stmt* k : st->children()) names(k, out);
  };
  names(object, roots);
  bool held = false;
  std::function<void(const Stmt*)> scan = [&](const Stmt* st) {
    if (st == nullptr || held) return;
    if (const auto* ds = dyn_cast<DeclStmt>(st))
      for (const Decl* d : ds->decls())
        if (const auto* vd = dyn_cast<VarDecl>(d);
            vd != nullptr && vd->getInit() != nullptr &&
            (vd->getType()->isReferenceType() || vd->getType()->isPointerType())) {
          std::set<const ValueDecl*> used;
          names(vd->getInit(), used);
          for (const ValueDecl* r : roots)
            if (r != nullptr && used.contains(r)) held = true;
          if (roots.contains(nullptr) && used.contains(nullptr)) held = true;
        }
    if (const auto* rf = dyn_cast<CXXForRangeStmt>(st)) {
      std::set<const ValueDecl*> used;
      names(rf->getRangeInit(), used);
      for (const ValueDecl* r : roots)
        if (r != nullptr && used.contains(r)) held = true;
    }
    for (const Stmt* k : st->children()) scan(k);
  };
  scan(fd_.getBody());
  return held;
}


// SLV-185: std::valarray<T> is translated only as a local variable (not
// static, not a reference) used as the object or an argument of its own
// members, and initialised by a constructor or by one of those members
// (shift, cshift). It is then never an input, an output or a field, whose
// translations know only the sequences.
std::optional<std::string> Translator::valarrayUse() {
  auto isValarray = [&](QualType t) { return valarraySpec(t) != nullptr; };
  for (const ParmVarDecl* p : fd_.parameters())
    if (isValarray(p->getType())) return std::string("std::valarray parameter (not translated yet)");
  if (isValarray(fd_.getReturnType())) return std::string("std::valarray result (not translated yet)");
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_))
    for (const FieldDecl* f : md->getParent()->fields())
      if (isValarray(f->getType())) return std::string("std::valarray field (not translated yet)");
  if (!fd_.hasBody()) return std::nullopt;
  std::optional<std::string> why;
  auto allowedAt = [&](const Expr* e) {
    const Expr* at = e;
    for (;;) {
      auto ps = ctx_.getParents(*at);
      if (ps.size() != 1) return false;
      if (const auto* v = ps[0].get<VarDecl>())
        return v->getInit() != nullptr && v->hasLocalStorage() && !v->getType()->isReferenceType() && !isa<ParmVarDecl>(v) &&
               isValarray(v->getType());
      const Stmt* p = ps[0].get<Stmt>();
      if (p == nullptr) return false;
      // a member call of its own whose result (*this) is discarded: `w += v;`
      if (!isa<Expr>(p)) {
        const CXXMethodDecl* m = nullptr;
        if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e)) m = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
        if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) m = mc->getMethodDecl();
        return m != nullptr && isValarray(ctx_.getCanonicalTagType(m->getParent()));
      }
      if (isa<ImplicitCastExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, ExprWithCleanups, ParenExpr>(p)) {
        // a valarray made from an expression (`T c = a + b;`) is a
        // constructor conversion
        if (const auto* ic = dyn_cast<ImplicitCastExpr>(p);
            ic != nullptr && ic->getCastKind() != CK_NoOp && ic->getCastKind() != CK_ConstructorConversion)
          return false;
        at = cast<Expr>(p);
        continue;
      }
      // a copy into a local: `T a = v.shift(1);`
      if (const auto* ce = dyn_cast<CXXConstructExpr>(p); ce != nullptr && ce->getNumArgs() == 1 && isValarray(ce->getType())) {
        at = ce;
        continue;
      }
      if (const auto* me = dyn_cast<MemberExpr>(p))
        return me->getBase() == at && isa<CXXMethodDecl>(me->getMemberDecl()) &&
               isValarray(ctx_.getCanonicalTagType(cast<CXXMethodDecl>(me->getMemberDecl())->getParent()));
      if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(p)) {
        // an operand of a free operator of the standard library (`a + b`):
        // its result is translated only where a valarray is made from it
        if (const FunctionDecl* fn = oc->getDirectCallee();
            fn != nullptr && !isa<CXXMethodDecl>(fn) && library::inStdNamespace(*fn) && oc->getNumArgs() == 2)
          return true;
        const auto* m = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
        return m != nullptr && isValarray(ctx_.getCanonicalTagType(m->getParent()));
      }
      if (const auto* mc = dyn_cast<CXXMemberCallExpr>(p)) {
        const CXXMethodDecl* m = mc->getMethodDecl();
        return m != nullptr && isValarray(ctx_.getCanonicalTagType(m->getParent()));
      }
      return false;
    }
  };
  std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
    if (s == nullptr || why) return;
    if (const auto* ds = dyn_cast<DeclStmt>(s))
      for (const Decl* d : ds->decls())
        if (const auto* v = dyn_cast<VarDecl>(d); v != nullptr && isValarray(v->getType()) &&
                                                  (!v->hasLocalStorage() || v->getType()->isReferenceType()))
          why = "std::valarray other than a local variable (not translated yet)";
    if (const auto* e = dyn_cast<Expr>(s); e != nullptr && isValarray(e->getType()) && !isa<ImplicitCastExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, ExprWithCleanups, ParenExpr>(e)) {
      if (!allowedAt(e)) {
        why = "std::valarray used other than through its members or as a local (not translated yet)";
        return;
      }
    }
    if (isa<LambdaExpr>(s)) {
      for (const Stmt* c : s->children())
        if (const auto* e = dyn_cast_or_null<Expr>(c); e != nullptr && isValarray(e->getType()))
          why = "std::valarray in a lambda (not translated yet)";
    }
    for (const Stmt* c : s->children()) scan(c);
  };
  scan(fd_.getBody());
  return why;
}

// SLV-185, [valarray.cons]: valarray() is empty, valarray(n) has n
// value-initialised elements, valarray(x, n) n copies of x (the value
// first), valarray{a, b} the list.
Text Translator::valarrayConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec) {
  const CXXConstructorDecl* ctor = c.getConstructor();
  if (ctor->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
  if (c.getNumArgs() == 0) return zero(c.getType());
  if (std::optional<Text> listed = listConstruct(c, spec)) return *listed;
  // valarray(e) with e an element-wise expression (`a + b`, `a * 2`)
  if (c.getNumArgs() == 1 && ctor->getNumParams() == 1 && ctor->getParamDecl(0)->getType()->isReferenceType() &&
      ctor->getParamDecl(0)->getType().getNonReferenceType()->getAsCXXRecordDecl() != nullptr)
    return valarrayExpr(c.getArg(0), spec);
  QualType et = optionalValue(spec);
  TRY(ct, cType(c.getType()));
  TRY(z, zero(c.getType()));
  std::string t = "pork_va" + std::to_string(++loops_), k = "pork_vk" + std::to_string(loops_);
  const Expr* count = nullptr;
  std::string value = "0";
  if (c.getNumArgs() == 1 && ctor->getNumParams() == 1 && ctor->getParamDecl(0)->getType()->isIntegerType() &&
      !ctor->getParamDecl(0)->getType()->isReferenceType()) {
    count = c.getArg(0);
  } else if (c.getNumArgs() == 2 && ctor->getNumParams() == 2 && !ctor->getParamDecl(0)->getType()->isPointerType() &&
             ctor->getParamDecl(1)->getType()->isIntegerType()) {
    TRY(x, convertedTo(c.getArg(0), et));
    value = x;
    count = c.getArg(1);
  } else {
    return fail("constructor of std::valarray (not translated yet)");
  }
  TRY(n, expr(count));
  TRY(ect, cType(et));
  return "({ " + ect + " pork_vx = " + value + "; unsigned long pork_vn = (unsigned long)(" + n + "); " + ct + " " + t +
         " = " + z + "; PORK_LIMIT(pork_vn <= " + bound() + ", " + quoted(vectorGrowMessage("std::valarray")) +
         "); if (pork_vn <= " + bound() + ") { for (unsigned long " + k + " = 0; " + k + " < pork_vn; ++" + k + ") " +
         t + ".data[" + k + "] = pork_vx; " + t + ".size = pork_vn; } " + t + "; })";
}

// SLV-185, [valarray.binary]: an element-wise expression of the free
// operators +, - and * over valarrays of the same element type and values
// of it, as the valarray it gives: each operator a loop over the elements,
// with the precondition that two valarrays have the same size. The
// standard library's expression templates (std::_Expr in libstdc++) are
// read through: only the operator calls and their operands matter.
Text Translator::valarrayExpr(const Expr* e, const ClassTemplateSpecializationDecl& spec) {
  const std::string q = "std::valarray";
  for (;;) {
    e = e->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* p = dyn_cast<ParenExpr>(e)) e = p->getSubExpr();
    else if (const auto* ce = dyn_cast<CXXConstructExpr>(e); ce != nullptr && ce->getNumArgs() == 1 &&
                                                              ce->getConstructor()->isCopyOrMoveConstructor() &&
                                                              valarraySpec(ce->getType()) == nullptr)
      e = ce->getArg(0);
    else break;
  }
  QualType vt = ctx_.getCanonicalTagType(&spec);
  if (const auto* vs = valarraySpec(e->getType())) {
    if (!ctx_.hasSameUnqualifiedType(ctx_.getCanonicalTagType(vs), vt)) return fail(q + " expression of another type");
    return expr(e);
  }
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
  const FunctionDecl* fn = oc != nullptr ? oc->getDirectCallee() : nullptr;
  if (fn == nullptr || isa<CXXMethodDecl>(fn) || !library::inStdNamespace(*fn) || oc->getNumArgs() != 2 ||
      (oc->getOperator() != OO_Plus && oc->getOperator() != OO_Minus && oc->getOperator() != OO_Star))
    return fail(q + " expression other than +, - and * (not translated yet)");
  const char* op = oc->getOperator() == OO_Plus ? "+" : oc->getOperator() == OO_Minus ? "-" : "*";
  // an operand is a valarray (or an expression of them) or a value
  auto isValue = [&](const Expr* a) { return a->getType().getNonReferenceType()->isArithmeticType(); };
  const Expr* l = oc->getArg(0);
  const Expr* r = oc->getArg(1);
  if (isValue(l) && isValue(r)) return fail(q + " expression without a valarray");
  TRY(ct, cType(vt));
  TRY(et, cType(optionalValue(spec)));
  const std::string n = std::to_string(++loops_);
  const std::string a = "pork_vea" + n, b = "pork_veb" + n, t = "pork_vet" + n, k = "pork_vek" + n;
  std::string decl, at;
  if (isValue(l)) {
    TRY(x, convertedTo(l, optionalValue(spec)));
    TRY(v, valarrayExpr(r, spec));
    decl = et + " " + a + " = " + x + "; " + ct + " " + b + " = " + v + "; " + ct + " " + t + " = " + b + "; ";
    at = t + ".data[" + k + "] = " + a + " " + op + " " + b + ".data[" + k + "];";
  } else if (isValue(r)) {
    TRY(v, valarrayExpr(l, spec));
    TRY(x, convertedTo(r, optionalValue(spec)));
    decl = ct + " " + a + " = " + v + "; " + et + " " + b + " = " + x + "; " + ct + " " + t + " = " + a + "; ";
    at = t + ".data[" + k + "] = " + a + ".data[" + k + "] " + op + " " + b + ";";
  } else {
    TRY(v, valarrayExpr(l, spec));
    TRY(w, valarrayExpr(r, spec));
    decl = ct + " " + a + " = " + v + "; " + ct + " " + b + " = " + w + "; __CPROVER_assert(" + a + ".size == " + b +
           ".size, " + quoted("precondition of '" + q + "::operator" + op + "': the valarrays have the same size") +
           "); " + ct + " " + t + " = " + a + "; ";
    at = "if (" + k + " < " + b + ".size) " + t + ".data[" + k + "] = " + a + ".data[" + k + "] " + op + " " + b + ".data[" + k + "];";
  }
  return "({ " + decl + "for (unsigned long " + k + " = 0; " + k + " < " + t + ".size; ++" + k + ") " + at + " " + t + "; })";
}

// SLV-185, [valarray.access], [valarray.members], [valarray.cassign]:
// size, operator[] (precondition n < size()), sum, min and max
// (precondition size() > 0), shift and cshift, resize(n, c) (every
// element c), swap, assignment, and the compound assignments +=, -=, *=
// with a value or a valarray of the same size (precondition).
Text Translator::valarrayCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
  const auto* spec = valarraySpec(ctx_.getCanonicalTagType(md.getParent()));
  const std::string q = "std::valarray";
  std::string member = memberName(md);
  unsigned nargs = c.getNumArgs() - first;
  if (isThis(object)) return fail(q + " as 'this'");
  if (std::optional<Text> once = onceObject(object, q + "::" + member, ctx_.getCanonicalTagType(spec),
                                            [&] { return valarrayCall(c, md, object, first); }))
    return *once;
  TRY(o, objectExpr(object));
  TRY(ct, cType(ctx_.getCanonicalTagType(spec)));
  TRY(et, cType(optionalValue(*spec)));
  std::string k = "pork_vk" + std::to_string(++loops_);
  if (member == "size" && nargs == 0) return "(" + o + ").size";
  if (member == "operator[]" && nargs == 1 && c.getArg(first)->getType()->isIntegerType()) {
    TRY(i, expr(c.getArg(first)));
    if (!isPath(object))  // a temporary (`v.shift(1)[0]`): the element's value
      return "({ " + ct + " pork_vt = " + o + "; unsigned long pork_vi = (unsigned long)(" + i +
             "); __CPROVER_assert(pork_vi < pork_vt.size, " +
             quoted("precondition of '" + q + "::operator[]': n < size()") +
             "); pork_vt.data[pork_vi < pork_vt.size ? pork_vi : 0]; })";
    std::string r = "(*({ unsigned long pork_vi = (unsigned long)(" + i + "); __CPROVER_assert(pork_vi < (" + o +
                    ").size, " + quoted("precondition of '" + q + "::operator[]': n < size()") + "); &(" + o +
                    ").data[pork_vi < (" + o + ").size ? pork_vi : 0]; }))";
    return r;
  }
  auto nonEmpty = [&](const std::string& m) {
    return "__CPROVER_assert((" + o + ").size > 0, " + quoted("precondition of '" + q + "::" + m + "': size() > 0") + ")";
  };
  if ((member == "sum" || member == "min" || member == "max") && nargs == 0) {
    std::string step = member == "sum" ? "pork_vr = pork_vr + (" + o + ").data[" + k + "];"
                       : member == "min" ? "if ((" + o + ").data[" + k + "] < pork_vr) pork_vr = (" + o + ").data[" + k + "];"
                                         : "if (pork_vr < (" + o + ").data[" + k + "]) pork_vr = (" + o + ").data[" + k + "];";
    return "({ " + nonEmpty(member) + "; " + et + " pork_vr = (" + o + ").size > 0 ? (" + o + ").data[0] : (" + et +
           ")0; for (unsigned long " + k + " = 1; " + k + " < (" + o + ").size; ++" + k + ") " + step + " pork_vr; })";
  }
  if ((member == "shift" || member == "cshift") && nargs == 1) {
    TRY(s, expr(c.getArg(first)));
    std::string src = member == "shift"
                          ? "(pork_vj >= 0 && pork_vj < pork_vs ? (" + o + ").data[pork_vj] : (" + et + ")0)"
                          : "(" + o + ").data[(unsigned long)(((pork_vj % pork_vs) + pork_vs) % pork_vs)]";
    return "({ " + ct + " pork_vt = " + o + "; long long pork_vs = (long long)(" + o + ").size; long long pork_vd = (long long)(" + s +
           "); for (unsigned long " + k + " = 0; " + k + " < (" + o + ").size; ++" + k + ") { long long pork_vj = (long long)" +
           k + " + pork_vd; pork_vt.data[" + k + "] = " + src + "; } pork_vt; })";
  }
  if (!isPath(object)) return fail(q + "::" + member + " on a temporary");
  auto self = [&](const std::string& body) { return "(*({ " + body + " &" + o + "; }))"; };
  if (member == "resize" && (nargs == 1 || nargs == 2)) {
    TRY(n, expr(c.getArg(first)));
    std::string x = "(" + et + ")0";
    if (nargs == 2) {
      TRY(v, convertedTo(c.getArg(first + 1), optionalValue(*spec)));
      x = v;
    }
    return "({ " + et + " pork_vx = " + x + "; unsigned long pork_vn = (unsigned long)(" + n + "); PORK_LIMIT(pork_vn <= " +
           bound() + ", " + quoted(vectorGrowMessage(q)) + "); if (pork_vn <= " + bound() + ") { for (unsigned long " + k +
           " = 0; " + k + " < pork_vn; ++" + k + ") " + o + ".data[" + k + "] = pork_vx; " + o + ".size = pork_vn; } })";
  }
  if (member == "swap" && nargs == 1) return swapPaths(object, c.getArg(first), q + "::swap");
  if (member == "operator=" && nargs == 1 && valarraySpec(c.getArg(first)->getType()) != nullptr) {
    TRY(b, expr(c.getArg(first)));
    return self(o + " = " + b + ";");
  }
  if (member == "operator=" && nargs == 1 && c.getArg(first)->getType()->getAsCXXRecordDecl() != nullptr) {
    TRY(b, valarrayExpr(c.getArg(first), *spec));
    return self(o + " = " + b + ";");
  }
  if ((member == "operator+=" || member == "operator-=" || member == "operator*=") && nargs == 1) {
    std::string op = member.substr(8, 1);
    if (valarraySpec(c.getArg(first)->getType()) != nullptr) {
      TRY(b, expr(c.getArg(first)));
      return self(ct + " pork_vb = " + b + "; __CPROVER_assert(pork_vb.size == " + o + ".size, " +
                  quoted("precondition of '" + q + "::" + member + "': size() == v.size()") + "); for (unsigned long " + k +
                  " = 0; " + k + " < " + o + ".size && " + k + " < pork_vb.size; ++" + k + ") " + o + ".data[" + k +
                  "] = " + o + ".data[" + k + "] " + op + " pork_vb.data[" + k + "];");
    }
    TRY(x, convertedTo(c.getArg(first), optionalValue(*spec)));
    return self(et + " pork_vx = " + x + "; for (unsigned long " + k + " = 0; " + k + " < " + o + ".size; ++" + k + ") " +
                o + ".data[" + k + "] = " + o + ".data[" + k + "] " + op + " pork_vx;");
  }
  return fail(q + "::" + member + " (not translated yet)");
}

}  // namespace pork::ctranslate
