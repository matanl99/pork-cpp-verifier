// C types, arrays, bitsets and indexed positions.
#include "Translator.hpp"
#include "LibraryOrigin.hpp"

using namespace clang;

namespace pork::ctranslate {

// --- Typer ---------------------------------------------------------------
Text Translator::cType(QualType t) {
  t = t.getCanonicalType().getUnqualifiedType();
  // SLV-159: an element of a vector of tasks is its result, whether a
  // thread is joinable(), or nothing.
  if (taskElementTypes_.contains(t.getTypePtr())) {
    if (t->getAsCXXRecordDecl()->getName() == "jthread") return std::string("_Bool");  // joinable()
    const auto* spec = cast<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
    if (spec->getTemplateArgs()[0].getAsType()->isVoidType()) return unitStruct();
    return cType(spec->getTemplateArgs()[0].getAsType());
  }
  // SLV-255 (planned): Stone takes vector values (STN-269); Silver does
  // not translate them yet.
  if (const auto* v = t->getAs<VectorType>())
    return fail("vector values (" + std::to_string(v->getNumElements()) + " lanes of " +
                v->getElementType().getAsString() + ") (not translated yet)");
  if (const auto* bt = t->getAs<BuiltinType>()) {
    switch (bt->getKind()) {
      case BuiltinType::Bool: return "_Bool";
      case BuiltinType::Char_S:
      case BuiltinType::Char_U: return "char";
      case BuiltinType::SChar: return "signed char";
      case BuiltinType::UChar: return "unsigned char";
      case BuiltinType::Short: return "short";
      case BuiltinType::UShort: return "unsigned short";
      case BuiltinType::Int: return "int";
      case BuiltinType::UInt: return "unsigned int";
      case BuiltinType::Long: return "long";
      case BuiltinType::ULong: return "unsigned long";
      case BuiltinType::Int128:
      case BuiltinType::UInt128:
        out_.assumptions.insert("target supports __int128");
        return bt->getKind() == BuiltinType::Int128 ? "__int128" : "unsigned __int128";
      case BuiltinType::LongLong: return "long long";
      case BuiltinType::ULongLong: return "unsigned long long";
      case BuiltinType::Float: return "float";
      case BuiltinType::Double: return "double";
      case BuiltinType::LongDouble:
        return fail("long double values in the target's x87 80-bit format");  // SLV-2
      // SLV-65: teckentyperna är heltalstyper med målets bredd och tecken
      // ([basic.fundamental]); i C den heltalstyp som har samma. Befordran
      // ([conv.prom]) blir då densamma som i C.
      case BuiltinType::Char8:
      case BuiltinType::Char16:
      case BuiltinType::Char32:
      case BuiltinType::WChar_S:
      case BuiltinType::WChar_U: {
        uint64_t bits = ctx_.getTypeSize(t);
        bool isSigned = t->isSignedIntegerType();
        for (const auto& [name, width, sign] :
             {std::tuple{"unsigned char", ctx_.getTypeSize(ctx_.UnsignedCharTy), false},
              std::tuple{"signed char", ctx_.getTypeSize(ctx_.SignedCharTy), true},
              std::tuple{"unsigned short", ctx_.getTypeSize(ctx_.UnsignedShortTy), false},
              std::tuple{"short", ctx_.getTypeSize(ctx_.ShortTy), true},
              std::tuple{"unsigned int", ctx_.getTypeSize(ctx_.UnsignedIntTy), false},
              std::tuple{"int", ctx_.getTypeSize(ctx_.IntTy), true}})
          if (width == bits && sign == isSigned) return std::string(name);
        break;
      }
      // SLV-25: std::nullptr_t has one value; it is read only as the null
      // pointer (CK_NullToPointer), so the byte stored is never read.
      case BuiltinType::NullPtr: return std::string("unsigned char");
      default: break;
    }
    return fail("type " + t.getAsString() + " is not supported");
  }
  if (const auto* at = ownedArray(t)) return arrayStruct(*at);
  if (stdArraySpec(t) != nullptr) return fail("type " + t.getAsString() + " is not supported");  // N == 0
  const TagDecl* tag = t->getAsTagDecl();
  if (const auto* ed = dyn_cast_or_null<EnumDecl>(tag)) return cType(ed->getIntegerType());
  if (isOrdering(t)) return std::string("signed char");  // SLV-60
  if (const auto* rd = dyn_cast_or_null<CXXRecordDecl>(tag)) return record(*rd);
  if (const auto* rd = dyn_cast_or_null<RecordDecl>(tag); rd != nullptr && !rd->isUnion()) return cRecord(*rd);
  // STN-268, SLV-254: with the bytes it has written.
  if (const RecordDecl* u = programUnion(t)) return unionStruct(*u);
  return fail("type " + t.getAsString() + " is not supported");
}

// SLV-200: a struct of C (STN-260) is translated as itself, its fields
// as their types: value types and owned arrays of them.
Text Translator::cRecord(const RecordDecl& decl) {
  const RecordDecl* rd = decl.getDefinition();
  std::string shown = decl.getTypedefNameForAnonDecl() != nullptr ? decl.getTypedefNameForAnonDecl()->getNameAsString()
                                                                  : decl.getNameAsString();
  if (rd == nullptr) return fail("incomplete type struct " + shown);
  std::string name = "struct s_" + ident(shown) + "_" + hash8(usrOf(*rd));
  if (!types_.insert(name).second) return name;
  std::string fields;
  for (const FieldDecl* f : rd->fields()) {
    // STN-260: an observing pointer field (SLV-201). Any other pointer
    // field (a handle to a struct the unit only declares) is a placeholder
    // as in C++ (SLV-117): a function that does not use it is proved, any
    // use of it is not translated.
    if (unusedPointer(f)) {
      fields += "  " + unusedPointerStruct() + " " + f->getNameAsString() + ";\n";
      continue;
    }
    if (f->getType()->isPointerType() && !observedPointer(f)) return unusedPointerUse(*f);
    TRY(t, f->getType()->isPointerType() ? observedPointerType(*f) : cType(f->getType()));
    fields += "  " + t + " " + cField(*f) + ";\n";
  }
  if (fields.empty()) fields = "  char pork_empty;\n";
  out_.decls.emplace_back(name, name + " {\n" + fields + "};\n");
  return name;
}

// En ägd array T[N], eller std::array<T, N> med N > 0 (samma C-struct).
const ConstantArrayType* Translator::ownedArray(QualType t) const {
  t = t.getNonReferenceType().getCanonicalType();
  if (const auto* at = ctx_.getAsConstantArrayType(t)) return at;
  // SLV-184: the bits of a std::bitset<N> are the value bool[N], bit k at
  // v[k] (a bitset has no iterators or data(), so no form of the program
  // takes it as a range).
  if (const auto* bs = bitsetSpec(t)) {
    QualType arr = ctx_.getConstantArrayType(ctx_.BoolTy,
                                             llvm::APInt(64, bs->getTemplateArgs()[0].getAsIntegral().getZExtValue()),
                                             nullptr, ArraySizeModifier::Normal, 0);
    return ctx_.getAsConstantArrayType(arr);
  }
  const auto* spec = stdArraySpec(t);
  if (spec == nullptr || spec->getTemplateArgs().size() != 2) return nullptr;
  const TemplateArgument& n = spec->getTemplateArgs()[1];
  if (n.getKind() != TemplateArgument::Integral) return nullptr;  // N == 0: SLV-79
  QualType arr = ctx_.getConstantArrayType(spec->getTemplateArgs()[0].getAsType(),
                                           llvm::APInt(64, n.getAsIntegral().getZExtValue()), nullptr,
                                           ArraySizeModifier::Normal, 0);
  return ctx_.getAsConstantArrayType(arr);
}

// Index i i en ägd array med N element: `({ T pork_ix = i; assert(0 <= pork_ix < N); pork_ix; })`.
// Är i en variabel eller en konstant skrivs kontrollen på i själv,
// `(assert((unsigned long long)(i) < N), (i))`: en analysator som snävar in
// värdet efter kontrollen (Frama-C Eva) snävar då in variabeln, inte en
// temporär. Samma villkor: ett negativt i blir stort.
Text Translator::checkedIndex(const Expr* idx, const llvm::APInt& size, const std::string& message, const std::string& thrown) {
  TRY(i, expr(idx));
  TRY(it, cType(idx->getType()));
  std::string n = llvm::toString(size, 10, false);
  const Expr* bare = idx->IgnoreParenImpCasts();
  const auto* dr = dyn_cast<DeclRefExpr>(bare);
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  bool pure = (vd != nullptr && !vd->getType().isVolatileQualified()) || bare->isIntegerConstantExpr(ctx_);
  if (ctx_.getIntWidth(idx->getType()) > 64)
    return "({ " + it + " pork_ix = " + i + "; " +
           check("(unsigned __int128)pork_ix < " + n + "ULL", message, thrown) + "; pork_ix; })";
  if (pure)
    return "(" + check("(unsigned long long)(" + i + ") < " + n + "ULL", message, thrown) + ", (" + i + "))";
  std::string cond = idx->getType()->isSignedIntegerOrEnumerationType()
                         ? "(long long)pork_ix >= 0LL && (long long)pork_ix < " + n + "LL"
                         : "(unsigned long long)pork_ix < " + n + "ULL";
  return "({ " + it + " pork_ix = " + i + "; " + check(cond, message, thrown) + "; pork_ix; })";
}

// std::array<T, N>: operator[] och at med kontroll, front/back (N > 0),
// size/max_size/empty och fill. Objektet är structen med v[N].
Text Translator::arrayCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
  std::string member = memberName(md);
  QualType objectType = object->getType();
  if (objectType->isPointerType()) objectType = objectType->getPointeeType();  // a->size()
  const ConstantArrayType* at = ownedArray(objectType);
  if (at == nullptr) return fail("std::array::" + member + " on an empty array");
  if (out_.comparison.buffer == Comparison::Buffer::fixed && pork::library::systemDeclaration(md) &&
      (member == "operator[]" || member == "at" || member == "front" || member == "back" ||
       member == "size" || member == "max_size" || member == "empty"))
    out_.comparison.arrayAccesses.insert(usrOf(md));
  std::string n = llvm::toString(at->getSize(), 10, false);
  unsigned nargs = c.getNumArgs() - first;
  TRY(o, objectExpr(object));
  if ((member == "size" || member == "max_size") && nargs == 0) return n + "ul";
  if (member == "empty" && nargs == 0) return std::string(at->getSize() == 0 ? "1" : "0");
  if ((member == "front" || member == "back") && nargs == 0 && at->getSize() == 0)  // SLV-79
    return "(*(__CPROVER_assert(0, " + quoted("precondition of 'std::array::" + member + "': !empty()") + "), &" + o +
           ".v[0]))";
  if (member == "front" && nargs == 0) return o + ".v[0]";
  if (member == "back" && nargs == 0) return o + ".v[" + n + "ul - 1]";
  if ((member == "operator[]" || member == "at") && nargs == 1) {
    TRY(k, checkedIndex(c.getArg(first), at->getSize(),
                        "precondition of 'std::array::" + member + "': index < size()",
                        member == "at" ? "std::out_of_range" : ""));
    return o + ".v[" + k + "]";
  }
  if (member == "fill" && nargs == 1) {
    if (!isPath(object)) return fail("std::array::fill on a temporary");
    TRY(x, expr(c.getArg(first)));
    TRY(et, cType(at->getElementType()));
    return "({ " + et + " pork_fx = " + x + "; for (unsigned long pork_fk = 0; pork_fk < " + n +
           "ul; ++pork_fk) " + o + ".v[pork_fk] = pork_fx; })";
  }
  if (member == "swap" && nargs == 1) return swapPaths(object, c.getArg(first), "std::array::swap");
  return fail("std::array::" + member + " (not translated yet)");
}

