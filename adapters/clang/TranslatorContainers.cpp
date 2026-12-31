// Associative containers, bucket state and container-specific checks.
#include "Translator.hpp"
#include "LibraryOrigin.hpp"
#include "PorkHeader.hpp"
#include "StaticExtrema.hpp"

using namespace clang;

namespace pork::ctranslate {

// --- std::map, std::set, std::unordered_map, std::unordered_set (SLV-58) ---
//
// {size, used[N], data[N]}: element i finns om used[i]. Elementen flyttas
// aldrig (insättning tar en ledig plats, borttagning släpper platsen), så
// referenser och iteratorer förblir giltiga som i C++ ([associative.reqmts],
// [unord.req]). En iterator är platsens index, end() är N. Ordningen i
// map/set är nyckelordningen: begin() är minsta nyckeln, ++ nästa större.
QualType Translator::assocValue(const ClassTemplateSpecializationDecl& spec) {
  for (const NamedDecl* d : spec.lookup(&ctx_.Idents.get("value_type")))
    if (const auto* td = dyn_cast<TypedefNameDecl>(d)) return td->getUnderlyingType().getCanonicalType();
  // SLV-186: libstdc++ declares value_type of the flat containers in a base.
  if (assocFlat(spec) && spec.hasDefinition())
    for (const CXXBaseSpecifier& b : spec.bases())
      if (const auto* base = b.getType()->getAsCXXRecordDecl())
        for (const NamedDecl* d : base->lookup(&ctx_.Idents.get("value_type")))
          if (const auto* td = dyn_cast<TypedefNameDecl>(d)) return td->getUnderlyingType().getCanonicalType();
  return QualType();
}

// Nyckeln i plats i av o (C-text).
std::string Translator::assocKeyAt(const ClassTemplateSpecializationDecl& spec, const std::string& slot) {
  return slot + (assocIsMap(spec) ? ".first" : "");
}

// Jämförelse av nycklar: heltal, enum och std::string.
Text Translator::keyLess(QualType k, const std::string& a, const std::string& b) {
  k = k.getCanonicalType().getUnqualifiedType();
  if (k->isIntegralOrEnumerationType()) return "(" + a + " < " + b + ")";
  if (stringSpec(k) != nullptr) {
    needStringHelpers();
    return "(pork_s_compare(" + a + ".data, " + a + ".size, " + b + ".data, " + b + ".size) < 0)";
  }
  return fail("key type " + k.getAsString() + " (not translated yet)");
}

Text Translator::keyEq(QualType k, const std::string& a, const std::string& b) {
  k = k.getCanonicalType().getUnqualifiedType();
  if (k->isIntegralOrEnumerationType()) return "(" + a + " == " + b + ")";
  if (stringSpec(k) != nullptr) return elementEq(k, a, b);
  if (const FunctionDecl* eq = keyEqualOperator(k)) {  // SLV-139
    // A defaulted member compares field by field without a call; a friend
    // or free one is in the proof as a callee (Stone sees it called), so it
    // is called and its lines are reached.
    if (eq->isDefaulted() && isa<CXXMethodDecl>(eq))
      if (std::optional<std::string> m = memberwiseEq(k, a, b)) return *m;
    TRY(call, isa<CXXMethodDecl>(eq) ? keyMethodCall(*eq, a, {b}) : keyMethodCall(*eq, "", {a, b}));
    return "(" + call + ")";
  }
  return fail("key type " + k.getAsString() + " (not translated yet)");
}

// A parameter that reads a key: K by value or const K&.
bool Translator::readsKey(QualType param, QualType k) const {
  if (!ctx_.hasSameUnqualifiedType(param.getNonReferenceType(), k)) return false;
  return !param->isReferenceType() || param.getNonReferenceType().isConstQualified();
}

// SLV-139: the program's operator== of a class key (defaulted or its own),
// which std::equal_to<K> calls as `a == b` ([comparisons.equal_to]): a
// member `bool operator==(const K&) const`, a friend declared in K (a hidden
// friend, found by argument-dependent lookup) or a function in K's
// namespace, each taking two keys. Not a template.
const FunctionDecl* Translator::keyEqualOperator(QualType k) const {
  const CXXRecordDecl* rd = k->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || pork::library::systemDeclaration(*rd)) return nullptr;
  rd = rd->getDefinition();
  auto twoKeys = [&](const FunctionDecl* f) {
    return f != nullptr && f->getOverloadedOperator() == OO_EqualEqual && !isa<CXXMethodDecl>(f) &&
           f->getNumParams() == 2 && f->getReturnType()->isBooleanType() &&
           readsKey(f->getParamDecl(0)->getType(), k) && readsKey(f->getParamDecl(1)->getType(), k);
  };
  for (const CXXMethodDecl* m : rd->methods())
    if (m->getOverloadedOperator() == OO_EqualEqual && m->isConst() && m->getNumParams() == 1 &&
        m->getReturnType()->isBooleanType() && readsKey(m->getParamDecl(0)->getType(), k))
      return m;
  for (const FriendDecl* fr : rd->friends())
    if (const auto* f = dyn_cast_or_null<FunctionDecl>(fr->getFriendDecl()); twoKeys(f))
      return f->getDefinition() != nullptr ? f->getDefinition() : f;
  DeclarationName eq = ctx_.DeclarationNames.getCXXOperatorName(OO_EqualEqual);
  for (const NamedDecl* d : rd->getDeclContext()->getRedeclContext()->lookup(eq))
    if (const auto* f = dyn_cast<FunctionDecl>(d); twoKeys(f))
      return f->getDefinition() != nullptr ? f->getDefinition() : f;
  return nullptr;
}

// A defaulted operator== compares the subobjects in order with ==
// ([class.eq]): with fields that are scalars, strings or classes with a
// defaulted operator== of their own, that is the comparison of each field,
// without a call. Otherwise nothing, and the operator is called.
std::optional<std::string> Translator::memberwiseEq(QualType k, const std::string& a, const std::string& b) {
  const CXXRecordDecl* rd = k->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return std::nullopt;
  std::string out = "1";
  for (const FieldDecl* f : allFields(*rd->getDefinition())) {
    if (f->isBitField()) return std::nullopt;
    QualType ft = f->getType().getCanonicalType().getUnqualifiedType();
    std::string fa = a + "." + f->getNameAsString(), fb = b + "." + f->getNameAsString();
    if (ft->isArithmeticType() || ft->isEnumeralType() || stringSpec(ft) != nullptr) {
      auto e = elementEq(ft, fa, fb);
      if (!e) return std::nullopt;
      out += " && " + *e;
    } else if (const FunctionDecl* inner = keyEqualOperator(ft);
               inner != nullptr && inner->isDefaulted() && isa<CXXMethodDecl>(inner)) {
      std::optional<std::string> e = memberwiseEq(ft, fa, fb);
      if (!e) return std::nullopt;
      out += " && " + *e;
    } else {
      return std::nullopt;
    }
  }
  return "(" + out + ")";
}

