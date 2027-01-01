// The translation to C: variant visitation and valid input values.
#include "Translator.hpp"
#include "CObservingArray.hpp"
#include "TranslationHarness.hpp"
#include "LibraryOrigin.hpp"

using namespace clang;

namespace pork::ctranslate {

// std::visit(f, v) -> (v.index == 0 ? f0(..., v.u.a0) : f1(..., v.u.a1)).
// With more variants, a call per combination of their indexes.
Text Translator::visit(const CallExpr& c) {
  if (c.getNumArgs() < 2) return fail("std::visit without a variant");
  const Expr* visitor = c.getArg(0)->IgnoreImplicit();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(visitor)) visitor = m->getSubExpr()->IgnoreImplicit();
  const LambdaExpr* le = dyn_cast<LambdaExpr>(visitor);
  const VarDecl* var = nullptr;
  // An overload set of lambdas (STN-40) is Stone: which lambda an alternative
  // calls is overload resolution, which the translation does not redo.
  if (le == nullptr && overloadSetOfLambdas(c.getArg(0))) return fail("std::visit with an overload set of lambdas");
  // The call of the visitor for one alternative (or combination). SLV-52:
  // the statements of an instance translated for this dispatch alone are
  // an arm (an instance translated before is called from elsewhere too).
  auto armCall = [&](const CXXMethodDecl& op, const std::vector<std::string>& args) -> Text {
    const std::size_t firstReach = out_.reach.size();
    TRY(call, lambdaCall(op, *le, var, args));
    if (out_.reach.size() > firstReach) {
      std::set<std::size_t> arm;
      for (std::size_t r = firstReach; r < out_.reach.size(); ++r) arm.insert(r);
      out_.dispatchArms.push_back(std::move(arm));
    }
    return call;
  };
  if (c.getNumArgs() > 2) {
    if (le == nullptr) {
      const auto* dr = dyn_cast<DeclRefExpr>(visitor->IgnoreParenImpCasts());
      var = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      if (var == nullptr || !lambdaVars_.contains(var)) return fail("std::visit without a lambda");
      le = lambdaVars_.at(var);
    }
    std::vector<std::string> vs;
    std::vector<std::vector<QualType>> alts;
    std::vector<std::size_t> counts;
    for (unsigned i = 1; i < c.getNumArgs(); ++i) {
      const auto* spec = variantSpec(c.getArg(i)->getType());
      if (spec == nullptr) return fail("std::visit over a non-variant");
      if (!isPath(c.getArg(i))) return fail("std::visit over a temporary");
      TRY(v, expr(c.getArg(i)));
      vs.push_back(v);
      alts.push_back(variantAlternatives(*spec));
      counts.push_back(alts.back().size());
    }
    std::vector<std::vector<std::size_t>> combos = visitCombinations(counts, 64);
    if (combos.empty()) return fail("std::visit over more than 64 combinations of alternatives");
    std::string out;
    for (std::size_t n = combos.size(); n-- > 0;) {
      std::vector<QualType> types;
      for (std::size_t i = 0; i < combos[n].size(); ++i) types.push_back(alts[i][combos[n][i]]);
      const CXXMethodDecl* op = callOperatorForAll(*le, types);
      if (op == nullptr) return fail("no lambda call operator for these alternatives");
      std::vector<std::string> args;
      std::string test;
      for (std::size_t i = 0; i < combos[n].size(); ++i) {
        std::string k = std::to_string(combos[n][i]);
        std::string slot = vs[i] + ".u.a" + k;
        args.push_back(viaPointer(op->getParamDecl(unsigned(i))->getType(), op) ? "&" + slot : slot);
        test += (test.empty() ? "" : " && ") + vs[i] + ".index == " + k + "ul";
      }
      TRY(call, armCall(*op, args));
      out = out.empty() ? call : "(" + test + " ? " + call + " : " + out + ")";
    }
    return out;
  }
  if (le == nullptr) {
    const auto* dr = dyn_cast<DeclRefExpr>(visitor->IgnoreParenImpCasts());
    var = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (var == nullptr || !lambdaVars_.contains(var)) return fail("std::visit without a lambda");
    le = lambdaVars_.at(var);
  }
  const Expr* object = c.getArg(1);
  const auto* spec = variantSpec(object->getType());
  if (spec == nullptr) return fail("std::visit over a non-variant");
  if (!isPath(object)) return fail("std::visit over a temporary");
  TRY(v, expr(object));
  std::vector<QualType> alts = variantAlternatives(*spec);
  std::string out;
  for (std::size_t k = alts.size(); k-- > 0;) {
    const CXXMethodDecl* op = callOperatorFor(*le, alts[k]);
    if (op == nullptr) return fail("no lambda call operator for " + alts[k].getAsString());
    std::string slot = v + ".u.a" + std::to_string(k);
    // Som parametern i lambdaFunction (SLV-59: också const T& med en sträng).
    std::string arg = viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + slot : slot;
    TRY(call, armCall(*op, {arg}));
    out = out.empty() ? call : "(" + v + ".index == " + std::to_string(k) + "ul ? " + call + " : " + out + ")";
  }
  return out;
}

