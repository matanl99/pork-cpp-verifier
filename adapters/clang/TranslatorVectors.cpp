// The translation to C: std::vector, strings, span.
#include "LibraryOrigin.hpp"
#include "Translator.hpp"
#include "Lookup.hpp"

#include <set>

using namespace clang;

namespace pork::ctranslate {

// Varje användning är en gräns på indata eller godtyckligt tillstånd.
// SLV-130: the size of a std::vector of model B is no bound there; any
// other use is (otherBound_).
std::string Translator::inputBound(bool modelBVector) {
  ++inputBounds_;
  if (!modelBVector) otherBound_ = true;
  return "PORK_BOUND";
}

// SLV-147: the length of the data array of a sequence, and the limit of a
// loop over all of it: for std::inplace_vector<T, N> the smaller of N and
// the model's capacity (PORK_CAP, which the second proof raises).
std::string Translator::seqArray(const ClassTemplateSpecializationDecl& spec) {
  if (auto n = inplaceCapacity(spec)) {
    std::string c = std::to_string(*n) + "ul";
    return "(" + c + " < " + arrayCap() + " ? " + c + " : " + arrayCap() + ")";
  }
  return arrayCap();
}
std::string Translator::seqLimit(const ClassTemplateSpecializationDecl& spec) const {
  if (auto n = inplaceCapacity(spec)) {
    std::string c = std::to_string(*n) + "ul";
    return "(" + c + " < " + bound() + " ? " + c + " : " + bound() + ")";
  }
  return bound();
}

// SLV-130: a std::vector whose elements are integers (not bool or enum:
// they need no assumption of a valid value) can have model B, its data in an
// object of its own of exactly size elements.
// A std::deque too: the model shares the vector's struct, and in place
// (index, size, front, back) its elements are a sequence of size values.
bool Translator::modelBVector(const ClassTemplateSpecializationDecl& spec) {
  if (sequenceName(spec) != "std::vector" && dequeSpec(&spec) == nullptr) return false;
  QualType et = optionalValue(spec).getCanonicalType();
  return et->isIntegerType() && !et->isBooleanType() && !et->isEnumeralType();
}

// SLV-130: a std::vector or a std::deque, the sequences that can have model B.
static const ClassTemplateSpecializationDecl* modelBSeq(const CXXRecordDecl* rd) {
  if (const auto* v = vectorSpec(rd)) return v;
  return dequeSpec(rd);
}
static const ClassTemplateSpecializationDecl* modelBSeq(QualType t) {
  return modelBSeq(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
}

// SLV-130: a type that holds a std::vector or std::deque (itself, a field,
// an element, a template argument), or one pork does not look through.
bool Translator::mentionsVector(QualType t, int depth) const {
  if (depth > 8) return true;
  t = t.getNonReferenceType().getCanonicalType();
  if (const auto* at = dyn_cast<ArrayType>(t.getTypePtr())) return mentionsVector(at->getElementType(), depth + 1);
  if (t->isPointerType()) return mentionsVector(t->getPointeeType(), depth + 1);
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr) return false;
  if (modelBSeq(rd) != nullptr) return true;
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
    for (QualType a : typeArguments(*spec))  // a pack too: std::tuple<std::vector<int>>
      if (mentionsVector(a, depth + 1)) return true;
  // a closure: a capture by copy is a copy expression of its own, which
  // modelBFits sees; one by reference holds no vector
  if (rd->isLambda() || library::inStdNamespace(*rd) || !rd->hasDefinition()) return false;
  for (const CXXBaseSpecifier& b : rd->getDefinition()->bases())
    if (mentionsVector(b.getType(), depth + 1)) return true;
  for (const FieldDecl* f : rd->getDefinition()->fields())
    if (mentionsVector(f->getType(), depth + 1)) return true;
  return false;
}

// SLV-130: a reference parameter of the function to a std::vector of model B.
const ParmVarDecl* Translator::modelBParam(const Expr* e) const {
  const auto* d = dyn_cast<DeclRefExpr>(e);
  const auto* p = d != nullptr ? dyn_cast<ParmVarDecl>(d->getDecl()) : nullptr;
  if (p == nullptr || p->getDeclContext() != &fd_ || !p->getType()->isLValueReferenceType()) return nullptr;
  const auto* spec = modelBSeq(p->getType().getNonReferenceType());
  return spec != nullptr && modelBVector(*spec) ? p : nullptr;
}

// SLV-130: every std::vector in the function is a reference parameter used
// in place: size, empty, [], at, front and back on it, or passed on by
// reference to a function of the program or as a span. Nothing makes,
// copies or resizes a vector, and no loop runs over one by itself, so the
// data of each is the caller's object, shared in C only where C++ shares it.
// SLV-133: the integer value parameters that the body divides by (`/`, `%`,
// `/=`, `%=` with the parameter itself as the divisor), as C names.
std::vector<std::string> Translator::divisorParams() {
  std::vector<std::string> names;
  if (!fd_.hasBody()) return names;
  std::vector<const Stmt*> todo{fd_.getBody()};
  while (!todo.empty()) {
    const Stmt* s = todo.back();
    todo.pop_back();
    if (s == nullptr) continue;
    if (isa<LambdaExpr>(s)) continue;
    if (const auto* b = dyn_cast<BinaryOperator>(s)) {
      BinaryOperatorKind op = b->getOpcode();
      if (op == BO_Div || op == BO_Rem || op == BO_DivAssign || op == BO_RemAssign)
        if (const auto* r = dyn_cast<DeclRefExpr>(b->getRHS()->IgnoreParenImpCasts()))
          if (const auto* p = dyn_cast<ParmVarDecl>(r->getDecl());
              p != nullptr && p->getDeclContext() == &fd_ && p->getType()->isIntegerType() &&
              !p->getType()->isBooleanType() && !p->getType()->isEnumeralType()) {
            std::string n = varName(*p, p->getFunctionScopeIndex());
            // SLV-133: the tip is C++ the program can write. An element of a
            // parameter pack (`t_pork1` in C) has no name of its own there,
            // and a PORK_PRE in a template holds for every instance.
            if (n != p->getNameAsString()) continue;
            if (std::ranges::find(names, n) == names.end()) names.push_back(n);
          }
    }
    for (const Stmt* c : s->children()) todo.push_back(c);
  }
  return names;
}

// SLV-130: a class of the program whose std::vectors are all fields of
// their own, of model B (`std::vector<std::uint8_t> bytes_;`), not inside
// another type; its other fields and bases hold none.
bool Translator::modelBHolder(QualType t) const {
  t = t.getNonReferenceType().getCanonicalType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || rd->isLambda() || library::inStdNamespace(*rd) || rd->isUnion()) return false;
  rd = rd->getDefinition();
  for (const CXXBaseSpecifier& b : rd->bases())
    if (mentionsVector(b.getType())) return false;
  bool any = false;
  for (const FieldDecl* f : rd->fields()) {
    if (!mentionsVector(f->getType())) continue;
    const auto* spec = modelBSeq(f->getType());
    if (f->getType()->isReferenceType() || f->isMutable() || spec == nullptr || !modelBVector(*spec)) return false;
    any = true;
  }
  return any;
}

bool Translator::modelBFits() const {
  const auto* body = fd_.getBody();
  if (body == nullptr || mentionsVector(fd_.getReturnType())) return false;
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_);
      md != nullptr && mentionsVector(ctx_.getCanonicalTagType(md->getParent())) &&
      (!objectMember(md) || isa<CXXConstructorDecl, CXXDestructorDecl>(md) ||
       !modelBHolder(ctx_.getCanonicalTagType(md->getParent()))))
    return false;
  for (const ParmVarDecl* p : fd_.parameters()) {
    if (!mentionsVector(p->getType())) continue;
    if (p->getType()->isLValueReferenceType() && modelBHolder(p->getType())) continue;
    const auto* spec = modelBSeq(p->getType().getNonReferenceType());
    if (!p->getType()->isLValueReferenceType() || spec == nullptr || !modelBVector(*spec)) return false;
  }
  ParentMap pm(const_cast<Stmt*>(body));
  auto parent = [&](const Stmt* s) -> const Stmt* { return pm.getParent(const_cast<Stmt*>(s)); };
  auto inPlace = [&](const Expr* d) {
    const Stmt* c = d;
    const Stmt* p = parent(c);
    while (p != nullptr && (isa<ParenExpr>(p) || (isa<ImplicitCastExpr>(p) &&
                                                  cast<ImplicitCastExpr>(p)->getCastKind() == CK_NoOp))) {
      c = p;
      p = parent(c);
    }
    if (p == nullptr) return false;
    if (const auto* m = dyn_cast<MemberExpr>(p); m != nullptr && m->getBase() == c) {
      const auto* call = dyn_cast_or_null<CXXMemberCallExpr>(parent(m));
      if (call == nullptr || call->getCallee()->IgnoreParens() != m || call->getMethodDecl() == nullptr) return false;
      static const std::set<std::string> fine = {"size", "empty", "operator[]", "at", "front", "back"};
      return fine.contains(memberName(*call->getMethodDecl()));
    }
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(p))
      return oc->getOperator() == OO_Subscript && oc->getNumArgs() == 2 && oc->getArg(0) == c;
    // a capture by reference (PORK_POST's [&]) is no copy
    if (const auto* le = dyn_cast<LambdaExpr>(p)) {
      auto capture = le->capture_begin();
      for (const Expr* init : le->capture_inits()) {
        if (init == c) return capture->getCaptureKind() == LCK_ByRef;
        ++capture;
      }
      return false;
    }
    if (const auto* ce = dyn_cast<CXXConstructExpr>(p))
      return silverSpanSpec(ce->getType()) != nullptr && ce->getNumArgs() == 1 && ce->getArg(0) == c;
    if (const auto* call = dyn_cast<CallExpr>(p); call != nullptr && !isa<CXXMemberCallExpr, CXXOperatorCallExpr>(call)) {
      const FunctionDecl* callee = call->getDirectCallee();
      if (callee == nullptr || isTrustedCallee(*callee)) return false;
      for (unsigned i = 0; i < call->getNumArgs() && i < callee->getNumParams(); ++i)
        if (call->getArg(i) == c) {
          QualType pt = callee->getParamDecl(i)->getType();
          return pt->isLValueReferenceType() &&
                 ctx_.hasSameUnqualifiedType(pt.getNonReferenceType(), d->getType().getNonReferenceType());
        }
    }
    return false;
  };
  // a field of model B, in a path from *this or from a parameter of the
  // function that holds it (`bytes_`, `h.data`)
  auto holderRoot = [&](const Expr* e) {
    e = e->IgnoreParenImpCasts();
    if (isa<CXXThisExpr>(e)) return isa<CXXMethodDecl>(&fd_);
    const auto* d = dyn_cast<DeclRefExpr>(e);
    const auto* p = d != nullptr ? dyn_cast<ParmVarDecl>(d->getDecl()) : nullptr;
    return p != nullptr && p->getDeclContext() == &fd_ && p->getType()->isLValueReferenceType() &&
           modelBHolder(p->getType());
  };
  // a use of a holder that is no copy of it: a field read through it, or a
  // method of the program called on it (its own proof fits model B or not)
  auto holderUse = [&](const Expr* root) {
    const Stmt* c = root;
    const Stmt* p = parent(c);
    while (p != nullptr && (isa<ParenExpr>(p) || (isa<ImplicitCastExpr>(p) &&
                                                  cast<ImplicitCastExpr>(p)->getCastKind() == CK_NoOp))) {
      c = p;
      p = parent(c);
    }
    // `this` captured by a lambda (PORK_POST's [&]): no copy
    if (const auto* le = dyn_cast_or_null<LambdaExpr>(p)) {
      auto capture = le->capture_begin();
      for (const Expr* init : le->capture_inits()) {
        if (init == c) return capture->getCaptureKind() == LCK_This || capture->getCaptureKind() == LCK_ByRef;
        ++capture;
      }
      return false;
    }
    const auto* m = dyn_cast_or_null<MemberExpr>(p);
    if (m == nullptr || m->getBase() != c) return false;
    if (isa<FieldDecl>(m->getMemberDecl())) return true;
    const auto* method = dyn_cast<CXXMethodDecl>(m->getMemberDecl());
    return method != nullptr && !isTrustedCallee(*method) && objectMember(method);
  };
  bool fits = true;
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    if (s == nullptr || !fits) return;
    // A range-for over a vector of model B (a parameter, or a field of a
    // holder): the C loop goes by index up to its size, as `v[k]` does. Its
    // implicit range and iterators are no copy; only the init statement,
    // the loop variable and the body are walked.
    if (const auto* rf = dyn_cast<CXXForRangeStmt>(s)) {
      const Expr* r = rf->getRangeInit()->IgnoreParenImpCasts();
      bool inB = false;
      if (const auto* d = dyn_cast<DeclRefExpr>(r)) inB = modelBParam(d) != nullptr;
      else if (const auto* m = dyn_cast<MemberExpr>(r); m != nullptr && isa<FieldDecl>(m->getMemberDecl()))
        if (const auto* spec = modelBSeq(m->getType()); spec != nullptr && modelBVector(*spec))
          inB = holderRoot(m->getBase());
      if (inB) {
        walk(rf->getInit());
        if (const VarDecl* x = rf->getLoopVariable(); x != nullptr && mentionsVector(x->getType())) fits = false;
        walk(rf->getBody());
        return;
      }
    }
    // `bytes_`, `h.data`: a field of model B used in place
    if (const auto* m = dyn_cast<MemberExpr>(s); m != nullptr && isa<FieldDecl>(m->getMemberDecl())) {
      const auto* spec = modelBSeq(m->getType());
      if (spec != nullptr && modelBVector(*spec) && holderRoot(m->getBase())) {
        if (!inPlace(m)) fits = false;
        return;
      }
    }
    if (const auto* e = dyn_cast<Expr>(s); e != nullptr && !e->isTypeDependent() && holderRoot(e) &&
                                           !isa<ImplicitCastExpr, ParenExpr>(e)) {
      if (!holderUse(e) && !(isa<DeclRefExpr>(e) && inPlace(e))) fits = false;
      return;
    }
    if (const auto* ds = dyn_cast<DeclStmt>(s))
      for (const Decl* d : ds->decls())
        if (const auto* v = dyn_cast<VarDecl>(d); v != nullptr && mentionsVector(v->getType())) fits = false;
    if (const auto* e = dyn_cast<Expr>(s); e != nullptr && !e->isTypeDependent() && mentionsVector(e->getType())) {
      if (isa<ParenExpr>(e) || (isa<ImplicitCastExpr>(e) && cast<ImplicitCastExpr>(e)->getCastKind() == CK_NoOp)) {
        // checked at the parameter below
      } else if (const auto* d = dyn_cast<DeclRefExpr>(e); d != nullptr && modelBParam(d) != nullptr) {
        if (!inPlace(d)) fits = false;
      } else {
        fits = false;
      }
    }
    for (const Stmt* c : s->children()) walk(c);
  };
  walk(body);
  return fits;
}