// SLV-139: the program's std::hash<K>::operator()(const K&) const of an
// unordered container's hash (the explicit specialization is the program's).
const CXXMethodDecl* Translator::keyHashOperator(const ClassTemplateSpecializationDecl& spec) const {
  unsigned at = assocIsMap(spec) ? 2 : 1;
  const TemplateArgumentList& args = spec.getTemplateArgs();
  if (at >= args.size() || args[at].getKind() != TemplateArgument::Type) return nullptr;
  const CXXRecordDecl* h = args[at].getAsType()->getAsCXXRecordDecl();
  if (h == nullptr || !h->hasDefinition() || pork::library::systemDeclaration(*h)) return nullptr;
  for (const CXXMethodDecl* m : h->getDefinition()->methods())
    if (m->getOverloadedOperator() == OO_Call && m->isConst() && m->getNumParams() == 1) return m;
  return nullptr;
}

// A call of the program's function fd on C lvalues, passed as a call in
// the program would pass them (SLV-59): a const method on `self` and
// `args`, a free function (or friend) on `args`.
Text Translator::keyMethodCall(const FunctionDecl& fd, const std::string& self, const std::vector<std::string>& args) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if ((md != nullptr && (!objectMember(md) || !md->isConst())) || fd.getNumParams() != args.size() ||
      isTrustedCallee(fd) || fd.isVariadic())
    return fail("'" + displayName(fd) + "' (not translated yet)");
  if (!fd.isDefined()) return fail("'" + displayName(fd) + "' without a definition here (not translated yet)");
  // In the proof although Stone sees std's code call it, not the function.
  out_.contractCallees.insert(usrOf(fd));
  // Its prototype before the model's helpers that call it (Eva rejects an
  // implicit declaration; the definition comes later).
  std::string fn = cFunctionName(fd);
  if (!types_.contains("proto " + fn)) {
    TRY(rt, cType(fd.getReturnType()));
    std::string params;
    if (md != nullptr) {
      TRY(st, cType(selfTypeOf(*md)));
      params = st + (constSelfPointer(*md) ? " *" : " ");
    }
    for (unsigned i = 0; i < fd.getNumParams(); ++i) {
      QualType pt = fd.getParamDecl(i)->getType();
      TRY(ct, cType(pt.getNonReferenceType().getUnqualifiedType()));
      params += (params.empty() ? "" : ", ") + ct + (viaPointer(pt, &fd) ? " *" : " ");
    }
    types_.insert("proto " + fn);
    out_.decls.emplace_back("proto " + fn, rt + " " + fn + "(" + params + ");\n");
  }
  std::string out;
  if (md != nullptr) out = constSelfPointer(*md) ? "&" + self : self;
  for (unsigned i = 0; i < args.size(); ++i)
    out += (out.empty() ? "" : ", ") + (viaPointer(fd.getParamDecl(i)->getType(), &fd) ? "&" + args[i] : args[i]);
  return fn + "(" + out + ")";
}