Text Translator::zero(QualType t) {
  TRY(ct, cType(t));
  bool compound = t.getCanonicalType()->getAsCXXRecordDecl() != nullptr || t->isArrayType();
  return compound ? "(" + ct + "){0}" : "((" + ct + ")0)";
}

// SLV-45: a std::string_view or a std::span of const elements inside an
// input (an element of a vector, a member of a pair, a field) has data of
// its own, as a view that is a parameter has (SLV-45, SLV-67): an object
// of the model's capacity, which outlives the call (it may be the value of
// a contract), with size at most the bound or the span's extent. Views
// that read the same characters in the program are separate here, which
// changes nothing as nothing is written through them. The fuzzer runs the
// program and makes such a view empty. A span of elements that may be
// written is left as it was. Nothing for another type.
std::optional<std::string> Translator::viewInInput(QualType t, const std::string& path,
                                                    const InputStorage& storage) {
  const auto* spanSpec = silverSpanSpec(t);
  const auto* view = viewSpec(t);
  if (spanSpec == nullptr && view == nullptr) return std::nullopt;
  QualType et = spanSpec != nullptr ? spanElement(*spanSpec) : ctx_.CharTy;
  if (spanSpec != nullptr && !spanSpec->getTemplateArgs()[0].getAsType().isConstQualified()) return std::string();
  auto ect = cType(et.getUnqualifiedType());
  if (!ect) return std::string();  // the error is in out_ already (fail)
  std::optional<uint64_t> extent = spanSpec != nullptr ? spanExtent(*spanSpec) : std::nullopt;
  std::string room = extent ? std::to_string(*extent) + "ul" : arrayCap();
  std::string size = extent ? "== " + std::to_string(*extent) + "ul" : "<= " + inputBound();
  if (!extent) {
    out_.assumptions.insert(std::string(view != nullptr ? "std::string_view" : "std::span") + " size <= " +
                            std::to_string(options_.vectorBound));
    out_.bounded = true;
    otherBound_ = true;
  }
  out_.decls.emplace_back("proto:malloc", "void *malloc(unsigned long);\n");
  std::string out = "#ifdef PORK_FUZZ_H\n  " + path + ".size = 0;\n  " + path + ".data = 0;\n#else\n  __CPROVER_assume(" +
                    path + ".size " + size + ");\n  " + path + ".data = (" + *ect + " *)malloc(" + room + " * sizeof(" +
                    *ect + "));\n  __CPROVER_assume(" + path + ".data != 0);\n";
  std::string k = "pork_k" + std::to_string(++loops_);
  std::string inner = assumeValid(et, "((" + *ect + " *)" + path + ".data)[" + k + "]", storage.elements(room));
  if (!inner.empty())
    out += "  for (unsigned long " + k + " = 0; " + k + " < " + room + "; ++" + k + ") {\n" + inner + "  }\n";
  return out + "#endif\n";
}

static bool contextObject(QualType t) {
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  return rd != nullptr && rd->hasDefinition() && !rd->getDefinition()->isPolymorphic();
}

