// SLV-255: the vector values of STN-269. A vector is a C struct of lanes,
// and each operation is written lane by lane where it stands, so the
// checks of the provers and of Pork are on its line. Integer lanes wrap as
// clang defines them; division, shifts, conversions and element indices
// are checked per lane.
#include "Translator.hpp"
#include "VectorTypes.hpp"
#include "Intrinsics.hpp"
#include "VectorPlace.hpp"

#include <clang/Lex/Lexer.h>

using namespace clang;

namespace pork::ctranslate {

namespace {

std::string lane(const std::string& v, unsigned k) { return v + ".l[" + std::to_string(k) + "]"; }

}  // namespace

Text Translator::simdType(const VectorType& v) {
  TRY(et, cType(v.getElementType()));
  std::string n = std::to_string(v.getNumElements());
  std::string name = "struct pork_simd" + n + "_" + mangled(et);
  if (types_.insert(name).second) out_.decls.emplace_back(name, name + " {\n  " + et + " l[" + n + "];\n};\n");
  return name;
}

// The 64-bit wrapping operations, written so that no operation of their
// own overflows (--silver-strict checks unsigned arithmetic too).
void Translator::simdWrap64() {
  out_.decls.emplace_back(
      "fn:pork_wrap64",
      "static unsigned long long pork_wrap_add64(unsigned long long a, unsigned long long b)\n{\n"
      "  return b <= 18446744073709551615ull - a ? a + b : b - (18446744073709551615ull - a) - 1ull;\n}\n"
      "static unsigned long long pork_wrap_sub64(unsigned long long a, unsigned long long b)\n{\n"
      "  return a >= b ? a - b : 18446744073709551615ull - (b - a) + 1ull;\n}\n"
      "static unsigned long long pork_wrap_mul64(unsigned long long a, unsigned long long b)\n{\n"
      "  unsigned long long al = a & 0xffffffffull, ah = a >> 32, bl = b & 0xffffffffull, bh = b >> 32;\n"
      "  unsigned long long cross = ((al * bh) & 0xffffffffull) + ((ah * bl) & 0xffffffffull);\n"
      "  return pork_wrap_add64(al * bl, (cross & 0xffffffffull) << 32);\n}\n");
}

// a OP b for one integer lane of type et, modulo 2^width (SLV-255 (a)).
Text Translator::simdWrap(BinaryOperatorKind op, QualType et, const std::string& a, const std::string& b) {
  TRY(t, cType(et));
  TRY(u, cType(ctx_.getCorrespondingUnsignedType(et)));
  unsigned w = ctx_.getIntWidth(et);
  std::string ua = "(unsigned long long)(" + u + ")(" + a + ")", ub = "(unsigned long long)(" + u + ")(" + b + ")";
  std::string r;
  if (w <= 32) {
    if (op == BO_Add) r = ua + " + " + ub;
    else if (op == BO_Sub) r = ua + " + ((1ull << " + std::to_string(w) + ") - " + ub + ")";
    else r = ua + " * " + ub;
  } else if (w == 64) {
    simdWrap64();
    r = std::string(op == BO_Add ? "pork_wrap_add64(" : op == BO_Sub ? "pork_wrap_sub64(" : "pork_wrap_mul64(") + ua +
        ", " + ub + ")";
  } else {
    return fail("vector lanes of " + std::to_string(w) + " bits (not translated yet)");
  }
  return "(" + t + ")(" + u + ")(" + r + ")";
}

// One lane of a binary operation, with its checks as statements in `checks`.
Text Translator::simdLane(BinaryOperatorKind op, QualType et, QualType rt, const std::string& a, const std::string& b,
                          std::string& checks) {
  TRY(t, cType(et));
  bool integer = et->isIntegerType();
  switch (op) {
    case BO_Add: case BO_Sub: case BO_Mul:
      if (integer) return simdWrap(op, et, a, b);
      return "(" + a + (op == BO_Add ? " + " : op == BO_Sub ? " - " : " * ") + b + ")";
    case BO_Div: case BO_Rem: {
      // (b) The provers check a lane that is 0. The minimum divided by -1
      // is checked here: below int's width the operands are promoted and
      // the quotient fits, but the lane's own division is undefined.
      if (integer && et->isSignedIntegerType()) {
        llvm::APSInt min = llvm::APSInt::getMinValue(ctx_.getIntWidth(et), false);
        checks += "__CPROVER_assert(!((" + a + ") == (" + t + ")(" + llvm::toString(min, 10) + "LL) && (" + b +
                  ") == -1), " + quoted("arithmetic overflow on signed division in a vector lane") + "); ";
      }
      return "(" + t + ")(" + a + (op == BO_Div ? " / " : " % ") + b + ")";
    }
    case BO_Shl: case BO_Shr: {
      // (c) a count below 0 or not below the lane's width.
      unsigned w = ctx_.getIntWidth(et);
      checks += "__CPROVER_assert((" + b + ") >= 0 && (" + b + ") < " + std::to_string(w) + ", " +
                quoted("shift count out of range in lane") + "); ";
      if (op == BO_Shr) return "(" + t + ")((" + a + ") >> (" + b + "))";
      TRY(u, cType(ctx_.getCorrespondingUnsignedType(et)));
      // The bits that stay, shifted: nothing is shifted out.
      std::string umax = llvm::toString(llvm::APInt::getMaxValue(w), 10, false) + "ull";
      return "(" + t + ")(" + u + ")(((unsigned long long)(" + u + ")(" + a + ") & (" + umax + " >> (" + b +
             "))) << (" + b + "))";
    }
    case BO_And: case BO_Or: case BO_Xor:
      return "(" + t + ")((" + a + ")" + (op == BO_And ? " & " : op == BO_Or ? " | " : " ^ ") + "(" + b + "))";
    case BO_LT: case BO_GT: case BO_LE: case BO_GE: case BO_EQ: case BO_NE: {
      TRY(r, cType(rt));
      std::string o = BinaryOperator::getOpcodeStr(op).str();
      return "((" + a + ") " + o + " (" + b + ") ? (" + r + ")-1 : (" + r + ")0)";
    }
    default:
      return fail(std::string("the vector operator ") + BinaryOperator::getOpcodeStr(op).str() + " (not translated yet)");
  }
}

// Lanes of a binary operation: ({ V pa = A; V pb = B; R pr; checks; pr.l[k] = ...; pr; }).
Text Translator::simdBinary(BinaryOperatorKind op, QualType lt, QualType bt, QualType rt, const std::string& a,
                            const std::string& b) {
  const VectorType* lv = pork::vectorType(lt);
  const VectorType* bv = pork::vectorType(bt);
  const VectorType* rv = pork::vectorType(rt);
  if (bv == nullptr) return fail("a vector operator with a scalar operand (not translated yet)");
  TRY(lty, simdType(*lv));
  TRY(bty, simdType(*bv));
  TRY(rty, simdType(*rv));
  std::string id = std::to_string(++loops_);
  std::string pa = "pork_va" + id, pb = "pork_vb" + id, pr = "pork_vr" + id;
  std::string checks, lanes;
  for (unsigned k = 0; k < rv->getNumElements(); ++k) {
    TRY(x, simdLane(op, lv->getElementType(), rv->getElementType(), lane(pa, k), lane(pb, k), checks));
    lanes += lane(pr, k) + " = " + x + "; ";
  }
  return "({ " + lty + " " + pa + " = " + a + "; " + bty + " " + pb + " = " + b + "; " + rty + " " + pr + "; " +
         checks + lanes + pr + "; })";
}

// ({ V px = X; R pr; pr.l[k] = f(px.l[k]); pr; }) for a lane-wise map.
template <typename F>
Text Translator::simdMap(const VectorType& from, const VectorType& to, const std::string& x, F f) {
  TRY(fty, simdType(from));
  TRY(tty, simdType(to));
  std::string id = std::to_string(++loops_);
  std::string px = "pork_vx" + id, pr = "pork_vr" + id;
  std::string lanes;
  for (unsigned k = 0; k < to.getNumElements(); ++k) {
    TRY(y, f(lane(px, k)));
    lanes += lane(pr, k) + " = " + y + "; ";
  }
  return "({ " + fty + " " + px + " = " + x + "; " + tty + " " + pr + "; " + lanes + pr + "; })";
}

std::optional<Text> Translator::simdExpr(const Expr* e) {
  if (e == nullptr) return std::nullopt;
  // (f) an element, read or written: the index is checked.
  if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
    const VectorType* v = pork::vectorType(a->getBase()->getType());
    if (v == nullptr) return std::nullopt;
    TRY(base, expr(a->getBase()));
    TRY(index, expr(a->getIdx()));
    std::string k = "pork_vi" + std::to_string(++loops_);
    return "(" + base + ").l[({ long long " + k + " = (long long)(" + index + "); __CPROVER_assert(" + k +
           " >= 0 && " + k + " < " + std::to_string(v->getNumElements()) + ", " +
           quoted("vector element index out of range") + "); " + k + "; })]";
  }
  const VectorType* v = pork::vectorType(e->getType());
  if (v == nullptr) return std::nullopt;
  if (const auto* b = dyn_cast<BinaryOperator>(e)) {
    if (b->getOpcode() == BO_Assign || b->getOpcode() == BO_Comma) return std::nullopt;
    TRY(l, expr(b->getLHS()));
    TRY(r, expr(b->getRHS()));
    if (const auto* ca = dyn_cast<CompoundAssignOperator>(b)) {
      TRY(x, simdBinary(BinaryOperator::getOpForCompoundAssignment(ca->getOpcode()), b->getLHS()->getType(),
                        b->getRHS()->getType(), b->getType(), l, r));
      return "(" + l + " = " + x + ")";
    }
    return simdBinary(b->getOpcode(), b->getLHS()->getType(), b->getRHS()->getType(), b->getType(), l, r);
  }
  if (const auto* u = dyn_cast<UnaryOperator>(e)) {
    TRY(x, expr(u->getSubExpr()));
    QualType et = v->getElementType();
    TRY(t, cType(et));
    switch (u->getOpcode()) {
      case UO_Plus: case UO_Extension: return x;
      case UO_Minus:
        return simdMap(*v, *v, x, [&](const std::string& l) -> Text {
          if (et->isIntegerType()) return simdWrap(BO_Sub, et, "0", l);
          return "(-" + l + ")";
        });
      case UO_Not: return simdMap(*v, *v, x, [&](const std::string& l) -> Text { return "(" + t + ")~" + l; });
      default: return fail(std::string("the vector operator ") + UnaryOperator::getOpcodeStr(u->getOpcode()).str() +
                           " (not translated yet)");
    }
  }
  if (const auto* c = dyn_cast<CastExpr>(e)) {
    const Expr* sub = c->getSubExpr();
    if (c->getCastKind() == CK_VectorSplat) {
      TRY(x, expr(sub));
      TRY(vt, simdType(*v));
      TRY(t, cType(v->getElementType()));
      std::string s = "pork_vs" + std::to_string(++loops_), lanes;
      for (unsigned k = 0; k < v->getNumElements(); ++k) lanes += (k == 0 ? "" : ", ") + s;
      return "({ " + t + " " + s + " = (" + t + ")(" + x + "); (" + vt + "){ { " + lanes + " } }; })";
    }
    if (c->getCastKind() == CK_BitCast) {
      // (g) the bytes, read as the other type.
      const VectorType* from = pork::vectorType(sub->getType());
      if (from == nullptr) return std::nullopt;
      TRY(x, expr(sub));
      TRY(ft, simdType(*from));
      TRY(tt, simdType(*v));
      if (ft == tt) return x;
      std::string pun = "union pork_pun_" + mangled(ft) + "_" + mangled(tt);
      if (types_.insert(pun).second) out_.decls.emplace_back(pun, pun + " {\n  " + ft + " a;\n  " + tt + " b;\n};\n");
      return "((" + pun + "){ .a = " + x + " }).b";
    }
    if (c->getCastKind() == CK_NoOp || c->getCastKind() == CK_LValueToRValue) return std::nullopt;
    return fail(std::string("cast ") + c->getCastKindName() + " of a vector (not translated yet)");
  }
  if (const auto* sv = dyn_cast<ShuffleVectorExpr>(e)) {
    if (sv->getNumSubExprs() < 3) return fail("__builtin_shufflevector with a vector of indices");
    const VectorType* in = pork::vectorType(sv->getExpr(0)->getType());
    TRY(a, expr(sv->getExpr(0)));
    TRY(b, expr(sv->getExpr(1)));
    TRY(it, simdType(*in));
    TRY(rt, simdType(*v));
    std::string id = std::to_string(++loops_), pa = "pork_va" + id, pb = "pork_vb" + id, lanes;
    unsigned n = in->getNumElements();
    for (unsigned k = 2; k < sv->getNumSubExprs(); ++k) {
      std::optional<llvm::APSInt> i = sv->getExpr(k)->getIntegerConstantExpr(ctx_);
      if (!i || i->isNegative()) return fail("__builtin_shufflevector with an undefined lane");
      unsigned j = static_cast<unsigned>(i->getZExtValue());
      lanes += (k == 2 ? "" : ", ") + (j < n ? lane(pa, j) : lane(pb, j - n));
    }
    return "({ " + it + " " + pa + " = " + a + "; " + it + " " + pb + " = " + b + "; (" + rt + "){ { " + lanes +
           " } }; })";
  }
  if (const auto* cv = dyn_cast<ConvertVectorExpr>(e)) {
    const VectorType* from = pork::vectorType(cv->getSrcExpr()->getType());
    TRY(x, expr(cv->getSrcExpr()));
    QualType fe = from->getElementType(), te = v->getElementType();
    TRY(t, cType(te));
    return simdMap(*from, *v, x, [&](const std::string& l) -> Text {
      if (fe->isRealFloatingType() && te->isIntegerType()) return floatToInt(fe, te, l);  // (e)
      if (fe->isRealFloatingType() && te->isRealFloatingType()) return floatCast(fe, te, l);
      return "(" + t + ")(" + l + ")";  // (a) an integer conversion truncates
    });
  }
  if (const auto* co = dyn_cast<ConditionalOperator>(e); co != nullptr && pork::vectorType(co->getCond()->getType())) {
    const VectorType* cvt = pork::vectorType(co->getCond()->getType());
    TRY(c, expr(co->getCond()));
    TRY(a, expr(co->getTrueExpr()));
    TRY(b, expr(co->getFalseExpr()));
    TRY(ct, simdType(*cvt));
    TRY(vt, simdType(*v));
    std::string id = std::to_string(++loops_), pc = "pork_vc" + id, pa = "pork_va" + id, pb = "pork_vb" + id,
                pr = "pork_vr" + id, lanes;
    // A vector_size condition selects where the lane is not 0; an
    // ext_vector_type one where its high bit is set (clang: icmp slt 0,
    // also for unsigned lanes).
    QualType cet = cvt->getElementType();
    bool high = isa<ExtVectorType>(co->getCond()->getType().getCanonicalType());
    TRY(cu, cType(ctx_.getCorrespondingUnsignedType(cet)));
    std::string top = std::to_string(ctx_.getIntWidth(cet) - 1);
    for (unsigned k = 0; k < v->getNumElements(); ++k) {
      std::string test = high ? "((unsigned long long)(" + cu + ")(" + lane(pc, k) + ") >> " + top + ") != 0"
                              : lane(pc, k) + " != 0";
      lanes += lane(pr, k) + " = " + test + " ? " + lane(pa, k) + " : " + lane(pb, k) + "; ";
    }
    return "({ " + ct + " " + pc + " = " + c + "; " + vt + " " + pa + " = " + a + "; " + vt + " " + pb + " = " + b +
           "; " + vt + " " + pr + "; " + lanes + pr + "; })";
  }
  if (const auto* il = dyn_cast<InitListExpr>(e)) {
    // A list gives the first lanes; the others are 0.
    TRY(vt, simdType(*v));
    std::string lanes;
    for (unsigned k = 0; k < il->getNumInits(); ++k) {
      if (pork::vectorType(il->getInit(k)->getType()) != nullptr) return fail("a vector list of vectors");
      TRY(x, expr(il->getInit(k)));
      lanes += (k == 0 ? "" : ", ") + x;
    }
    return "(" + vt + "){ { " + (lanes.empty() ? std::string("0") : lanes) + " } }";
  }
  if (const auto* cl = dyn_cast<CompoundLiteralExpr>(e)) return expr(cl->getInitializer());
  if (isa<ImplicitValueInitExpr, CXXScalarValueInitExpr>(e)) {
    TRY(vt, simdType(*v));
    return "(" + vt + "){ { 0 } }";
  }
  return std::nullopt;
}

