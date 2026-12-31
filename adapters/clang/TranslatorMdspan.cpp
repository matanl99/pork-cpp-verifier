// The translation to C: std::mdspan over a pointer with a known extent
// (SLV-239).
#include <functional>

#include "CStdTypes.hpp"
#include "LibraryOrigin.hpp"
#include "Translator.hpp"

using namespace clang;

namespace pork::ctranslate {

namespace {

const CXXRecordDecl* typeArgRecord(const ClassTemplateSpecializationDecl& spec, unsigned k) {
  const TemplateArgumentList& a = spec.getTemplateArgs();
  if (a.size() <= k || a[k].getKind() != TemplateArgument::Type) return nullptr;
  return a[k].getAsType()->getAsCXXRecordDecl();
}

}  // namespace

// SLV-239: std::mdspan<T, std::extents<I, E...>, L, std::default_accessor<T>>
// with L layout_right or layout_left and at least one extent.
const ClassTemplateSpecializationDecl* Translator::mdspanSpec(QualType t) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::mdspan" ||
      !pork::library::systemDeclaration(*spec) || spec->getTemplateArgs().size() != 4)
    return nullptr;
  const CXXRecordDecl* layout = typeArgRecord(*spec, 2);
  const CXXRecordDecl* acc = typeArgRecord(*spec, 3);
  if (layout == nullptr || acc == nullptr || acc->getQualifiedNameAsString() != "std::default_accessor") return nullptr;
  const std::string ln = layout->getQualifiedNameAsString();
  if (ln != "std::layout_right::mapping" && ln != "std::layout_left::mapping" && ln != "std::layout_right" &&
      ln != "std::layout_left")
    return nullptr;
  const auto* ext = dyn_cast_or_null<ClassTemplateSpecializationDecl>(typeArgRecord(*spec, 1));
  if (ext == nullptr || ext->getTemplateArgs().size() != 2 ||
      ext->getTemplateArgs()[0].getKind() != TemplateArgument::Type ||
      ext->getTemplateArgs()[1].getKind() != TemplateArgument::Pack || ext->getTemplateArgs()[1].pack_size() == 0)
    return nullptr;
  for (const TemplateArgument& e : ext->getTemplateArgs()[1].pack_elements())
    if (e.getKind() != TemplateArgument::Integral) return nullptr;
  return spec;
}

namespace {

const ClassTemplateSpecializationDecl& extentsOf(const ClassTemplateSpecializationDecl& md) {
  return *cast<ClassTemplateSpecializationDecl>(md.getTemplateArgs()[1].getAsType()->getAsCXXRecordDecl());
}

// The static extents, std::nullopt for std::dynamic_extent.
std::vector<std::optional<std::uint64_t>> staticExtents(const ClassTemplateSpecializationDecl& md) {
  std::vector<std::optional<std::uint64_t>> r;
  for (const TemplateArgument& e : extentsOf(md).getTemplateArgs()[1].pack_elements()) {
    const llvm::APSInt& v = e.getAsIntegral();
    if (v.isAllOnes()) r.emplace_back(std::nullopt);
    else r.emplace_back(v.getZExtValue());
  }
  return r;
}

QualType indexType(const ClassTemplateSpecializationDecl& md) {
  return extentsOf(md).getTemplateArgs()[0].getAsType().getCanonicalType();
}

bool layoutLeft(const ClassTemplateSpecializationDecl& md) {
  return typeArgRecord(md, 2)->getQualifiedNameAsString().starts_with("std::layout_left");
}

}  // namespace

// The data pointer and the number of elements of the extents: an array of
// rank unsigned longs, static extents included.
Text Translator::mdspanStruct(const ClassTemplateSpecializationDecl& spec) {
  std::string name = "struct pork_md_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  QualType el = spec.getTemplateArgs()[0].getAsType();
  TRY(et, cType(el.getUnqualifiedType()));
  types_.insert(name);
  out_.decls.emplace_back(name, name + " {\n  " + (el.isConstQualified() ? "const " : "") + et +
                                    " *data;\n  unsigned long e[" + std::to_string(staticExtents(spec).size()) +
                                    "];\n};\n");
  return name;
}

