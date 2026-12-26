#pragma once

#include <clang/AST/Decl.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/Basic/Builtins.h>
#include <clang/Basic/SourceManager.h>

#include <optional>
#include <utility>

#include "ArrayData.hpp"
#include "LibraryOrigin.hpp"
#include "Lookup.hpp"
#include "Span.hpp"
#include "VlaPointer.hpp"

namespace pork {

using namespace clang;

// STN-17: the C library's memset, memcpy and memmove, in their library
// declaration (std:: or not) or in clang's builtin spelling
// (__builtin_memset, __builtin_memcpy, __builtin_memmove), which means the
// same: the name of the library function, or none.
inline std::optional<llvm::StringRef> memoryFunction(const clang::FunctionDecl& fd) {
  switch (fd.getBuiltinID()) {
    case clang::Builtin::BI__builtin_memset: return llvm::StringRef("memset");
    case clang::Builtin::BI__builtin_memcpy: return llvm::StringRef("memcpy");
    case clang::Builtin::BI__builtin_memmove: return llvm::StringRef("memmove");
    default: break;
  }
  for (llvm::StringRef name : {"memset", "memcpy", "memmove"})
    if (hasName(&fd, name) && !pork::library::projectDeclaration(fd)) return name;
  return std::nullopt;
}
// The declaration a call of fd rests on: fd itself, or for a builtin
// spelling the C library's declaration of the same name in the unit (the
// trust list names that one, std::memset). None when the unit does not
// declare it: the builtin is then refused, as before.
inline const clang::FunctionDecl* libraryDeclaration(const clang::FunctionDecl& fd) {
  auto name = memoryFunction(fd);
  if (!name || fd.getBuiltinID() == 0 || hasName(&fd, *name)) return &fd;
  clang::ASTContext& ctx = fd.getASTContext();
  for (const clang::NamedDecl* d : ctx.getTranslationUnitDecl()->lookup(&ctx.Idents.get(*name)))
    if (const auto* f = dyn_cast<clang::FunctionDecl>(d); f != nullptr && memoryFunction(*f) == name)
      return f;
  return nullptr;
}

// STN-17 (memset över hela objektet): `memset(&x, c, sizeof x)` (std:: eller
// inte), `memset(a, c, sizeof a)` för en array a, eller `sizeof(T)` med T x:s
// typ. x är en lokal eller en referensparameter. Ger x och namnet på x i d.
// Bara formen; typen och bytevärdet granskar Checker::memsetStmt.
inline const clang::FunctionDecl* memsetFunction(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXMethodDecl>(fd) || fd->getNumParams() != 3 || c.getNumArgs() != 3 ||
      memoryFunction(*fd) != llvm::StringRef("memset") || libraryDeclaration(*fd) == nullptr)
    return nullptr;
  return fd;
}
inline std::optional<std::pair<const clang::VarDecl*, const clang::DeclRefExpr*>> memsetWhole(const CallExpr& c) {
  if (memsetFunction(c) == nullptr) return std::nullopt;
  const Expr* d = c.getArg(0)->IgnoreParenImpCasts();
  bool address = false;
  if (const auto* u = dyn_cast<UnaryOperator>(d); u != nullptr && u->getOpcode() == UO_AddrOf) {
    d = u->getSubExpr()->IgnoreParens();
    address = true;
  }
  const auto* dr = dyn_cast<DeclRefExpr>(d);
  const auto* x = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (x == nullptr) return std::nullopt;
  QualType t = x->getType().getNonReferenceType();
  if (!address && !t->isConstantArrayType()) return std::nullopt;  // en array ger sin pekare själv
  bool local = x->hasLocalStorage() && !isa<ParmVarDecl>(x) && !x->getType()->isReferenceType();
  bool refParam = isa<ParmVarDecl>(x) && x->getType()->isLValueReferenceType();
  if (!local && !refParam) return std::nullopt;
  const auto* n = dyn_cast<UnaryExprOrTypeTraitExpr>(c.getArg(2)->IgnoreParenImpCasts());
  if (n == nullptr || n->getKind() != UETT_SizeOf) return std::nullopt;
  ASTContext& ctx = x->getASTContext();
  if (n->isArgumentType()) {
    if (!ctx.hasSameUnqualifiedType(n->getArgumentType(), t)) return std::nullopt;
  } else {
    const auto* nr = dyn_cast<DeclRefExpr>(n->getArgumentExpr()->IgnoreParens());
    if (nr == nullptr || nr->getDecl() != x) return std::nullopt;
  }
  return std::pair{x, dr};
}