// SLV-184, [template.bitset]: the members of std::bitset<N> on its bits
// v[0..N). A position out of range throws std::out_of_range (test, set,
// reset, flip) or breaks the precondition of operator[]; to_ulong and
// to_ullong throw std::overflow_error when a set bit does not fit.
Text Translator::bitsetCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first) {
  std::string member = memberName(md);
  QualType objectType = object->getType();
  if (objectType->isPointerType()) objectType = objectType->getPointeeType();
  const ConstantArrayType* at = ownedArray(objectType);
  if (at == nullptr) return fail("std::bitset::" + member + " (not translated yet)");
  if (std::optional<Text> once = onceObject(object, "std::bitset::" + member, objectType,
                                            [&] { return bitsetCall(c, md, object, first); }))
    return *once;
  std::uint64_t bits = at->getSize().getZExtValue();
  std::string n = std::to_string(bits) + "ul";
  unsigned nargs = c.getNumArgs() - first;
  TRY(o, objectExpr(object));
  TRY(ct, cType(objectType.getNonReferenceType().getUnqualifiedType()));
  std::string k = "pork_bk" + std::to_string(++loops_);
  auto each = [&](const std::string& body) { return "for (unsigned long " + k + " = 0; " + k + " < " + n + "; ++" + k + ") " + body; };
  auto all = [&](const std::string& cond) { return forAll(k, n, cond); };
  if (member == "size" && nargs == 0) return n;
  if (member == "count" && nargs == 0)
    return "({ unsigned long pork_bc = 0; " + each("pork_bc += " + o + ".v[" + k + "];") + " pork_bc; })";
  if (member == "any" && nargs == 0) return "(!" + all("!" + o + ".v[" + k + "]") + ")";
  if (member == "none" && nargs == 0) return all("!" + o + ".v[" + k + "]");
  if (member == "all" && nargs == 0) return all(o + ".v[" + k + "]");
  if ((member == "test" || member == "operator[]") && nargs == 1) {
    TRY(i, checkedIndex(c.getArg(first), at->getSize(),
                        member == "test" ? "std::bitset::test throws std::out_of_range: pos >= N"
                                         : "precondition of 'std::bitset::operator[]': pos < size()",
                        member == "test" ? "std::out_of_range" : ""));
    if (member == "operator[]" && !md.isConst()) return fail("std::bitset::reference (not translated yet)");
    return "((_Bool)" + o + ".v[" + i + "])";
  }
  if ((member == "operator==" || member == "operator!=") && nargs == 1) {
    TRY(b, expr(c.getArg(first)));
    std::string eq = "({ " + ct + " pork_bb = " + b + "; " + all(o + ".v[" + k + "] == pork_bb.v[" + k + "]") + "; })";
    return member == "operator==" ? eq : "(!" + eq + ")";
  }
  if ((member == "to_ulong" || member == "to_ullong") && nargs == 0) {
    std::string width = member == "to_ulong" ? std::to_string(ctx_.getTypeSize(ctx_.UnsignedLongTy)) + "ul"
                                             : std::to_string(ctx_.getTypeSize(ctx_.UnsignedLongLongTy)) + "ul";
    std::string rt = member == "to_ulong" ? "unsigned long" : "unsigned long long";
    std::string fits = check(all(k + " < " + width + " || !" + o + ".v[" + k + "]"),
                             "std::bitset::" + member + " throws std::overflow_error: the value does not fit",
                             "std::overflow_error");
    return "({ " + fits + "; " + rt + " pork_bv = 0; " +
           each("if (" + k + " < " + width + " && " + o + ".v[" + k + "]) pork_bv |= (" + rt + ")1 << " + k + ";") +
           " pork_bv; })";
  }
  if (member == "operator~" && nargs == 0)
    return "({ " + ct + " pork_bn = " + o + "; " + each("pork_bn.v[" + k + "] = !pork_bn.v[" + k + "];") + " pork_bn; })";
  if ((member == "operator<<" || member == "operator>>") && nargs == 1) {
    TRY(s, expr(c.getArg(first)));
    std::string src = member == "operator<<" ? "(" + k + " >= pork_bs ? " + o + ".v[" + k + " - pork_bs] : 0)"
                                             : "(" + k + " + pork_bs < " + n + " ? " + o + ".v[" + k + " + pork_bs] : 0)";
    return "({ unsigned long pork_bs = (unsigned long)(" + s + "); if (pork_bs > " + n + ") pork_bs = " + n + "; " +
           ct + " pork_bn; " + each("pork_bn.v[" + k + "] = " + src + ";") + " pork_bn; })";
  }
  if (!isPath(object)) return fail("std::bitset::" + member + " on a temporary");
  // The changes return *this.
  auto self = [&](const std::string& body) { return "(*({ " + body + " &" + o + "; }))"; };
  if ((member == "set" || member == "reset" || member == "flip") && nargs == 0) {
    std::string v = member == "set" ? "1" : member == "reset" ? "0" : "!" + o + ".v[" + k + "]";
    return self(each(o + ".v[" + k + "] = " + v + ";"));
  }
  if ((member == "set" || member == "reset" || member == "flip") && (nargs == 1 || (nargs == 2 && member == "set"))) {
    TRY(i, checkedIndex(c.getArg(first), at->getSize(),
                        "std::bitset::" + member + " throws std::out_of_range: pos >= N", "std::out_of_range"));
    std::string v = "1";
    if (member == "reset") v = "0";
    if (member == "flip") v = "!" + o + ".v[pork_bi]";
    if (nargs == 2) {
      TRY(x, expr(c.getArg(first + 1)));
      v = "(_Bool)(" + x + ")";
    }
    return self("unsigned long pork_bi = " + i + "; " + o + ".v[pork_bi] = " + v + ";");
  }
  if ((member == "operator&=" || member == "operator|=" || member == "operator^=") && nargs == 1) {
    TRY(b, expr(c.getArg(first)));
    std::string op = member.substr(8, 1);
    return self(ct + " pork_bb = " + b + "; " +
                each(o + ".v[" + k + "] = (_Bool)(" + o + ".v[" + k + "] " + op + " pork_bb.v[" + k + "]);"));
  }
  if ((member == "operator<<=" || member == "operator>>=") && nargs == 1) {
    TRY(s, expr(c.getArg(first)));
    std::string src = member == "operator<<=" ? "(" + k + " >= pork_bs ? pork_bo.v[" + k + " - pork_bs] : 0)"
                                              : "(" + k + " + pork_bs < " + n + " ? pork_bo.v[" + k + " + pork_bs] : 0)";
    return self("unsigned long pork_bs = (unsigned long)(" + s + "); if (pork_bs > " + n + ") pork_bs = " + n + "; " +
                ct + " pork_bo = " + o + "; " + each(o + ".v[" + k + "] = " + src + ";"));
  }
  if (member == "operator=" && nargs == 1) {
    TRY(b, expr(c.getArg(first)));
    return self(o + " = " + b + ";");
  }
  return fail("std::bitset::" + member + " (not translated yet)");
}