// The data handle: `x.data()` of a std::span, std::vector or std::array x
// (a path), or a C array a or a + k (k a constant) as STN-243 allows it,
// with the number of elements from the pointer on.
std::optional<std::pair<std::string, std::string>> Translator::mdspanSource(const Expr* e, QualType element,
                                                                           std::string& why) {
  e = e->IgnoreParenImpCasts();
  auto sameElement = [&](QualType t) {
    return ctx_.hasSameUnqualifiedType(t.getNonReferenceType(), element.getNonReferenceType());
  };
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
      mc != nullptr && mc->getNumArgs() == 0 && mc->getMethodDecl() != nullptr &&
      mc->getMethodDecl()->getIdentifier() != nullptr && mc->getMethodDecl()->getName() == "data") {
    const Expr* x = mc->getImplicitObjectArgument();
    QualType xt = x->getType().getNonReferenceType();
    if (!isPath(x) || !sameElement(mc->getType()->getPointeeType())) {
      why = "std::mdspan over data() of an object other than a variable or a field";
      return std::nullopt;
    }
    if (silverSpanSpec(xt) != nullptr || vectorSpec(xt) != nullptr) {
      auto o = objectExpr(x);
      if (!o) {
        why = o.error();
        return std::nullopt;
      }
      return std::pair{"(" + *o + ").data", "(" + *o + ").size"};
    }
    if (const ConstantArrayType* at = stdArraySpec(xt) != nullptr ? ownedArray(xt) : nullptr) {
      auto o = objectExpr(x);
      if (!o) {
        why = o.error();
        return std::nullopt;
      }
      return std::pair{"(" + *o + ").v", llvm::toString(at->getSize(), 10, false) + "ul"};
    }
  }
  // a or a + k of a C array
  const Expr* base = e;
  std::uint64_t k = 0;
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->getOpcode() == BO_Add) {
    Expr::EvalResult r;
    if (!b->getRHS()->EvaluateAsInt(r, ctx_) || r.Val.getInt().isNegative()) {
      why = "std::mdspan over a + k with k not a constant";
      return std::nullopt;
    }
    k = r.Val.getInt().getZExtValue();
    base = b->getLHS()->IgnoreParens();
  }
  if (const auto* decay = dyn_cast<ImplicitCastExpr>(base);
      decay != nullptr && decay->getCastKind() == CK_ArrayToPointerDecay)
    if (const auto* at = ctx_.getAsConstantArrayType(decay->getSubExpr()->getType());
        at != nullptr && sameElement(at->getElementType()) && isPath(decay->getSubExpr()) &&
        k <= at->getSize().getZExtValue()) {
      auto o = expr(decay->getSubExpr());
      if (!o) {
        why = o.error();
        return std::nullopt;
      }
      return std::pair{"((" + *o + ").v + " + std::to_string(k) + "ul)",
                       std::to_string(at->getSize().getZExtValue() - k) + "ul"};
    }
  why = "std::mdspan over a pointer whose extent is not known: data() of a std::span, std::vector or "
        "std::array, or a C array, is translated";
  return std::nullopt;
}