// SLV-130: a std::span<T> or std::span<const T> parameter of dynamic
// extent, with integer elements (not bool or enum), that the body uses only
// in place: size, empty, [], at, front, back, subspan, first and last on it,
// or passed on as a span to a function of the program. Its data is the
// caller's object, a pointer in C in both models, so in model B it can be an
// object of exactly size elements, which the body may write as it writes a
// std::vector of model B: every bit pattern of the element is a value.
bool Translator::modelBSpan(const ParmVarDecl& p) const {
  const auto* spec = silverSpanSpec(p.getType().getNonReferenceType());
  if (spec == nullptr || spanExtent(*spec)) return false;
  QualType et = spanElement(*spec).getCanonicalType();
  if (!et->isIntegerType() || et->isBooleanType() || et->isEnumeralType()) return false;
  const Stmt* body = fd_.getBody();
  if (body == nullptr) return false;
  ParentMap pm(const_cast<Stmt*>(body));
  auto up = [&](const Stmt* s) {
    const Stmt* c = s;
    const Stmt* q = pm.getParent(const_cast<Stmt*>(c));
    while (q != nullptr && (isa<ParenExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr>(q) ||
                            (isa<ImplicitCastExpr>(q) && (cast<ImplicitCastExpr>(q)->getCastKind() == CK_NoOp ||
                                                          cast<ImplicitCastExpr>(q)->getCastKind() == CK_LValueToRValue)))) {
      c = q;
      q = pm.getParent(const_cast<Stmt*>(c));
    }
    return std::pair{c, q};
  };
  // an argument of a call to a function of the program whose parameter is
  // a span of the same type (by value or by const reference)
  auto passedOn = [&](const Stmt* c, const Stmt* q) {
    const auto* call = dyn_cast_or_null<CallExpr>(q);
    if (call == nullptr || isa<CXXMemberCallExpr, CXXOperatorCallExpr>(call)) return false;
    const FunctionDecl* callee = call->getDirectCallee();
    if (callee == nullptr || isTrustedCallee(*callee)) return false;
    for (unsigned i = 0; i < call->getNumArgs() && i < callee->getNumParams(); ++i)
      if (call->getArg(i) == c) {
        QualType pt = callee->getParamDecl(i)->getType();
        if (pt->isReferenceType() && !pt.getNonReferenceType().isConstQualified()) return false;
        return ctx_.hasSameUnqualifiedType(pt.getNonReferenceType(), p.getType().getNonReferenceType());
      }
    return false;
  };
  // SLV-189: a precondition that allows at most the model's size already
  // puts every input in the proof; a range-for then keeps model A.
  std::optional<std::uint64_t> most = contractOf_ == nullptr ? preSizeBound(fd_, p, ctx_) : std::nullopt;
  const bool preBounded = most && *most <= options_.vectorBound;
  bool fits = true;
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    if (s == nullptr || !fits) return;
    // A range-for over the span proved by induction (SLV-125): the C loop
    // goes by index up to its size, as `p[k]` does, and needs no bound.
    // Its implicit range and iterators are no copy; only the init statement
    // and the body are walked. An unrolled one keeps the bound of model A.
    if (const auto* rf = dyn_cast<CXXForRangeStmt>(s)) {
      const auto* d = dyn_cast<DeclRefExpr>(rf->getRangeInit()->IgnoreParenImpCasts());
      if (d != nullptr && d->getDecl() == &p && !preBounded && (induction(*rf) || genericRange(*rf))) {
        walk(rf->getInit());
        walk(rf->getBody());
        return;
      }
    }
    if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == &p) {
      auto [c, q] = up(d);
      bool ok = false;
      if (const auto* m = dyn_cast_or_null<MemberExpr>(q); m != nullptr && m->getBase() == c) {
        const auto* call = dyn_cast_or_null<CXXMemberCallExpr>(pm.getParent(const_cast<MemberExpr*>(m)));
        static const std::set<std::string> fine = {"size",  "empty",   "operator[]", "at",
                                                   "front", "back",    "subspan",    "first", "last"};
        ok = call != nullptr && call->getCallee()->IgnoreParens() == m && call->getMethodDecl() != nullptr &&
             fine.contains(memberName(*call->getMethodDecl()));
      } else if (const auto* oc = dyn_cast_or_null<CXXOperatorCallExpr>(q)) {
        ok = oc->getOperator() == OO_Subscript && oc->getNumArgs() == 2 && oc->getArg(0) == c;
      } else if (const auto* ce = dyn_cast_or_null<CXXConstructExpr>(q)) {
        // a copy of the span as an argument
        if (ce->getNumArgs() == 1 && ce->getArg(0) == c && ce->getConstructor()->isCopyOrMoveConstructor()) {
          auto [c2, q2] = up(ce);
          ok = passedOn(c2, q2);
        }
      } else if (const auto* le = dyn_cast_or_null<LambdaExpr>(q)) {
        auto capture = le->capture_begin();
        for (const Expr* init : le->capture_inits()) {
          if (init == c) ok = capture->getCaptureKind() == LCK_ByRef;
          ++capture;
        }
      } else {
        ok = passedOn(c, q);
      }
      if (!ok) fits = false;
    }
    for (const Stmt* c : s->children()) walk(c);
  };
  walk(body);
  return fits;
}

// The macros of model B, once in a program. PORK_VECTOR_B is defined by
// the core for the proof in model B; the fuzzer runs model A.
void Translator::needModelB() {
  if (std::ranges::any_of(out_.decls, [](const auto& d) { return d.first == "pork_model_b"; })) return;
  out_.decls.emplace_back("proto:malloc", "void *malloc(unsigned long);\n");
  out_.decls.emplace_back(
      "pork_model_b",
      "#ifdef PORK_VECTOR_B\n"
      "#define PORK_VB_FITS(v) ((v).size <= 9223372036854775807ul / sizeof((v).data[0]))\n"
      "#define PORK_VB_INPUT(v, T) do { __CPROVER_assume((v).size <= 9223372036854775807ul / sizeof(T)); "
      "(v).data = (T *)malloc((v).size * sizeof(T)); __CPROVER_assume((v).data != 0); } while (0)\n"
      "#define PORK_VB_ONLY_A __CPROVER_assert(0, \"pork: an operation of model A in model B\")\n"
      "#else\n"
      "#define PORK_VB_FITS(v) ((v).size <= PORK_BOUND)\n"
      "#define PORK_VB_INPUT(v, T) __CPROVER_assume((v).size <= PORK_BOUND)\n"
      "#define PORK_VB_ONLY_A ((void)0)\n"
      "#endif\n");
}

// SLV-116: a path is its text, a bounded char sequence like std::string.
// Only the representation: copies, moves and members of a class; every
// path operation is declined (not translated yet).
Text Translator::pathStruct() {
  std::string name = "struct pork_path";
  out_.assumptions.insert("std::filesystem::path size <= " + std::to_string(options_.vectorBound));
  out_.bounded = true;
  otherBound_ = true;
  if (types_.contains(name)) return name;
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n  char data[" + arrayCap() +
                                    "];\n};\n");
  return name;
}

Text Translator::vectorStruct(const ClassTemplateSpecializationDecl& spec) {
  std::string name = "struct v_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  TRY(et, cType(optionalValue(spec)));  // första templateargumentet: elementtypen
  const std::optional<std::uint64_t> inplaceCap = inplaceCapacity(spec);
  if (inplaceVectorSpec(&spec) != nullptr && (!inplaceCap || *inplaceCap == 0))
    return fail("type " + recordName(spec) + " with no capacity (not translated yet)");
  types_.insert(name);
  const std::string seq = sequenceName(spec);
  // SLV-147: an inplace_vector of at most N elements (N <= --vector-bound)
  // is all of its values: no bound.
  if (!inplaceCap || *inplaceCap > options_.vectorBound) {
    out_.assumptions.insert(seq + " size <= " + std::to_string(options_.vectorBound));
    out_.bounded = true;
  }
  // SLV-130: in model B the data is an object of its own (PORK_VB_INPUT).
  const bool modelB = modelBVector(spec);
  if (inplaceCap) {
    if (*inplaceCap > options_.vectorBound) otherBound_ = true;
    out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n  " + et + " data[" + seqArray(spec) + "];\n};\n");
  } else if (modelB) {
    needModelB();
    out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n#ifdef PORK_VECTOR_B\n  " + et +
                                      " *data;\n#else\n  " + et + " data[" + arrayCap() + "];\n#endif\n" + heapVectorField(spec) + "};\n");
  } else {
    otherBound_ = true;
    out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n  " + et + " data[" + arrayCap() + "];\n" + heapVectorField(spec) + "};\n");
  }
  const std::string onlyA = modelB ? "  PORK_VB_ONLY_A;\n" : "";
  // Hjälpare för objekt som inte är en väg (t.ex. ett returvärde).
  std::string h = optionalHelper(name);
  auto helper = [&](const std::string& op, const std::string& params, const std::string& cond,
                    const std::string& index) {
    out_.decls.emplace_back(
        h + "__" + ident(op),
        "static " + et + " " + h + "__" + ident(op) + "(" + name + " o" + params + ")\n{\n  __CPROVER_assert(" +
            cond + ", " + quoted(vectorMessage(seq, op)) + ");\n  return o.data[" + index + "];\n}\n");
  };
  helper("operator[]", ", unsigned long i", "i < o.size", "i");
  helper("at", ", unsigned long i", "i < o.size", "i");
  helper("front", "", "o.size > 0", "0");
  helper("back", "", "o.size > 0", "o.size - 1");
  // assign(n, x) utan kontroll (den står vid anropet, med C++-raden). Loopen
  // stannar vid N även om kontrollen fallerar (cbmc fortsätter efter en
  // assert), så data aldrig skrivs utanför.
  out_.decls.emplace_back(
      h + "__assign",
      "static void " + h + "__assign(" + name + "* o, unsigned long n, " + et + " x)\n{\n" +
          onlyA + "  for (unsigned long i = 0; i < n && i < " + bound() + "; ++i)\n    o->data[i] = x;\n  o->size = n <= " +
          bound() + " ? n : " + bound() + ";\n}\n");
  // resize(n, x): nya element [size, n) får x. Samma gräns som assign.
  out_.decls.emplace_back(
      h + "__resize",
      "static void " + h + "__resize(" + name + "* o, unsigned long n, " + et + " x)\n{\n" +
          onlyA + "  for (unsigned long i = o->size; i < n && i < " + bound() + "; ++i)\n    o->data[i] = x;\n  o->size = n <= " +
          bound() + " ? n : " + bound() + ";\n}\n");
  if (seq == "std::string") {
    // replace(pos, count, x) med r = min(count, size - pos) uträknat vid
    // anropet, och kontrollerna där (C++-raden). Looparna stannar vid N.
    out_.decls.emplace_back(
        h + "__replace", "static void " + h + "__replace(" + name + "* o, unsigned long p, unsigned long r, " + name +
                             " x)\n{\n  if (p > o->size || r > o->size - p) return;\n  " + name + " t = *o;\n" +
                             "  for (unsigned long i = 0; i < x.size && p + i < " + bound() + "; ++i)\n" +
                             "    t.data[p + i] = x.data[i];\n" +
                             "  for (unsigned long i = p + r; i < o->size && i - r + x.size < " + bound() + "; ++i)\n" +
                             "    t.data[i - r + x.size] = o->data[i];\n" +
                             "  unsigned long n = o->size - r + x.size;\n  t.size = n <= " + bound() + " ? n : " + bound() +
                             ";\n  *o = t;\n}\n");
    // Lika: samma längd och samma tecken. append utan kontroll (den står
    // vid anropet, med C++-raden); loopen stannar vid N.
    out_.decls.emplace_back(
        h + "__eq", "static _Bool " + h + "__eq(" + name + " a, " + name + " b)\n{\n" +
                        "  if (a.size != b.size) return 0;\n  for (unsigned long i = 0; i < a.size && i < " + bound() +
                        "; ++i)\n    if (a.data[i] != b.data[i]) return 0;\n  return 1;\n}\n");
    out_.decls.emplace_back(
        h + "__append", "static void " + h + "__append(" + name + "* o, " + name + " x)\n{\n" +
                            "  for (unsigned long i = 0; i < x.size && o->size < " + bound() +
                            "; ++i)\n    o->data[o->size++] = x.data[i];\n}\n");
  }
  return name;
}