Text Translator::assocStruct(const ClassTemplateSpecializationDecl& spec) {
  const TemplateArgumentList& args = spec.getTemplateArgs();
  std::string n = assocName(spec);
  QualType k = assocKey(spec);
  auto isStd = [&](unsigned i, const char* name) {
    if (i >= args.size() || args[i].getKind() != TemplateArgument::Type) return false;
    const auto* s = dyn_cast_or_null<ClassTemplateSpecializationDecl>(args[i].getAsType()->getAsCXXRecordDecl());
    return s != nullptr && s->getSpecializedTemplate()->getQualifiedNameAsString() == name;
  };
  unsigned extra = assocIsMap(spec) ? 2 : 1;
  // SLV-58: std::greater<K> for an integer, enum or std::string key K is
  // the reverse of std::less<K>: a < b in its order is b < a.
  bool reversed = false;
  if (assocOrdered(spec) && isStd(extra, "std::greater")) {
    const auto* g = cast<ClassTemplateSpecializationDecl>(args[extra].getAsType()->getAsCXXRecordDecl());
    QualType gk = g->getTemplateArgs()[0].getKind() == TemplateArgument::Type ? g->getTemplateArgs()[0].getAsType()
                                                                               : QualType();
    QualType ck = k.getCanonicalType().getUnqualifiedType();
    reversed = !gk.isNull() && ctx_.hasSameType(gk.getCanonicalType(), ck) &&
              (ck->isIntegralOrEnumerationType() || stringSpec(ck) != nullptr);
  }
  if (assocOrdered(spec) ? !isStd(extra, "std::less") && !reversed
                         : (!isStd(extra, "std::hash") || !isStd(extra + 1, "std::equal_to")))
    return fail(n + " with a custom comparison or hash (not translated yet)");
  // a before b in the container's order
  auto less = [&](const std::string& a, const std::string& b) { return reversed ? keyLess(k, b, a) : keyLess(k, a, b); };
  std::string name = "struct a_" + ident(recordName(spec)) + "_" + hash8(usrOf(spec));
  if (types_.contains(name)) return name;
  QualType vt = assocValue(spec);
  if (vt.isNull()) return fail("value type of " + n);
  TRY(et, cType(vt));
  if (assocOrdered(spec)) {
    TRY(lt, less("a", "b"));
  }
  TRY(eq, keyEq(k, "a", "b"));
  TRY(kt, cType(k));
  // SLV-139: a lookup hashes its key with the program's std::hash<K> first
  // ([unord.req.general]); the elements' hashes were taken when they were
  // inserted. The value does not matter to the model: only what the call
  // may do wrong.
  std::string hashing;
  if (!assocOrdered(spec) && keyEqualOperator(k) != nullptr) {
    const CXXMethodDecl* hm = keyHashOperator(spec);
    if (hm == nullptr) return fail(n + " with a class key and std's hash of it (not translated yet)");
    TRY(ht, cType(ctx_.getCanonicalTagType(hm->getParent())));
    // A copy of b: its address would make b address-taken in the search
    // loop, which cbmc then follows through memory (much slower).
    TRY(hc, keyMethodCall(*hm, "pork_hash", {"pork_hkey"}));
    hashing = "  {\n    " + ht + " pork_hash = " + nondet(ht) + ";\n    " + kt + " pork_hkey = b;\n    (void)" + hc +
              ";\n  }\n";
  }
  types_.insert(name);
  std::string N = bound();
  out_.assumptions.insert(n + " size <= " + std::to_string(options_.vectorBound));
  out_.bounded = true;
  otherBound_ = true;
  // SLV-58: a multiset or multimap keeps when each element was inserted
  // (seq): equal keys stay in insertion order ([associative.reqmts.general]).
  bool multi = assocMulti(spec);
  out_.decls.emplace_back(name, name + " {\n  unsigned long size;\n  _Bool used[" + arrayCap() + "];\n  " + et +
                                    " data[" + arrayCap() + "];\n" +
                                    (multi ? "  unsigned long seq[" + arrayCap() + "];\n" : "") + "};\n");
  std::string h = optionalHelper(name);
  std::string key = assocKeyAt(spec, "o.data[i]");
  // find: platsen med nyckeln k, annars N.
  out_.decls.emplace_back(h + "__find", "static unsigned long " + h + "__find(" + name + " o, " + kt + " b)\n{\n" +
                                            hashing + "  for (unsigned long i = 0; i < " + bound() + "; ++i) {\n    " + kt +
                                            " a = " + key + ";\n    if (o.used[i] && " + eq +
                                            ") return i;\n  }\n  return " + bound() + ";\n}\n");
  // free: första lediga platsen, annars N.
  out_.decls.emplace_back(h + "__free", "static unsigned long " + h + "__free(" + name + " o)\n{\n" +
                                            "  for (unsigned long i = 0; i < " + bound() +
                                            "; ++i)\n    if (!o.used[i]) return i;\n  return " + bound() + ";\n}\n");
  if (multi) {
    // count: the elements with key k; next: a seq above every element's.
    out_.decls.emplace_back(h + "__count", "static unsigned long " + h + "__count(" + name + " o, " + kt +
                                               " b)\n{\n" + hashing + "  unsigned long n = 0;\n  for (unsigned long i = 0; i < " +
                                               bound() + "; ++i) {\n    " + kt + " a = " + key + ";\n    if (o.used[i] && " +
                                               eq + ") ++n;\n  }\n  return n;\n}\n");
    out_.decls.emplace_back(h + "__next", "static unsigned long " + h + "__next(" + name +
                                              " o)\n{\n  unsigned long n = 0;\n  for (unsigned long i = 0; i < " + bound() +
                                              "; ++i)\n    if (o.used[i] && o.seq[i] >= n) n = o.seq[i] + 1;\n  return n;\n}\n");
  }
  if (assocOrdered(spec)) {
    // after(o, i): platsen med minsta nyckel större än nyckeln i plats i
    // (i == N: minsta nyckeln över huvud taget); before: största mindre
    // (i == N: största). N om ingen finns.
    for (bool up : {true, false}) {
      std::string fn = h + (up ? "__after" : "__before");
      // x på rätt sida om pivoten p, och bättre än nuvarande y.
      TRY(side, up ? less("p", "x") : less("x", "p"));
      TRY(better, up ? less("x", "y") : less("y", "x"));
      if (multi) {  // equal keys: by seq
        TRY(px, keyEq(k, "p", "x"));
        TRY(xy, keyEq(k, "x", "y"));
        side = "(" + side + " || (" + px + " && " + (up ? "o.seq[c] < o.seq[i]" : "o.seq[i] < o.seq[c]") + "))";
        better = "(" + better + " || (" + xy + " && " + (up ? "o.seq[i] < o.seq[r]" : "o.seq[r] < o.seq[i]") + "))";
      }
      out_.decls.emplace_back(
          fn, "static unsigned long " + fn + "(" + name + " o, unsigned long c)\n{\n  unsigned long r = " + bound() +
                  ";\n  for (unsigned long i = 0; i < " + bound() + "; ++i) {\n    if (!o.used[i]) continue;\n    " +
                  kt + " x = " + key + ";\n    if (c < " + bound() + ") {\n      " + kt + " p = " +
                  assocKeyAt(spec, "o.data[c]") + ";\n      if (!" + side + ") continue;\n    }\n    if (r < " +
                  bound() + ") {\n      " + kt + " y = " + assocKeyAt(spec, "o.data[r]") + ";\n      if (!" +
                  better + ") continue;\n    }\n    r = i;\n  }\n  return r;\n}\n");
    }
    // SLV-180: bound(o, b, strict): the first element in order whose key is
    // not less than b (strict: greater than b), N if none
    // ([associative.reqmts.general]: lower_bound, upper_bound).
    {
      TRY(notLess, less("x", "b"));
      TRY(greater, less("b", "x"));
      TRY(better, less("x", "y"));
      if (multi) {
        TRY(xy, keyEq(k, "x", "y"));
        better = "(" + better + " || (" + xy + " && o.seq[i] < o.seq[r]))";
      }
      std::string fn = h + "__bound";
      out_.decls.emplace_back(
          fn, "static unsigned long " + fn + "(" + name + " o, " + kt + " b, _Bool strict)\n{\n  unsigned long r = " +
                  bound() + ";\n  for (unsigned long i = 0; i < " + bound() + "; ++i) {\n    if (!o.used[i]) continue;\n    " +
                  kt + " x = " + key + ";\n    if (strict ? !" + greater + " : " + notLess + ") continue;\n    if (r < " +
                  bound() + ") {\n      " + kt + " y = " + assocKeyAt(spec, "o.data[r]") + ";\n      if (!" + better +
                  ") continue;\n    }\n    r = i;\n  }\n  return r;\n}\n");
    }
  }
  return name;
}