// mdspan(p, e...), with e every extent or the dynamic ones, and the copy
// constructor ([mdspan.mdspan.cons]). The preconditions: every extent is
// representable as index_type and not negative, a static one given equals
// its value ([mdspan.extents.cons]), and [p, p + required_span_size()) is
// an accessible range of p, which here means the product of the extents is
// at most the number of elements from p on.
std::optional<Text> Translator::mdspanConstruct(const CXXConstructExpr& c) {
  const ClassTemplateSpecializationDecl* spec = mdspanSpec(c.getType());
  if (spec == nullptr) return std::nullopt;
  const CXXConstructorDecl* ctor = c.getConstructor();
  if (ctor->isCopyOrMoveConstructor() && c.getNumArgs() == 1) return expr(c.getArg(0));
  if (c.getNumArgs() == 0 || !c.getArg(0)->getType()->isPointerType())
    return Text(fail("std::mdspan constructor other than from a pointer and extents (not translated yet)"));
  const std::vector<std::optional<std::uint64_t>> stat = staticExtents(*spec);
  const unsigned rank = stat.size();
  unsigned dynamic = 0;
  for (const auto& s : stat) dynamic += s ? 0 : 1;
  const unsigned given = c.getNumArgs() - 1;
  if (given != rank && given != dynamic)
    return Text(fail("std::mdspan constructor other than from a pointer and extents (not translated yet)"));
  for (unsigned i = 1; i < c.getNumArgs(); ++i)
    if (!c.getArg(i)->IgnoreParenImpCasts()->getType()->isIntegerType())
      return Text(fail("std::mdspan constructor other than from a pointer and extents (not translated yet)"));
  std::string why;
  auto src = mdspanSource(c.getArg(0), spec->getTemplateArgs()[0].getAsType(), why);
  if (!src) return Text(fail(why));
  TRY(st, mdspanStruct(*spec));
  const QualType it = indexType(*spec);
  const std::string k = std::to_string(++loops_);
  const std::string p = "pork_mdp" + k, a = "pork_mda" + k;
  QualType el = spec->getTemplateArgs()[0].getAsType();
  TRY(et, cType(el.getUnqualifiedType()));
  std::string s = "({ " + std::string(el.isConstQualified() ? "const " : "") + et + " *" + p + " = " + src->first +
                  "; unsigned long " + a + " = " + src->second + "; ";
  std::vector<std::string> ext;
  unsigned next = 1;
  for (unsigned r = 0; r < rank; ++r) {
    std::string x = "pork_mdx" + k + "_" + std::to_string(r);
    if (stat[r] && given == dynamic) {
      ext.push_back(std::to_string(*stat[r]) + "ul");
      continue;
    }
    const Expr* arg = c.getArg(next++)->IgnoreParenImpCasts();
    TRY(v, expr(arg));
    TRY(at, cType(arg->getType().getCanonicalType().getUnqualifiedType()));
    s += at + " " + x + " = " + v + "; ";
    std::string cond = arg->getType()->isSignedIntegerType() ? x + " >= 0 && " : "";
    cond += "(unsigned long long)" + x + " <= (unsigned long long)" + largestValue(it);
    s += "__CPROVER_assert(" + cond + ", " +
         quoted("precondition of 'std::mdspan::mdspan': an extent is representable as index_type") + "); ";
    if (stat[r])
      s += "__CPROVER_assert((unsigned long long)" + x + " == " + std::to_string(*stat[r]) + "ull, " +
           quoted("precondition of 'std::mdspan::mdspan': a static extent is given its own value") + "); ";
    ext.push_back("(unsigned long)" + x);
  }
  // The product, checked against the elements from p on one factor at a
  // time, so that it never wraps: a zero extent makes it zero.
  std::string zero, fits;
  std::string prefix = "1ul";
  for (unsigned r = 0; r < rank; ++r) {
    zero += (r == 0 ? "" : " || ") + ext[r] + " == 0";
    fits += (r == 0 ? "" : " && ") + ext[r] + " <= " + a + " / " + prefix;
    prefix = r == 0 ? ext[r] : "(" + prefix + " * " + ext[r] + ")";
  }
  s += "__CPROVER_assert(" + zero + " || (" + fits + "), " +
       quoted("precondition of 'std::mdspan::mdspan': [p, p + required_span_size()) is an accessible range") +
       "); ";
  if (ctx_.getTypeSize(it) < 64 || it->isSignedIntegerType())
    s += "__CPROVER_assert(" + zero + " || " + prefix + " <= (unsigned long)" + largestValue(it) + ", " +
         quoted("precondition of 'std::mdspan::mdspan': the size of the index space is representable as "
                "index_type") +
         "); ";
  s += "(" + st + "){ " + p + ", { " + llvm::join(ext, ", ") + " } }; })";
  return Text(s);
}