// "abc" som std::string: en sammansatt literal. Längre än N: fyndet att
// strängen inte ryms, och bara de första N tecknen. Literalen når strängen
// genom en const char*-parameter, så den slutar vid första NUL ("a\0b" är "a").
Text Translator::stringLiteral(const ClassTemplateSpecializationDecl& spec, const StringLiteral& lit) {
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  llvm::StringRef bytes = lit.getBytes();
  bytes = bytes.take_until([](char ch) { return ch == '\0'; });
  std::size_t n = std::min<std::size_t>(bytes.size(), capacity());
  std::string data;
  for (std::size_t i = 0; i < n; ++i)
    data += (i ? ", " : "") + std::to_string(static_cast<int>(static_cast<signed char>(bytes[i])));
  std::string value = "((" + name + "){" + std::to_string(n) + "ul, {" + (data.empty() ? "0" : data) + "}})";
  if (bytes.size() <= capacity()) return value;
  return "(PORK_LIMIT(0, " + quoted(vectorGrowMessage("std::string")) + "), " + value + ")";
}

// Ett argument som std::string: en sträng, eller en literal (till const char*).
// SLV-45: another `const char*` is the C string it points at.
Text Translator::stringArg(const ClassTemplateSpecializationDecl& spec, const Expr* e) {
  if (const auto* lit = dyn_cast<StringLiteral>(e->IgnoreParenImpCasts())) return stringLiteral(spec, *lit);
  if (cStringPointer(e->getType())) {
    if (const Expr* str = cStringOf(e)) return stringFromCString(spec, str, nullptr);
    return stringFromCPointer(spec, e);
  }
  if (stringSpec(e->getType()) == nullptr) return fail("std::string operand of type " + e->getType().getAsString());
  return expr(e);
}

// o += x: längden kontrolleras vid anropet (C++-raden). The result is o
// itself, an lvalue ([string.op.append] returns *this), so that
// `(s += x).size()` reads the appended string. o is a path (the callers
// refuse a temporary), so taking its address again evaluates nothing.
Text Translator::stringAppend(const ClassTemplateSpecializationDecl& spec, const std::string& o, const std::string& x) {
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  std::string h = optionalHelper(name);
  return "(*({ " + name + " pork_sx = " + x + "; PORK_LIMIT(" + o + ".size + pork_sx.size <= " + bound() +
         ", " + quoted(vectorGrowMessage("std::string")) + "); " + h + "__append(&" + o + ", pork_sx); &(" + o +
         "); }))";
}

// contracts/pork_string.h (kPorkStringC) en gång i programmet: sökning och
// ordning för std::string och std::string_view, testade mot libstdc++
// (tests/unit/PorkStringTest.cpp).
void Translator::needStringHelpers() {
  const std::string key = "pork_string_h";
  if (std::ranges::none_of(out_.decls, [&](const auto& d) { return d.first == key; }))
    out_.decls.emplace_back(key, std::string(kPorkStringC) + "\n");
}

// `CT var = x; ` för en teckenföljd som operand: en std::string, en
// std::string_view eller en strängliteral (som sträng när objektet är en
// sträng, `spec`, annars som en vy av typen `viewType`).
Text Translator::seqDecl(const Expr* e, const ClassTemplateSpecializationDecl* spec, QualType viewType, const std::string& var) {
  if (const auto* lit = dyn_cast<StringLiteral>(e->IgnoreParenImpCasts())) {
    if (spec != nullptr) {
      TRY(t, cType(ctx_.getCanonicalTagType(spec)));
      TRY(x, stringLiteral(*spec, *lit));
      return t + " " + var + " = " + x + "; ";
    }
    TRY(t, cType(viewType));
    TRY(x, viewLiteral(viewType, *lit));
    return t + " " + var + " = " + x + "; ";
  }
  QualType t = e->getType().getNonReferenceType().getUnqualifiedType();
  if (stringSpec(t) == nullptr && viewSpec(t) == nullptr)
    return fail("operand of type " + e->getType().getAsString() + " (expected a string, a string_view or a literal)");
  TRY(ct, cType(t));
  TRY(x, expr(e));
  return ct + " " + var + " = " + x + "; ";
}

// compare(x) och compare(pos, n, x) på en sträng eller en vy ([string.compare],
// [string.view.ops]), x en sträng, en vy eller en literal: ett int med samma
// tecken som den lexikografiska ordningen; beloppet är ospecificerat och därför
// godtyckligt. compare(pos, n, x) jämför substr(pos, n) och kastar
// std::out_of_range om pos > size() (SLV-43). nullopt för andra överlagringar.
std::optional<Text> Translator::compareCall(const CallExpr& c, const Expr* object, unsigned first,
                                const ClassTemplateSpecializationDecl* spec) {
  unsigned nargs = c.getNumArgs() - first;
  if (nargs != 1 && nargs != 3) return std::nullopt;
  QualType ot = objectType(object);
  QualType viewType = viewSpec(ot) != nullptr ? ot : QualType();
  std::string type = viewType.isNull() ? "std::string" : "std::string_view";
  auto ct = cType(ot);
  if (!ct) return Text(std::unexpected(ct.error()));
  auto o = objectExpr(object);
  if (!o) return o;
  std::string k = std::to_string(++loops_);
  std::string w = "pork_co" + k, x = "pork_cx" + k, p = "pork_cp" + k, n = "pork_cn" + k, sign = "pork_cs" + k,
              r = "pork_cr" + k;
  auto d = seqDecl(c.getArg(first + nargs - 1), viewType.isNull() ? spec : nullptr, viewType, x);
  if (!d) return d;
  std::string sub = w + ".data, " + w + ".size";
  std::string range;
  if (nargs == 3) {
    auto pos = expr(c.getArg(first));
    if (!pos) return pos;
    auto cnt = expr(c.getArg(first + 1));
    if (!cnt) return cnt;
    range = "unsigned long " + p + " = (unsigned long)(" + *pos + "); unsigned long " + n + " = (unsigned long)(" +
            *cnt + "); __CPROVER_assert(" + p + " <= " + w + ".size, " +
            quoted(type + "::compare throws std::out_of_range: pos > size()") + "); if (" + p + " > " + w +
            ".size) " + p + " = " + w + ".size; if (" + n + " > " + w + ".size - " + p + ") " + n + " = " + w +
            ".size - " + p + "; ";
    sub = w + ".data + " + p + ", " + n;
  }
  needStringHelpers();
  return Text("({ " + *ct + " " + w + " = " + *o + "; " + *d + range + "int " + sign + " = pork_s_compare(" + sub +
              ", " + x + ".data, " + x + ".size); int " + r + " = " + nondet("int") + "; __CPROVER_assume(" + sign +
              " < 0 ? " + r + " < 0 : " + sign + " > 0 ? " + r + " > 0 : " + r + " == 0); " + r + "; })");
}

// find, rfind, find_first_of, find_first_not_of, find_last_of,
// find_last_not_of, contains, starts_with, ends_with på en sträng eller en vy
// ([string.find], [string.view.find], [string.starts.with] ...): ett tecken
// eller en teckenföljd, och en position (standard 0, för rfind npos). Inga
// förvillkor. nullopt för andra medlemmar och överlagringar.
std::optional<Text> Translator::searchCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                               const ClassTemplateSpecializationDecl* spec) {
  std::string member = memberName(md);
  if (member == "compare") return compareCall(c, object, first, spec);
  static const std::set<std::string> members = {"find",          "rfind",           "find_first_of",
                                                "find_first_not_of", "find_last_of", "find_last_not_of",
                                                "contains",      "starts_with",     "ends_with"};
  bool ofSet = member.starts_with("find_first_") || member.starts_with("find_last_");
  bool fromBack = member == "rfind" || member.starts_with("find_last_");
  if (!members.contains(member)) return std::nullopt;
  unsigned nargs = c.getNumArgs() - first;
  auto given = [&](unsigned i) { return i < nargs && !isa<CXXDefaultArgExpr>(c.getArg(first + i)); };
  bool takesPos = member == "find" || member == "rfind" || ofSet;
  if (nargs < 1 || nargs > (takesPos ? 2u : 1u)) return std::nullopt;
  QualType ot = objectType(object);
  QualType viewType = viewSpec(ot) != nullptr ? ot : QualType();
  auto ct = cType(ot);
  if (!ct) return Text(std::unexpected(ct.error()));
  auto o = objectExpr(object);
  if (!o) return o;
  std::string k = std::to_string(++loops_);
  std::string w = "pork_so" + k, x = "pork_sx" + k, pv = "pork_sp" + k;
  const Expr* arg = c.getArg(first);
  bool isChar = arg->getType()->isAnyCharacterType();
  std::string decl;
  if (isChar) {
    auto v = expr(arg);
    if (!v) return v;
    decl = "char " + x + " = (char)(" + *v + "); ";
  } else {
    auto d = seqDecl(arg, viewType.isNull() ? spec : nullptr, viewType, x);
    if (!d) return d;
    decl = *d;
  }
  std::string pos = fromBack ? "PORK_NPOS" : "0ul";
  if (given(1)) {
    auto v = expr(c.getArg(first + 1));
    if (!v) return v;
    pos = "(unsigned long)(" + *v + ")";
  }
  needStringHelpers();
  std::string hay = w + ".data, " + w + ".size, ";
  std::string needle = isChar ? x : x + ".data, " + x + ".size";
  std::string call;
  if (member == "starts_with" || member == "ends_with") {
    call = isChar ? "(" + w + ".size > 0 && " + w + ".data[" + (member == "starts_with" ? "0" : w + ".size - 1") +
                        "] == " + x + ")"
                  : "(_Bool)pork_s_" + member + "(" + hay + needle + ")";
  } else if (ofSet) {
    // A single char is a set of one ([string.find]: the char overloads
    // search for basic_string(1, c)).
    std::string set = isChar ? "&" + x + ", 1ul" : needle;
    bool want = !member.ends_with("_not_of");
    call = std::string(fromBack ? "pork_s_find_last_in(" : "pork_s_find_first_in(") + hay + set + ", " + pv +
           ", " + (want ? "1" : "0") + ")";
  } else {
    std::string fn = std::string("pork_s_") + (member == "rfind" ? "rfind" : "find") + (isChar ? "_char" : "");
    call = fn + "(" + hay + needle + ", " + pv + ")";
    if (member == "contains") call = "(" + call + " != PORK_NPOS)";
  }
  return Text("({ " + *ct + " " + w + " = " + *o + "; " + decl + "unsigned long " + pv + " = " + pos + "; " + call +
              "; })");
}

// substr(pos, count) på en sträng ([string.substr]): out_of_range om pos >
// size() (ett kast, SLV-43), annars de min(count, size() - pos) tecknen från
// pos i en ny sträng.
Text Translator::stringSubstr(const CallExpr& c, const Expr* object, unsigned first, const ClassTemplateSpecializationDecl& spec) {
  unsigned nargs = c.getNumArgs() - first;
  auto given = [&](unsigned i) { return i < nargs && !isa<CXXDefaultArgExpr>(c.getArg(first + i)); };
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  TRY(o, objectExpr(object));
  TRY(z, zero(ctx_.getCanonicalTagType(&spec)));
  std::string pos = "0ul", count = "(unsigned long)-1";
  if (given(0)) {
    TRY(x, expr(c.getArg(first)));
    pos = "(unsigned long)(" + x + ")";
  }
  if (given(1)) {
    TRY(x, expr(c.getArg(first + 1)));
    count = "(unsigned long)(" + x + ")";
  }
  return substrValue(name, z, o, pos, count, "std::string::substr throws std::out_of_range: pos > size()");
}

// Delsträngen [pos, pos + min(count, size - pos)) av o; pos > size är ett kast.
Text Translator::substrValue(const std::string& name, const std::string& z, const std::string& o, const std::string& pos,
                 const std::string& count, const std::string& message) {
  std::string k = std::to_string(++loops_);
  std::string w = "pork_bw" + k, p = "pork_bp" + k, r = "pork_br" + k, t = "pork_bt" + k, i = "pork_bi" + k;
  return "({ " + name + " " + w + " = " + o + "; unsigned long " + p + " = " + pos + "; __CPROVER_assert(" + p +
         " <= " + w + ".size, " + quoted(message) + "); if (" +
         p + " > " + w + ".size) " + p + " = " + w + ".size; unsigned long " + r + " = " + w + ".size - " + p +
         "; if (" + count + " < " + r + ") " + r + " = " + count + "; " + name + " " + t + " = " + z +
         "; for (unsigned long " + i + " = 0; " + i + " < " + r + "; ++" + i + ") " + t + ".data[" + i + "] = " +
         w + ".data[" + p + " + " + i + "]; " + t + ".size = " + r + "; " + t + "; })";
}

