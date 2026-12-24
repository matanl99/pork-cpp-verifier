// Diamond eligibility, executable body, domain and observable values.
#include "Translator.hpp"
#include "TranslationHarness.hpp"
#include "TranslationSignature.hpp"
#include "FloatingMode.hpp"

using namespace clang;

namespace pork::ctranslate {

void Translator::buildComparison(const TranslationSignature& signature, const TranslationHarness& frame,
                                 const std::vector<Cond>& pre, const std::string& proofConditionText) {
  auto& pair = out_.comparison;
  const auto& params = frame.params;
  pair.signature = fd_.getType().getCanonicalType().getAsString();
  pair.result = frame.ret;
  pair.arguments = frame.argsA;
  pair.copiedArguments = frame.argsB;
  auto plain = [&](this auto&& self, QualType t, bool receiver = false, unsigned nested = 0) -> bool {
    if (t.isVolatileQualified()) return false;
    if (t->isIntegerType() || binaryFloat(t)) return true;
    const auto* rd = t->getAsCXXRecordDecl();
    if (!rd || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (rd->isUnion() || rd->getNumBases() || rd->field_empty()) return false;
    // DIA-4: the receiver is already alive. The oracle copies its fields,
    // without constructing it or assuming the constructor's initial values.
    if (!(rd->isAggregate() && rd->isTrivial()) &&
        !(receiver && rd->isStandardLayout() && rd->isTriviallyCopyable())) return false;
    for (const auto* field : rd->fields()) {
      QualType ft = field->getType();
      if (field->isBitField() || field->isMutable() || ft.isVolatileQualified() || ft.isConstQualified()) return false;
      // Only a by-value input may contain nested records. oracleLeaves
      // already equates every scalar leaf of the two independent inputs.
      if (!ft->isIntegerType() &&
          (!nested || !ft->isRecordType() || !self(ft, false, nested - 1))) return false;
    }
    return true;
  };
  if ((!out_.oracle && pair.buffer == Comparison::Buffer::none) || fd_.isVariadic() ||
      !(signature.result->isVoidType() || plain(signature.result)))
    pair.unsupported = "unsupported replacement signature";
  unsigned places = 0;
  if (auto* md = signature.receiver) {
    if (md->isVirtual() || !plain(signature.receiverType, /*receiver=*/true) || isa<CXXConstructorDecl, CXXDestructorDecl>(md))
      pair.unsupported = "unsupported receiver";
    ++places;
  }
  for (const auto& param : signature.parameters) {
    if (pair.buffer == Comparison::Buffer::none) {
      auto t = param.source;
      if (param.pointeePlace)
        pair.nonNullPlaces += (pair.nonNullPlaces.empty() ? "" : ",") + std::to_string(param.index);
      else if (!plain(param.observed(), false, t->isReferenceType() ? 0 : 3) || t->isRValueReferenceType())
        pair.unsupported = "unsupported replacement parameter";
    }
    if (param.countsForAlias(pair.buffer != Comparison::Buffer::none)) ++places;
  }
  if (FloatingUse{}.function(fd_)) {
    // Limit representation proofs to literal and transport operations.
    // Arithmetic could select an unspecified NaN payload.
    auto exact = [&](this auto&& self, const Stmt* s) -> bool {
      if (!s) return true;
      if (auto* e = dyn_cast<Expr>(s); e && e->getType()->isRealFloatingType()) {
        if (!binaryFloat(e->getType())) return false;
        if (auto* cast = dyn_cast<CastExpr>(e)) {
          if (cast->getCastKind() != CK_LValueToRValue && cast->getCastKind() != CK_NoOp) return false;
        } else if (auto* op = dyn_cast<UnaryOperator>(e)) {
          if (op->getOpcode() != UO_Minus && op->getOpcode() != UO_Plus) return false;
        } else if (!isa<DeclRefExpr, FloatingLiteral, ParenExpr>(e)) return false;
      }
      for (auto* child : s->children()) if (!self(child)) return false;
      return true;
    };
    if (unsupportedFloatingMode(fd_) || ctx_.getTargetInfo().getTriple().getArch() != llvm::Triple::x86_64 ||
        !exact(fd_.getBody())) pair.unsupported = "unsupported floating representation or operation";
  }
  if (places > 1) pair.unsupported = "possible aliasing between input objects";
  // Substitute only complete blocks emitted by orUnrolled. Recheck the
  // entire executable definition, including code outside the loop.
  if (out_.unrolled && !out_.searchLoops && out_.unrolledAssumptions.empty() && !spanLoops_.empty()) {
    auto body = out_.definition;
    for (const auto& [block, plain] : spanLoops_) {
      auto pos = body.find(block);
      if (pos == std::string::npos) {
        body.clear();
        break;
      }
      body.replace(pos, block.size(), plain);
    }
    if (!body.contains("PORK_UNROLL")) pair.executable = std::move(body);
  }
  const auto& executable = pair.executable.empty() ? out_.definition : pair.executable;
  if (executable.contains("__CPROVER_assume(") || executable.contains("PORK_ASSUMED(") ||
      (out_.unrolled && pair.executable.empty()) || out_.searchLoops)
    pair.unsupported = "normal return requires an assumption-free body";
  if (pair.buffer == Comparison::Buffer::none && signature.singleIntegerResultInput) {
    QualType t = fd_.getParamDecl(0)->getType();
    if (silverSpanSpec(t) || stdArraySpec(t))
      pair.unsupported = "expected one read-only integer buffer: const std::array<T, N>& or std::span<const T, N> by value";
  }
  if (pair.unsupported.empty()) {
    pair.alternative = !signature.result->isVoidType();
    pair.predicate = "_Bool " + out_.name + "__domain(" + params + ") {\n";
    if (pair.buffer == Comparison::Buffer::span) {
      // Prove representability before evaluating the span's preconditions.
      const auto name = varName(*fd_.getParamDecl(0), 0);
      pair.predicate += "if (" + name + ".size && !" + name + ".data) return 0;\n"
                        "if (" + name + ".size > PORK_BOUND) { "
                        "__CPROVER_assert(0, \"Diamond buffer exceeds model capacity\"); return 0; }\n";
    }
    for (const auto& c : pre) pair.predicate += c.line + "if (!(" + c.text + ")) return 0;\n";
    pair.predicate += "return 1;\n}\n";
    if (!proofConditionText.empty())
      pair.predicate += "_Bool " + out_.name + "__scope(" + params + ") { return " + proofConditionText + "; }\n";
    if (pair.buffer == Comparison::Buffer::none) pair.inputs = out_.oracle->setup;
    if (pair.buffer == Comparison::Buffer::pointer) {
      const auto& base = frame.source(0).b.variable;
      const auto& size = frame.source(1).b.variable;
      pair.inputs = frame.setupB +
          "__CPROVER_input(\"input size\", " + size + ");\n"
          "__CPROVER_input(\"input null\", (int)(" + base + " == 0));\n"
          "if (" + base + ") __CPROVER_input(\"input first\", +*" + base + ");\n";
    }
    auto trace = [&](QualType t, std::string label, std::string a, std::string b, bool input, bool output) {
      auto emit = [&](const std::string& field) {
        auto record = [&](const std::string& role, const std::string& expr) {
          return "__CPROVER_input(" + quoted(role + label + field) + ", " + expr + field + ");\n";
        };
        if (input) pair.inputs += record("input", a);
        if (output) pair.copies += record("implementation", a) + record("reference", b);
      };
      auto fields = [&](this auto&& self, QualType type, const std::string& path) -> void {
        if (const auto* rd = type->getAsCXXRecordDecl()) {
          for (const auto* f : rd->getDefinition()->fields())
            self(f->getType(), path + "." + f->getNameAsString());
        } else emit(path);
      };
      fields(t, "");
    };
    if (signature.receiver)
      trace(signature.receiverType, " this", frame.inputs.front().a.object, frame.inputs.front().b.object,
            true, signature.receiverWritable);
    if (pair.buffer == Comparison::Buffer::none) {
      for (const auto& param : signature.parameters) {
        const auto k = std::to_string(param.index);
        const auto& binding = frame.source(param.index);
        trace(param.observed(), " " + k, binding.a.object, binding.b.object, true, param.writable);
      }
    }
    if (!signature.result->isVoidType()) trace(signature.result, "", "pork_ra", "pork_rb", false, true);
    if (pair.buffer != Comparison::Buffer::none) {
      pair.observations = " && (pork_ra == pork_rb)";
    } else {
      for (const auto& leaf : out_.oracle->leaves) {
        if (leaf.path != "return" && !leaf.path.starts_with("return."))
          pair.inputs += "__CPROVER_assume(" + leaf.assume + ");\n";
        if (leaf.output) {
          pair.alternative = true;
          pair.observations += " && " + leaf.assume;
        }
      }
    }
  }
}

}  // namespace pork::ctranslate