// swap av två vägar av samma typ: C-värdena byter plats (modellen av
// std::array, std::string, std::vector ... är ett värde).
Text Translator::swapPaths(const Expr* a, const Expr* b, const std::string& what) {
  if (!isPath(a) || !isPath(b)) return fail(what + " on a temporary");
  QualType t = a->getType().getNonReferenceType().getUnqualifiedType();
  if (!ctx_.hasSameType(t, b->getType().getNonReferenceType().getUnqualifiedType()))
    return fail(what + " of two different types");
  // The pointer is a complete array value in the model. The explicit
  // length field is swapped separately by the next source statement.
  const auto* field = owningField(a);
  const auto* other = owningField(b);
  // The same owning field of two objects (array or single value): the
  // field proof (STN-106) checked the swap.
  if ((field || other) && (!field || field != other || !owning_.owning(field)))
    return fail(what + " on incompatible owner fields");
  TRY(ct, field ? ownedStruct(*field) : cType(t));
  TRY(x, expr(a));
  TRY(y, expr(b));
  std::string k = "pork_sw" + std::to_string(++loops_);
  return "({ " + ct + " " + k + " = " + x + "; " + x + " = " + y + "; " + y + " = " + k + "; })";
}

// Fria funktioner på std::array<T, N> (N > 0): ==, != (elementvis, T ett
// tal, en enum eller bool), std::get<I> (elementet, I < N enligt
// kompilatorn) och std::swap (även för andra typer, två vägar).
std::optional<Text> Translator::arrayFunction(const CallExpr& c, const FunctionDecl& callee) {
  std::string name = callee.getNameAsString();
  if (name == "get" && c.getNumArgs() == 1 && ownedArray(c.getArg(0)->getType()) != nullptr &&
      stdArraySpec(c.getArg(0)->getType()) != nullptr) {
    const TemplateArgumentList* targs = callee.getTemplateSpecializationArgs();
    if (targs == nullptr || targs->size() == 0 || targs->get(0).getKind() != TemplateArgument::Integral)
      return std::nullopt;
    auto o = expr(c.getArg(0));
    if (!o) return o;
    return Text(*o + ".v[" + std::to_string(targs->get(0).getAsIntegral().getZExtValue()) + "ul]");
  }
  if (name == "swap" && c.getNumArgs() == 2) return swapPaths(c.getArg(0), c.getArg(1), "std::swap");
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  if (oc == nullptr || c.getNumArgs() != 2) return std::nullopt;
  OverloadedOperatorKind op = oc->getOperator();
  if (op != OO_EqualEqual && op != OO_ExclaimEqual) return std::nullopt;
  const ConstantArrayType* at = ownedArray(c.getArg(0)->getType());
  if (at == nullptr || stdArraySpec(c.getArg(0)->getType()) == nullptr ||
      stdArraySpec(c.getArg(1)->getType()) == nullptr)
    return std::nullopt;
  if (!at->getElementType()->isArithmeticType() && !at->getElementType()->isEnumeralType())
    return Text(fail("== on std::array of " + at->getElementType().getAsString()));
  auto r = arrayCompare(c.getArg(0), c.getArg(1), *at, false);
  if (!r) return r;
  return Text("(" + *r + (op == OO_EqualEqual ? " == 0)" : " != 0)"));
}