// SLV-19, SLV-98: nestedInvariants reads the path to each predicate even
// when no C++ expression names it. In particular, assumeValid must bind a
// context reference before the generated check dereferences it. Collect
// the predicate's own reads through the usual function worklist.
bool InputReads::invariantsOf(QualType t, unsigned depth) {
  if (t.isNull()) return false;
  t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
  if (const auto* a = dyn_cast<ArrayType>(t.getTypePtr()))
    return depth <= 8 && invariantsOf(a->getElementType(), depth + 1);
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  auto [it, fresh] = invariantReads_.try_emplace({t.getTypePtr(), depth}, false);
  bool& read = it->second;
  if (!fresh) return read;
  if (const CXXMethodDecl* inv = invariantOf(t)) {
    function(inv);
    read = true;
  }
  if (depth > 8) return read;  // nestedInvariants still checks the last child itself
  if (pork::library::systemDeclaration(*rd)) {
    // Keep discovering predicates in template arguments, but only
    // propagate a path through elements that nestedInvariants visits.
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd)) {
      bool elements = stdArraySpec(t) || optionalSpec(rd) || sequenceSpec(rd);
      for (QualType a : typeArguments(*spec))
        if (invariantsOf(a, depth + 1) && elements) read = true;
    }
    return read;
  }
  for (const FieldDecl* f : allFields(*rd)) {
    QualType ft = f->getType();
    if (ft->isReferenceType() && (!ft->isLValueReferenceType() || !contextObject(ft->getPointeeType()))) continue;
    if (invariantsOf(ft, depth + 1)) {
      fields_.insert(f);
      read = true;
    }
  }
  return read;
}

// SLV-19: the invariants of the objects inside an object of type t (not
// its own): in its fields, the elements of a std::array or std::vector, the
// value of an engaged std::optional, at any depth. A C condition ("" when
// there are none); `types` gets the names of the types whose invariants it
// calls. The elements of a vector are those below its size.
std::string Translator::nestedInvariants(QualType t, const std::string& value, std::set<std::string>& types,
                                         unsigned depth, bool viaReferences) {
  if (depth > 8) return "";
  t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
  // the object itself, at a deeper level
  auto whole = [&](QualType et, const std::string& v) {
    std::string out;
    if (const CXXMethodDecl* inv = invariantOf(et); inv != nullptr && !invariantHelper(*inv, fd_)) {
      out_.contractCallees.insert(usrOf(*inv));
      types.insert(inv->getParent()->getQualifiedNameAsString());
      out = cFunctionName(*inv) + "(" + (constSelfPointer(*inv) ? "&(" + v + ")" : v) + ")";
    }
    // The objects inside first: the invariant assumes theirs on entry.
    std::string inner = nestedInvariants(et, v, types, depth + 1, viaReferences);
    if (inner.empty()) return out;
    return out.empty() ? inner : inner + " && " + out;
  };
  auto each = [&](QualType et, const std::string& data, const std::string& n, const std::string& limit = "") {
    std::string k = "pork_i" + std::to_string(++loops_);
    std::string inner = whole(et, data + "[" + k + "]");
    if (inner.empty()) return std::string();
    // A symbolic size alone makes CBMC expand the invariant up to --unwind.
    // Keep the model limit visible in the loop and reject oversized sequences
    // so checking a prefix can never establish the whole invariant.
    std::string cap = limit.empty() ? "" : k + " < " + limit + " && ";
    std::string complete = limit.empty() ? "" : " && " + n + " <= " + limit;
    return "({ _Bool pork_ok = 1; for (unsigned long " + k + " = 0; " + cap + "pork_ok && " + k + " < " + n +
           "; ++" + k + ") pork_ok = " + inner + "; pork_ok" + complete + "; })";
  };
  if (const auto* at = ownedArray(t))
    return each(at->getElementType(), "(" + value + ").v", llvm::toString(at->getSize(), 10, false) + "ul");
  const auto* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return "";
  if (const auto* spec = optionalSpec(rd)) {
    std::string inner = whole(optionalValue(*spec), "(" + value + ").v");
    return inner.empty() ? "" : "(!(" + value + ").has || " + inner + ")";
  }
  if (const auto* spec = sequenceSpec(rd)) {
    auto et = cType(optionalValue(*spec));
    if (!et) return "";
    return each(optionalValue(*spec), "((" + *et + " *)(" + value + ").data)", "(" + value + ").size",
                seqLimit(*spec));
  }
  if (pork::library::systemDeclaration(*rd)) return "";
  std::string out;
  for (const FieldDecl* f : allFields(*rd->getDefinition())) {
    if (owning_.owning(f)) continue;
    std::string inner;
    if (const auto* ref = f->getType()->getAs<LValueReferenceType>()) {
      // SLV-19: the object a context reference reaches (as havocInto: not a
      // port, which has no fields of its own here).
      if (!viaReferences) continue;
      QualType pt = ref->getPointeeType();
      if (!contextObject(pt)) continue;
      inner = whole(pt, "(*(" + value + ")." + cField(*f) + ")");
    } else {
      inner = whole(f->getType(), "(" + value + ")." + cField(*f));
    }
    if (!inner.empty()) out += (out.empty() ? "" : " && ") + inner;
  }
  return out;
}