// a < b, a <= b, a > b, a >= b för två strängar eller två vyer (lexikografiskt,
// tecken som unsigned char).
Text Translator::seqOrder(OverloadedOperatorKind op, const std::string& ct, const std::string& x, const std::string& y) {
  needStringHelpers();
  const char* rel = op == OO_Less ? " < 0" : op == OO_LessEqual ? " <= 0" : op == OO_Greater ? " > 0"
                    : op == OO_GreaterEqual ? " >= 0" : "";
  std::string k = std::to_string(++loops_);
  std::string a = "pork_oa" + k, b = "pork_ob" + k;
  // <=> (SLV-60): libstdc++ ger compare() <=> 0, alltså tecknet, som strong_ordering.
  std::string cast = op == OO_Spaceship ? "(signed char)" : "";
  return "({ " + ct + " " + a + " = " + x + "; " + ct + " " + b + " = " + y + "; " + cast + "(pork_s_compare(" + a +
         ".data, " + a + ".size, " + b + ".data, " + b + ".size)" + rel + "); })";
}

// SLV-47/55: r = min(cnt, size - pos) tecken vid pos byts mot x; pos > size
// kastar std::out_of_range (SLV-43), resultatet ska rymmas. Värdet är strängen.
Text Translator::stringReplace(const ClassTemplateSpecializationDecl& spec, const Expr* object, const std::string& pos,
                   const std::string& cnt, const std::string& x, const std::string& member) {
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  TRY(o, objectExpr(object));
  std::string k = std::to_string(++loops_);
  std::string p = "pork_rp" + k, n = "pork_rc" + k, v = "pork_rx" + k, r = "pork_rr" + k;
  return "({ unsigned long " + p + " = (unsigned long)(" + pos + "); unsigned long " + n + " = (unsigned long)(" +
         cnt + "); " + name + " " + v + " = " + x + "; __CPROVER_assert(" + p + " <= " + o + ".size, " +
         quoted("std::string::" + member + " throws std::out_of_range: pos > size()") + "); unsigned long " + r +
         " = " + p + " <= " + o + ".size ? (" + n + " < " + o + ".size - " + p + " ? " + n + " : " + o + ".size - " +
         p + ") : 0; PORK_LIMIT(" + o + ".size - " + r + " + " + v + ".size <= " + bound() + ", " +
         quoted(vectorGrowMessage("std::string")) + "); " + optionalHelper(name) + "__replace(&" + o + ", " + p +
         ", " + r + ", " + v + "); " + o + "; })";
}

// SLV-169: std::to_string of an integer is the text sprintf gives with
// "%d", "%ld", "%lld", "%u", "%lu" or "%llu" ([string.conversions]): the
// digits, with '-' first for a negative value. Straight-line C, no loop:
// at most 20 digits.
std::optional<Text> Translator::toStringCall(const CallExpr& c, const FunctionDecl& callee) {
  if (pork::library::projectDeclaration(callee) || callee.getNumParams() != 1 || c.getNumArgs() != 1) return std::nullopt;
  const std::string q = callee.getQualifiedNameAsString();
  if (q != "std::to_string" && q != "std::__cxx11::to_string") return std::nullopt;
  QualType pt = callee.getParamDecl(0)->getType().getCanonicalType();
  if (!pt->isIntegerType()) return Text(fail("std::to_string of a floating-point number (not translated yet)"));
  QualType st = c.getType().getCanonicalType();
  if (stringSpec(st) == nullptr) return Text(fail("std::to_string with this result (not translated yet)"));
  TRY(name, cType(st));
  TRY(z, zero(st));
  TRY(pct, cType(pt));
  TRY(x, convertedTo(c.getArg(0), pt));
  const bool sign = pt->isSignedIntegerType();
  std::string k = std::to_string(++loops_);
  std::string v = "pork_tv" + k, s = "pork_ts" + k, b = "pork_tb" + k, n = "pork_tn" + k, m = "pork_tm" + k;
  std::string out = "({ " + pct + " " + v + " = " + x + "; " + name + " " + s + " = " + z + "; char " + b +
                    "[21]; unsigned long " + n + " = 0; unsigned long long " + m + " = " +
                    (sign ? v + " < 0 ? 0ull - (unsigned long long)" + v + " : (unsigned long long)" + v
                          : "(unsigned long long)" + v) +
                    "; ";
  for (int d = 0; d < 20; ++d)
    out += std::string(d == 0 ? "" : "if (" + m + " != 0ull) ") + "{ " + b + "[" + n + "] = (char)('0' + (int)(" + m +
           " % 10ull)); " + n + " = " + n + " + 1; " + m + " = " + m + " / 10ull; } ";
  if (sign) out += "if (" + v + " < 0) { " + b + "[" + n + "] = '-'; " + n + " = " + n + " + 1; } ";
  out += "PORK_LIMIT(" + n + " <= " + bound() + ", " + quoted(vectorGrowMessage("std::string")) + "); ";
  for (int d = 0; d < 21; ++d) {
    std::string i = std::to_string(d) + "ul";
    out += "if (" + i + " < " + n + " && " + i + " < " + bound() + ") " + s + ".data[" + i + "] = " + b + "[" + n +
           " - 1ul - " + i + "]; ";
  }
  return Text(out + s + ".size = " + n + " <= " + bound() + " ? " + n + " : " + bound() + "; " + s + "; })");
}

// SLV-169: std::stoi, stol, stoll, stoul, stoull, stof, stod and stold of a
// std::string ([string.conversions]). The value is any value of the result
// type; the call throws std::invalid_argument when no number can be read
// (always for empty text) and std::out_of_range when it does not fit. Each
// throw goes to a handler that catches it, or is a run-time error. A null
// pos (the default) is dropped; pos = &n of a variable gets the number of
// characters read, 1 to s.size(). The base of the integer forms must be 0
// or 2 to 36: strtol leaves the end pointer unset for another
// ([c.strings] via C's strtol), which libstdc++ then reads.
std::optional<Text> Translator::stoCall(const CallExpr& c, const FunctionDecl& callee) {
  if (pork::library::projectDeclaration(callee) || !pork::library::inStdNamespace(callee) ||
      callee.getIdentifier() == nullptr)
    return std::nullopt;
  static const std::set<std::string> names = {"stoi", "stol", "stoll", "stoul", "stoull", "stof", "stod", "stold"};
  const std::string fn = callee.getName().str();
  if (!names.contains(fn) || c.getNumArgs() < 1 || c.getNumArgs() > 3 || callee.getNumParams() != c.getNumArgs())
    return std::nullopt;
  const std::string name = "std::" + fn;
  QualType st = callee.getParamDecl(0)->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
  if (stringSpec(st) == nullptr) return Text(fail(name + " of a wide string (not translated yet)"));
  QualType rt = c.getType().getCanonicalType();
  TRY(sname, cType(st));
  TRY(rname, cType(rt));
  TRY(sx, expr(c.getArg(0)));
  std::string k = std::to_string(++loops_);
  std::string sv = "pork_sts" + k, r = "pork_str" + k;
  std::string out = "({ " + sname + " " + sv + " = " + sx + "; ";
  std::string pos;
  if (c.getNumArgs() >= 2) {
    const Expr* p = c.getArg(1);
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(p)) p = d->getExpr();
    if (!p->IgnoreParenImpCasts()->isNullPointerConstant(ctx_, Expr::NPC_ValueDependentIsNotNull)) {
      const auto* amp = dyn_cast<UnaryOperator>(p->IgnoreParenImpCasts());
      const auto* dr = amp != nullptr && amp->getOpcode() == UO_AddrOf
                           ? dyn_cast<DeclRefExpr>(amp->getSubExpr()->IgnoreParens())
                           : nullptr;
      const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      if (vd == nullptr || vd->getType()->isReferenceType())
        return Text(fail(name + " with a pos other than nullptr or &n of a variable (not translated yet)"));
      TRY(pv, expr(amp->getSubExpr()));
      pos = pv;
    }
  }
  if (c.getNumArgs() == 3) {
    const Expr* b = c.getArg(2);
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(b)) b = d->getExpr();
    TRY(bx, expr(b));
    std::string bv = "pork_stb" + k;
    out += "int " + bv + " = " + bx + "; " +
           check(bv + " == 0 || (" + bv + " >= 2 && " + bv + " <= 36)",
                 "precondition of '" + name + "': base == 0 || (2 <= base && base <= 36)") +
           "; ";
  }
  out += check("!(" + nondet("_Bool") + " || " + sv + ".size == 0ul)",
               name + " throws std::invalid_argument: no number at the start of the text (std::from_chars "
                      "reports this without an exception)",
               "std::invalid_argument") +
         "; ";
  out += check("!" + nondet("_Bool"),
               name + " throws std::out_of_range: the number does not fit (std::from_chars reports this without "
                      "an exception)",
               "std::out_of_range") +
         "; ";
  if (!pos.empty())
    out += pos + " = " + nondet("unsigned long") + "; __CPROVER_assume(" + pos + " >= 1ul && " + pos + " <= " + sv +
           ".size); ";
  out += rname + " " + r + " = " + nondet(rname) + "; " + r + "; })";
  return Text(out);
}

// SLV-235: std::any as whether it holds a value and a tag for the type of
// the value (0 when empty). The tag of a type is a hash of its canonical
// name, the same in every function of the program. What the value is,
// is not in the model.
Text Translator::anyStruct() {
  std::string name = "struct pork_any";
  if (types_.contains(name)) return name;
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n  _Bool has;\n  unsigned long type;\n};\n");
  return name;
}

// SLV-235: std::any_cast<T>(a) of a std::any by value, with T an
// arithmetic or enumeration type: if a is empty or holds another type it
// throws std::bad_any_cast, to a handler or else a run-time error.
// Otherwise its value is any value of T. any_cast<T>(&a), which gives a
// pointer, is not translated yet.
std::optional<Text> Translator::anyCast(const CallExpr& c, const FunctionDecl& callee) {
  if (callee.getIdentifier() == nullptr || callee.getName() != "any_cast" || !library::inStdNamespace(callee) ||
      c.getNumArgs() != 1)
    return std::nullopt;
  const Expr* a = c.getArg(0);
  if (!anyType(a->getType())) {
    if (a->getType()->isPointerType() && anyType(a->getType()->getPointeeType()))
      return Text(fail("std::any_cast of a pointer to std::any (not translated yet)"));
    return std::nullopt;
  }
  QualType rt = callee.getReturnType();
  if (rt->isReferenceType()) return Text(fail("std::any_cast to a reference type (not translated yet)"));
  QualType t = rt.getCanonicalType().getUnqualifiedType();
  if (!t->isArithmeticType() && !t->isEnumeralType())
    return Text(fail("std::any_cast to a type that is not arithmetic or an enumeration (not translated yet)"));
  TRY(av, expr(a));
  TRY(ct, cType(t));
  TRY(at, cType(a->getType().getNonReferenceType().getUnqualifiedType()));
  std::string k = std::to_string(++loops_), x = "pork_any" + k;
  std::string tag = "(0x" + hash8(t.getAsString()) + "ul + 1ul)";
  return Text("({ " + at + " " + x + " = " + av + "; " +
              check(x + ".has && " + x + ".type == " + tag,
                    "std::any_cast throws std::bad_any_cast: the std::any is empty or holds another type",
                    "std::bad_any_cast") +
              "; " + nondet(ct) + "; })");
}

// SLV-237: std::error_code as its value; the category is not in the
// model. A default-constructed code is 0.
Text Translator::errorCodeStruct() {
  std::string name = "struct pork_ec";
  if (types_.contains(name)) return name;
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n  int val;\n};\n");
  return name;
}

// SLV-237: value(), operator bool and clear() of a std::error_code.
std::optional<Text> Translator::errorCodeMember(const CallExpr& c, const CXXMethodDecl& md, const Expr* object,
                                                unsigned first) {
  std::string m = memberName(md);
  if (c.getNumArgs() != first || isThis(object)) return std::nullopt;
  if (m == "value") {
    TRY(o, objectExpr(object));
    return Text("(" + o + ").val");
  }
  if (m == "operator bool") {
    TRY(o, objectExpr(object));
    return Text("((" + o + ").val != 0)");
  }
  if (m == "clear" && isPath(object)) {
    TRY(o, objectExpr(object));
    return Text("((" + o + ").val = 0)");
  }
  return std::nullopt;
}

