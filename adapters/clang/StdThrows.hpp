#pragma once
// BRZ-2: whether a call of a std function may throw an exception that its
// arguments, its object or the program decide. A caller may catch such an
// exception and see the outputs as they are at the call, so the call is an
// exit of the function's flow.
//
// The default is that a std function that is not noexcept may throw. The
// exceptions are data, from the standard, class by class:
//   - kResourceOnlyClasses: classes whose members throw only for a lack of
//     resources (std::bad_alloc, std::length_error from a size) or through
//     an element operation, except the members argumentThrowingMember names
//     ([container.reqmts], [string.require], [optional], [variant], ...);
//   - kResourceOnlyFunctions: free functions of the same kind (algorithms,
//     <cmath>, <utility>, ...).
// std::bad_alloc is taken as ending the program (BRZ-2), and so is
// std::length_error from a size that is known to fit (sizeMayExceed). An element operation or a callable of the program that
// may throw makes the call an exit again (programMayThrow).
#include "LibraryOrigin.hpp"
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Type.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <set>
#include <string_view>
#include <vector>

namespace pork {

#include "StdThrowTables.inc"

// The members of the classes above that throw for their arguments or the
// object's state ([sequence.reqmts] at, [optional.observe] value,
// [expected.object.obs] value, [template.bitset], [string.require]/3).
inline bool argumentThrowingMember(const clang::CXXMethodDecl& m, std::string_view cls) {
  using namespace clang;
  if (m.getIdentifier() == nullptr) return false;
  const std::string_view name = m.getName();
  if (name == "at") return true;
  if (name == "value" && (cls == "optional" || cls == "expected")) return true;
  if (cls == "bitset")
    return ((name == "test" || name == "set" || name == "reset" || name == "flip") && m.getNumParams() > 0) ||
           name == "to_ulong" || name == "to_ullong";
  return false;
}

// A position into a string ([string.require]/3): an integer parameter right
// after a parameter that is a string or a view (append(str, pos, n),
// basic_string(str, pos)), or the first parameter of substr, insert, erase,
// replace and compare when it is an integer. A count (append(n, c),
// basic_string(n, c), resize(n)) is no position.
inline bool positionOverload(const clang::FunctionDecl& f, std::string_view name) {
  using namespace clang;
  auto stringLike = [](QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    if (rd == nullptr || !library::inStdNamespace(*rd) || rd->getIdentifier() == nullptr) {
      // a template parameter (the string-view-like T of [string.cons])
      return t.getNonReferenceType()->isTemplateTypeParmType();
    }
    return rd->getName() == "basic_string" || rd->getName() == "basic_string_view";
  };
  for (unsigned i = 1; i < f.getNumParams(); ++i)
    if (f.getParamDecl(i)->getType()->isIntegerType() && stringLike(f.getParamDecl(i - 1)->getType())) return true;
  if (name == "copy") return true;
  if (name == "substr" || name == "insert" || name == "erase" || name == "replace" || name == "compare")
    return f.getNumParams() > 0 && f.getParamDecl(0)->getType()->isIntegerType();
  return false;
}

// A call of std::runtime_format in e: the format string is checked when it
// runs and may throw std::format_error.
inline bool mentionsRuntimeFormat(const clang::Stmt* e) {
  if (e == nullptr) return false;
  if (const auto* c = llvm::dyn_cast<clang::CallExpr>(e))
    if (const clang::FunctionDecl* f = c->getDirectCallee();
        f != nullptr && f->getIdentifier() != nullptr && f->getName() == "runtime_format")
      return true;
  for (const clang::Stmt* child : e->children())
    if (mentionsRuntimeFormat(child)) return true;
  return false;
}

class ProgramThrows;
inline bool stdCallMayThrow(const clang::FunctionDecl& f, llvm::ArrayRef<const clang::Expr*> args,
                            ProgramThrows& program);

// Does code of the program that the call runs inside std (an element
// operation of a class of the program, a callable argument) possibly throw?
// Conservative: a class of the program with a user-provided member or
// operator, a lambda or a function of the program, whose body has a throw,
// a call through a pointer, or a call that may throw (of the program, or of
// std by stdCallMayThrow); a function with no body here may throw.
class ProgramThrows {
 public:
  explicit ProgramThrows(clang::ASTContext& ctx) : ctx_(ctx) {}