// Indata: size <= N, size är antalet använda platser, nycklarna olika och
// elementen giltiga.
std::string Translator::assocValid(const ClassTemplateSpecializationDecl& spec, const std::string& path,
                                   const InputStorage& storage) {
  auto name = cType(ctx_.getCanonicalTagType(&spec));
  if (!name) return "";
  QualType k = assocKey(spec);
  std::string i = "pork_ai" + std::to_string(++loops_), j = "pork_aj" + std::to_string(loops_),
              n = "pork_an" + std::to_string(loops_);
  auto eq = keyEq(k, assocKeyAt(spec, path + ".data[" + i + "]"), assocKeyAt(spec, path + ".data[" + j + "]"));
  if (!eq) return "";
  std::string inner = assumeValid(assocValue(spec), path + ".data[" + i + "]", storage.elements(arrayCap()));
  // A multiset or multimap: equal keys may repeat; the seqs are distinct and
  // small, so an insertion's next seq never wraps.
  std::string distinct = "!" + *eq;
  if (assocMulti(spec)) {
    inner += "  __CPROVER_assume(" + path + ".seq[" + i + "] < " + bound() + ");\n";
    distinct = path + ".seq[" + i + "] != " + path + ".seq[" + j + "]";
  }
  return "  __CPROVER_assume(" + path + ".size <= " + inputBound() + ");\n  { unsigned long " + n + " = 0;\n" +
         "  for (unsigned long " + i + " = 0; " + i + " < " + bound() + "; ++" + i + ") if (" + path + ".used[" + i +
         "]) { ++" + n + ";\n" + inner + "  for (unsigned long " + j + " = " + i + " + 1; " + j + " < " + bound() +
         "; ++" + j + ") if (" + path + ".used[" + j + "]) __CPROVER_assume(" + distinct + "); }\n" +
         "  __CPROVER_assume(" + n + " == " + path + ".size); }\n";
}

std::string Translator::assocGrowMessage(const ClassTemplateSpecializationDecl& spec) const {
  return "std::" + spec.getName().str() + " may grow beyond " + std::to_string(capacity()) +
         " elements (raise --vector-growth)";
}

// Sätt in ett nytt element med nyckeln k (C-text) om nyckeln saknas.
// `init(slot)` ger satserna som fyller elementet; platsen är fri. Värdet är
// platsen (befintlig eller ny). Fullt: ett fynd.
Text Translator::assocPlace(const ClassTemplateSpecializationDecl& spec, const std::string& o, const std::string& key,
                const std::function<Text(const std::string&)>& init, const std::string& insertedVar) {
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  TRY(kt, cType(assocKey(spec)));
  std::string h = optionalHelper(name);
  std::string k = std::to_string(++loops_);
  std::string kv = "pork_ak" + k, sv = "pork_as" + k;
  TRY(fill, init(o + ".data[" + sv + "]"));
  return "({ " + kt + " " + kv + " = " + key + "; unsigned long " + sv + " = " + h + "__find(" + o + ", " + kv +
         "); " + (insertedVar.empty() ? "" : insertedVar + " = " + sv + " == " + bound() + "; ") + "if (" + sv +
         " == " + bound() + ") { PORK_LIMIT(" + o + ".size < " + bound() + ", " +
         quoted(assocGrowMessage(spec)) + "); " + sv + " = " + h + "__free(" + o + "); if (" + sv + " < " + bound() +
         ") { " + fill + o + ".used[" + sv + "] = 1; " + o + ".size = " + o + ".size + 1; } } " + sv + "; })";
}

// SLV-58: a multiset or multimap always inserts: a free slot whose seq is
// above every other element's, so equal keys stay in insertion order. The
// value is the slot (the iterator to the new element). Full: a finding.
Text Translator::assocAdd(const ClassTemplateSpecializationDecl& spec, const std::string& o, const std::string& key,
                          const std::function<Text(const std::string&)>& init) {
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  TRY(kt, cType(assocKey(spec)));
  std::string h = optionalHelper(name);
  std::string k = std::to_string(++loops_);
  std::string kv = "pork_ak" + k, sv = "pork_as" + k;
  TRY(fill, init(o + ".data[" + sv + "]"));
  // An unordered container hashes the key first ([unord.req.general]).
  std::string hash = assocOrdered(spec) ? "" : "(void)" + h + "__find(" + o + ", " + kv + "); ";
  return "({ " + kt + " " + kv + " = " + key + "; " + hash + "PORK_LIMIT(" + o + ".size < " + bound() + ", " +
         quoted(assocGrowMessage(spec)) + "); unsigned long " + sv + " = " + h + "__free(" + o + "); if (" + sv +
         " < " + bound() + ") { " + fill + o + ".seq[" + sv + "] = " + h + "__next(" + o + "); " + o + ".used[" + sv +
         "] = 1; " + o + ".size = " + o + ".size + 1; } " + sv + "; })";
}

// Elementet för (nyckel, värde) i plats `slot`: satser.
Text Translator::assocFill(const ClassTemplateSpecializationDecl& spec, const std::string& slot, const std::string& key,
               const std::string& mapped) {
  if (!assocIsMap(spec)) return slot + " = " + key + "; ";
  return slot + ".first = " + key + "; " + slot + ".second = " + mapped + "; ";
}

// Värdet ur ett argument till insert/emplace (nyckel eller mappat värde).
Text Translator::assocArg(const Expr* e, QualType t) {
  if (const auto* lit = dyn_cast<StringLiteral>(e->IgnoreParenImpCasts()); lit != nullptr && stringSpec(t))
    return stringLiteral(*stringSpec(t), *lit);
  QualType at = e->getType().getNonReferenceType().getUnqualifiedType();
  if (t->getAsCXXRecordDecl() != nullptr && !ctx_.hasSameType(at.getCanonicalType(), t.getCanonicalType().getUnqualifiedType()))
    return fail("element of a std::map or std::set built from " + e->getType().getAsString());
  return optionalPayload(e, t.getUnqualifiedType());
}

