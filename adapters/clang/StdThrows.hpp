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
//     an element operation, except the members kArgumentThrows names
//     ([container.reqmts], [string.require], [optional], [variant], ...);
//   - kResourceOnlyFunctions: free functions of the same kind (algorithms,
//     <cmath>, <utility>, ...).
// std::bad_alloc and std::length_error from a size are taken as ending the
// program (BRZ-2). An element operation or a callable of the program that
// may throw makes the call an exit again (programMayThrow).
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Type.h>

#include <optional>
#include <set>
#include <string_view>
#include <vector>

namespace pork {

// Classes of std whose members throw only for resources or element
// operations, apart from the members below. A class that is not here may
// throw for anything (the default).
inline const std::set<std::string_view> kResourceOnlyClasses = {
    "vector", "deque", "list", "forward_list", "array", "span", "basic_string", "basic_string_view",
    "map", "multimap", "set", "multiset", "unordered_map", "unordered_multimap", "unordered_set",
    "unordered_multiset", "flat_map", "flat_set", "flat_multimap", "flat_multiset", "stack", "queue",
    "priority_queue", "optional", "variant", "expected", "unexpected", "pair", "tuple", "unique_ptr",
    "shared_ptr", "weak_ptr", "reference_wrapper", "initializer_list", "bitset", "complex", "valarray",
    "less", "greater", "less_equal", "greater_equal", "equal_to", "not_equal_to", "hash", "plus", "minus",
    "multiplies", "divides", "modulus", "negate", "identity", "_Bit_reference", "_Bit_iterator",
    "_Bit_const_iterator", "__normal_iterator", "reverse_iterator", "move_iterator", "back_insert_iterator",
    "front_insert_iterator", "insert_iterator", "_Rb_tree_iterator", "_Rb_tree_const_iterator",
    "_List_iterator", "_List_const_iterator", "_Fwd_list_iterator", "_Fwd_list_const_iterator",
    "_Deque_iterator", "_Node_iterator", "_Node_const_iterator", "allocator", "char_traits",
    "numeric_limits", "_Vector_base", "_Deque_base", "_List_base", "_Fwd_list_base", "_Rb_tree",
    "_Hashtable", "_Optional_base", "_Variant_base",
};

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
    if (rd == nullptr || !rd->isInStdNamespace() || rd->getIdentifier() == nullptr) {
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

// Free functions of std that throw only for resources or through element
// operations and callables. Not here: std::get of a variant, std::visit,
// std::any_cast, std::stoi and the like, std::format at run time.
inline const std::set<std::string_view> kResourceOnlyFunctions = {
    // <algorithm>, <numeric>, <ranges> algorithms (callables are checked)
    "sort", "stable_sort", "partial_sort", "nth_element", "find", "find_if", "find_if_not", "count",
    "count_if", "all_of", "any_of", "none_of", "for_each", "for_each_n", "transform", "copy", "copy_n",
    "copy_if", "copy_backward", "move", "move_backward", "fill", "fill_n", "generate", "generate_n",
    "remove", "remove_if", "remove_copy", "remove_copy_if", "replace", "replace_if", "replace_copy",
    "replace_copy_if", "reverse", "reverse_copy", "rotate", "rotate_copy", "unique", "unique_copy",
    "lower_bound", "upper_bound", "equal_range", "binary_search", "merge", "inplace_merge", "includes",
    "set_union", "set_intersection", "set_difference", "set_symmetric_difference", "min", "max",
    "minmax", "min_element", "max_element", "minmax_element", "clamp", "equal", "mismatch",
    "lexicographical_compare", "lexicographical_compare_three_way", "search", "search_n", "find_end",
    "find_first_of", "adjacent_find", "is_sorted", "is_sorted_until", "is_partitioned", "partition",
    "stable_partition", "partition_copy", "partition_point", "is_permutation", "next_permutation",
    "prev_permutation", "is_heap", "is_heap_until", "make_heap", "push_heap", "pop_heap", "sort_heap",
    "accumulate", "reduce", "transform_reduce", "inner_product", "partial_sum", "inclusive_scan",
    "exclusive_scan", "transform_inclusive_scan", "transform_exclusive_scan", "adjacent_difference",
    "iota", "gcd", "lcm", "midpoint", "shuffle", "sample", "contains", "starts_with", "ends_with",
    "fold_left", "fold_right", "swap", "swap_ranges", "iter_swap", "exchange",
    // <iterator>, <utility>, <memory>
    "begin", "end", "cbegin", "cend", "rbegin", "rend", "size", "ssize", "empty", "data", "distance",
    "advance", "next", "prev", "back_inserter", "front_inserter", "inserter", "make_pair", "make_tuple",
    "tie", "forward_as_tuple", "make_unique", "make_shared", "make_optional", "addressof", "as_const",
    "to_underlying", "cmp_less", "cmp_equal", "cmp_greater", "in_range",
    // <string>, <charconv> (std::to_string, from_chars and to_chars do not throw for arguments)
    "to_string", "to_wstring", "from_chars", "to_chars", "getline",
    // <cmath>, <cstdlib>, <bit>, <cctype>: no exceptions
    "abs", "fabs", "sqrt", "cbrt", "pow", "exp", "exp2", "log", "log2", "log10", "sin", "cos", "tan",
    "asin", "acos", "atan", "atan2", "sinh", "cosh", "tanh", "floor", "ceil", "round", "lround",
    "llround", "trunc", "fmod", "remainder", "hypot", "fma", "fmin", "fmax", "fdim", "copysign",
    "signbit", "isnan", "isinf", "isfinite", "isnormal", "nextafter", "ldexp", "frexp", "modf",
    "lerp", "popcount", "countl_zero", "countr_zero", "countl_one", "countr_one", "bit_width",
    "bit_ceil", "bit_floor", "has_single_bit", "rotl", "rotr", "byteswap", "bit_cast", "isdigit",
    "isalpha", "isalnum", "isspace", "isupper", "islower", "isxdigit", "ispunct", "isprint", "toupper",
    "tolower", "forward", "move_if_noexcept", "declval", "launder", "assume_aligned", "construct_at",
    "destroy_at", "destroy", "uninitialized_copy", "uninitialized_fill", "uninitialized_move",
    "uninitialized_value_construct", "uninitialized_default_construct", "hash_combine", "isless",
    "isgreater", "unreachable", "is_constant_evaluated",
};

// Functions of <format> and <print> whose format string is checked at
// compile time (std::format_string), and the classes they take.
inline const std::set<std::string_view> kCheckedFormat = {"format", "format_to", "format_to_n", "formatted_size",
                                                          "print", "println"};
inline const std::set<std::string_view> kFormatClasses = {"basic_format_string", "_IO_FILE", "basic_ostream"};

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
    if (library(*rd)) {
      // A member the program specializes alone (`template <> bool
      // std::less<K>::operator()(...) const`) is code of the program in a
      // class of the library: its definition is where the program wrote it.
      for (const CXXMethodDecl* m : rd->methods())
        if (const FunctionDecl* d = m->getDefinition(); d != nullptr && !library(*d) && function(*d)) return true;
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

  // Declared in a system header: std, and libstdc++'s __gnu_cxx iterators.
  // A specialization the program writes in namespace std (std::hash<Key>,
  // std::less<Key>) is code of the program: its members are gone through.
  static bool library(const clang::Decl& d) {
    return d.getASTContext().getSourceManager().isInSystemHeader(d.getLocation());
  }

  bool function(const clang::FunctionDecl& f) {
    if (library(f) || nothrow(f)) return false;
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
        if (f->isOverloadedOperator() && !isa<CXXMethodDecl>(f) && !library(*f)) out->push_back(f);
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
      if (inStd(*f) ? stdCallMayThrow(*f, args, *this) : function(*f)) return true;
    }
    if (const auto* c = dyn_cast<CXXConstructExpr>(s)) {
      const CXXConstructorDecl* f = c->getConstructor();
      llvm::SmallVector<const Expr*, 4> args(c->arguments().begin(), c->arguments().end());
      if (inStd(*f) ? stdCallMayThrow(*f, args, *this) : function(*f)) return true;
    }
    for (const Stmt* child : s->children())
      if (child != nullptr && body(child)) return true;
    return false;
  }


  // A call of the library goes by the tables of stdCallMayThrow: what is
  // not in them may throw (a function of another library included).
  static bool inStd(const clang::FunctionDecl& f) {
    const auto* m = llvm::dyn_cast<clang::CXXMethodDecl>(&f);
    return library(f) || (m != nullptr && library(*m->getParent()));
  }

 public:
  clang::ASTContext& context() { return ctx_; }

 private:
  clang::ASTContext& ctx_;
  std::set<const clang::CXXRecordDecl*> seen_;
  std::set<const clang::FunctionDecl*> seenFn_;
  std::optional<std::vector<const clang::FunctionDecl*>> operators_;
};

// The record a std member or constructor belongs to, by its plain name.
inline std::string_view stdClassOf(const clang::FunctionDecl& f) {
  const auto* md = llvm::dyn_cast<clang::CXXMethodDecl>(&f);
  if (md == nullptr || md->getParent()->getIdentifier() == nullptr) return {};
  return md->getParent()->getName();
}

// BRZ-2: may this call of a std function (callee f, arguments args, the
// object first for a member) throw an exception that a caller may catch,
// other than std::bad_alloc and std::length_error from a size?
inline bool stdCallMayThrow(const clang::FunctionDecl& f, llvm::ArrayRef<const clang::Expr*> args,
                            ProgramThrows& program) {
  using namespace clang;
  ASTContext& ctx = program.context();
  // A function the program declares in std (a member of its own
  // std::hash<Key>, a specialization of a std function template): its body
  // decides, as for any function of the program.
  if (const auto* m = dyn_cast<CXXMethodDecl>(&f);
      !ProgramThrows::library(f) && (m == nullptr || !ProgramThrows::library(*m->getParent())))
    return program.function(f);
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
          !(rd->isInStdNamespace() && (kResourceOnlyClasses.contains(std::string_view(rd->getName())) ||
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