// SLV-237: the operations on a std::filesystem::path that read its text.
// empty() and string() are exact. filename(), extension(), stem() and
// parent_path() give some path no longer than the path ([fs.path.decompose]
// takes a part of its text), and p / q some path at least as long as q
// and at most p, a separator and q ([fs.path.append]). Which text they
// hold is not computed. A result past the model's bound is the model's
// limit (SLV-105).
std::optional<Text> Translator::pathCall(const CallExpr& c, const FunctionDecl& callee) {
  // Only the library's own functions: an operator/ of the program over
  // paths is its own body.
  if (!pork::library::systemDeclaration(callee)) return std::nullopt;
  if (callee.getIdentifier() == nullptr && callee.getOverloadedOperator() != OO_Slash) return std::nullopt;
  const auto* md = dyn_cast<CXXMethodDecl>(&callee);
  const Expr* object = nullptr;
  unsigned first = 0;
  if (md != nullptr && !md->isStatic()) {
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c)) object = mc->getImplicitObjectArgument();
    if (object == nullptr || pathDecl(objectType(object)) == nullptr) return std::nullopt;
  }
  std::string k = std::to_string(++loops_);
  if (object != nullptr) {
    std::string m = memberName(*md);
    if (c.getNumArgs() != first) return std::nullopt;
    if (m == "empty") {
      TRY(o, objectExpr(object));
      return Text("((" + o + ").size == 0)");
    }
    if (m == "string" || m == "native") {
      QualType rt = c.getType().getNonReferenceType().getUnqualifiedType();
      if (stringSpec(rt) == nullptr) return std::nullopt;
      TRY(st, cType(rt));
      TRY(o, objectExpr(object));
      std::string s = "pork_ps" + k, i = "pork_pi" + k, p = "pork_pp" + k;
      return Text("({ struct pork_path " + p + " = " + o + "; " + st + " " + s + "; unsigned long " + i + "; " + s +
                  ".size = " + p + ".size; for (" + i + " = 0; " + i + " < " + p + ".size && " + i + " < " +
                  bound() + "; ++" + i + ") " + s + ".data[" + i + "] = " + p + ".data[" + i + "]; " + s + "; })");
    }
    if (m == "filename" || m == "extension" || m == "stem" || m == "parent_path") {
      if (pathDecl(c.getType()) == nullptr) return std::nullopt;
      TRY(o, objectExpr(object));
      std::string r = "pork_pr" + k;
      return Text("({ unsigned long pork_pn" + k + " = (" + o + ").size; struct pork_path " + r + " = " +
                  nondet("struct pork_path") + "; __CPROVER_assume(" + r + ".size <= pork_pn" + k + "); " + r +
                  "; })");
    }
    return std::nullopt;
  }
  if (callee.getOverloadedOperator() == OO_Slash && c.getNumArgs() == 2 && pathDecl(c.getArg(0)->getType()) &&
      pathDecl(c.getArg(1)->getType()) && pathDecl(c.getType())) {
    TRY(a, expr(c.getArg(0)));
    TRY(b, expr(c.getArg(1)));
    std::string r = "pork_pr" + k, x = "pork_pa" + k, y = "pork_pb" + k;
    return Text("({ struct pork_path " + x + " = " + a + "; struct pork_path " + y + " = " + b +
                "; struct pork_path " + r + " = " + nondet("struct pork_path") + "; __CPROVER_assume(" + r +
                ".size >= " + y + ".size && " + r + ".size <= " + x + ".size + 1ul + " + y + ".size); PORK_LIMIT(" +
                r + ".size <= " + bound() + ", " +
                quoted("std::filesystem::path grows past the model's bound (raise --vector-bound)") + "); " + r +
                "; })");
  }
  return std::nullopt;
}

// SLV-233: the queries of std::filesystem on a path ([fs.op.funcs]):
// exists, is_regular_file, is_directory, is_symlink and file_size. What
// the file system holds is not in the model, so the result is any value.
// The overloads without a std::error_code throw
// std::filesystem::filesystem_error when the system reports an error:
// to a handler that catches it, else a run-time error.
std::optional<Text> Translator::filesystemQuery(const CallExpr& c, const FunctionDecl& callee) {
  if (pork::library::projectDeclaration(callee) || callee.getIdentifier() == nullptr) return std::nullopt;
  const DeclContext* dc = callee.getDeclContext()->getRedeclContext();
  bool fs = false;
  for (const DeclContext* d = dc; d != nullptr; d = d->getParent())
    if (const auto* ns = dyn_cast<NamespaceDecl>(d); ns != nullptr && ns->getName() == "filesystem") fs = true;
  if (!fs) return std::nullopt;
  static const std::set<std::string> queries = {"exists", "is_regular_file", "is_directory", "is_symlink",
                                                "file_size"};
  const std::string fn = callee.getName().str();
  if (!queries.contains(fn) || c.getNumArgs() < 1 || pathDecl(c.getArg(0)->getType()) == nullptr)
    return std::nullopt;
  const std::string name = "std::filesystem::" + fn;
  TRY(px, expr(c.getArg(0)));
  QualType rt = c.getType().getCanonicalType();
  TRY(rct, cType(rt));
  std::string k = std::to_string(++loops_), r = "pork_fsq" + k;
  // SLV-237: the overload with a std::error_code does not throw. It sets
  // the code to any value, 0 for success, and on an error returns false
  // ([fs.op.exists], [fs.op.is.regular.file] and the others), or
  // static_cast<uintmax_t>(-1) for file_size ([fs.op.file.size]).
  if (c.getNumArgs() == 2 && errorCodeType(c.getArg(1)->getType())) {
    TRY(ev, expr(c.getArg(1)));
    std::string e = "pork_fse" + k;
    std::string failed = fn == "file_size" ? "(" + rct + ")-1" : "0";
    return Text("({ " + discarded(c.getArg(0), px) + "; struct pork_ec *" + e + " = &(" + ev + "); " + e +
                "->val = " + nondet("int") + "; " + rct + " " + r + " = " + e + "->val != 0 ? " + failed + " : " +
                nondet(rct) + "; " + r + "; })");
  }
  if (c.getNumArgs() != 1) return Text(fail(name + " (not translated yet)"));
  return Text("({ " + discarded(c.getArg(0), px) + "; " +
              check("!" + nondet("_Bool"),
                    name + " throws std::filesystem::filesystem_error: the file system reports an error (the "
                           "overload with a std::error_code reports it without an exception)",
                    "std::filesystem::filesystem_error") +
              "; " + rct + " " + r + " = " + nondet(rct) + "; " + r + "; })");
}

// basic_string(n, c) som värde (SLV-73).
Text Translator::stringFilled(const ClassTemplateSpecializationDecl& spec, const Expr* n, const Expr* ch) {
  if (auto big = tooLarge("std::string", n)) return fail(*big);
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  TRY(z, zero(ctx_.getCanonicalTagType(&spec)));
  TRY(nx, expr(n));
  TRY(cx, expr(ch));
  std::string k = std::to_string(++loops_), t = "pork_ft" + k, m = "pork_fn" + k;
  return "({ unsigned long " + m + " = (unsigned long)(" + nx + "); PORK_LIMIT(" + m + " <= " + bound() +
         ", " + quoted(vectorGrowMessage("std::string")) + "); " + name + " " + t + " = " + z + "; " +
         optionalHelper(name) + "__assign(&" + t + ", " + m + ", " + cx + "); " + t + "; })";
}

// SLV-80, [string.replace]: replace(i1, i2, str), (i1, i2, "literal") och
// (i1, i2, n, c) är replace(i1 - begin(), i2 - i1, ...); förvillkoret är att
// [begin(), i1) och [i1, i2) är giltiga intervall. Att i1 och i2 pekar in i
// strängen har Stone visat (STN-150); här kontrolleras att C-texten är densamma.
Text Translator::stringIterReplace(const CallExpr& c, const Expr* object, const ClassTemplateSpecializationDecl& spec) {
  unsigned nargs = c.getNumArgs();
  if (nargs < 3 || iterSpec(c.getArg(0)->getType()) == nullptr || iterSpec(c.getArg(1)->getType()) == nullptr)
    return fail("std::string::replace with these arguments (not translated yet)");
  if (!isPath(object)) return fail("std::string::replace on a temporary");
  auto ij = iterPair(c.getArg(0), c.getArg(1));
  if (!ij) return fail("std::string::replace: " + ij.error());
  TRY(o, objectExpr(object));
  TRY(ci, expr(ij->first.container));
  if (ci != o) return fail("std::string::replace with iterators into another container");
  TRY(x, replacement(spec, c, 2, nargs));
  std::string k = std::to_string(++loops_), b = "pork_rb" + k, e = "pork_re" + k;
  std::string cnt = "({ unsigned long " + b + " = " + ij->first.index + "; unsigned long " + e + " = " +
                    ij->second.index + "; __CPROVER_assert(" + b + " <= " + e + ", " +
                    quoted("precondition of 'std::string::replace': [i1, i2) is a valid range") + "); " + e + " - " +
                    b + "; })";
  return stringReplace(spec, object, ij->first.index, cnt, x, "replace");
}

// SLV-80, SLV-82: ersättningen i replace, argumenten [from, to) efter
// positionen eller iteratorerna ([string.replace]), som ett strängvärde som
// beräknas före bytet: str, "literal", en string_view, en klammerlista,
// ("literal", n), (n, c) och ett iteratorpar (j1, j2). Stone har visat att
// ersättningen inte refererar in i strängen (STN-150).
Text Translator::replacement(const ClassTemplateSpecializationDecl& spec, const CallExpr& c, unsigned from, unsigned to) {
  Text no = fail("std::string::replace with these arguments (not translated yet)");
  unsigned m = to - from;
  const Expr* a = c.getArg(from);
  if (m == 1) {
    if (isa<StringLiteral>(a->IgnoreParenImpCasts()) || stringSpec(a->getType()) != nullptr)
      return stringArg(spec, a);
    if (viewSpec(a->getType()) != nullptr) return stringFromView(ctx_.getCanonicalTagType(&spec), a);
    if (const Expr* str = cStringOf(a)) return stringFromCString(spec, str, nullptr);
    if (const auto* sl = dyn_cast<CXXStdInitializerListExpr>(a->IgnoreImplicit())) {
      const auto* il = dyn_cast<InitListExpr>(sl->getSubExpr()->IgnoreImplicit());
      if (il == nullptr) return no;
      return listSequence(*il, ctx_.getCanonicalTagType(&spec), spec);
    }
    return no;
  }
  if (m != 2) return no;
  const Expr* b = c.getArg(from + 1);
  if (a->getType()->isIntegerType() && !a->getType()->isAnyCharacterType() && b->getType()->isAnyCharacterType())
    return stringFilled(spec, a, b);
  if (const auto* lit = dyn_cast<StringLiteral>(a->IgnoreParenImpCasts());
      lit != nullptr && b->getType()->isIntegerType() && !b->getType()->isAnyCharacterType())
    return literalPrefix(spec, *lit, b);
  if (iterSpec(a->getType()) != nullptr && iterSpec(b->getType()) != nullptr) return iterString(spec, a, b);
  if (const Expr* str = cStringOf(a); str != nullptr && b->getType()->isIntegerType() && !b->getType()->isAnyCharacterType())
    return stringFromCString(spec, str, b);
  return no;
}

// `str.c_str()` or `str.data()` of a std::string str: the string whose
// array the pointer points at, else nullptr.
const Expr* Translator::cStringOf(const Expr* e) {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
  if (mc == nullptr || mc->getNumArgs() != 0 || mc->getMethodDecl() == nullptr) return nullptr;
  std::string m = memberName(*mc->getMethodDecl());
  if (m != "c_str" && m != "data") return nullptr;
  const Expr* str = mc->getImplicitObjectArgument();
  if (str == nullptr || stringSpec(str->getType()) == nullptr) return nullptr;
  return str;
}

// The replacement from p = str.c_str() or str.data(), whose array is
// str[0], ..., str[size()] with str[size()] == '\0' ([string.accessors]):
// (p) takes the characters up to the first '\0' (traits::length(p)),
// (p, n) the first n, with the precondition that [p, p + n) is a valid
// range: n <= size() + 1. The value is taken before the change, so a
// pointer into the string itself reads its old characters.
Text Translator::stringFromCString(const ClassTemplateSpecializationDecl& spec, const Expr* str, const Expr* n) {
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  TRY(z, zero(ctx_.getCanonicalTagType(&spec)));
  TRY(sx, expr(str));
  std::string k = std::to_string(++loops_);
  std::string s = "pork_cs" + k, t = "pork_ct" + k, i = "pork_ci" + k, m = "pork_cm" + k;
  std::string head = "({ " + name + " " + s + " = " + sx + "; " + name + " " + t + " = " + z + "; ";
  if (n == nullptr)
    return head + "unsigned long " + i + " = 0; while (" + i + " < " + s + ".size && " + s + ".data[" + i +
           "] != 0) { " + t + ".data[" + i + "] = " + s + ".data[" + i + "]; ++" + i + "; } " + t + ".size = " + i +
           "; " + t + "; })";
  TRY(nx, expr(n));
  return head + "unsigned long " + m + " = (unsigned long)(" + nx + "); __CPROVER_assert(" + m + " <= " + s +
         ".size + 1, " + quoted("precondition of 'std::string::replace': [s, s + n) is a valid range") +
         "); PORK_LIMIT(" + m + " <= " + bound() + ", " + quoted(vectorGrowMessage("std::string")) +
         "); for (unsigned long " + i + " = 0; " + i + " < " + m + " && " + i + " < " + bound() + "; ++" + i + ") " +
         t + ".data[" + i + "] = " + i + " < " + s + ".size ? " + s + ".data[" + i + "] : 0; " + t + ".size = " + m +
         " <= " + bound() + " ? " + m + " : 0ul; " + t + "; })";
}