Text Translator::assocCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
               const ClassTemplateSpecializationDecl& spec, const std::string& slotResult) {
  std::string member = memberName(md);
  std::string n = assocName(spec);
  std::vector<const Expr*> args;
  for (unsigned i = first; i < c.getNumArgs(); ++i)
    if (!isa<CXXDefaultArgExpr>(c.getArg(i))) args.push_back(c.getArg(i));
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  std::string h = optionalHelper(name);
  QualType k = assocKey(spec);
  TRY(o, objectExpr(object));
  std::string N = bound();
  if (member == "size" && args.empty()) return "(" + o + ").size";
  if (member == "empty" && args.empty()) return "((" + o + ").size == 0)";
  if (member == "swap" && args.size() == 1) return swapPaths(object, args[0], n + "::swap");  // SLV-177
  // SLV-182, [unord.req.general]: the bucket interface without a hash
  // function or growth policy. The bucket count is any value, at least 1
  // when there are elements (each lies in a bucket); after rehash(n) or
  // reserve(n) at least n. A followed local keeps it in a variable that a
  // change makes any such value again; otherwise every read is a new one.
  if (!assocOrdered(spec) && (member == "bucket_count" || member == "bucket" || member == "load_factor" ||
                              member == "bucket_size" || member == "max_bucket_count" ||
                              member == "max_load_factor" || member == "rehash" || member == "reserve")) {
    const VarDecl* state = bucketStateOf(object);
    std::string bc = state != nullptr ? varName(*state) + "__bc" : "pork_bc" + std::to_string(++loops_);
    std::string fresh = state != nullptr ? std::string()
                                         : "unsigned long " + bc + " = " + nondet("unsigned long") +
                                               "; __CPROVER_assume(" + bc + " >= " + bucketLeast(o) + "); ";
    if (member == "bucket_count" && args.empty()) return "({ " + fresh + bc + "; })";
    if (member == "bucket" && args.size() == 1) {
      TRY(x, assocArg(args[0], k));
      std::string r = "pork_bk" + std::to_string(++loops_);
      return "({ " + fresh + "(void)(" + x + "); " +
             check(bc + " > 0", "precondition of '" + n + "::bucket': bucket_count() > 0") + "; unsigned long " + r +
             " = " + nondet("unsigned long") + "; __CPROVER_assume(" + r + " < " + bc + "); " + r + "; })";
    }
    if (member == "load_factor" && args.empty())
      return "({ " + fresh + "(" + bc + " == 0 ? 0.0f : (float)(" + o + ").size / (float)" + bc + "); })";
    if (member == "bucket_size" && args.size() == 1) {
      TRY(i, expr(args[0]));
      std::string r = "pork_bs" + std::to_string(++loops_);
      return "({ " + fresh + check("(unsigned long)(" + i + ") < " + bc,
                                   "precondition of '" + n + "::bucket_size': n < bucket_count()") +
             "; unsigned long " + r + " = " + nondet("unsigned long") + "; __CPROVER_assume(" + r + " <= (" + o +
             ").size); " + r + "; })";
    }
    if (member == "max_bucket_count" && args.empty()) {
      std::string r = "pork_mb" + std::to_string(++loops_);
      return "({ " + fresh + "unsigned long " + r + " = " + nondet("unsigned long") + "; __CPROVER_assume(" + r +
             " >= " + bc + "); " + r + "; })";
    }
    if (member == "max_load_factor" && args.empty()) {
      std::string r = "pork_ml" + std::to_string(++loops_);
      return "({ float " + r + " = " + nondet("float") + "; __CPROVER_assume(" + r + " > 0.0f); " + r + "; })";
    }
    if ((member == "rehash" || member == "reserve") && args.size() == 1) {
      TRY(m, expr(args[0]));
      if (state == nullptr) return "((void)(" + m + "))";
      std::string r = "pork_rh" + std::to_string(++loops_);
      return "({ unsigned long " + r + " = (unsigned long)(" + m + "); " + bc + " = " + nondet("unsigned long") +
             "; __CPROVER_assume(" + bc + " >= " + r + " && " + bc + " >= " + bucketLeast(o) + "); (void)0; })";
    }
    return fail(n + "::" + member + " with these arguments (not translated yet)");
  }
  if ((member == "contains" || member == "count") && args.size() == 1) {
    TRY(x, assocArg(args[0], k));
    if (member == "count" && assocMulti(spec)) return h + "__count(" + o + ", " + x + ")";
    std::string r = "(" + h + "__find(" + o + ", " + x + ") < " + N + ")";
    return member == "count" ? "((unsigned long)" + r + ")" : r;
  }
  if (member == "at" && args.size() == 1 && assocIsMap(spec)) {
    if (!isPath(object)) return fail(n + "::at on a temporary");
    TRY(x, assocArg(args[0], k));
    std::string sv = "pork_at" + std::to_string(++loops_);
    return "(*({ unsigned long " + sv + " = " + h + "__find(" + o + ", " + x + "); " +
           check(sv + " < " + N, n + "::at throws std::out_of_range: no such key", "std::out_of_range") + "; &" + o +
           ".data[" + sv + " < " + N + " ? " + sv + " : 0].second; }))";
  }
  if (!isPath(object)) return fail(n + "::" + member + " on a temporary");
  if (member == "clear" && args.empty()) {
    std::string i = "pork_ac" + std::to_string(++loops_);
    return "({ for (unsigned long " + i + " = 0; " + i + " < " + N + "; ++" + i + ") " + o + ".used[" + i +
           "] = 0; " + o + ".size = 0; })";
  }
  if (member == "operator[]" && args.size() == 1 && assocIsMap(spec)) {
    TRY(x, assocArg(args[0], k));
    TRY(v, valueInit(spec.getTemplateArgs()[1].getAsType()));
    TRY(place, assocPlace(spec, o, x, [&](const std::string& slot) -> Text {
      return assocFill(spec, slot, "pork_ak" + std::to_string(loops_), v);
    }, ""));
    std::string sv = "pork_ap" + std::to_string(++loops_);
    return "(*({ unsigned long " + sv + " = " + place + "; &" + o + ".data[" + sv + " < " + N + " ? " + sv +
           " : 0].second; }))";
  }
  bool emplace = member == "emplace" || member == "try_emplace";
  if ((member == "insert" || emplace || member == "insert_or_assign") && !args.empty() &&
      !assocIterType(args[0]->getType())) {
    std::string key, mapped;
    std::vector<QualType> els;
    if (assocIsMap(spec)) els = tupleElements(*tupleSpec(assocValue(spec)));
    if (assocIsMap(spec) && args.size() == 2) {
      TRY(x, assocArg(args[0], k));
      TRY(y, assocArg(args[1], els[1]));
      key = x;
      mapped = y;
    } else if (assocIsMap(spec) && args.size() == 1 && member == "insert") {
      const Expr* a = args[0];
      if (tupleSpec(a->getType()) == nullptr) return fail(n + "::insert of a " + a->getType().getAsString());
      TRY(pv, expr(a));
      TRY(pt, cType(a->getType().getNonReferenceType().getUnqualifiedType()));
      std::string t = "pork_ai" + std::to_string(++loops_);
      key = "({ " + pt + " " + t + " = " + pv + "; " + t + ".first; })";
      mapped = "({ " + pt + " " + t + "b = " + pv + "; " + t + "b.second; })";
    } else if (!assocIsMap(spec) && args.size() == 1 && member != "insert_or_assign") {
      TRY(x, assocArg(args[0], k));
      key = x;
    } else {
      return fail(n + "::" + member + " with these arguments (not translated yet)");
    }
    if (assocMulti(spec)) {
      if (member != "insert" && member != "emplace") return fail(n + "::" + member + " (not translated yet)");
      return assocAdd(spec, o, key, [&](const std::string& slot) -> Text {
        return assocFill(spec, slot, "pork_ak" + std::to_string(loops_), mapped);
      });
    }
    if (!assocIsMap(spec) || member != "insert_or_assign") {
      std::string ins = "pork_ain" + std::to_string(++loops_);
      TRY(place, assocPlace(spec, o, key, [&](const std::string& slot) -> Text {
        return assocFill(spec, slot, "pork_ak" + std::to_string(loops_), mapped);
      }, ins));
      // The expression yields inserted. A local pair also saves the
      // resulting slot, whether or not a new element was inserted.
      return "({ _Bool " + ins + "; " + (slotResult.empty() ? "(void)" : slotResult + " = ") +
             place + "; " + ins + "; })";
    }
    std::string ins = "pork_ain" + std::to_string(++loops_), sv = "pork_aio" + std::to_string(loops_);
    TRY(mt, cType(els[1]));
    std::string mv = "pork_aim" + std::to_string(loops_);
    TRY(place, assocPlace(spec, o, key, [&](const std::string& slot) -> Text {
      return assocFill(spec, slot, "pork_ak" + std::to_string(loops_), mv);
    }, ins));
    return "({ " + mt + " " + mv + " = " + mapped + "; _Bool " + ins + "; unsigned long " + sv + " = " + place +
           "; if (!" + ins + " && " + sv + " < " + N + ") " + o + ".data[" + sv + "].second = " + mv + "; " +
           (slotResult.empty() ? "" : slotResult + " = " + sv + "; ") + ins + "; })";
  }
  if (member == "erase" && args.size() == 1 && !assocIterType(args[0]->getType()) && assocMulti(spec)) {
    // Every element with the key; the value is how many.
    TRY(x, assocArg(args[0], k));
    TRY(kt, cType(k));
    std::string t = std::to_string(++loops_);
    std::string xv = "pork_aex" + t, i = "pork_aei" + t, c = "pork_aen" + t;
    TRY(eq, keyEq(k, assocKeyAt(spec, o + ".data[" + i + "]"), xv));
    return "({ " + kt + " " + xv + " = " + x + "; unsigned long " + c + " = 0; for (unsigned long " + i + " = 0; " +
           i + " < " + N + "; ++" + i + ") if (" + o + ".used[" + i + "] && " + eq + ") { " + o + ".used[" + i +
           "] = 0; " + o + ".size = " + o + ".size - 1; ++" + c + "; } " + c + "; })";
  }
  if (member == "erase" && args.size() == 1 && !assocIterType(args[0]->getType())) {
    TRY(x, assocArg(args[0], k));
    std::string sv = "pork_ae" + std::to_string(++loops_);
    return "({ unsigned long " + sv + " = " + h + "__find(" + o + ", " + x + "); if (" + sv + " < " + N + ") { " +
           o + ".used[" + sv + "] = 0; " + o + ".size = " + o + ".size - 1; } (unsigned long)(" + sv + " < " + N +
           "); })";
  }
  return fail(n + "::" + member + " (not translated yet)");
}