  bool type(clang::QualType t) {
    using namespace clang;
    t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
    while (const auto* p = t->getAs<PointerType>()) t = p->getPointeeType().getCanonicalType();
    if (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) return type(a->getElementType());
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition() || !seen_.insert(rd).second) return false;
    rd = rd->getDefinition();
    if (rd->isLambda()) return callable(rd);
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (const TemplateArgument& a : spec->getTemplateArgs().asArray())
        if (a.getKind() == TemplateArgument::Type && type(a.getAsType())) return true;
    if (library::systemDeclaration(*rd)) {
      // A member the program specializes alone (`template <> bool
      // std::less<K>::operator()(...) const`) is code of the program in a
      // class of the library: its definition is where the program wrote it.
      for (const CXXMethodDecl* m : rd->methods())
        if (const FunctionDecl* d = library::programDefinition(*m); d != nullptr && function(*d)) return true;
      return false;
    }
    for (const CXXMethodDecl* m : rd->methods())
      if (m->isUserProvided() && function(*m)) return true;
    for (const FieldDecl* f : rd->fields())
      if (type(f->getType())) return true;
    for (const CXXBaseSpecifier& b : rd->bases())
      if (type(b.getType())) return true;
    // A free operator of the program on the class (operator<, operator==),
    // also as a friend.
    for (const FunctionDecl* f : freeOperators())
      for (const ParmVarDecl* p : f->parameters())
        if (const CXXRecordDecl* pr = p->getType().getNonReferenceType()->getAsCXXRecordDecl();
            pr != nullptr && pr->getCanonicalDecl() == rd->getCanonicalDecl() && function(*f))
          return true;
    return false;
  }

  bool argument(const clang::Expr* e) {
    using namespace clang;
    e = e->IgnoreParenImpCasts();
    if (const auto* le = dyn_cast<LambdaExpr>(e)) return callable(le->getLambdaClass());
    if (const auto* dr = dyn_cast<DeclRefExpr>(e))
      if (const auto* f = dyn_cast<FunctionDecl>(dr->getDecl())) return function(*f);
    if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_AddrOf)
      return argument(u->getSubExpr());
    return type(e->getType());
  }

  bool function(const clang::FunctionDecl& f) {
    if (library::systemDeclaration(f) || nothrow(f)) return false;
    const clang::FunctionDecl* def = f.getDefinition();
    if (def == nullptr) return true;
    // A recursion adds no throw of its own: the first visit decides.
    if (!seenFn_.insert(def).second) return false;
    return body(def->getBody());
  }

 private:
  static bool nothrow(const clang::FunctionDecl& f) {
    const auto* p = f.getType()->getAs<clang::FunctionProtoType>();
    return f.isDeleted() || f.isDefaulted() || (p != nullptr && p->isNothrow());
  }


  // The operators of the program declared at namespace scope or as friends.
  const std::vector<const clang::FunctionDecl*>& freeOperators() {
    using namespace clang;
    if (operators_) return *operators_;
    operators_.emplace();
    struct Collect : RecursiveASTVisitor<Collect> {
      std::vector<const FunctionDecl*>* out;
      bool VisitFunctionDecl(FunctionDecl* f) {
        if (f->isOverloadedOperator() && !isa<CXXMethodDecl>(f) && !library::systemDeclaration(*f)) out->push_back(f);
        return true;
      }
    } c;
    c.out = &*operators_;
    c.TraverseDecl(ctx_.getTranslationUnitDecl());
    return *operators_;
  }

  bool callable(const clang::CXXRecordDecl* closure) {
    const clang::CXXMethodDecl* call = closure != nullptr ? closure->getLambdaCallOperator() : nullptr;
    return call == nullptr || (!nothrow(*call) && body(call->getBody()));
  }

  // A throw, or a call of the program that may throw, in the body.
  bool body(const clang::Stmt* s) {
    using namespace clang;
    if (s == nullptr) return true;
    if (isa<CXXThrowExpr>(s)) return true;
    if (const auto* c = dyn_cast<CallExpr>(s)) {
      const FunctionDecl* f = c->getDirectCallee();
      if (f == nullptr) return true;
      llvm::SmallVector<const Expr*, 4> args;
      if (const auto* m = dyn_cast<CXXMemberCallExpr>(c)) args.push_back(m->getImplicitObjectArgument());
      for (const Expr* a : c->arguments()) args.push_back(a);
      if (library::usesThrowTables(*f) ? stdCallMayThrow(*f, args, *this) : function(*f)) return true;
    }
    if (const auto* c = dyn_cast<CXXConstructExpr>(s)) {
      const CXXConstructorDecl* f = c->getConstructor();
      llvm::SmallVector<const Expr*, 4> args(c->arguments().begin(), c->arguments().end());
      if (library::usesThrowTables(*f) ? stdCallMayThrow(*f, args, *this) : function(*f)) return true;
    }
    for (const Stmt* child : s->children())
      if (child != nullptr && body(child)) return true;
    return false;
  }

 public:
  clang::ASTContext& context() { return ctx_; }

 private:
  clang::ASTContext& ctx_;
  std::set<const clang::CXXRecordDecl*> seen_;
  std::set<const clang::FunctionDecl*> seenFn_;
  std::optional<std::vector<const clang::FunctionDecl*>> operators_;
};