// SLV-45: the std::string of the C string p points at ([string.cons],
// [string.op.plus], [string.cmp], [string.op.append]: [p, p +
// traits::length(p)) a valid range). p is not null, and its characters up
// to the first '\0' are in its object: a read past it is a finding (no
// '\0' in it). A string longer than the model is a finding too (raise
// --vector-growth), as for += .
Text Translator::stringFromCPointer(const ClassTemplateSpecializationDecl& spec, const Expr* p) {
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  TRY(z, zero(ctx_.getCanonicalTagType(&spec)));
  TRY(px, expr(p));
  std::string k = std::to_string(++loops_);
  std::string q = "pork_pq" + k, n = "pork_pn" + k, t = "pork_pt" + k, i = "pork_pi" + k;
  return "({ const char *" + q + " = " + px + "; __CPROVER_assert(" + q + " != 0, " +
         quoted("precondition of 'std::string': s != nullptr") + "); unsigned long " + n + " = 0; while (" + n +
         " < " + arrayCap() + " && " + q + "[" + n + "] != 0) ++" + n + "; PORK_LIMIT(" + n + " <= " + bound() +
         ", " + quoted(vectorGrowMessage("std::string")) + "); " + name + " " + t + " = " + z +
         "; for (unsigned long " + i + " = 0; " + i + " < " + n + " && " + i + " < " + bound() + "; ++" + i + ") " +
         t + ".data[" + i + "] = " + q + "[" + i + "]; " + t + ".size = " + n + " <= " + bound() + " ? " + n +
         " : " + bound() + "; " + t + "; })";
}

// ("literal", n): de första n tecknen i literalens array, som slutar med
// NUL, så [s, s + n) är ett giltigt intervall när n <= längden + 1
// (förvillkor). NUL inuti literalen räknas, till skillnad från "literal".
Text Translator::literalPrefix(const ClassTemplateSpecializationDecl& spec, const StringLiteral& lit, const Expr* n) {
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  TRY(z, zero(ctx_.getCanonicalTagType(&spec)));
  TRY(nx, expr(n));
  llvm::StringRef bytes = lit.getBytes();
  std::string len = std::to_string(bytes.size() + 1) + "ul";
  std::string data;
  for (char ch : bytes) data += std::to_string(static_cast<int>(static_cast<signed char>(ch))) + ", ";
  data += "0";
  std::string k = std::to_string(++loops_);
  std::string m = "pork_pn" + k, a = "pork_pa" + k, t = "pork_pt" + k, i = "pork_pi" + k;
  return "({ unsigned long " + m + " = (unsigned long)(" + nx + "); __CPROVER_assert(" + m + " <= " + len + ", " +
         quoted("precondition of 'std::string::replace': [s, s + n) is a valid range") + "); PORK_LIMIT(" +
         m + " <= " + bound() + ", " + quoted(vectorGrowMessage("std::string")) + "); static const char " + a +
         "[] = {" + data + "}; " + name + " " + t + " = " + z + "; for (unsigned long " + i + " = 0; " + i + " < " +
         m + " && " + i + " < " + len + " && " + i + " < " + bound() + "; ++" + i + ") " + t + ".data[" + i +
         "] = " + a + "[" + i + "]; " + t + ".size = " + m + " <= " + len + " && " + m + " <= " + bound() + " ? " +
         m + " : 0ul; " + t + "; })";
}

// (j1, j2): tecknen i [j1, j2) i en sträng eller vector<char>, som
// basic_string(j1, j2); förvillkoret är att [j1, j2) är ett giltigt intervall.
Text Translator::iterString(const ClassTemplateSpecializationDecl& spec, const Expr* j1, const Expr* j2) {
  auto p = iterPair(j1, j2);
  if (!p) return fail("std::string::replace: " + p.error());
  const ClassTemplateSpecializationDecl* src = sequenceSpec(p->first.container->getType());
  if (src == nullptr || optionalValue(*src).getCanonicalType() != optionalValue(spec).getCanonicalType())
    return fail("std::string::replace with iterators over this container (not translated yet)");
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  TRY(z, zero(ctx_.getCanonicalTagType(&spec)));
  TRY(o, expr(p->first.container));
  std::string k = std::to_string(++loops_);
  std::string b = "pork_jb" + k, e = "pork_je" + k, n = "pork_jn" + k, t = "pork_jt" + k, i = "pork_ji" + k;
  return "({ unsigned long " + b + " = " + p->first.index + "; unsigned long " + e + " = " + p->second.index +
         "; __CPROVER_assert(" + b + " <= " + e + ", " +
         quoted("precondition of 'std::string::replace': [j1, j2) is a valid range") + "); unsigned long " + n +
         " = " + b + " <= " + e + " ? " + e + " - " + b + " : 0ul; PORK_LIMIT(" + n + " <= " + bound() +
         ", " + quoted(vectorGrowMessage("std::string")) + "); " + name + " " + t + " = " + z +
         "; for (unsigned long " + i + " = 0; " + i + " < " + n + " && " + i + " < " + bound() + "; ++" + i + ") " +
         t + ".data[" + i + "] = " + o + ".data[" + b + " + " + i + "]; " + t + ".size = " + n + " <= " + bound() +
         " ? " + n + " : " + bound() + "; " + t + "; })";
}

// A mutable subscript can also supply a writable reference. Only a
// direct lvalue-to-rvalue conversion guarantees that we just read it.
static bool readsStringCharacter(ASTContext& ctx, const Expr& subscript) {
  const Expr* e = &subscript;
  for (;;) {
    auto parents = ctx.getParents(*e);
    if (parents.size() != 1) return false;
    if (const auto* paren = parents[0].get<ParenExpr>()) {
      e = paren;
      continue;
    }
    const auto* cast = parents[0].get<ImplicitCastExpr>();
    return cast != nullptr && cast->getCastKind() == CK_LValueToRValue;
  }
}

// Is there an s.reserve(n) in the function on the variable `object` names
// (or is object no plain variable)?
bool Translator::reservedInFunction(const Expr* object) const {
  const auto* dr = dyn_cast<DeclRefExpr>(object->IgnoreParenImpCasts());
  if (dr == nullptr) return true;
  bool found = false;
  std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
    if (st == nullptr || found) return;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(st))
      if (const CXXMethodDecl* md = mc->getMethodDecl(); md != nullptr && md->getIdentifier() != nullptr &&
                                                         md->getName() == "reserve")
        if (const auto* o = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts());
            o != nullptr && o->getDecl() == dr->getDecl())
          found = true;
    for (const Stmt* k : st->children()) walk(k);
  };
  walk(fd_.getBody());
  return found;
}

Text Translator::stringCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                const ClassTemplateSpecializationDecl& spec) {
  std::string member = memberName(md);
  unsigned nargs = c.getNumArgs() - first;
  if (auto r = searchCall(c, md, object, first, &spec)) return *r;
  if (member == "substr" && nargs <= 2) return stringSubstr(c, object, first, spec);
  // SLV-35: s.swap(t) exchanges the two strings ([string.swap]).
  if (member == "swap" && nargs == 1) return swapPaths(object, c.getArg(first), "std::string::swap");
  // SLV-35: the model has no capacity. capacity() and max_size() are some
  // value at least size() ([string.capacity]), shrink_to_fit() keeps the
  // characters. After reserve(n) on the same string capacity() >= n would
  // need a capacity in the model: not translated.
  if ((member == "capacity" || member == "max_size") && nargs == 0) {
    if (member == "capacity" && reservedInFunction(object))
      return fail("std::string::capacity after reserve (not translated yet)");
    TRY(o, objectExpr(object));
    std::string k = "pork_cap" + std::to_string(++loops_);
    return "({ unsigned long " + k + " = " + nondet("unsigned long") + "; __CPROVER_assume(" + k + " >= " + o +
           ".size); " + k + "; })";
  }
  if (member == "shrink_to_fit" && nargs == 0) return std::string("((void)0)");
  // SLV-35: get_allocator() gives the string's std::allocator<char>, which
  // has one value ([default.allocator]).
  if (member == "get_allocator" && nargs == 0) {
    TRY(z, zero(c.getType()));
    return z;
  }
  if (member == "length" && nargs == 0) {
    TRY(o, objectExpr(object));
    return o + ".size";
  }
  // SLV-35: s.append(x) with one argument is s += x ([string.append]).
  if (member == "append" && nargs == 1 && !isa<InitListExpr>(c.getArg(first)->IgnoreImplicit())) {
    if (!isPath(object)) return fail("std::string::append on a temporary");
    TRY(o, objectExpr(object));
    TRY(x, stringArg(spec, c.getArg(first)));
    noteModelCost(c.getExprLoc(), "the string append");
    return stringAppend(spec, o, x);
  }
  // SLV-35: s.assign(x) with one argument is s = x ([string.assign]).
  if (member == "assign" && nargs == 1 && !isa<InitListExpr>(c.getArg(first)->IgnoreImplicit()) &&
      !c.getArg(first)->getType()->isAnyCharacterType()) {
    if (!isPath(object)) return fail("std::string::assign on a temporary");
    TRY(o, objectExpr(object));
    TRY(x, stringArg(spec, c.getArg(first)));
    return "(" + o + " = " + x + ")";
  }
  // SLV-35: s.assign_range(rg) and s.append_range(rg) with a std::string or
  // std::string_view rg are s = rg and s += rg ([string.assign],
  // [string.append]: basic_string(from_range, rg)). Not a char array (a
  // literal as a range ends with its '\0').
  if ((member == "assign_range" || member == "append_range") && nargs == 1) {
    const Expr* a = c.getArg(first);
    if (silverSpanSpec(a->getType()) != nullptr) {
      if (!isPath(object)) return fail("std::string::" + member + " on a temporary");
      TRY(o, objectExpr(object));
      TRY(ins, rangeInsert(o, spec, "std::string", member, member == "append_range" ? o + ".size" : "0ul", a, nullptr));
      return "(" + ins + ", " + o + ")";
    }
    if (stringSpec(a->getType()) == nullptr && viewSpec(a->getType()) == nullptr)
      return fail("std::string::" + member + " with a range of type " + a->getType().getAsString() +
                  " (not translated yet)");
    if (!isPath(object)) return fail("std::string::" + member + " on a temporary");
    TRY(o, objectExpr(object));
    TRY(x, replacement(spec, c, first, first + 1));
    if (member == "assign_range") return "(" + o + " = " + x + ")";
    noteModelCost(c.getExprLoc(), "the string append");
    return stringAppend(spec, o, x);
  }
  if ((member == "operator=" || member == "operator+=") && nargs == 1) {
    const Expr* a = c.getArg(first);
    bool isString = stringSpec(a->getType()) != nullptr;
    if (member == "operator=" && isString) return vectorCall(c, md, object, first, spec);
    if (!isPath(object)) return fail("std::string::" + member + " on a temporary");
    TRY(o, objectExpr(object));
    if (member == "operator+=" && a->getType()->isAnyCharacterType()) {  // s += 'c': push_back
      TRY(x, expr(a));
      return "(*(PORK_LIMIT(" + o + ".size < " + bound() + ", " + quoted(vectorGrowMessage("std::string")) +
             "), " + o + ".data[" + o + ".size] = " + x + ", " + o + ".size = " + o + ".size + 1, &(" + o + ")))";
    }
    TRY(x, stringArg(spec, a));
    if (member == "operator=") return "(" + o + " = " + x + ")";
    noteModelCost(c.getExprLoc(), "the string append");
    return stringAppend(spec, o, x);
  }
  // SLV-47: replace(pos, count, str) ([string.replace]): out_of_range om
  // pos > size() (ett kast, SLV-43), r = min(count, size() - pos) tecken byts
  // mot str, längden ska rymmas.
  if (member == "replace" && nargs == 3 && c.getArg(first)->getType()->isIntegerType() &&
      c.getArg(first + 1)->getType()->isIntegerType()) {
    if (!isPath(object)) return fail("std::string::replace on a temporary");
    TRY(pos, expr(c.getArg(first)));
    TRY(cnt, expr(c.getArg(first + 1)));
    TRY(x, replacement(spec, c, first + 2, first + 3));
    return stringReplace(spec, object, pos, cnt, x, "replace");
  }
  // SLV-55: erase(pos, n) är replace(pos, n, "") och insert(pos, str) är
  // replace(pos, 0, str) ([string.erase], [string.insert]): samma kontroller.
  auto given = [&](unsigned i) { return i < nargs && !isa<CXXDefaultArgExpr>(c.getArg(first + i)); };
  if (member == "erase" && nargs <= 2 && (!given(0) || c.getArg(first)->getType()->isIntegerType())) {
    if (!isPath(object)) return fail("std::string::erase on a temporary");
    std::string pos = "0ul", cnt = "(unsigned long)-1";
    if (given(0)) {
      TRY(x, expr(c.getArg(first)));
      pos = x;
    }
    if (given(1)) {
      TRY(x, expr(c.getArg(first + 1)));
      cnt = x;
    }
    TRY(empty, zero(ctx_.getCanonicalTagType(&spec)));
    return stringReplace(spec, object, pos, cnt, empty, "erase");
  }
  // SLV-73: insert(pos, n, c) och replace(pos, count, n, c) med n kopior av c
  // ([string.insert]/[string.replace]: som replace(pos, count, basic_string(n, c))),
  // och replace(pos, count, str, pos2, count2) med str.substr(pos2, count2)
  // (out_of_range om pos2 > str.size()).
  auto filled = [&](const Expr* n, const Expr* ch) { return stringFilled(spec, n, ch); };
  auto isInt = [&](unsigned i) { return c.getArg(first + i)->getType()->isIntegerType(); };
  auto isChar = [&](unsigned i) { return c.getArg(first + i)->getType()->isAnyCharacterType(); };
  if (member == "insert" && nargs == 3 && isInt(0) && isInt(1) && !isChar(1) && isChar(2)) {
    if (!isPath(object)) return fail("std::string::insert on a temporary");
    TRY(pos, expr(c.getArg(first)));
    TRY(x, filled(c.getArg(first + 1), c.getArg(first + 2)));
    return stringReplace(spec, object, pos, "0ul", x, "insert");
  }
  if (member == "replace" && nargs == 4 && isInt(0) && isInt(1) && isInt(2) && !isChar(2) && isChar(3)) {
    if (!isPath(object)) return fail("std::string::replace on a temporary");
    TRY(pos, expr(c.getArg(first)));
    TRY(cnt, expr(c.getArg(first + 1)));
    TRY(x, filled(c.getArg(first + 2), c.getArg(first + 3)));
    return stringReplace(spec, object, pos, cnt, x, "replace");
  }
  if (member == "replace" && (nargs == 4 || nargs == 5) && isInt(0) && isInt(1) &&
      stringSpec(c.getArg(first + 2)->getType()) != nullptr && isInt(3)) {
    if (!isPath(object)) return fail("std::string::replace on a temporary");
    TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
    TRY(z, zero(ctx_.getCanonicalTagType(&spec)));
    TRY(pos, expr(c.getArg(first)));
    TRY(cnt, expr(c.getArg(first + 1)));
    TRY(str, expr(c.getArg(first + 2)));
    TRY(pos2, expr(c.getArg(first + 3)));
    std::string cnt2 = "(unsigned long)-1";
    if (given(4)) {
      TRY(x, expr(c.getArg(first + 4)));
      cnt2 = "(unsigned long)(" + x + ")";
    }
    // [string.replace]: pos > size() kastar före pos2 > str.size().
    TRY(o, objectExpr(object));
    std::string k = std::to_string(++loops_), q = "pork_rq" + k;
    TRY(sub, substrValue(name, z, str, "(unsigned long)(" + pos2 + ")", cnt2,
                         "std::string::replace throws std::out_of_range: pos2 > str.size()"));
    TRY(rep, stringReplace(spec, object, q, cnt, sub, "replace"));
    return "({ unsigned long " + q + " = (unsigned long)(" + pos + "); __CPROVER_assert(" + q + " <= " + o +
           ".size, " + quoted("std::string::replace throws std::out_of_range: pos > size()") + "); " + rep + "; })";
  }
  // SLV-82: replace(pos, count, "literal", n), and (pos, count, str.c_str(), n).
  if (member == "replace" && nargs == 4 && isInt(0) && isInt(1) &&
      (isa<StringLiteral>(c.getArg(first + 2)->IgnoreParenImpCasts()) || cStringOf(c.getArg(first + 2)) != nullptr) &&
      isInt(3) && !isChar(3)) {
    if (!isPath(object)) return fail("std::string::replace on a temporary");
    TRY(pos, expr(c.getArg(first)));
    TRY(cnt, expr(c.getArg(first + 1)));
    TRY(x, replacement(spec, c, first + 2, first + 4));
    return stringReplace(spec, object, pos, cnt, x, "replace");
  }
  if (member == "insert" && nargs == 2 && c.getArg(first)->getType()->isIntegerType() &&
      !c.getArg(first + 1)->getType()->isIntegerType()) {
    if (!isPath(object)) return fail("std::string::insert on a temporary");
    TRY(pos, expr(c.getArg(first)));
    TRY(x, stringArg(spec, c.getArg(first + 1)));
    return stringReplace(spec, object, pos, "0ul", x, "insert");
  }
  // [string.access]: reading the terminator yields zero. Writes and
  // mutable references keep the strict vector bound below.
  if (member == "operator[]" && nargs == 1 && isPath(object) &&
      (md.isConst() || readsStringCharacter(ctx_, c))) {
    TRY(o, objectExpr(object));
    TRY(i, expr(c.getArg(first)));
    if (std::string key = "pork_nul"; std::ranges::none_of(out_.decls, [&](const auto& d) { return d.first == key; }))
      out_.decls.emplace_back(key, "static const char pork_nul = 0;\n");
    return "(*({ unsigned long pork_si = (" + i + "); __CPROVER_assert(pork_si <= " + o + ".size, " +
           quoted("precondition of 'std::string::operator[]': index <= size()") + "); pork_si < " + o +
           ".size ? (const char*)&" + o + ".data[pork_si] : &pork_nul; }))";
  }
  return vectorCall(c, md, object, first, spec);
}