// Jämförelse av två std::array<T, N>: 0 om lika; med `order` -1/1 efter
// första olika element (lexikografiskt), och 2 om det är oordnat (flyttal
// med NaN, SLV-78); annars 1.
Text Translator::arrayCompare(const Expr* a, const Expr* b, const ConstantArrayType& at, bool order) {
  TRY(ct, cType(a->getType().getNonReferenceType().getUnqualifiedType()));
  TRY(x, expr(a));
  TRY(y, expr(b));
  std::string k = std::to_string(++loops_);
  std::string l = "pork_al" + k, r = "pork_ar" + k, i = "pork_ai" + k, res = "pork_ac" + k;
  std::string n = llvm::toString(at.getSize(), 10, false) + "ul";
  std::string li = l + ".v[" + i + "]", ri = r + ".v[" + i + "]";
  std::string diff = !order                                   ? "1"
                     : at.getElementType()->isRealFloatingType() ? li + " < " + ri + " ? -1 : " + li + " > " + ri + " ? 1 : 2"
                                                                 : li + " < " + ri + " ? -1 : 1";
  return "({ " + ct + " " + l + " = " + x + "; " + ct + " " + r + " = " + y + "; int " + res +
         " = 0; for (unsigned long " + i + " = 0; " + i + " < " + n + " && " + res + " == 0; ++" + i + ") if (" +
         l + ".v[" + i + "] != " + r + ".v[" + i + "]) " + res + " = " + diff + "; " + res + "; })";
}

