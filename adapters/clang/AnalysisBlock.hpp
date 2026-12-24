// STN-128: only complete function definitions may disappear as a unit.
#pragma once
#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>
#include <map>

namespace pork {
struct AnalysisBlock {
  std::string path, where;
  unsigned first, last;
  bool alternatives;
  bool whole = false;
};

inline void checkWholeDefinitions(clang::ASTContext& ctx, std::vector<AnalysisBlock>& blocks) {
  using namespace clang;
  if (blocks.empty() || ctx.getDiagnostics().hasErrorOccurred()) return;
  auto& sm = ctx.getSourceManager();
  // Only accept file-scope definitions with their entire spelling in
  // the block. A statement, initializer, type or directive leaves tokens.
  for (auto& block : blocks) {
    if (block.whole || block.alternatives) continue;
    std::map<unsigned, unsigned> spans;
    SourceLocation start;
    for (const auto* d : ctx.getTranslationUnitDecl()->decls()) {
      const auto* fd = dyn_cast<FunctionDecl>(d);
      if (const auto* t = dyn_cast<FunctionTemplateDecl>(d)) fd = t->getTemplatedDecl();
      const auto* inst = dyn_cast<ClassTemplateSpecializationDecl>(d);
      if (!(fd && fd->doesThisDeclarationHaveABody()) &&
          !(inst && inst->getSpecializationKind() == TSK_ExplicitInstantiationDefinition)) continue;
      auto b = d->getBeginLoc(), e = d->getEndLoc();
      if (b.isInvalid() || e.isInvalid() || b.isMacroID() || e.isMacroID() ||
          !sm.isWrittenInSameFile(b, e) || sm.getFilename(b) != block.path) continue;
      unsigned first = sm.getFileOffset(b);
      unsigned last = sm.getFileOffset(e) + Lexer::MeasureTokenLength(e, sm, ctx.getLangOpts());
      if (first < block.first || last > block.last || last <= first) continue;
      start = sm.getLocForStartOfFile(sm.getFileID(b));
      spans[first] = last;
    }
    if (spans.empty()) continue;
    unsigned pos = block.first;
    while (pos < block.last) {
      Token tok;
      if (Lexer::getRawToken(start.getLocWithOffset(pos), tok, sm, ctx.getLangOpts(), true)) break;
      unsigned off = sm.getFileOffset(tok.getLocation());
      if (off >= block.last) { pos = block.last; break; }
      if (auto it = spans.find(off); it != spans.end()) pos = it->second;
      else if (tok.isOneOf(tok::comment, tok::semi) && tok.getLength()) pos = off + tok.getLength();
      else break;
    }
    block.whole = pos == block.last;
  }
}
}  // namespace pork