std::string Translator::invariantCondition(QualType t, const std::string& value) {
  std::set<std::string> types;
  std::string out;
  if (const CXXMethodDecl* inv = invariantOf(t); inv != nullptr && !invariantHelper(*inv, fd_)) {
    out_.contractCallees.insert(usrOf(*inv));
    out = cFunctionName(*inv) + "(" + (constSelfPointer(*inv) ? "&(" + value + ")" : value) + ")";
  }
  std::string nested = nestedInvariants(t, value, types, 0, true);
  if (nested.empty()) return out;
  return out.empty() ? nested : nested + " && " + out;  // the objects inside first, as in nestedInvariants
}

// Antaganden om godtyckliga indata: flyttal ändliga, enums inom sitt intervall.
std::string Translator::assumeValid(QualType t, const std::string& path) {
  std::string declarations;
  std::string setup = assumeValid(t, path, {declarations, {}});
  return declarations + setup;
}

// SLV-36: a loop-local object would be dead when the program reads the
// element. Reserve room for one fresh target per visit outside all loops.
// Copies of an element can also share its reference. Choose an earlier
// target or initialize a new one, without ever resetting a shared value.
std::string Translator::elementReference(QualType t, const std::string& ct, const std::string& field,
                                         const InputStorage& storage) {
  std::string pool = "pork_r" + std::to_string(++loops_);
  std::string used = pool + "_used", index = pool + "_index";
  std::string obj = pool + "[" + index + "]";
  const std::string& n = storage.capacity;
  storage.declarations += "  " + ct + " " + pool + "[" + n + " == 0 ? 1ul : " + n + "];\n"
                          "  unsigned long " + used + " = 0;\n";
  return "  unsigned long " + index + " = " + nondet("unsigned long") + ";\n"
         "  if (" + index + " >= " + used + ") {\n"
         "    " + index + " = " + used + "++;\n"
         "    " + obj + " = " + nondet(ct) + ";\n" + assumeValid(t, obj, storage) +
         "  }\n  " + field + " = &" + obj + ";\n";
}