// A call of an intrinsic of clang's headers (STN-269 lists it): its body,
// `{ return E; }`, with the parameters bound to the arguments where the
// call stands. A builtin of the body has no model yet.
// SLV-262: a vector load at a position k of a buffer (STN-273). In
// mathematical integers, 0 <= k and k + n / e <= the buffer's size, checked
// before the position is formed; then a copy of the n bytes as the
// instruction reads them (little-endian: lane 0 at the lowest address).
// No assumption: the header's body is not used.
// SLV-262: the start of a vector access of `count` elements at a position
// in a buffer: `({ unsigned long long k = ...; check; ` with k checked in
// its own width (>= 0, and <= 2^64 - 1 when wider) and then k + count <=
// size, before the position is formed. *at is the position as char*.
Text Translator::vectorRange(const VectorPlace& place, std::uint64_t count, const std::string& what, std::string& at) {
  TRY(b, expr(place.buffer));
  std::string base = place.sized ? "(" + b + ").data" : "(" + b + ").v";
  std::string size = place.sized ? "(unsigned long long)(" + b + ").size" : std::to_string(place.length) + "ull";
  std::string k = "pork_vk" + std::to_string(++loops_);
  std::string message = quoted("vector " + what + " out of range");
  std::string start = "0ull";
  if (place.offset != nullptr) {
    TRY(o, expr(place.offset));
    bool sign = place.offset->getType()->isSignedIntegerType();
    if (ctx_.getIntWidth(place.offset->getType()) > 64) {
      // Checked in its own width: k past 2^64 - 1 is outside every buffer.
      std::string t = sign ? "__int128" : "unsigned __int128";
      start = "({ " + t + " pork_k = (" + t + ")(" + o + "); __CPROVER_assert(" + (sign ? "pork_k >= 0 && " : "") +
              "pork_k <= (" + t + ")0xFFFFFFFFFFFFFFFFull, " + message + "); (unsigned long long)pork_k; })";
    } else {
      start = sign ? "({ long long pork_k = (long long)(" + o + "); __CPROVER_assert(pork_k >= 0, " + message +
                         "); (unsigned long long)pork_k; })"
                   : "(unsigned long long)(" + o + ")";
    }
  }
  byteDecls();
  std::string n = std::to_string(count) + "ull";
  at = "(char*)(" + base + " + " + k + ")";
  return "({ unsigned long long " + k + " = " + start + "; __CPROVER_assert(" + k + " <= " + size + " && " + size +
         " - " + k + " >= " + n + ", " + message + "); ";
}