// a < b ... med C++20-omskrivning (<=>) på std::array<T, N> med T ett
// heltal, en enum, bool eller ett flyttal (SLV-78: <=> är en
// partial_ordering; oordnat gör alla fyra falska).
std::optional<Text> Translator::arrayRelational(const CXXRewrittenBinaryOperator& rw) {
  CXXRewrittenBinaryOperator::DecomposedForm d = rw.getDecomposedForm();
  if (!BinaryOperator::isRelationalOp(d.Opcode)) return std::nullopt;
  if (stdArraySpec(d.LHS->getType()) == nullptr || stdArraySpec(d.RHS->getType()) == nullptr) return std::nullopt;
  const ConstantArrayType* at = ownedArray(d.LHS->getType());
  if (at == nullptr) return std::nullopt;
  if (!at->getElementType()->isIntegralOrEnumerationType() && !at->getElementType()->isRealFloatingType())
    return Text(fail("ordering of std::array of " + at->getElementType().getAsString()));
  auto r = arrayCompare(d.LHS, d.RHS, *at, true);
  if (!r) return r;
  std::string op = BinaryOperator::getOpcodeStr(d.Opcode).str();
  if (!at->getElementType()->isRealFloatingType()) return Text("(" + *r + " " + op + " 0)");
  std::string t = "pork_ao" + std::to_string(++loops_);
  return Text("({ int " + t + " = " + *r + "; " + t + " != 2 && " + t + " " + op + " 0; })");
}

