#include "CTranslate.hpp"
#include "CStdTypes.hpp"
#include "Translator.hpp"
#include "Memset.hpp"
#include "ArrayPositions.hpp"
#include "FieldId.hpp"
#include "Ports.hpp"

#include "Assert.hpp"
#include "Dispatch.hpp"
#include "HintAttributes.hpp"
#include "Move.hpp"
#include "OwningField.hpp"
#include "PlainAggregate.hpp"
#include "TemplateArgs.hpp"
#include "LocalCheck.hpp"
#include "Span.hpp"
#include "StdOutput.hpp"
#include "StringLiteralArg.hpp"
#include "VectorBool.hpp"

#include <cctype>
#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMap.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/StmtCXX.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <regex>
#include <set>

using namespace clang;
using llvm::dyn_cast;
using llvm::isa;

namespace pork {

using namespace ctranslate;

namespace ctranslate {

std::unexpected<std::string> fail(std::string why) { return std::unexpected(std::move(why)); }

std::string hash8(const std::string& s) {
  std::uint32_t h = 2166136261u;  // FNV-1a: samma namn i alla översättningsenheter
  for (unsigned char c : s) {
    h ^= c;
    h *= 16777619u;
  }
  char buf[9];
  std::snprintf(buf, sizeof buf, "%08x", h);
  return buf;
}

// "rugby::operator+" -> "rugby__operator_"
std::string ident(const std::string& s) {
  std::string out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (c == ':' && i + 1 < s.size() && s[i + 1] == ':') {
      out += "__";
      ++i;
    } else {
      out += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    }
  }
  return out;
}

std::string quoted(const std::string& s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out + "\"";
}

std::string linesAt(const std::string& text, const std::string& at) {
  if (at.empty()) return text;
  std::string out;
  bool marked = false;  // the line before is a marker
  for (std::size_t from = 0; from < text.size();) {
    std::size_t end = text.find('\n', from);
    const bool last = end == std::string::npos;
    std::string_view line(text.data() + from, (last ? text.size() : end) - from);
    if (!line.empty() && !line.starts_with("#") && !marked) out += at;
    out.append(line);
    if (!last) out += '\n';
    marked = line.starts_with("#line ");
    from = last ? text.size() : end + 1;
  }
  return out;
}

// PORK_INVARIANT för en typ (värde eller referens), om den har en.
const CXXMethodDecl* invariantOf(QualType t) {
  const auto* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr || rd->getDefinition() == nullptr) return nullptr;
  for (const CXXMethodDecl* m : rd->getDefinition()->methods())
    if (hasAnnotation(*m, Annotation::invariant)) return m;
  return nullptr;
}

// Invarianten och allt den anropar, transitivt (kanoniska deklarationer).
// De får inte själva invarianten som villkor: det blir rekursion.
bool invariantHelper(const CXXMethodDecl& inv, const FunctionDecl& fd) {
  struct Calls : DynamicRecursiveASTVisitor {
    std::vector<const FunctionDecl*> found;
    bool VisitCallExpr(CallExpr* c) override {
      if (const FunctionDecl* f = c->getDirectCallee()) found.push_back(f);
      return true;
    }
  };
  std::set<const FunctionDecl*> seen;
  std::vector<const FunctionDecl*> todo{&inv};
  while (!todo.empty()) {
    const FunctionDecl* f = todo.back();
    todo.pop_back();
    if (!seen.insert(f->getCanonicalDecl()).second) continue;
    const FunctionDecl* def = nullptr;
    if (!f->hasBody(def)) continue;
    Calls calls;
    calls.TraverseStmt(const_cast<Stmt*>(def->getBody()));
    todo.insert(todo.end(), calls.found.begin(), calls.found.end());
  }
  return seen.contains(fd.getCanonicalDecl());
}

// Gränssnittskontraktet för en virtuell metod: samma C-namn i alla TU:er
// (anroparen, kontraktsfilen, implementationernas Liskov-bevis).
std::string interfaceContractName(const CXXMethodDecl& md) {
  return "pork_ic_" + ident(displayName(md)) + "_" + hash8(usrOf(md));
}

std::string cFunctionName(const FunctionDecl& fd) {
  return "f_" + ident(displayName(fd)) + "_" + hash8(usrOf(fd));
}

const FieldDecl* asField(const ValueDecl* d) { return dyn_cast<FieldDecl>(d); }

bool isMemberwiseAssign(const CXXOperatorCallExpr& oc) {
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc.getDirectCallee());
  return md != nullptr && (md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator()) &&
         (md->isTrivial() || !md->isUserProvided());
}

}  // namespace ctranslate

#undef TRY

std::expected<CFunction, std::string> translateToC(const FunctionDecl& fd, const TranslateOptions& options,
                                                   const std::set<unsigned>& nonNullParams) {
  Translator translator(fd, options, nonNullParams);
  auto result = translator.run();
  // Until call continuations and evidence are available, keep the root
  // proof internal. Neither the ordinary definition nor a contract may
  // be used to discharge an exceptional dependency.
  if (translator.declaresExit()) return fail("declared exceptional exits (PORK_THROWS_IF)");
  return result;
}

}  // namespace pork