Text Translator::vectorLoad(const CallExpr& c, const MemoryIntrinsic& m) {
  std::string name = c.getDirectCallee()->getNameAsString();
  auto place = vectorPlace(c.getArg(m.pointer), ctx_);
  if (!place) return fail("the pointer argument of '" + name + "' " + place.error());
  TRY(rt, cType(c.getType()));
  std::uint64_t e = static_cast<std::uint64_t>(ctx_.getTypeSizeInChars(place->element).getQuantity());
  std::uint64_t vector = static_cast<std::uint64_t>(ctx_.getTypeSizeInChars(c.getType()).getQuantity());
  if (e == 0 || m.bytes % e != 0 || m.bytes > vector) return fail("the load '" + name + "' from this buffer");
  std::string from;
  TRY(out, vectorRange(*place, m.bytes / e, "load", from));
  from = "(const char*)" + from;
  std::string v = "pork_vv" + std::to_string(++loops_);
  std::string bytes = std::to_string(m.bytes);
  switch (m.form) {
    case MemoryIntrinsic::Form::whole:
      out += rt + " " + v + "; memcpy(&" + v + ", " + from + ", " + bytes + "); ";
      break;
    case MemoryIntrinsic::Form::low:
      out += rt + " " + v + "; memset(&" + v + ", 0, sizeof " + v + "); memcpy(&" + v + ", " + from + ", " + bytes + "); ";
      break;
    case MemoryIntrinsic::Form::broadcast:
      out += rt + " " + v + "; ";
      for (std::uint64_t to = 0; to + m.bytes <= vector; to += m.bytes)
        out += "memcpy((char*)&" + v + " + " + std::to_string(to) + ", " + from + ", " + bytes + "); ";
      break;
    case MemoryIntrinsic::Form::mergeLow:
    case MemoryIntrinsic::Form::mergeHigh: {
      if (c.getNumArgs() != 2) return fail("the load '" + name + "' with other arguments");
      TRY(a, expr(c.getArg(m.pointer == 0 ? 1 : 0)));
      std::string offset = m.form == MemoryIntrinsic::Form::mergeHigh ? std::to_string(vector - m.bytes) : "0";
      out += rt + " " + v + " = " + a + "; memcpy((char*)&" + v + " + " + offset + ", " + from + ", " + bytes + "); ";
      break;
    }
    case MemoryIntrinsic::Form::high:
      return fail("the load '" + name + "'");
  }
  return out + v + "; })";
}