// m[i, ...] (precondition: every index is not negative and less than its
// extent), extent(r) (precondition r < rank()), size(), empty(), rank()
// and rank_dynamic() ([mdspan.mdspan.members], [mdspan.extents.obs]). The
// element of layout_right is at ((i0 * e1) + i1) * e2 + ..., of
// layout_left at i0 + e0 * (i1 + e1 * (...)).
std::optional<Text> Translator::mdspanCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object,
                                           unsigned first) {
  const ClassTemplateSpecializationDecl* spec = mdspanSpec(ctx_.getCanonicalTagType(md.getParent()));
  if (spec == nullptr) return std::nullopt;
  const std::string m = memberName(md);
  const unsigned nargs = c.getNumArgs() - first;
  const unsigned rank = staticExtents(*spec).size();
  TRY(it, cType(indexType(*spec)));
  if ((m == "rank" || m == "rank_dynamic") && nargs == 0) {
    unsigned dynamic = 0;
    for (const auto& s : staticExtents(*spec)) dynamic += s ? 0 : 1;
    return Text(std::to_string(m == "rank" ? rank : dynamic) + "ul");
  }
  if (object == nullptr || !isPath(object))
    return Text(fail("std::mdspan::" + m + " of an object other than a variable or a field (not translated yet)"));
  TRY(o, objectExpr(object));
  std::string product, zero;
  for (unsigned r = 0; r < rank; ++r) {
    product += (r == 0 ? "" : " * ") + o + ".e[" + std::to_string(r) + "]";
    zero += (r == 0 ? "" : " || ") + o + ".e[" + std::to_string(r) + "] == 0";
  }
  if (m == "size" && nargs == 0) return Text("(" + product + ")");
  if (m == "empty" && nargs == 0) return Text("(" + zero + ")");
  const std::string k = std::to_string(++loops_);
  if (m == "extent" && nargs == 1) {
    TRY(r, expr(c.getArg(first)));
    std::string x = "pork_mdr" + k;
    return Text("({ unsigned long " + x + " = " + r + "; __CPROVER_assert(" + x + " < " + std::to_string(rank) +
                "ul, " + quoted("precondition of 'std::mdspan::extent': r < rank()") + "); (" + it + ")" + o +
                ".e[" + x + " < " + std::to_string(rank) + "ul ? " + x + " : 0]; })");
  }
  if (m == "operator[]" && nargs == rank) {
    std::string s = "(*({ ", cond, off;
    std::vector<std::string> ix;
    for (unsigned r = 0; r < rank; ++r) {
      const Expr* arg = c.getArg(first + r)->IgnoreParenImpCasts();
      if (!arg->getType()->isIntegerType())
        return Text(fail("std::mdspan::operator[] with an array or a span of indices (not translated yet)"));
      TRY(v, expr(arg));
      TRY(at, cType(arg->getType().getCanonicalType().getUnqualifiedType()));
      std::string x = "pork_mdi" + k + "_" + std::to_string(r);
      s += at + " " + x + " = " + v + "; ";
      cond += (r == 0 ? "" : " && ") + std::string(arg->getType()->isSignedIntegerType() ? x + " >= 0 && " : "") +
              "(unsigned long long)" + x + " < " + o + ".e[" + std::to_string(r) + "]";
      ix.push_back("(unsigned long)" + x);
    }
    if (layoutLeft(*spec)) {
      off = ix[rank - 1];
      for (unsigned r = rank - 1; r-- > 0;) off = ix[r] + " + " + o + ".e[" + std::to_string(r) + "] * (" + off + ")";
    } else {
      off = ix[0];
      for (unsigned r = 1; r < rank; ++r) off = "(" + off + ") * " + o + ".e[" + std::to_string(r) + "] + " + ix[r];
    }
    s += "__CPROVER_assert(" + cond + ", " +
         quoted("precondition of 'std::mdspan::operator[]': every index is less than its extent") + "); &" + o +
         ".data[" + off + "]; }))";
    return Text(s);
  }
  return Text(fail("std::mdspan::" + m + " (not translated yet)"));
}

// SLV-239: a std::mdspan is translated only as a local variable (not
// static, not a reference): its pointer comes from a construction in the
// function. A parameter, a result or a field would need the extent of a
// pointer the function did not see made.
std::optional<std::string> Translator::mdspanUse() {
  auto isMd = [&](QualType t) { return mdspanSpec(t) != nullptr; };
  for (const ParmVarDecl* p : fd_.parameters())
    if (isMd(p->getType())) return std::string("std::mdspan parameter (not translated yet)");
  if (isMd(fd_.getReturnType())) return std::string("std::mdspan result (not translated yet)");
  if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_))
    for (const FieldDecl* f : md->getParent()->fields())
      if (isMd(f->getType())) return std::string("std::mdspan field (not translated yet)");
  if (!fd_.hasBody()) return std::nullopt;
  std::optional<std::string> why;
  std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
    if (s == nullptr || why) return;
    if (const auto* ds = dyn_cast<DeclStmt>(s))
      for (const Decl* d : ds->decls())
        if (const auto* v = dyn_cast<VarDecl>(d);
            v != nullptr && isMd(v->getType()) && (!v->hasLocalStorage() || v->getType()->isReferenceType()))
          why = "std::mdspan other than a local variable (not translated yet)";
    if (const auto* l = dyn_cast<LambdaExpr>(s))
      for (const LambdaCapture& cap : l->captures())
        if (cap.capturesVariable() && isMd(cap.getCapturedVar()->getType()))
          why = "std::mdspan captured by a lambda (not translated yet)";
    for (const Stmt* k : s->children()) scan(k);
  };
  scan(fd_.getBody());
  return why;
}

}  // namespace pork::ctranslate