// BRZ-2: a size argument (a count of elements or buckets) that may exceed
// max_size(), so that the call may throw std::length_error (or
// std::bad_array_new_length) for it: a constructor of a class of
// kSizeClasses, or a member of kSizeMembers, with an argument for a
// parameter of type size_t that is not known to fit. Known to fit: a
// constant within max_size(), an unsigned value of at most 32 bits widened
// (`std::uint32_t n`) within it, a default argument of the library, and
// size() or length() of a std object whose elements, at most 2^56 bytes of
// them, are no more than max_size() (not `std::vector<Huge>` from a
// string's size). A
// signed number converted (`std::vector<int> v(n)` with int n, which may be
// negative), a size_t from elsewhere and arithmetic are not.
inline bool sizeMayExceed(const clang::CXXMethodDecl& m, std::string_view cls, llvm::ArrayRef<const clang::Expr*> args,
                          clang::ASTContext& ctx) {
  using namespace clang;
  if (!kSizeClasses.contains(cls)) return false;
  const bool constructor = isa<CXXConstructorDecl>(m);
  if (!constructor && (m.getIdentifier() == nullptr || !kSizeMembers.contains(std::string_view(m.getName()))))
    return false;
  if (constructor && cast<CXXConstructorDecl>(m).isCopyOrMoveConstructor()) return false;
  // A lower bound of max_size(): PTRDIFF_MAX / sizeof(element) for
  // std::vector, std::deque and std::valarray; a quarter of it for a string
  // (its own bookkeeping); a node (two pointers more) for the lists and the
  // unordered containers, whose buckets are pointers.
  auto elementSize = [&](const CXXRecordDecl& rd) -> std::uint64_t {
    for (const NamedDecl* d : rd.lookup(&ctx.Idents.get("value_type")))
      if (const auto* td = dyn_cast<TypedefNameDecl>(d); td != nullptr && !td->getUnderlyingType()->isDependentType() &&
                                                         !td->getUnderlyingType()->isIncompleteType())
        return ctx.getTypeSizeInChars(td->getUnderlyingType()).getQuantity();
    return 0;
  };
  const std::uint64_t pointer = ctx.getTypeSizeInChars(ctx.VoidPtrTy).getQuantity();
  std::uint64_t element = elementSize(*m.getParent());
  const bool node = cls == "list" || cls == "forward_list" || cls.starts_with("unordered_");
  if (node && element != 0) element = (element + pointer - 1) / pointer * pointer + 2 * pointer;
  const std::uint64_t ptrdiffMax = llvm::APInt::getSignedMaxValue(ctx.getTypeSize(ctx.getSizeType())).getZExtValue();
  const std::uint64_t limit = element == 0 ? 0 : ptrdiffMax / element / (cls == "basic_string" ? 4 : 1);
  // An existing object's size: its elements lie in memory, which a 64-bit
  // address space holds at most 2^56 bytes of (2^57 with five-level paging,
  // half of it the program's); a std::vector<bool> keeps eight to a byte.
  auto sizeBound = [&](const CXXRecordDecl& rd) -> std::uint64_t {
    std::uint64_t e = elementSize(rd);
    if (e == 0) return ~std::uint64_t{0};
    const std::uint64_t bytes = std::uint64_t{1} << 56;
    if (rd.getIdentifier() != nullptr && rd.getName() == "vector")
      for (const NamedDecl* d : rd.lookup(&ctx.Idents.get("value_type")))
        if (const auto* td = dyn_cast<TypedefNameDecl>(d); td != nullptr && td->getUnderlyingType()->isBooleanType())
          return bytes * 8;
    return bytes / e;
  };
  // insert, append and replace add to the size the object has, which lies
  // in the same memory: what fits is what is left above it.
  const bool adds = !constructor && (m.getName() == "insert" || m.getName() == "append" || m.getName() == "replace");
  const std::uint64_t existing = sizeBound(*m.getParent());
  const std::uint64_t room = !adds ? limit : limit > existing ? limit - existing : 0;
  auto fits = [&](const Expr* a) {
    if (isa<CXXDefaultArgExpr>(a->IgnoreImplicit())) return true;
    if (Expr::EvalResult r; !a->isValueDependent() && a->EvaluateAsInt(r, ctx))
      return r.Val.getInt().isNonNegative() && r.Val.getInt().getZExtValue() <= room;
    // Widenings that keep the value: an unsigned of fewer bits.
    const Expr* e = a->IgnoreParens();
    while (const auto* c = dyn_cast<CastExpr>(e)) {
      const QualType from = c->getSubExpr()->getType();
      if (c->getCastKind() == CK_LValueToRValue || c->getCastKind() == CK_NoOp) {
        e = c->getSubExpr()->IgnoreParens();
        continue;
      }
      if (c->getCastKind() != CK_IntegralCast || !from->isUnsignedIntegerType() ||
          ctx.getTypeSize(from) > ctx.getTypeSize(c->getType()))
        break;
      e = c->getSubExpr()->IgnoreParens();
    }
    if (e->getType()->isUnsignedIntegerType() && !e->getType()->isEnumeralType() && ctx.getTypeSize(e->getType()) <= 32 &&
        ctx.getTypeSize(e->getType()) < 64 && ((std::uint64_t{1} << ctx.getTypeSize(e->getType())) - 1) <= room)
      return true;
    if (const auto* call = dyn_cast<CXXMemberCallExpr>(e))
      if (const CXXMethodDecl* sm = call->getMethodDecl(); sm != nullptr && sm->getIdentifier() != nullptr &&
                                                         (sm->getName() == "size" || sm->getName() == "length") &&
                                                         sm->getNumParams() == 0 && library::inStdNamespace(*sm->getParent()))
        return sizeBound(*sm->getParent()) <= room;
    return false;
  };
  const unsigned offset = constructor ? 0 : 1;
  const QualType size = ctx.getCanonicalType(ctx.getSizeType());
  for (unsigned i = 0; i < m.getNumParams() && i + offset < args.size(); ++i)
    if (ctx.getCanonicalType(m.getParamDecl(i)->getType()) == size && args[i + offset] != nullptr &&
        !fits(args[i + offset]))
      return true;
  return false;
}