// SLV-47: (n, x) och (n) för std::vector/std::string; nullopt för andra
// konstruktorer.
// Sekvens ur en klammerlista (std::initializer_list<T> som första argument,
// resten standardargument): elementen i tur och ordning. Fler än
// --vector-bound element är ett fynd, som för push_back.
std::optional<Text> Translator::listConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec) {
  if (c.getNumArgs() < 1) return std::nullopt;
  for (unsigned i = 1; i < c.getNumArgs(); ++i)
    if (!isa<CXXDefaultArgExpr>(c.getArg(i))) return std::nullopt;
  const auto* sl = dyn_cast<CXXStdInitializerListExpr>(c.getArg(0)->IgnoreImplicit());
  if (sl == nullptr) return std::nullopt;
  const auto* il = dyn_cast<InitListExpr>(sl->getSubExpr()->IgnoreImplicit());
  if (il == nullptr) return Text(fail("constructor of " + recordName(spec) + " from a list that is not a literal list"));
  return listSequence(*il, c.getType(), spec);
}

// Sekvensen (typ `type`) med elementen i listan, i tur och ordning.
Text Translator::listSequence(const InitListExpr& lst, QualType type, const ClassTemplateSpecializationDecl& spec) {
  const InitListExpr* il = &lst;
  auto name = cType(type);
  if (!name) return Text(std::unexpected(name.error()));
  auto empty = zero(type);
  if (!empty) return empty;
  std::string t = "pork_lv" + std::to_string(++loops_);
  std::string body = "({ " + *name + " " + t + " = " + *empty + "; ";
  unsigned n = il->getNumInits();
  // SLV-147: a list longer than an inplace_vector's capacity throws
  // std::bad_alloc ([inplace.vector.cons]): a finding where it is reached.
  std::uint64_t room = capacity();
  const std::optional<std::uint64_t> cap = inplaceCapacity(spec);
  if (cap) {
    room = std::min<std::uint64_t>(room, *cap);
    if (n > *cap)
      body += "__CPROVER_assert(0, " +
              quoted("std::inplace_vector of " + std::to_string(n) + " elements throws std::bad_alloc: more than " +
                     std::to_string(*cap)) +
              "); ";
  }
  if (!cap || n <= *cap)
    if (auto big = tooLarge(sequenceName(spec), n, il->getBeginLoc())) return fail(*big);
  for (unsigned k = 0; k < n; ++k) {
    auto x = optionalPayload(il->getInit(k), optionalValue(spec));
    if (!x) return x;
    if (k < room) body += t + ".data[" + std::to_string(k) + "] = " + *x + "; ";
  }
  unsigned kept = static_cast<unsigned>(std::min<std::uint64_t>(n, room));
  return Text(body + t + ".size = " + std::to_string(kept) + "ul; " + t + "; })");
}

std::optional<Text> Translator::countConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec) {
  const CXXConstructorDecl* ctor = c.getConstructor();
  unsigned given = 0;
  for (unsigned i = 0; i < c.getNumArgs(); ++i)
    if (!isa<CXXDefaultArgExpr>(c.getArg(i))) ++given;
  if (given < 1 || given > 2 || ctor->getNumParams() < given) return std::nullopt;
  if (!ctor->getParamDecl(0)->getType()->isIntegerType()) return std::nullopt;
  bool isString = stringSpec(&spec) != nullptr;
  if (given == 1 && isString) return std::nullopt;  // basic_string(n) finns inte
  if (given == 2) {
    QualType vt = ctor->getParamDecl(1)->getType().getNonReferenceType().getUnqualifiedType();
    if (!ctx_.hasSameType(vt.getCanonicalType(), optionalValue(spec).getCanonicalType())) return std::nullopt;
  }
  if (auto big = tooLarge(sequenceName(spec), c.getArg(0))) return Text(fail(*big));
  auto name = cType(c.getType());
  if (!name) return Text(std::unexpected(name.error()));
  auto n = expr(c.getArg(0));
  if (!n) return n;
  Text x = given == 2 ? optionalPayload(c.getArg(1), optionalValue(spec)) : valueInit(optionalValue(spec));
  if (!x) return x;
  auto empty = zero(c.getType());
  if (!empty) return empty;
  std::string k = std::to_string(++loops_);
  std::string t = "pork_nv" + k, count = "pork_nn" + k;
  // SLV-147: inplace_vector(n) and (n, x) throw std::bad_alloc for n > N.
  std::string capCheck;
  if (auto cap = inplaceCapacity(spec))
    capCheck = "__CPROVER_assert(" + count + " <= " + std::to_string(*cap) + "ul, " +
               quoted("std::inplace_vector::inplace_vector throws std::bad_alloc: n > capacity()") +
               "); __CPROVER_assume(" + count + " <= " + std::to_string(*cap) + "ul); ";
  return Text("({ unsigned long " + count + " = (unsigned long)(" + *n + "); " + capCheck + *name + " " + t + " = " + *empty +
              "; PORK_LIMIT(" + count + " <= " + bound() + ", " + quoted(vectorGrowMessage(sequenceName(spec))) +
              "); " + optionalHelper(*name) + "__assign(&" + t + ", " + count + ", " + *x + "); " + t + "; })");
}

// Jämförelser på std::strong_ordering/weak_ordering (SLV-60): mot literalen 0
// (`o < 0`, `0 > o`) eller två ordningar (`o == std::strong_ordering::less`).
std::optional<Text> Translator::orderingFunction(const CallExpr& c) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
  QualType a = c.getArg(0)->getType(), b = c.getArg(1)->getType();
  if (!(isOrdering(a) && (isOrdering(b) || isLiteralZero(b))) && !(isLiteralZero(a) && isOrdering(b)))
    return std::nullopt;
  OverloadedOperatorKind op = oc->getOperator();
  const char* sym = op == OO_EqualEqual ? "==" : op == OO_ExclaimEqual ? "!=" : op == OO_Less ? "<"
                    : op == OO_LessEqual ? "<=" : op == OO_Greater ? ">" : op == OO_GreaterEqual ? ">=" : nullptr;
  if (sym == nullptr) return std::nullopt;
  auto side = [&](const Expr* e) -> Text {
    if (isLiteralZero(e->getType())) return std::string("0");
    return expr(e);
  };
  auto x = side(c.getArg(0));
  if (!x) return x;
  auto y = side(c.getArg(1));
  if (!y) return y;
  return Text("(" + *x + " " + sym + " " + *y + ")");
}

// Fria funktioner på std::string: ==, != och +.
std::optional<Text> Translator::stringFunction(const CallExpr& c) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
  const Expr* a = c.getArg(0);
  const Expr* b = c.getArg(1);
  const ClassTemplateSpecializationDecl* spec = stringSpec(a->getType());
  if (spec == nullptr) spec = stringSpec(b->getType());
  if (spec == nullptr) return std::nullopt;
  OverloadedOperatorKind op = oc->getOperator();
  bool order = op == OO_Less || op == OO_LessEqual || op == OO_Greater || op == OO_GreaterEqual || op == OO_Spaceship;
  if (op != OO_EqualEqual && op != OO_ExclaimEqual && op != OO_Plus && !order) return std::nullopt;
  auto name = cType(ctx_.getCanonicalTagType(spec));
  if (!name) return Text(std::unexpected(name.error()));
  auto x = stringArg(*spec, a);
  if (!x) return x;
  auto y = stringArg(*spec, b);
  if (!y) return y;
  if (order) return seqOrder(op, *name, *x, *y);
  if (op == OO_Plus) {
    noteModelCost(oc->getOperatorLoc(), "the string concatenation");
    auto app = stringAppend(*spec, "pork_sa", *y);
    if (!app) return app;
    return Text("({ " + *name + " pork_sa = " + *x + "; " + *app + "; pork_sa; })");
  }
  return Text(std::string(op == OO_ExclaimEqual ? "!" : "") + optionalHelper(*name) + "__eq(" + *x + ", " + *y + ")");
}