// Målet `&x` (eller x för en array) i ett bytesanrop: x och namnet på x, när
// x är en lokal (inte en referens) eller en T&-parameter.
inline std::optional<std::pair<const clang::VarDecl*, const clang::DeclRefExpr*>> byteObject(const Expr* e,
                                                                                            bool param) {
  const Expr* d = e->IgnoreParenImpCasts();
  bool address = false;
  if (const auto* u = dyn_cast<UnaryOperator>(d); u != nullptr && u->getOpcode() == UO_AddrOf) {
    d = u->getSubExpr()->IgnoreParens();
    address = true;
  }
  const auto* dr = dyn_cast<DeclRefExpr>(d);
  const auto* x = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (x == nullptr) return std::nullopt;
  if (!address && !x->getType().getNonReferenceType()->isConstantArrayType()) return std::nullopt;
  bool local = x->hasLocalStorage() && !isa<ParmVarDecl>(x) && !x->getType()->isReferenceType();
  bool refParam = isa<ParmVarDecl>(x) && (x->getType()->isLValueReferenceType() || (param && !x->getType()->isReferenceType() &&
                                                                                     !x->getType()->isPointerType()));
  if (!local && !refParam) return std::nullopt;
  return std::pair{x, dr};
}

// STN-253: a byte type, whose objects any bytes may be copied into and out
// of: char, signed char, unsigned char and std::byte.
inline bool byteType(QualType t) {
  t = t.getCanonicalType().getUnqualifiedType();
  if (t->isSpecificBuiltinType(BuiltinType::Char_S) || t->isSpecificBuiltinType(BuiltinType::Char_U) ||
      t->isSpecificBuiltinType(BuiltinType::SChar) || t->isSpecificBuiltinType(BuiltinType::UChar))
    return true;
  const auto* e = t->getAsEnumDecl();
  return e != nullptr && e->getName() == "byte" && library::inStdNamespace(*e);
}

// STN-253: a position in a std::span of bytes named directly, `s.data()`
// or `s.data() + k` with an integer k. The span's size bounds it; Silver
// proves that what is read stays inside.
struct BufferPlace {
  const clang::VarDecl* span = nullptr;
  const clang::DeclRefExpr* spanRef = nullptr;
  const clang::Expr* offset = nullptr;  // nullptr: s.data() itself
};
inline std::optional<BufferPlace> bufferPlace(const Expr* e) {
  e = e->IgnoreParenImpCasts();
  const Expr* offset = nullptr;
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->getOpcode() == BO_Add) {
    offset = b->getRHS();
    e = b->getLHS()->IgnoreParenImpCasts();
    if (!offset->getType()->isIntegerType()) return std::nullopt;
  }
  auto mc = library::noArgumentCall(e, "data");
  if (!mc) return std::nullopt;
  const auto* dr = dyn_cast<DeclRefExpr>(mc->object->IgnoreParenImpCasts());
  const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (v == nullptr || v->getType()->isReferenceType()) return std::nullopt;
  const auto* spec = silverSpanSpec(v->getType());
  if (spec == nullptr || !byteType(spanElement(*spec))) return std::nullopt;
  return BufferPlace{v, dr, offset};
}

