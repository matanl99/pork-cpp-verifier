#include "NativeInteger.hpp"
#include "TargetModel.hpp"

#include <clang/AST/DeclCXX.h>
#include <clang/AST/Expr.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>
#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/SHA256.h>

namespace pork {
namespace {
using namespace clang;

// Keep each operand in a distinct int temporary. Even discarded intermediate
// results have an obligation. Two int32 operands cannot overflow int64 when
// added, subtracted or multiplied.
struct Expression {
  struct Step {
    std::string value;
    std::string check;
  };
  const FunctionDecl& fd;
  std::vector<Step> steps{};
  unsigned nodes = 0;

  bool integer(QualType t) const {
    return !t.isVolatileQualified() && fd.getASTContext().hasSameUnqualifiedType(t, fd.getASTContext().IntTy);
  }

  std::expected<std::string, std::string> lower(const Expr* e) {
    if (++nodes > 256) return std::unexpected("expression_limit");
    if (e->getBeginLoc().isMacroID() || e->getEndLoc().isMacroID()) return std::unexpected("macro");
    if (!integer(e->getType())) return std::unexpected("operand_type");
    if (const auto* p = dyn_cast<ParenExpr>(e)) return lower(p->getSubExpr());
    if (const auto* c = dyn_cast<ImplicitCastExpr>(e)) {
      if (c->getCastKind() != CK_LValueToRValue && c->getCastKind() != CK_NoOp)
        return std::unexpected("conversion");
      return lower(c->getSubExpr());
    }
    if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
      for (unsigned i = 0; i < fd.getNumParams(); ++i)
        if (d->getDecl() == fd.getParamDecl(i)) return "a" + std::to_string(i);
      return std::unexpected("external_reference");
    }
    if (const auto* n = dyn_cast<IntegerLiteral>(e)) {
      if (n->getValue().getActiveBits() > 31) return std::unexpected("literal_range");
      return std::to_string(n->getValue().getZExtValue());
    }
    if (const auto* u = dyn_cast<UnaryOperator>(e); u && u->getOpcode() == UO_Minus) {
      auto arg = lower(u->getSubExpr());
      if (!arg) return arg;
      steps.push_back({"-" + *arg, *arg + " != -2147483648LL"});
      return "t" + std::to_string(steps.size());
    }
    const auto* b = dyn_cast<BinaryOperator>(e);
    if (!b) return std::unexpected("expression");
    auto left = lower(b->getLHS());
    if (!left) return left;
    auto right = lower(b->getRHS());
    if (!right) return right;
    auto op = " " + b->getOpcodeStr().str() + " ";
    std::string check;
    switch (b->getOpcode()) {
      case BO_Add: case BO_Sub: case BO_Mul: {
        auto wide = "(static_cast<long long>(" + *left + ")" + op + *right + ")";
        check = wide + " >= -2147483648LL && " + wide + " <= 2147483647LL";
        break;
      }
      case BO_Div: case BO_Rem:
        check = *right + " != 0 && !(" + *left + " == -2147483648LL && " + *right + " == -1)";
        break;
      case BO_And: case BO_Or: case BO_Xor: break;
      default: return std::unexpected("operator");
    }
    steps.push_back({*left + op + *right, std::move(check)});
    return "t" + std::to_string(steps.size());
  }

  NativeQuery query(const std::string& value, const std::string& id, bool reach) const {
    NativeQuery q;
    unsigned line = 0;
    auto put = [&](const std::string& s) { q.program += s + "\n"; ++line; };
    auto assertion = [&](const std::string& condition) {
      auto label = (reach ? "pork_native_return_" : "pork_native_safety_") + id + "_" +
                   std::to_string(q.markers.size() + 1);
      q.markers.push_back({label, line + 1, condition});
      put("  __ESBMC_assert(" + condition + ", \"" + label + "\");");
    };
    put("static_assert(__CHAR_BIT__ == 8 && sizeof(int) == 4 && sizeof(long long) == 8);");
    put("extern \"C\" void __ESBMC_assert(bool, const char*);");
    for (unsigned i = 0; i < fd.getNumParams(); ++i)
      put("extern \"C\" int nondet_pork_int_" + std::to_string(i) + "();");
    put("extern \"C\" int pork_cpp_probe() {");
    for (unsigned i = 0; i < fd.getNumParams(); ++i)
      put("  int a" + std::to_string(i) + " = nondet_pork_int_" + std::to_string(i) + "();");
    unsigned i = 0;
    for (const auto& step : steps) {
      if (!reach && !step.check.empty()) assertion(step.check);
      put("  int t" + std::to_string(++i) + " = " + step.value + ";");
    }
    put("  volatile int answer = " + value + ";");
    assertion(reach ? "false" : "static_cast<long long>(answer) >= -2147483648LL");
    put("  return 0;");
    put("}");
    return q;
  }
};
}  // namespace