std::string Translator::assumeValid(QualType t, const std::string& path, const InputStorage& storage) {
  t = t.getCanonicalType();
  if (QualType c = adaptedContainer(t); !c.isNull()) return assumeValid(c, path, storage);  // SLV-168
  if (isOrdering(t)) return "  __CPROVER_assume(" + path + " >= -1 && " + path + " <= 1);\n";
  if (std::optional<std::string> view = viewInInput(t, path, storage)) return *view;
  if (const auto* at = ownedArray(t)) {
    std::string k = "pork_k" + std::to_string(++loops_);
    std::string n = llvm::toString(at->getSize(), 10, false) + "ul";
    std::string inner = assumeValid(at->getElementType(), path + ".v[" + k + "]", storage.elements(n));
    if (inner.empty()) return "";
    return "  for (unsigned long " + k + " = 0; " + k + " < " + n + "; ++" + k + ") {\n" + inner + "  }\n";
  }
  if (const auto* v = t->getAs<VectorType>()) {  // SLV-255: each lane as a scalar input
    std::string out;
    for (unsigned k = 0; k < v->getNumElements(); ++k)
      out += assumeValid(v->getElementType(), path + ".l[" + std::to_string(k) + "]", storage);
    return out;
  }
  if (const auto* bt = t->getAs<BuiltinType>()) {
    // SLV-64: en bool i indata är 0 eller 1 (en annan representation är UB
    // att skapa); testramens godtyckliga struct ger annars fältet andra bitar.
    if (bt->getKind() == BuiltinType::Bool) return "  __CPROVER_assume(" + path + " == 0 || " + path + " == 1);\n";
    const char* sfx = bt->getKind() == BuiltinType::Float    ? "f"
                      : bt->getKind() == BuiltinType::Double ? "d"
                      : bt->getKind() == BuiltinType::LongDouble ? "ld"
                                                                  : nullptr;
    if (sfx == nullptr) return "";
    return std::string("  __CPROVER_assume(!__CPROVER_isnan") + sfx + "(" + path +
           ") && !__CPROVER_isinf" + sfx + "(" + path + "));\n";
  }
  const TagDecl* tag = t->getAsTagDecl();
  // En enum kan ha andra värden än de uppräknade (`static_cast<E>(7)`), också
  // från Silver-funktioner: med fast typ alla värden av den underliggande
  // typen, annars intervallet ([dcl.enum]/8).
  if (const auto* ed = dyn_cast_or_null<EnumDecl>(tag)) {
    const EnumDecl* def = ed->getDefinition();
    if (def == nullptr || def->isFixed()) return "";
    auto range = enumRange(*def);
    if (!range) return "";
    return "  __CPROVER_assume((long long)" + path + " >= " + std::to_string(range->first) + "LL && (long long)" +
           path + " < " + std::to_string(range->second) + "LL);\n";
  }
  if (const auto* spec = optionalSpec(dyn_cast_or_null<CXXRecordDecl>(tag)))
    return assumeValid(optionalValue(*spec), path + ".v", storage);
  if (const auto* spec = complexSpec(t)) {  // SLV-236: finite parts, as a floating-point input
    QualType et = spec->getTemplateArgs()[0].getAsType();
    return assumeValid(et, path + ".re", storage) + assumeValid(et, path + ".im", storage);
  }
  if (const auto* spec = assocSpec(t)) return assocValid(*spec, path, storage);
  if (const auto* spec = uniqueSpec(t); spec != nullptr && uniqueArrayElement(*spec) != nullptr) {
    // SLV-146: an array of at most the bound elements, like a std::vector.
    QualType et(uniqueArrayElement(*spec), 0);
    std::string k = "pork_k" + std::to_string(++loops_);
    std::string inner = assumeValid(et, path + ".data[" + k + "]", storage.elements(arrayCap()));
    std::string out = "  __CPROVER_assume(" + path + ".size <= " + inputBound() + ");\n";
    if (!inner.empty())
      out += "  for (unsigned long " + k + " = 0; " + k + " < " + bound() + "; ++" + k + ") {\n" + inner + "  }\n";
    return out;
  }
  if (const auto* spec = indirectSpec(t)) {  // SLV-148: as std::unique_ptr
    std::string inner = assumeValid(spec->getTemplateArgs()[0].getAsType(), path + ".v", storage);
    if (inner.empty()) return "";
    return "  if (" + path + ".has) {\n" + inner + "  }\n";
  }
  if (const auto* spec = uniqueSpec(t)) {
    if (polymorphicPointee(t) != nullptr) return "";  // SLV-190: only has
    std::string inner = assumeValid(spec->getTemplateArgs()[0].getAsType(), path + ".v", storage);
    if (inner.empty()) return "";
    return "  if (" + path + ".has) {\n" + inner + "  }\n";
  }
  if (const auto* spec = tupleSpec(dyn_cast_or_null<CXXRecordDecl>(tag))) {
    std::string out;
    std::vector<QualType> els = tupleElements(*spec);
    for (std::size_t i = 0; i < els.size(); ++i) out += assumeValid(els[i], path + "." + tupleField(*spec, i), storage);
    return out;
  }
  if (const RecordDecl* u = programUnion(t)) return unionValid(*u, path, storage);  // SLV-254
  if (const auto* spec = variantSpec(dyn_cast_or_null<CXXRecordDecl>(tag))) {
    std::vector<QualType> alts = variantAlternatives(*spec);
    std::string out = "  __CPROVER_assume(" + path + ".index < " + std::to_string(alts.size()) + "ul);\n";
    for (std::size_t k = 0; k < alts.size(); ++k) {
      std::string inner = assumeValid(alts[k], path + ".u.a" + std::to_string(k), storage);
      if (!inner.empty()) out += "  if (" + path + ".index == " + std::to_string(k) + "ul) {\n" + inner + "  }\n";
    }
    return out;
  }
  if (pathDecl(t) != nullptr) return "  __CPROVER_assume(" + path + ".size <= " + inputBound() + ");\n";
  if (const auto* spec = sequenceSpec(dyn_cast_or_null<CXXRecordDecl>(tag)); spec != nullptr && modelBVector(*spec)) {
    // SLV-130: size <= the bound in model A; in model B any size, the data
    // an object of its own. The elements need no assumption.
    auto et = cType(optionalValue(*spec));
    if (!et) return "";  // the error is in out_ already (fail)
    needModelB();
    inputBound(true);
    return "  PORK_VB_INPUT(" + path + ", " + *et + ");\n";
  }
  if (const auto* spec = sequenceSpec(dyn_cast_or_null<CXXRecordDecl>(tag))) {
    std::string k = "pork_k" + std::to_string(++loops_);
    std::string inner = assumeValid(optionalValue(*spec), path + ".data[" + k + "]", storage.elements(arrayCap()));
    // SLV-147: an inplace_vector<T, N> has at most N elements; with N <=
    // --vector-bound that is no bound of the model.
    std::string most;
    if (auto n = inplaceCapacity(*spec); n && *n <= options_.vectorBound) {
      most = std::to_string(*n) + "ul";
    } else {
      most = inputBound();
      if (n) most = "(" + most + " < " + std::to_string(*n) + "ul ? " + most + " : " + std::to_string(*n) + "ul)";
    }
    std::string out;
    // Keep the original bound and backing storage. The extra assumption
    // is active only in a separate existential query for a record vector.
    if (options_.smallWitness && options_.vectorBound > 1 && vectorSpec(spec) &&
        optionalValue(*spec)->isRecordType() && !path.contains('[') &&
        TranslationHarness::witnessPath(path))
      out = "#ifdef PORK_SINGLE_INPUT\n  __CPROVER_assume(" + path + ".size == 1ul);\n#endif\n";
    out += "  __CPROVER_assume(" + path + ".size <= " + most + ");\n";
    if (!inner.empty())
      out += "  for (unsigned long " + k + " = 0; " + k + " < " + seqLimit(*spec) + "; ++" + k + ") {\n" + inner + "  }\n";
    return out;
  }
  std::string out;
  // SLV-201: a struct of C: its observing pointer fields, also in a struct
  // or an array field (its other fields need no assumption in C).
  if (const auto* rd = dyn_cast_or_null<RecordDecl>(tag);
      rd != nullptr && !isa<CXXRecordDecl>(rd) && !rd->isUnion() && rd->getDefinition() != nullptr)
    for (const FieldDecl* f : rd->getDefinition()->fields()) {
      std::string field = path + "." + cField(*f);
      if (observedPointer(f)) out += observedPointerInput(f->getType(), field);
      else if (cObservingArray(*f)) {  // STN-260: each element of `const T *p[N]`
        const auto* at = ctx_.getAsConstantArrayType(f->getType());
        if (observedPointee(at->getElementType()))
          for (std::uint64_t k = 0; k < at->getSize().getZExtValue(); ++k)
            out += observedPointerInput(at->getElementType(), field + ".v[" + std::to_string(k) + "]");
      } else if (f->getType()->isRecordType() || (f->getType()->isArrayType() &&
                                                 f->getType()->getBaseElementTypeUnsafe()->isRecordType()))
        out += assumeValid(f->getType(), field, storage);
    }
  if (const auto* rd = dyn_cast_or_null<CXXRecordDecl>(tag); rd != nullptr && rd->getDefinition())
    for (const FieldDecl* f : allFields(*rd->getDefinition())) {
      std::string field = path + "." + cField(*f);
      // SLV-201: also when this function does not read it: a callee may.
      if (observedPointer(f)) {
        out += observedPointerInput(f->getType(), field);
        continue;
      }
      if (reads_ != nullptr && !reads_->contains(f)) continue;  // läses inte
      if (const auto* ref = f->getType()->getAs<LValueReferenceType>()) {
        // Kontextreferens: ett eget objekt med godtyckligt innehåll. Stone
        // garanterar att det inte är samma som något annat argument.
        const CXXRecordDecl* target = ref->getPointeeType()->getAsCXXRecordDecl();
        if (target != nullptr && target->hasDefinition() && target->getDefinition()->isPolymorphic()) continue;
        QualType pt = ref->getPointeeType().getUnqualifiedType();
        auto ct = cType(pt);
        if (!ct) continue;  // felet står redan i out_ via fail
        if (!storage.capacity.empty()) {
          out += elementReference(pt, *ct, field, storage);
          continue;
        }
        std::string obj = "pork_r" + std::to_string(++loops_);
        out += "  " + *ct + " " + obj + " = " + nondet(*ct) + ";\n" + assumeValid(pt, obj, storage) + "  " + field + " = &" + obj +
               ";\n";
        continue;
      }
      if (owning_.owning(f)) {
        if (const auto* length = arrayLength(*f)) {
          std::string n = path + "." + length->getNameAsString();
          out += "  __CPROVER_assume(" + n + " <= " + inputBound() + " && " + field +
                 ".size == " + n + " && (" + field + ".has || !" + n + "));\n";
          continue;
        }
        std::string inner = assumeValid(f->getType()->getPointeeType(), field + ".v", storage);
        if (!inner.empty()) out += "  if (" + field + ".has) {\n" + inner + "  }\n";
        continue;
      }
      out += assumeValid(f->getType(), field, storage);
    }
  return out;
}

}  // namespace pork::ctranslate