// SLV-262: a store writes the vector's n bytes (its low or high n for the
// stores of a part) to the position, as memcpy into the buffer does.
Text Translator::vectorStore(const CallExpr& c, const MemoryIntrinsic& m) {
  std::string name = c.getDirectCallee()->getNameAsString();
  auto place = vectorPlace(c.getArg(m.pointer), ctx_);
  if (!place) return fail("the pointer argument of '" + name + "' " + place.error());
  if (c.getNumArgs() != 2 || place->constElements) return fail("the store '" + name + "'");
  const Expr* value = c.getArg(m.pointer == 0 ? 1 : 0);
  TRY(vt, cType(value->getType()));
  std::uint64_t e = static_cast<std::uint64_t>(ctx_.getTypeSizeInChars(place->element).getQuantity());
  std::uint64_t vector = static_cast<std::uint64_t>(ctx_.getTypeSizeInChars(value->getType()).getQuantity());
  if (e == 0 || m.bytes % e != 0 || m.bytes > vector) return fail("the store '" + name + "' into this buffer");
  std::string offset;
  switch (m.form) {
    case MemoryIntrinsic::Form::whole:
    case MemoryIntrinsic::Form::low:
      offset = "0";
      break;
    case MemoryIntrinsic::Form::high:
      offset = std::to_string(vector - m.bytes);
      break;
    case MemoryIntrinsic::Form::broadcast:
    case MemoryIntrinsic::Form::mergeLow:
    case MemoryIntrinsic::Form::mergeHigh:
      return fail("the store '" + name + "'");
  }
  std::string to;
  TRY(out, vectorRange(*place, m.bytes / e, "store", to));
  TRY(x, expr(value));
  std::string v = "pork_vv" + std::to_string(++loops_);
  return out + vt + " " + v + " = " + x + "; memcpy(" + to + ", (const char*)&" + v + " + " + offset + ", " +
         std::to_string(m.bytes) + "); (void)0; })";
}

