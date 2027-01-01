// Input equalities and output observations for the two executions.
#include "Translator.hpp"
#include "TranslationHarness.hpp"
#include "TranslationSignature.hpp"
#include "LibraryOrigin.hpp"

using namespace clang;

namespace pork::ctranslate {

// --- Beroendeoraklet (--flow-oracle) -----------------------------------------
// Två körningar av samma funktion i ett program: körning b:s indata heter
// pork_b<i> (och pork_bself) i stället för pork_a<i> (self). Löven namnges
// som platserna i --flow (FlowBuild.cpp): parameternamn, "this",
// "f@Klass" för fält, "[*]" för element.
std::string Translator::forAll(const std::string& k, const std::string& limit, const std::string& cond) {
  return "({ _Bool pork_ok = 1; for (unsigned long " + k + " = 0; " + k + " < " + limit + "; ++" + k + ") if (!(" +
         cond + ")) pork_ok = 0; pork_ok; })";
}

// Lika värde i hela värdet. compare: bara det som finns (k < size).
std::optional<std::string> Translator::sameValue(QualType t, const std::string& a, const std::string& b, bool compare) {
  t = t.getCanonicalType().getUnqualifiedType();
  if (QualType c = adaptedContainer(t); !c.isNull()) return sameValue(c, a, b, compare);  // SLV-168
  if (const auto* at = ownedArray(t)) {
    std::string k = "pork_q" + std::to_string(++loops_);
    auto v = sameValue(at->getElementType(), a + ".v[" + k + "]", b + ".v[" + k + "]", compare);
    if (!v) return std::nullopt;
    return forAll(k, llvm::toString(at->getSize(), 10, false) + "ul", *v);
  }
  if (const auto* bt = t->getAs<BuiltinType>()) {
    // Indata (compare == false) hålls lika bit för bit: kod som läser bitarna
    // (memcpy, std::bit_cast, STN-39) skiljer +0.0 från -0.0 och NaN med
    // olika bitar, som `==` räknar som samma värde. Utdata jämförs som värden.
    if (bt->isFloatingPoint() && !compare) {
      out_.decls.emplace_back("proto:pork_memcmp", "int memcmp(const void *, const void *, unsigned long);\n");
      return "(memcmp(&(" + a + "), &(" + b + "), sizeof(" + a + ")) == 0)";
    }
    if (bt->isFloatingPoint()) return "(" + a + " == " + b + " || (" + a + " != " + a + " && " + b + " != " + b + "))";
    return "(" + a + " == " + b + ")";
  }
  if (t->isEnumeralType()) return "(" + a + " == " + b + ")";
  const auto* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return std::nullopt;
  if (const auto* spec = optionalSpec(rd)) {
    auto v = sameValue(optionalValue(*spec), a + ".v", b + ".v", compare);
    if (!v) return std::nullopt;
    return "(" + a + ".has == " + b + ".has && (!" + a + ".has || " + *v + "))";
  }
  if (const auto* spec = variantSpec(t)) {
    std::vector<QualType> alts = variantAlternatives(*spec);
    std::string out = "(" + a + ".index == " + b + ".index";
    for (std::size_t k = 0; k < alts.size(); ++k) {
      std::string u = ".u.a" + std::to_string(k);
      auto v = sameValue(alts[k], a + u, b + u, compare);
      if (!v) return std::nullopt;
      out += " && (" + a + ".index != " + std::to_string(k) + "ul || " + *v + ")";
    }
    return out + ")";
  }
  if (const auto* spec = sequenceSpec(rd)) {
    std::string k = "pork_q" + std::to_string(++loops_);
    auto v = sameValue(optionalValue(*spec), a + ".data[" + k + "]", b + ".data[" + k + "]", compare);
    if (!v) return std::nullopt;
    return "(" + a + ".size == " + b + ".size && " + forAll(k, compare ? a + ".size" : seqLimit(*spec), *v) + ")";
  }
  if (pork::library::systemDeclaration(*rd) || rd->isUnion()) return std::nullopt;  // SLV-254
  std::string out = "1";
  for (const FieldDecl* f : allFields(*rd->getDefinition())) {
    if (f->getType()->isReferenceType()) return std::nullopt;
    auto v = sameValue(f->getType(), a + "." + cField(*f), b + "." + cField(*f), compare);
    if (!v) return std::nullopt;
    out += " && " + *v;
  }
  return "(" + out + ")";
}

// Löven i ett värde: fält och element för sig, så att oraklet kan låta
// just den delen variera.
bool Translator::oracleLeaves(QualType t, const std::string& path, const std::string& a, const std::string& b, bool output,
                  std::vector<OracleLeaf>& out) {
  t = t.getCanonicalType().getUnqualifiedType();
  if (QualType c = adaptedContainer(t); !c.isNull()) return oracleLeaves(c, path, a, b, output, out);  // SLV-168
  // SLV-44: elementen i en ägd array heter `a[*]`, som i en sekvens (flödets namn).
  if (const ConstantArrayType* at = ownedArray(t)) {
    std::vector<OracleLeaf> inner;
    std::string k = "pork_q" + std::to_string(++loops_);
    if (!oracleLeaves(at->getElementType(), path + "[*]", a + ".v[" + k + "]", b + ".v[" + k + "]", output, inner))
      return false;
    std::string n = llvm::toString(at->getSize(), 10, false) + "ul";
    for (OracleLeaf& l : inner) out.push_back({l.path, forAll(k, n, l.assume), forAll(k, n, l.compare), output});
    return true;
  }
  const auto* rd = t->getAsCXXRecordDecl();
  if (rd != nullptr && rd->hasDefinition() && optionalSpec(rd) == nullptr && variantSpec(t) == nullptr) {
    if (const auto* spec = sequenceSpec(rd)) {
      out.push_back({path, "(" + a + ".size == " + b + ".size)", "(" + a + ".size == " + b + ".size)", output});
      std::vector<OracleLeaf> inner;
      std::string k = "pork_q" + std::to_string(++loops_);
      if (!oracleLeaves(optionalValue(*spec), path + "[*]", a + ".data[" + k + "]", b + ".data[" + k + "]", output,
                        inner))
        return false;
      for (OracleLeaf& l : inner)
        out.push_back({l.path, forAll(k, seqLimit(*spec), l.assume), forAll(k, a + ".size", l.compare), output});
      return true;
    }
    // SLV-254: a union is outside Gold and Diamond in this step.
    if (pork::library::systemDeclaration(*rd) || rd->isUnion()) return false;
    for (const FieldDecl* f : allFields(*rd->getDefinition())) {
      if (f->getType()->isReferenceType()) return false;
      std::string name = cField(*f);
      if (!oracleLeaves(f->getType(), path + "." + flowFieldId(*f),
                        a + "." + name, b + "." + name, output, out))
        return false;
    }
    return true;
  }
  auto assume = sameValue(t, a, b, false);
  auto compare = sameValue(t, a, b, true);
  if (!assume || !compare) return false;
  out.push_back({path, *assume, *compare, output});
  return true;
}

void Translator::buildOracle(const TranslationSignature& signature, const TranslationHarness& frame) {
  const auto& ret = frame.ret;
  const auto& harness = frame.setupA;
  if (harness.find("pork_r") != std::string::npos) {  // kontextobjekt (egna lokaler i harnessen)
    out_.oracleWhy = "context reference";
    return;
  }
  FlowOracleHarness h;
  if (const auto* md = signature.receiver) {
    if (isa<CXXConstructorDecl>(md)) {
      out_.oracleWhy = "constructor";
      return;
    }
    if (!oracleLeaves(signature.receiverType, "this", frame.inputs.front().a.object, frame.inputs.front().b.object,
                      signature.receiverWritable,
                      h.leaves)) {
      out_.oracleWhy = "type of *this";
      return;
    }
  }
  for (const auto& param : signature.parameters) {
    const auto* p = param.decl;
    const auto i = param.index;
    std::string path = p->getName().empty() ? "#param" + std::to_string(i) : p->getNameAsString();
    QualType t = param.source;
    // main has a single synthetic input for argc/argv, not two source objects.
    if (argvCopy_ && i != 0) {
      out_.oracleWhy = "type of '" + path + "'";
      return;
    }
    const auto& binding = frame.source(i);
    const auto& a = param.pointeePlace ? binding.a.object : binding.a.variable;
    const auto& b = param.pointeePlace ? binding.b.object : binding.b.variable;
    const auto* oracleSpan = silverSpanSpec(t.getNonReferenceType());
    if (oracleSpan != nullptr && writableSpan(*oracleSpan)) {  // an output the oracle does not compare yet
      out_.oracleWhy = "writable std::span '" + path + "'";
      return;
    }
    if (oracleSpan != nullptr || viewSpec(t) != nullptr) {
      std::string k = "pork_q" + std::to_string(++loops_);
      auto v = sameValue(oracleSpan != nullptr ? spanElement(*oracleSpan) : ctx_.CharTy, a + ".data[" + k + "]",
                         b + ".data[" + k + "]", false);
      if (!v) {
        out_.oracleWhy = "type of '" + path + "'";
        return;
      }
      std::string same = "(" + a + ".size == " + b + ".size && " + forAll(k, bound(), *v) + ")";
      h.leaves.push_back({path, same, same, false});
      continue;
    }
    if (!oracleLeaves(param.observed(), path, a, b, param.writable, h.leaves)) {
      out_.oracleWhy = "type of '" + path + "'";
      return;
    }
  }
  if (!signature.result->isVoidType()) {
    std::vector<OracleLeaf> r;
    // A returned reference is a pointer in C: the two calls return places in
    // two different objects, so the oracle compares what they hold.
    bool place = signature.result->isReferenceType();
    if (!oracleLeaves(signature.result.getNonReferenceType(), "return", place ? "(*pork_ra)" : "pork_ra",
                      place ? "(*pork_rb)" : "pork_rb", true, r)) {
      out_.oracleWhy = "return type";
      return;
    }
    h.leaves.insert(h.leaves.end(), r.begin(), r.end());
  }
  const auto& args = frame.argsA;
  const auto& argsB = frame.argsB;
  h.setup = harness + frame.setupB;
  std::string call = out_.name + "__entry(";
  if (ret == "void")
    h.run = "  " + call + args + ");\n  " + call + argsB + ");\n";
  else
    h.run = "  " + ret + " pork_ra = " + call + args + ");\n  " + ret + " pork_rb = " + call + argsB + ");\n";
  out_.oracle = std::move(h);
}

}  // namespace pork::ctranslate