NativeDecision nativeInteger(const clang::FunctionDecl& fd, const std::set<unsigned>& macroOffsets) {
  const auto& ctx = fd.getASTContext();
  const auto& lang = ctx.getLangOpts();
  const auto& target = ctx.getTargetInfo().getTriple();
  if (!lang.CPlusPlus23 || lang.CPlusPlus26 || lang.getSignedOverflowBehavior() != LangOptions::SOB_Undefined)
    return std::unexpected("language_mode");
  if (const char* flag = unsupportedProofLayout(lang)) return std::unexpected(flag);
  if (!supportedProofTarget(ctx) || target.getArch() != llvm::Triple::x86_64 || !target.isOSLinux())
    return std::unexpected("target");
  if (!fd.getIdentifier() || fd.isMain() || fd.isVariadic() || isa<CXXMethodDecl>(fd) ||
      fd.isConsteval() || fd.getTemplatedKind() != FunctionDecl::TK_NonTemplate || fd.isExternC() ||
      !fd.getDeclContext()->isFileContext()) return std::unexpected("function_kind");
  if (fd.getNumParams() < 1 || fd.getNumParams() > 8) return std::unexpected("arity");
  const auto& sm = ctx.getSourceManager();
  for (const auto* decl : fd.redecls()) {
    if (decl->hasAttrs() || decl->getTrailingRequiresClause()) return std::unexpected("declaration");
    if (!decl->getBeginLoc().isFileID() || !decl->getEndLoc().isFileID() ||
        !sm.isWrittenInMainFile(decl->getBeginLoc()) || !sm.isWrittenInMainFile(decl->getEndLoc()))
      return std::unexpected("source_location");
    const auto first = sm.getFileOffset(decl->getBeginLoc());
    const auto last = sm.getFileOffset(decl->getEndLoc());
    // Look at spelling before preprocessing. This also sees inactive code,
    // empty includes, #embed and digraphs, without mistaking comments for
    // directives. A hash token has no other use in the accepted grammar.
    auto file = sm.getMainFileID();
    bool invalid = false;
    auto data = sm.getBufferData(file, &invalid);
    if (invalid || first > last || last >= data.size()) return std::unexpected("source_location");
    Lexer lexer(sm.getLocForStartOfFile(file), lang, data.begin(), data.begin() + first, data.end());
    Token token;
    do {
      lexer.LexFromRawLexer(token);
      if (token.is(tok::eof)) return std::unexpected("source_location");
      if (token.isOneOf(tok::hash, tok::hashhash) ||
          (token.is(tok::raw_identifier) && Lexer::getSpelling(token, sm, lang) == "_Pragma"))
        return std::unexpected("source_directive");
    } while (sm.getFileOffset(token.getLocation()) < last);
    auto it = macroOffsets.lower_bound(first);
    if (it != macroOffsets.end() && *it <= last) return std::unexpected("macro");
    if (!isa<BuiltinType>(decl->getReturnType().getTypePtr())) return std::unexpected("result_spelling");
    for (auto* p : decl->parameters()) {
      if (!isa<BuiltinType>(p->getOriginalType().getTypePtr())) return std::unexpected("parameter_spelling");
      if (p->hasAttrs() || p->hasDefaultArg()) return std::unexpected("parameter_declaration");
    }
  }
  Expression expr{fd};
  if (!expr.integer(fd.getReturnType())) return std::unexpected("result_type");
  for (auto* p : fd.parameters())
    if (!expr.integer(p->getType())) return std::unexpected("parameter_type");
  auto* body = dyn_cast_or_null<CompoundStmt>(fd.getBody());
  if (!body || body->size() != 1) return std::unexpected("body");
  auto* ret = dyn_cast<ReturnStmt>(*body->body_begin());
  if (!ret || !ret->getRetValue()) return std::unexpected("return");
  auto value = expr.lower(ret->getRetValue());
  if (!value) return std::unexpected(value.error());
  llvm::SHA256 hash;
  const std::string domain = "native-int32-v1";
  hash.update(domain + "/c++23/");
  hash.update(target.str());
  hash.update(expr.query(*value, "", false).program);
  auto id = llvm::toHex(hash.final(), true);
  return NativeIntegerPlan{id, domain, "1", target.str(), {"c++23", "signed overflow undefined"}, fd.getNumParams(),
                           expr.query(*value, id, false), expr.query(*value, id, true)};
}
}  // namespace pork