// STN-17, STN-39 (memcpy och memmove över hela objekt): `memcpy(&x, &y, n)`
// (std:: eller inte, också memmove) där x är som i memset, y en lokal, en
// parameter eller (för en char-array x) en strängliteral, och n är `sizeof`
// av x, y eller deras typer. Bara formen; typerna och storleken granskar
// Checker::memcpyStmt.
// STN-254: a position in the array of variable length of bytes a points
// to, a parameter `const unsigned char (*a)[n]`: `*a`, `*a + k` or
// `&(*a)[k]`.
struct VlaPlace {
  const clang::DeclRefExpr* array = nullptr;
  const clang::Expr* offset = nullptr;  // nullptr: *a itself
};
inline std::optional<VlaPlace> vlaPlace(const Expr* e) {
  e = e->IgnoreParenImpCasts();
  const Expr* offset = nullptr;
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->getOpcode() == BO_Add) {
    if (!b->getRHS()->getType()->isIntegerType()) return std::nullopt;
    offset = b->getRHS();
    e = b->getLHS()->IgnoreParenImpCasts();
  } else if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_AddrOf) {
    const auto* s = dyn_cast<ArraySubscriptExpr>(u->getSubExpr()->IgnoreParens());
    if (s == nullptr) return std::nullopt;
    offset = s->getIdx();
    e = s->getBase()->IgnoreParenImpCasts();
  }
  const auto* d = dyn_cast<UnaryOperator>(e);
  if (d == nullptr || d->getOpcode() != UO_Deref) return std::nullopt;
  const auto* dr = dyn_cast<DeclRefExpr>(d->getSubExpr()->IgnoreParenImpCasts());
  const auto* pv = dr != nullptr ? dyn_cast<ParmVarDecl>(dr->getDecl()) : nullptr;
  if (pv == nullptr || !vlaParam(*pv) || !byteType(vlaPointee(pv->getType()))) return std::nullopt;
  return VlaPlace{dr, offset};
}

struct ByteCopy {
  const clang::VarDecl* x = nullptr;
  const clang::DeclRefExpr* xRef = nullptr;
  const clang::VarDecl* y = nullptr;  // nullptr: källan är en strängliteral
  const clang::DeclRefExpr* yRef = nullptr;
  const clang::StringLiteral* literal = nullptr;
  bool move = false;  // memmove: x och y får överlappa
  std::optional<BufferPlace> from;  // STN-253: the source is a position in a span of bytes
  std::optional<VlaPlace> fromVla;  // STN-254: the source is a position in an array of variable length
};
inline const clang::FunctionDecl* memcpyFunction(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXMethodDecl>(fd) || fd->getNumParams() != 3 || c.getNumArgs() != 3 ||
      (memoryFunction(*fd) != llvm::StringRef("memcpy") && memoryFunction(*fd) != llvm::StringRef("memmove")) ||
      libraryDeclaration(*fd) == nullptr)
    return nullptr;
  return fd;
}
inline std::optional<ByteCopy> memcpyWhole(const CallExpr& c) {
  const FunctionDecl* fd = memcpyFunction(c);
  if (fd == nullptr) return std::nullopt;
  auto dst = byteObject(c.getArg(0), false);
  if (!dst) return std::nullopt;
  ByteCopy b{dst->first, dst->second, nullptr, nullptr, nullptr, memoryFunction(*fd) == llvm::StringRef("memmove"), std::nullopt,
             std::nullopt};
  if (const auto* lit = dyn_cast<StringLiteral>(c.getArg(1)->IgnoreParenImpCasts())) {
    b.literal = lit;
  } else if (auto src = byteObject(c.getArg(1), true)) {
    b.y = src->first;
    b.yRef = src->second;
  } else if (auto place = bufferPlace(c.getArg(1))) {
    b.from = place;
  } else if (auto vla = vlaPlace(c.getArg(1))) {
    b.fromVla = vla;
  } else {
    return std::nullopt;
  }
  const auto* n = dyn_cast<UnaryExprOrTypeTraitExpr>(c.getArg(2)->IgnoreParenImpCasts());
  if (n == nullptr || n->getKind() != UETT_SizeOf) return std::nullopt;
  ASTContext& ctx = b.x->getASTContext();
  QualType tx = b.x->getType().getNonReferenceType();
  if (b.from || b.fromVla) {  // the size is x's: sizeof x or sizeof(T)
    if (n->isArgumentType()) return ctx.hasSameUnqualifiedType(n->getArgumentType(), tx) ? std::optional(b) : std::nullopt;
    const auto* nr = dyn_cast<DeclRefExpr>(n->getArgumentExpr()->IgnoreParens());
    return nr != nullptr && nr->getDecl() == b.x ? std::optional(b) : std::nullopt;
  }
  QualType ty = b.y != nullptr ? b.y->getType().getNonReferenceType() : b.literal->getType();
  if (n->isArgumentType()) {
    if (!ctx.hasSameUnqualifiedType(n->getArgumentType(), tx) && !ctx.hasSameUnqualifiedType(n->getArgumentType(), ty))
      return std::nullopt;
  } else {
    const auto* nr = dyn_cast<DeclRefExpr>(n->getArgumentExpr()->IgnoreParens());
    if (nr == nullptr || (nr->getDecl() != b.x && (b.y == nullptr || nr->getDecl() != b.y))) return std::nullopt;
  }
  return b;
}