// SLV-207: a == b and a != b of two sequences of one type (std::vector,
// std::inplace_vector, std::deque, std::list; std::string is
// stringFunction's): the same size and equal elements in order
// ([container.reqmts]), each compared as elementEq does (numbers, enums,
// strings, pairs and tuples of them). Each side is evaluated once.
std::optional<Text> Translator::sequenceEquality(const CallExpr& c) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
  OverloadedOperatorKind op = oc->getOperator();
  if (op != OO_EqualEqual && op != OO_ExclaimEqual) return std::nullopt;
  const auto* spec = sequenceSpec(c.getArg(0)->getType());
  if (spec == nullptr || stringSpec(c.getArg(0)->getType()) != nullptr) return std::nullopt;
  if (!ctx_.hasSameType(c.getArg(0)->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType(),
                        c.getArg(1)->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType()))
    return std::nullopt;
  TRY(name, cType(ctx_.getCanonicalTagType(spec)));
  TRY(x, expr(c.getArg(0)));
  TRY(y, expr(c.getArg(1)));
  std::string k = std::to_string(++loops_);
  std::string a = "pork_qa" + k, b = "pork_qb" + k, i = "pork_qi" + k, r = "pork_qr" + k;
  TRY(same, elementEq(optionalValue(*spec), a + ".data[" + i + "]", b + ".data[" + i + "]"));
  return Text("({ " + name + " " + a + " = " + x + "; " + name + " " + b + " = " + y + "; _Bool " + r + " = " + a +
              ".size == " + b + ".size; for (unsigned long " + i + " = 0; " + r + " && " + i + " < " + a + ".size && " +
              i + " < " + bound() + "; ++" + i + ") if (!" + same + ") " + r + " = 0; " +
              (op == OO_EqualEqual ? r : "!" + r) + "; })");
}

// Värdeinitiering T{} (resize(n)): fältinitierare, annars värdeinitierade fält.
Text Translator::valueInit(QualType t) {
  t = t.getCanonicalType().getUnqualifiedType();
  if (optionalSpec(t) || sequenceSpec(t) || uniqueSpec(t) || assocSpec(t)) return zero(t);
  if (const auto* spec = indirectSpec(t)) {  // SLV-148: [indirect.ctor] value-initialises T
    TRY(ct, cType(t));
    TRY(v, valueInit(spec->getTemplateArgs()[0].getAsType()));
    return "((" + ct + "){1, " + v + "})";
  }
  if (const auto* spec = variantSpec(t)) return variantDefault(*spec);
  if (const RecordDecl* u = programUnion(t)) return unionDefault(*u);  // SLV-254
  if (const auto* spec = tupleSpec(t)) {
    TRY(ct, cType(t));
    std::string parts;
    std::vector<QualType> els = tupleElements(*spec);
    for (std::size_t i = 0; i < els.size(); ++i) {
      TRY(x, valueInit(els[i]));
      parts += (i ? ", " : "") + x;
    }
    return "((" + ct + "){" + (parts.empty() ? "0" : parts) + "})";
  }
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr) return zero(t);
  rd = rd->getDefinition();
  if (rd == nullptr) return fail("incomplete type " + t.getAsString());
  if (pork::library::systemDeclaration(*rd)) return fail("value of " + recordName(*rd));
  if (rd->hasUserProvidedDefaultConstructor()) return fail("user-provided constructor of " + recordName(*rd));
  if (auto p = baseConstructorProblem(*rd)) return fail(*p);
  TRY(ct, cType(t));
  // SLV-87: designerat, i structens ordning (basernas fält först).
  std::string parts;
  std::vector<std::pair<std::string, std::string>> fields;
  bool self = std::ranges::any_of(allFields(*rd), [](const FieldDecl* f) {
    return f->hasInClassInitializer() && readsThis(f->getInClassInitializer());
  });
  for (const FieldDecl* f : allFields(*rd)) {
    std::string v;
    if (f->hasInClassInitializer()) {
      std::optional<SelfAsObject> object;  // STN-104 (fieldByField)
      if (self) object.emplace(*this);
      TRY(x, fieldInit(*f, f->getInClassInitializer()));
      v = x;
    } else {
      TRY(x, valueInit(f->getType()));
      v = x;
    }
    parts += (parts.empty() ? "." : ", .") + cField(*f) + " = " + v;
    fields.emplace_back(cField(*f), v);
  }
  if (self) return fieldByField(ct, fields);
  if (parts.empty()) return "(" + ct + "){0}";
  return "(" + ct + "){" + parts + "}";
}

// std::span<const T>: { size, const T* data }. Namnet från spanens USR, så
// att anropare och anropad i olika TU:er får samma typ.
Text Translator::spanStruct(const ClassTemplateSpecializationDecl& spec) {
  std::string name = "struct p_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  // SLV-67: en fast storlek N ska rymmas inom gränsen: loopar och index
  // över spans begränsas till --vector-bound.
  if (std::optional<uint64_t> n = spanExtent(spec); n && *n > capacity())
    return fail(recordName(spec) + " with extent " + std::to_string(*n) + " above --vector-bound + --vector-growth");
  TRY(et, cType(spanElement(spec)));
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n  " + (writableSpan(spec) ? "" : "const ") + et +
                                    " *data;\n};\n");
  return name;
}

std::string Translator::spanMessage(const std::string& op) {
  if (op == "front" || op == "back") return "precondition of 'std::span::" + op + "': !empty()";
  return "precondition of 'std::span::" + op + "': index < size()";
}

// SLV-120: translating the inner part of a chain
// SLV-120: `std::span<const T>(a)` over an owned array larger than the
// model (SLV-68 declines it), when it is only the object of subspan, first
// or last: the array, else nullptr.
const Expr* Translator::largeArraySpan(const Expr* object, uint64_t& n) const {
  const Expr* e = object;
  for (;;) {
    e = e->IgnoreImplicit()->IgnoreParens();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* f = dyn_cast<CXXFunctionalCastExpr>(e)) e = f->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else break;
  }
  const auto* ce = dyn_cast<CXXConstructExpr>(e);
  if (ce == nullptr || ce->getNumArgs() != 1 || silverSpanSpec(ce->getType()) == nullptr) return nullptr;
  const Expr* src = ce->getArg(0)->IgnoreParenImpCasts();
  const ConstantArrayType* at = ownedArray(src->getType());
  if (at == nullptr || !isPath(src) ||
      !ctx_.hasSameUnqualifiedType(at->getElementType(), spanElement(*silverSpanSpec(ce->getType()))))
    return nullptr;
  n = at->getSize().getZExtValue();
  return n > capacity() ? src : nullptr;
}

Text Translator::spanCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
  std::string member = memberName(md);
  bool named = silverSpanParam(object) != nullptr || silverSpanLocal(object) != nullptr;
  if (!named && silverSpanSpec(objectType(object)) == nullptr)
    return fail("std::span::" + member + " on something else than a span");
  // SLV-120: a part of a large owned array. The whole span exists only in
  // this call; the part it gives is a span like any other, so it has at
  // most --vector-bound elements (the size every proof of a span assumes).
  uint64_t arrayN = 0;
  bool narrowing = member == "subspan" || member == "first" || member == "last";
  const Expr* array = narrowing ? largeArraySpan(object, arrayN) : nullptr;
  // A chain (`std::span(a).subspan(k).first<16>()`): the inner part may be
  // large, only the part this call gives is bounded.
  bool chained = false;
  if (narrowing && array == nullptr)
    if (const auto* inner = dyn_cast<CXXMemberCallExpr>(object->IgnoreImplicit()->IgnoreParens()))
      if (const auto* imd = inner->getMethodDecl(); imd != nullptr && silverSpanSpec(inner->getType()) != nullptr) {
        std::string im = memberName(*imd);
        uint64_t ignored = 0;
        chained = (im == "subspan" || im == "first" || im == "last") &&
                  largeArraySpan(inner->getImplicitObjectArgument(), ignored) != nullptr;
      }
  bool bounded = (array != nullptr || chained) && !innerPart_;
  std::string value;
  if (array != nullptr) {
    TRY(st, cType(objectType(object)));
    TRY(a, expr(array));
    value = "((" + st + "){" + std::to_string(arrayN) + "ul, (" + a + ").v})";
  } else {
    bool outer = innerPart_;
    innerPart_ = chained;
    auto v = objectExpr(object);
    innerPart_ = outer;
    if (!v) return v;
    value = *v;
  }
  auto partBound = [&](const std::string& size) -> std::string {
    if (!bounded) return "";
    return "__CPROVER_assert(" + size + " <= " + inputBound() + ", " +
           quoted("a part of an array as a std::span has at most --vector-bound elements") + "); ";
  };
  std::string o = value, pre;
  if (!named) {
    TRY(st, cType(objectType(object)));
    o = "pork_sp" + std::to_string(++loops_);
    pre = st + " " + o + " = " + value + "; ";
  }
  // Argument i, utan ett standardargument (subspan(off) = subspan(off, dynamic_extent)).
  std::vector<const Expr*> args;
  for (unsigned i = first; i < c.getNumArgs(); ++i)
    if (!isa<CXXDefaultArgExpr>(c.getArg(i))) args.push_back(c.getArg(i));
  std::size_t nargs = args.size();
  auto result = [&](const std::string& body) { return pre.empty() ? body : "({ " + pre + body + "; })"; };
  if (member == "size" && nargs == 0) return result(o + ".size");
  if (member == "empty" && nargs == 0) return result("(" + o + ".size == 0)");
  // first<N>() and last<N>(): the count is the template argument.
  std::optional<std::string> fixedCount;
  if ((member == "first" || member == "last") && nargs == 0)
    if (const TemplateArgumentList* ta = md.getTemplateSpecializationArgs();
        ta != nullptr && ta->size() == 1 && ta->get(0).getKind() == TemplateArgument::Integral)
      fixedCount = llvm::toString(ta->get(0).getAsIntegral(), 10) + "ul";
  if ((member == "subspan" && (nargs == 1 || nargs == 2)) ||
      ((member == "first" || member == "last") && (nargs == 1 || fixedCount))) {
    TRY(rt, cType(c.getType()));
    std::string k = "pork_sk" + std::to_string(++loops_);
    std::string decl = pre, cond, size, data;
    if (fixedCount) {
      decl += "unsigned long " + k + " = " + *fixedCount + "; ";
    } else {
      TRY(a, expr(args[0]));
      decl += "unsigned long " + k + " = " + a + "; ";
    }
    if (member == "subspan") {
      cond = k + " <= " + o + ".size";
      std::string message = "precondition of 'std::span::subspan': offset <= size()";
      if (nargs == 2) {
        std::string n = "pork_sn" + std::to_string(loops_);
        TRY(b, expr(args[1]));
        decl += "unsigned long " + n + " = " + b + "; ";
        cond += " && " + n + " <= " + o + ".size - " + k;
        message = "precondition of 'std::span::subspan': offset <= size() && count <= size() - offset";
        size = n;
      } else {
        size = o + ".size - " + k;
      }
      data = o + ".data + " + k;
      return "({ " + decl + "__CPROVER_assert(" + cond + ", " + quoted(message) + "); " + partBound(size) + "(" + rt +
             "){" + size + ", " + data + "}; })";
    }
    cond = k + " <= " + o + ".size";
    data = member == "first" ? o + ".data" : o + ".data + (" + o + ".size - " + k + ")";
    return "({ " + decl + "__CPROVER_assert(" + cond + ", " +
           quoted("precondition of 'std::span::" + member + "': count <= size()") + "); " + partBound(k) + "(" + rt +
           "){" + k + ", " + data + "}; })";
  }
  std::string cond, slot;
  if ((member == "front" || member == "back") && nargs == 0) {
    cond = o + ".size > 0";
    slot = member == "front" ? "0" : o + ".size - 1";
  } else if (member == "operator[]" && nargs == 1) {
    TRY(i, expr(args[0]));
    if (named) {
      cond = "(" + i + ") < " + o + ".size";
      slot = "(" + i + ")";
    } else {
      std::string ix = "pork_si" + std::to_string(++loops_);
      pre += "unsigned long " + ix + " = " + i + "; ";
      cond = ix + " < " + o + ".size";
      slot = ix;
    }
  } else {
    return fail("std::span::" + member + " is not supported");
  }
  if (!named)
    return "({ " + pre + "__CPROVER_assert(" + cond + ", " + quoted(spanMessage(member)) + "); " + o + ".data[" +
           slot + "]; })";
  return "(*(__CPROVER_assert(" + cond + ", " + quoted(spanMessage(member)) + "), &" + o + ".data[" + slot + "]))";
}

// span<const T> skapad vid ett anrop: från en vektor (som är en väg) pekar
// den in i vektorns data, från en annan span-parameter är den en kopia.
// SLV-83: från en temporär vektor (`f(make_bytes())`) pekar spannet in i en
// sammansatt literal `(V[1]){ e }`, som i C lever till det omslutande
// blockets slut, minst lika länge som temporären i C++ (satsens slut).
Text Translator::spanFrom(QualType spanType, const Expr* src) {
  if (silverSpanParam(src) != nullptr) return expr(src);
  TRY(t, cType(spanType));
  TRY(v, expr(src));
  if (isPath(src)) return "((" + t + "){" + v + ".size, " + v + ".data})";
  TRY(vt, cType(src->getType().getUnqualifiedType()));
  std::string h = optionalHelper(t) + "__from_temporary";
  if (!types_.contains(h)) {
    types_.insert(h);
    out_.decls.emplace_back(h, "static " + t + " " + h + "(const " + vt + " *v)\n{\n  return (" + t +
                                   "){v->size, v->data};\n}\n");
  }
  return h + "((" + vt + "[1]){" + v + "})";
}

}  // namespace pork::ctranslate