// The record a std member or constructor belongs to, by its plain name.
inline std::string_view stdClassOf(const clang::FunctionDecl& f) {
  const auto* md = llvm::dyn_cast<clang::CXXMethodDecl>(&f);
  if (md == nullptr || md->getParent()->getIdentifier() == nullptr) return {};
  return md->getParent()->getName();
}

// BRZ-2: may this call of a std function (callee f, arguments args, the
// object first for a member) throw an exception that a caller may catch,
// other than std::bad_alloc and std::length_error from a size known to fit?
inline bool stdCallMayThrow(const clang::FunctionDecl& f, llvm::ArrayRef<const clang::Expr*> args,
                            ProgramThrows& program) {
  using namespace clang;
  ASTContext& ctx = program.context();
  // A function the program declares in std (a member of its own
  // std::hash<Key>, a specialization of a std function template): its body
  // decides, as for any function of the program.
  if (!library::usesThrowTables(f)) return program.function(f);
  if (const auto* p = f.getType()->getAs<FunctionProtoType>(); p != nullptr && p->isNothrow()) return false;
  if (f.isDeleted()) return false;
  const auto* md = dyn_cast<CXXMethodDecl>(&f);
  const std::string_view cls = stdClassOf(f);
  bool listed = false;
  if (md != nullptr) {
    if (!kResourceOnlyClasses.contains(cls)) return true;
    // std::variant's members that throw: none but through the alternatives;
    // std::optional's and std::expected's value(): argumentThrowingMember.
    if (argumentThrowingMember(*md, cls)) return true;
    if (sizeMayExceed(*md, cls, args, ctx)) return true;
    const std::string_view name = f.getIdentifier() != nullptr ? std::string_view(f.getName()) : std::string_view{};
    // A position left to its default (`s.substr()`, `s.erase()`) is 0.
    const bool defaulted = args.size() > 1 && args[1] != nullptr && llvm::isa<CXXDefaultArgExpr>(args[1]->IgnoreImplicit()) &&
                           !llvm::isa<CXXConstructorDecl>(md);
    if ((cls == "basic_string" || cls == "basic_string_view") && positionOverload(f, name) && !defaulted) return true;
    // bitset from a string or characters: std::invalid_argument, out_of_range.
    if (cls == "bitset" && isa<CXXConstructorDecl>(md) && md->getNumParams() > 0 &&
        !md->getParamDecl(0)->getType()->isIntegerType() && !cast<CXXConstructorDecl>(md)->isCopyOrMoveConstructor())
      return true;
    listed = true;
  } else if (f.getIdentifier() != nullptr && kResourceOnlyFunctions.contains(std::string_view(f.getName()))) {
    listed = true;
  } else if (f.getIdentifier() != nullptr && f.getName() == "get") {
    // std::get of a tuple, pair or array; of a variant it throws
    // std::bad_variant_access ([variant.get]).
    listed = true;
    for (const ParmVarDecl* p : f.parameters())
      if (const CXXRecordDecl* rd = p->getType().getNonReferenceType()->getAsCXXRecordDecl();
          rd == nullptr || rd->getIdentifier() == nullptr || !kResourceOnlyClasses.contains(std::string_view(rd->getName())) ||
          rd->getName() == "variant")
        return true;
  } else if (f.getIdentifier() != nullptr && kCheckedFormat.contains(std::string_view(f.getName()))) {
    // [format.fmt.string]: a format string checked at compile time throws
    // no std::format_error; [print.fun] std::system_error when the output
    // fails is not decided by the arguments. std::runtime_format, and an
    // argument of a class with a formatter of the program, may throw.
    listed = true;
    for (const Expr* a : args) {
      if (a == nullptr) continue;
      if (mentionsRuntimeFormat(a)) return true;
      QualType t = a->getType().getNonReferenceType();
      if (t->isBuiltinType() || t->isPointerType() || t->isEnumeralType() || t->isArrayType()) continue;
      const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
      if (rd == nullptr || rd->getIdentifier() == nullptr ||
          !(library::inStdNamespace(*rd) && (kResourceOnlyClasses.contains(std::string_view(rd->getName())) ||
                                       kFormatClasses.contains(std::string_view(rd->getName())))))
        return true;
    }
  } else if (f.isOverloadedOperator()) {
    // A free operator of std (==, <, +, <=>) on classes of the list.
    listed = true;
    for (const ParmVarDecl* p : f.parameters()) {
      QualType t = p->getType().getNonReferenceType();
      if (t->isBuiltinType() || t->isPointerType() || t->isEnumeralType()) continue;
      const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
      if (rd == nullptr || rd->getIdentifier() == nullptr || !kResourceOnlyClasses.contains(std::string_view(rd->getName())))
        return true;
    }
  }
  if (!listed) return true;
  if (md != nullptr && program.type(ctx.getCanonicalTagType(md->getParent()))) return true;
  if (const TemplateArgumentList* targs = f.getTemplateSpecializationArgs())
    for (const TemplateArgument& a : targs->asArray())
      if (a.getKind() == TemplateArgument::Type && program.type(a.getAsType())) return true;
  for (const Expr* a : args)
    if (a != nullptr && program.argument(a)) return true;
  return false;
}

}  // namespace pork