// SLV-44: en ägd array T[N] (STN-75) blir `struct pork_arr_<T>_<N> { T v[N]; }`,
// ett värde i C som i C++ (kopieras, fält, indata från en nondet-funktion).
// Samma struct som span-datan i testramen.
// STN-254: a pointer to an array of variable length of T is {size, data}:
// the length on entry and the address of the first element, or null.
Text Translator::vlaStruct(QualType element) {
  TRY(et, cType(element.getUnqualifiedType()));
  bool c = element.isConstQualified();
  std::string name = std::string("struct pork_vla_") + (c ? "c_" : "") + ident(et);
  if (types_.insert(name).second)
    out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n  " + (c ? "const " : "") + et + " *data;\n};\n");
  return name;
}

Text Translator::arrayStruct(const ConstantArrayType& at) {
  // SLV-201: an array of observing pointers (STN-260, `const T *p[N]`).
  if (observedPointee(at.getElementType())) {
    TRY(pt, observedPointerType(at.getElementType()));
    std::string n = llvm::toString(at.getSize(), 10, false) + "ul";
    std::string name = "struct pork_oarr_" + mangled(pt) + "_" + n;
    out_.decls.emplace_back(name, name + " {\n  " + pt + "v[" + n + "];\n};\n");
    return name;
  }
  TRY(et, cType(at.getElementType()));
  std::string n = llvm::toString(at.getSize(), 10, false) + "ul";
  std::string name = "struct pork_arr_" + mangled(et) + "_" + n;
  // SLV-79: C har inga arrayer med 0 element; v[0] används aldrig (index och
  // front/back på en tom array är fynd, looparna går N varv).
  std::string dim = at.getSize() == 0 ? "1ul" : n;
  out_.decls.emplace_back(name, name + " {\n  " + et + " v[" + dim + "];\n};\n");
  return name;
}