// SLV-58: a std::map, std::set or unordered container from a literal
// brace list (the comparison, hash and allocator as default arguments) is
// the empty container with the elements inserted in list order
// ([associative.reqmts.general], [unord.req.general]): a repeated key is
// inserted once and keeps its first element. More keys than the bound are a
// finding, as for insert. nullopt for other constructors.
std::optional<Text> Translator::assocListConstruct(const CXXConstructExpr& c) {
  const ClassTemplateSpecializationDecl* spec = assocSpec(c.getType());
  if (spec == nullptr || c.getNumArgs() < 1) return std::nullopt;
  for (unsigned i = 1; i < c.getNumArgs(); ++i)
    if (!isa<CXXDefaultArgExpr>(c.getArg(i))) return std::nullopt;
  const auto* sl = dyn_cast<CXXStdInitializerListExpr>(c.getArg(0)->IgnoreImplicit());
  if (sl == nullptr) return std::nullopt;
  std::string n = assocName(*spec);
  const auto* il = dyn_cast<InitListExpr>(sl->getSubExpr()->IgnoreImplicit());
  if (il == nullptr) return Text(fail("constructor of " + n + " from a list that is not a literal list"));
  TRY(ct, cType(c.getType()));
  TRY(z, zero(c.getType()));
  QualType k = assocKey(*spec);
  std::vector<QualType> els;
  if (assocIsMap(*spec)) els = tupleElements(*tupleSpec(assocValue(*spec)));
  std::string t = "pork_al" + std::to_string(++loops_);
  std::string body;
  for (const Expr* e : il->inits()) {
    std::string key, mapped;
    if (!assocIsMap(*spec)) {
      TRY(x, assocArg(e, k));
      key = x;
    } else {
      // {key, value}: the pair's constructor from the two (or a brace list).
      const Expr* in = e->IgnoreImplicit();
      std::vector<const Expr*> parts;
      if (const auto* pc = dyn_cast<CXXConstructExpr>(in)) {
        for (const Expr* a : pc->arguments())
          if (!isa<CXXDefaultArgExpr>(a)) parts.push_back(a);
      } else if (const auto* pl = dyn_cast<InitListExpr>(in)) {
        for (const Expr* a : pl->inits()) parts.push_back(a);
      }
      if (parts.size() != 2) return Text(fail("element of " + n + " from a list that is not a {key, value} pair"));
      TRY(x, assocArg(parts[0], k));
      TRY(y, assocArg(parts[1], els[1]));
      key = x;
      mapped = y;
    }
    auto fill = [&](const std::string& slot) -> Text {
      return assocFill(*spec, slot, "pork_ak" + std::to_string(loops_), mapped);
    };
    TRY(place, assocMulti(*spec) ? assocAdd(*spec, t, key, fill) : assocPlace(*spec, t, key, fill, ""));
    body += "(void)" + place + "; ";
  }
  return Text("({ " + ct + " " + t + " = " + z + "; " + body + t + "; })");
}