Text Translator::intrinsicInline(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  std::string name = fd->getNameAsString();
  if (fd->getBuiltinID() != 0) {
    // A macro intrinsic (`_mm_shuffle_epi32`) names its builtin.
    std::string macro;
    if (SourceLocation loc = c.getBeginLoc(); loc.isMacroID())
      macro = Lexer::getImmediateMacroName(loc, sm_, ctx_.getLangOpts()).str();
    std::string of = !macro.empty() ? macro : intrinsicStack_.empty() ? std::string() : intrinsicStack_.back();
    if (std::optional<std::string> model = builtinModel(name)) {
      // The model's C function, with the types of this call.
      std::vector<std::string> args, types;
      for (unsigned i = 0; i < c.getNumArgs(); ++i) {
        TRY(a, expr(c.getArg(i)));
        TRY(t, cType(c.getArg(i)->getType()));
        args.push_back(a);
        types.push_back(t);
      }
      TRY(rt, cType(c.getType()));
      std::string key = rt;
      for (const std::string& t : types) key += "," + t;
      std::string fn = "pork_model_" + name.substr(std::string("__builtin_").size()) + "_" + hash8(key);
      std::string text = *model;
      auto put = [&](const std::string& from, const std::string& to) {
        for (std::size_t at; (at = text.find(from)) != std::string::npos;) text.replace(at, from.size(), to);
      };
      put("@NAME@", fn);
      put("@R@", rt);
      for (std::size_t i = 0; i < types.size(); ++i) put("@P" + std::to_string(i) + "@", types[i]);
      // A generic builtin (`__builtin_elementwise_add_sat`) works on the
      // lanes of its argument: @Nk@ lanes of @Ek@; for integer lanes also
      // @INTk@ (empty), which a model for integer lanes only names, and for
      // those of at most 32 bits @LOk@ and @HIk@ (the range).
      auto lanes = [&](QualType t, const std::string& k) -> Text {
        const VectorType* v = pork::vectorType(t);
        if (v == nullptr) return std::string();
        QualType et = v->getElementType();
        TRY(e, cType(et));
        put("@N" + k + "@", std::to_string(v->getNumElements()));
        put("@E" + k + "@", e);
        if (et->isIntegerType()) put("@INT" + k + "@", "");
        if (et->isIntegerType() && ctx_.getIntWidth(et) <= 32) {
          unsigned w = ctx_.getIntWidth(et);
          bool sign = et->isSignedIntegerType();
          std::int64_t lo = sign ? llvm::APSInt::getMinValue(w, false).getExtValue() : 0;
          std::uint64_t hi = sign ? llvm::APInt::getSignedMaxValue(w).getZExtValue() : llvm::APInt::getMaxValue(w).getZExtValue();
          put("@LO" + k + "@", "(" + std::to_string(lo) + "LL)");
          put("@HI" + k + "@", "(" + std::to_string(hi) + "LL)");
        }
        return std::string();
      };
      for (unsigned i = 0; i < c.getNumArgs(); ++i) {
        TRY(ignored, lanes(c.getArg(i)->getType(), std::to_string(i)));
      }
      TRY(ignoredResult, lanes(c.getType(), "R"));
      if (text.find('@') != std::string::npos) return fail("the model of '" + name + "' with other arguments");
      out_.decls.emplace_back("model:" + fn, text);
      out_.assumptions.insert("the model of " + name);
      std::string call = fn + "(";
      for (std::size_t i = 0; i < args.size(); ++i) call += (i == 0 ? "" : ", ") + args[i];
      return call + ")";
    }
    return fail("the x86 builtin '" + name + "'" + (of.empty() ? "" : " of the intrinsic '" + of + "'") +
                " (not translated yet)");
  }
  const FunctionDecl* def = nullptr;
  const auto* body = fd->hasBody(def) ? dyn_cast_or_null<CompoundStmt>(def->getBody()) : nullptr;
  // The body: locals with initialisers, then one return.
  const ReturnStmt* ret = nullptr;
  std::vector<const VarDecl*> locals;
  if (body != nullptr)
    for (const Stmt* st : body->body()) {
      if (ret != nullptr) {
        ret = nullptr;
        break;
      }
      if (const auto* r = dyn_cast<ReturnStmt>(st)) {
        ret = r;
        continue;
      }
      const auto* ds = dyn_cast<DeclStmt>(st);
      const auto* v = ds != nullptr && ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
      if (v == nullptr || v->getInit() == nullptr) break;
      locals.push_back(v);
    }
  if (ret == nullptr || ret->getRetValue() == nullptr)
    return fail("the intrinsic '" + name + "', whose body is not locals and one return (not translated yet)");
  std::string binds;
  std::vector<std::pair<const ValueDecl*, std::optional<std::string>>> saved;
  struct Restore {
    std::map<const ValueDecl*, std::string>& map;
    std::vector<std::pair<const ValueDecl*, std::optional<std::string>>>& saved;
    ~Restore() {
      for (auto& [d, old] : saved) {
        if (old) map[d] = *old;
        else map.erase(d);
      }
    }
  } restore{overrides_, saved};
  std::string id = std::to_string(++loops_);
  auto bind = [&](const ValueDecl* d, const std::string& local) {
    auto it = overrides_.find(d);
    saved.emplace_back(d, it != overrides_.end() ? std::optional<std::string>(it->second) : std::nullopt);
    overrides_[d] = local;
  };
  // The arguments are the caller's: translated before the body's names.
  std::vector<std::string> args;
  for (unsigned i = 0; i < c.getNumArgs(); ++i) {
    TRY(a, expr(c.getArg(i)));
    args.push_back(a);
  }
  if (args.size() != def->getNumParams()) return fail("the intrinsic '" + name + "' with default arguments");
  for (unsigned i = 0; i < def->getNumParams(); ++i) {
    const ParmVarDecl* p = def->getParamDecl(i);
    TRY(t, cType(p->getType()));
    std::string local = "pork_in" + id + "_" + std::to_string(i);
    binds += t + " " + local + " = " + args[i] + "; ";
    bind(p, local);
  }
  intrinsicStack_.push_back(name);
  struct Pop {
    std::vector<std::string>& stack;
    ~Pop() { stack.pop_back(); }
  } pop{intrinsicStack_};
  for (std::size_t i = 0; i < locals.size(); ++i) {
    TRY(t, cType(locals[i]->getType()));
    TRY(x, expr(locals[i]->getInit()));
    std::string local = "pork_in" + id + "_l" + std::to_string(i);
    binds += t + " " + local + " = " + x + "; ";
    bind(locals[i], local);
  }
  TRY(r, expr(ret->getRetValue()));
  return "({ " + binds + r + "; })";
}

}  // namespace pork::ctranslate