// a[i] för en ägd array: elementet i structen, med kontrollen 0 <= i < N.
// STN-191: element `index` of the array of a position: `.v[i]` of an owned
// array or a std::array, `.data[i]` of the elements of a std::vector,
// std::basic_string or std::span (data()).
Text Translator::positionElement(const array_positions::Position& p, const std::string& index) {
  TRY(a, expr(p.array));
  return a + (p.runTimeLength() ? ".data[" : ".v[") + index + "]";
}

// `*(a + k)`, `(a + k)->m` as Stone permits them (STN-191): k < N.
std::optional<array_positions::Position> Translator::readPosition(const Expr* e) {
  auto p = array_positions::position(e, ctx_);
  if (!p || !p->readable()) return std::nullopt;
  return p;
}

Text Translator::subscript(const ArraySubscriptExpr& s) {
  if (localArrayOwned(s.getBase())) return localArrayElement(s);  // SLV-242
  const Expr* base = s.getBase()->IgnoreParens();
  const auto* decay = dyn_cast<ImplicitCastExpr>(base);
  if (decay == nullptr || decay->getCastKind() != CK_ArrayToPointerDecay)
    return fail("subscript of a pointer");
  // STN-254: (*a)[k] for `const T (*a)[n]`: k below the length on entry.
  if (const auto* u = dyn_cast<UnaryOperator>(decay->getSubExpr()->IgnoreParens());
      u != nullptr && u->getOpcode() == UO_Deref && !vlaPointee(u->getSubExpr()->getType()).isNull()) {
    TRY(a, expr(u->getSubExpr()));
    TRY(index, expr(s.getIdx()));
    std::string k = "pork_vk" + std::to_string(++loops_), v = "pork_vv" + std::to_string(loops_);
    TRY(vt, vlaStruct(vlaPointee(u->getSubExpr()->getType())));
    std::string kt = s.getIdx()->getType()->isSignedIntegerType() ? "long long" : "unsigned long long";
    return "(*({ " + vt + " " + v + " = " + a + "; " + kt + " " + k + " = " + index + "; " +
           check(v + ".data != 0", "null pointer to an array of variable length") + "; " +
           check(std::string(kt == "long long" ? k + " >= 0 && " : "") + "(unsigned long long)" + k + " < " + v + ".size",
                 "array index out of bounds") +
           "; &" + v + ".data[" + k + "]; }))";
  }
  const ConstantArrayType* at = ctx_.getAsConstantArrayType(decay->getSubExpr()->getType());
  if (at == nullptr) return fail("subscript of an array without a known size");
  TRY(a, expr(decay->getSubExpr()));
  TRY(k, checkedIndex(s.getIdx(), at->getSize(), "array index out of bounds"));
  return a + ".v[" + k + "]";
}

}  // namespace pork::ctranslate