// SLV-182: the least bucket count of the unordered container o: 1 when it
// has elements, otherwise 0.
std::string Translator::bucketLeast(const std::string& o) const {
  return "(unsigned long)((" + o + ").size > 0)";
}

// SLV-182: is vd a local unordered container whose bucket count is a
// variable? Every use is the object of a member call (a non-const one makes
// the count any value again) or a read as a const value (a copy, a const
// reference parameter), outside any lambda.
bool Translator::bucketState(const VarDecl& vd) {
  if (auto it = bucketStates_.find(&vd); it != bucketStates_.end()) return it->second;
  bool& ok = bucketStates_[&vd];
  ok = false;
  const auto* spec = assocSpec(vd.getType());
  if (spec == nullptr || assocOrdered(*spec)) return false;
  if (!vd.hasLocalStorage() || isa<ParmVarDecl>(vd) || vd.getType()->isReferenceType() || fd_.getBody() == nullptr)
    return false;
  bool good = true, any = false;
  auto constRead = [&](const Stmt* use) {
    const Stmt* at = use;
    for (;;) {
      auto ps = ctx_.getParents(*at);
      if (ps.size() != 1) return false;
      const Stmt* p = ps[0].get<Stmt>();
      if (p == nullptr) {
        const auto* v = ps[0].get<VarDecl>();
        if (v == nullptr) return false;
        QualType t = v->getType();
        return !t->isReferenceType() || t.getNonReferenceType().isConstQualified();
      }
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(p);
          ic != nullptr && ic->getCastKind() == CK_NoOp && ic->getType().isConstQualified()) {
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
      if (const auto* mc = dyn_cast_or_null<CXXMemberCallExpr>(p); mc != nullptr && mc->getMethodDecl() != nullptr)
        return;
      if (const auto* oc = dyn_cast_or_null<CXXOperatorCallExpr>(p);
          oc != nullptr && isa_and_nonnull<CXXMethodDecl>(oc->getDirectCallee()) && oc->getNumArgs() >= 1 &&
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

// The unordered container whose bucket count a member call on object reads
// or changes.
const VarDecl* Translator::bucketStateOf(const Expr* object) {
  const auto* dr = object != nullptr ? dyn_cast<DeclRefExpr>(object->IgnoreParenImpCasts()) : nullptr;
  if (dr == nullptr) return nullptr;
  const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
  if (vd == nullptr || !bucketState(*vd)) return nullptr;
  return vd;
}


// SLV-186: the iterators of std::flat_map and std::flat_set are those of
// their std::vector, which the sequence model would take as positions in
// a vector. A function is translated only when every member it calls on a
// flat container gives no iterator: its result is not a class, or is the
// container itself or (operator[], at) the mapped type; and when no flat
// container is the range of a range-for or an argument of a standard
// library function that is not a member.
const Expr* Translator::flatObject(const CXXMethodDecl& md, const Expr* object) {
  if (object == nullptr || !flatImplMember(md)) return object;
  while (const auto* ic = dyn_cast<ImplicitCastExpr>(object)) {
    if (ic->getCastKind() != CK_DerivedToBase && ic->getCastKind() != CK_UncheckedDerivedToBase &&
        ic->getCastKind() != CK_NoOp)
      break;
    object = ic->getSubExpr();
  }
  return object;
}

const ClassTemplateSpecializationDecl* Translator::assocOfMember(const CXXMethodDecl& md, const Expr* object) {
  if (!flatImplMember(md)) return assocSpec(ctx_.getCanonicalTagType(md.getParent()));
  object = flatObject(md, object);
  if (object == nullptr) return nullptr;
  QualType t = object->getType().getNonReferenceType();
  if (t->isPointerType()) t = t->getPointeeType();
  const auto* spec = assocSpec(t);
  return spec != nullptr && assocFlat(*spec) ? spec : nullptr;
}

std::optional<std::string> Translator::flatUse() {
  if (!fd_.hasBody()) return std::nullopt;
  auto flat = [&](QualType t) -> const ClassTemplateSpecializationDecl* {
    const auto* s = assocSpec(t);
    return s != nullptr && assocFlat(*s) ? s : nullptr;
  };
  std::optional<std::string> why;
  std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
    if (s == nullptr || why) return;
    if (const auto* rf = dyn_cast<CXXForRangeStmt>(s); rf != nullptr && flat(rf->getRangeInit()->getType()) != nullptr) {
      // SLV-186: a range-for over a flat set gives its keys in order, as
      // over a std::set (the loop goes by the container, not by the
      // iterators the hidden begin and end give). The element of a flat
      // map is a pair of references, not translated yet.
      if (assocIsMap(*flat(rf->getRangeInit()->getType()))) {
        why = "range-for over a flat map (not translated yet)";
        return;
      }
      scan(rf->getInit());
      scan(rf->getRangeInit());
      scan(rf->getBody());
      return;
    }
    if (const auto* call = dyn_cast<CallExpr>(s)) {
      const auto* md = dyn_cast_or_null<CXXMethodDecl>(call->getDirectCallee());
      if (md != nullptr && !isa<CXXConstructorDecl>(md)) {
        const Expr* object = nullptr;
        if (const auto* mc = dyn_cast<CXXMemberCallExpr>(call)) object = mc->getImplicitObjectArgument();
        else if (isa<CXXOperatorCallExpr>(call) && call->getNumArgs() > 0) object = call->getArg(0);
        if (flatImplMember(*md) && assocOfMember(*md, object) == nullptr) {
          why = "member of a flat container on an object of another type (not translated yet)";
          return;
        }
        if (const auto* spec = flatImplMember(*md) ? assocOfMember(*md, object) : flat(ctx_.getCanonicalTagType(md->getParent()))) {
          QualType r = md->getReturnType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
          const bool mapped = assocIsMap(*spec) && ctx_.hasSameUnqualifiedType(r, spec->getTemplateArgs()[1].getAsType());
          // a result that is discarded (`s.insert(x);`) is never read as
          // a position
          auto discarded = [&] {
            const Stmt* at = call;
            for (;;) {
              auto ps = ctx_.getParents(*at);
              if (ps.size() != 1) return false;
              const Stmt* q = ps[0].get<Stmt>();
              if (q == nullptr) return false;
              if (isa<ExprWithCleanups, CXXBindTemporaryExpr, MaterializeTemporaryExpr>(q)) {
                at = q;
                continue;
              }
              if (const auto* c = dyn_cast<CStyleCastExpr>(q); c != nullptr && c->getType()->isVoidType()) return true;
              return isa<CompoundStmt>(q);
            }
          };
          if (r->getAsCXXRecordDecl() != nullptr && !ctx_.hasSameUnqualifiedType(r, ctx_.getCanonicalTagType(spec)) && !mapped &&
              !discarded()) {
            why = recordName(*spec) + "::" + md->getNameAsString() + ", which gives an iterator or a container (not translated yet)";
            return;
          }
        }
      } else if (const FunctionDecl* fn = call->getDirectCallee(); fn != nullptr && pork::library::systemDeclaration(*fn)) {
        for (const Expr* a : call->arguments())
          if (flat(a->getType()) != nullptr) {
            why = "flat container passed to " + fn->getQualifiedNameAsString() + " (not translated yet)";
            return;
          }
      }
    }
    for (const Stmt* c : s->children()) scan(c);
  };
  scan(fd_.getBody());
  return why;
}

// SLV-187: std::initializer_list is translated only as a local variable
// (including a static scalar list, never a reference) made from braces, read through
// size, begin and end or as the range of a range-for. A copy would share
// the backing array in C++ but not in the translation, so it is not
// translated; nor is a list as a parameter or a field, or one of another
// element type.
std::optional<std::string> Translator::initListUse() {
  auto isList = [&](QualType t) {
    if (t.isNull()) return false;
    const auto* s = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
    return s != nullptr && s->getSpecializedTemplate()->getQualifiedNameAsString() == "std::initializer_list";
  };
  for (const ParmVarDecl* p : fd_.parameters())
    if (isList(p->getType()) &&
        (initListSpec(p->getType()) == nullptr ||
         (p->getType()->isReferenceType() && !p->getType().getNonReferenceType().isConstQualified())))
      return std::string("std::initializer_list parameter of this type (not translated yet)");
  if (isList(fd_.getReturnType())) return std::string("std::initializer_list result (not translated yet)");
  if (!fd_.hasBody()) return std::nullopt;
  std::optional<std::string> why;
  auto readAt = [&](const DeclRefExpr* dr) {
    const Stmt* at = dr;
    for (;;) {
      auto ps = ctx_.getParents(*at);
      if (ps.size() != 1) return false;
      if (const auto* v = ps[0].get<VarDecl>()) {
        // the range of a range-for (`auto&& __range = l;`)
        for (auto qs = ctx_.getParents(*v); !qs.empty();) {
          const auto* ds = qs[0].get<DeclStmt>();
          if (ds == nullptr) return false;
          auto rs = ctx_.getParents(*ds);
          if (rs.size() != 1) return false;
          const auto* rf = rs[0].get<CXXForRangeStmt>();
          return rf != nullptr && rf->getRangeStmt() == ds;
        }
        return false;
      }
      const Stmt* p = ps[0].get<Stmt>();
      if (p == nullptr) return false;
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(p); ic != nullptr && ic->getCastKind() == CK_NoOp) {
        at = p;
        continue;
      }
      if (isa<ParenExpr>(p)) {
        at = p;
        continue;
      }
      // a copy as the argument of a function of the program whose
      // parameter is a std::initializer_list: it shares the array, in C
      // as in C++
      if (const auto* ce = dyn_cast<CXXConstructExpr>(p);
          ce != nullptr && ce->getConstructor()->isCopyOrMoveConstructor() && ce->getNumArgs() == 1) {
        at = p;
        continue;
      }
      if (const auto* call = dyn_cast<CallExpr>(p); call != nullptr && !isa<CXXMemberCallExpr, CXXOperatorCallExpr>(call)) {
        const FunctionDecl* callee = call->getDirectCallee();
        // PORK_DEPENDS and PORK_DEPENDS_RESULT only name what an output
        // may depend on; the translation drops them (no run-time use).
        if (callee != nullptr && (hasAnnotation(*callee, Annotation::depends) ||
                                  hasAnnotation(*callee, Annotation::dependsResult)))
          return true;
        if (callee == nullptr || isTrustedCallee(*callee)) return false;
        for (unsigned i = 0; i < call->getNumArgs() && i < callee->getNumParams(); ++i)
          if (call->getArg(i) == at) {
            QualType pt = callee->getParamDecl(i)->getType();
            return !pt->isReferenceType() && initListSpec(pt) != nullptr;
          }
        return false;
      }
      if (const auto* me = dyn_cast<MemberExpr>(p)) {
        const auto* m = dyn_cast<CXXMethodDecl>(me->getMemberDecl());
        if (m == nullptr || m->getIdentifier() == nullptr) return false;
        const llvm::StringRef n = m->getName();
        return n == "size" || n == "begin" || n == "end";
      }
      return false;
    }
  };
  std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
    if (s == nullptr || why) return;
    if (const auto* ds = dyn_cast<DeclStmt>(s); ds && ds->isSingleDecl())
      if (const auto* v = dyn_cast<VarDecl>(ds->getSingleDecl()); v && localcheck::staticExtrema(*v)) return;
    if (const auto* ds = dyn_cast<DeclStmt>(s))
      for (const Decl* d : ds->decls())
        if (const auto* v = dyn_cast<VarDecl>(d); v != nullptr && isList(v->getType()) && !v->isImplicit()) {
          const Expr* init = v->getInit();
          if (initListSpec(v->getType()) == nullptr)
            why = "std::initializer_list of this element type (not translated yet)";
          else if ((!v->hasLocalStorage() && !staticListArray(*v)) || v->getType()->isReferenceType() || !init ||
                   !isa<CXXStdInitializerListExpr>(init->IgnoreImplicit()))
            why = "std::initializer_list other than a local made from a braced list (not translated yet)";
        }
    if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && isList(dr->getType()) && !readAt(dr)) {
      why = "std::initializer_list used other than through size, begin, end or a range-for (not translated yet)";
      return;
    }
    if (isa<LambdaExpr>(s))
      for (const Stmt* c : s->children())
        if (const auto* e = dyn_cast_or_null<Expr>(c); e != nullptr && isList(e->getType()))
          why = "std::initializer_list in a lambda (not translated yet)";
    for (const Stmt* c : s->children()) scan(c);
  };
  scan(fd_.getBody());
  return why;
}

}  // namespace pork::ctranslate