// Målet för memset eller memcpy/memmove över hela x (STN-17): x skrivs helt.
inline std::optional<std::pair<const clang::VarDecl*, const clang::DeclRefExpr*>> wholeWrite(const CallExpr& c) {
  if (auto m = memsetWhole(c)) return m;
  if (auto m = memcpyWhole(c)) return std::pair{m->x, m->xRef};
  return std::nullopt;
}
// STN-255: a position in a buffer of bytes, a std::span of a byte type
// (`s.data() + k`, STN-253) or an array of variable length of bytes a
// parameter points to (`*a + k`, STN-254).
struct BytePlace {
  const clang::DeclRefExpr* ref = nullptr;  // s or a
  const clang::Expr* offset = nullptr;      // nullptr: the first byte
  bool vla = false;
  bool writable = false;  // the elements are not const
};
inline std::optional<BytePlace> bytePlace(const Expr* e) {
  if (auto s = bufferPlace(e)) {
    const auto* spec = silverSpanSpec(s->span->getType());
    return BytePlace{s->spanRef, s->offset, false, spec != nullptr && writableSpan(*spec)};
  }
  if (auto v = vlaPlace(e))
    return BytePlace{v->array, v->offset, true, !vlaPointee(v->array->getType()).isConstQualified()};
  return std::nullopt;
}

// STN-255: the forms that write into a buffer of bytes. `memcpy(p, &x,
// sizeof x)` (also memmove) writes the bytes of a whole object x at p;
// `memset(p, c, n)` sets n bytes at p; `memmove(p, q, n)` moves n bytes
// from q to p, both in buffers of bytes (memcpy too, when they do not
// overlap). p is writable; Silver proves the bytes are inside.
struct BufferWrite {
  enum class Kind { store, set, move } kind = Kind::store;
  BytePlace to;
  std::optional<BytePlace> from;                 // move
  const clang::VarDecl* x = nullptr;              // store: the object
  const clang::DeclRefExpr* xRef = nullptr;
  const clang::Expr* value = nullptr;            // set: the byte value
  const clang::Expr* count = nullptr;            // set, move: the number of bytes
  bool overlap = false;                          // memmove: the two may overlap
};
inline std::optional<BufferWrite> bufferWrite(const CallExpr& c) {
  const FunctionDecl* fd = memsetFunction(c);
  bool set = fd != nullptr;
  if (!set) fd = memcpyFunction(c);
  if (fd == nullptr) return std::nullopt;
  auto to = bytePlace(c.getArg(0));
  if (!to) return std::nullopt;
  BufferWrite w;
  w.to = *to;
  if (set) {
    w.kind = BufferWrite::Kind::set;
    w.value = c.getArg(1);
    w.count = c.getArg(2);
    return w;
  }
  w.overlap = memoryFunction(*fd) == llvm::StringRef("memmove");
  if (auto from = bytePlace(c.getArg(1))) {
    w.kind = BufferWrite::Kind::move;
    w.from = from;
    w.count = c.getArg(2);
    return w;
  }
  auto src = byteObject(c.getArg(1), true);
  if (!src) return std::nullopt;
  const auto* n = dyn_cast<UnaryExprOrTypeTraitExpr>(c.getArg(2)->IgnoreParenImpCasts());
  if (n == nullptr || n->getKind() != UETT_SizeOf) return std::nullopt;
  QualType tx = src->first->getType().getNonReferenceType();
  if (n->isArgumentType()) {
    if (!src->first->getASTContext().hasSameUnqualifiedType(n->getArgumentType(), tx)) return std::nullopt;
  } else {
    const auto* nr = dyn_cast<DeclRefExpr>(n->getArgumentExpr()->IgnoreParens());
    if (nr == nullptr || nr->getDecl() != src->first) return std::nullopt;
  }
  w.x = src->first;
  w.xRef = src->second;
  return w;
}

inline bool byteFunction(const CallExpr& c) { return memsetFunction(c) != nullptr || memcpyFunction(c) != nullptr; }

}  // namespace pork
