// STN-128: only complete function definitions may disappear as a unit.
#pragma once
#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>
#include <clang/Lex/MacroInfo.h>
#include <clang/Lex/PPCallbacks.h>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace pork {
struct AnalysisBlock {
  std::string path, where;
  unsigned first, last;
  bool alternatives;
  bool whole = false;
  // Directives inside the block: only #define, #undef and nested
  // conditionals, checked in the build view by BlockMacros.
  bool directives = false;
  bool macrosEscape = false;  // a macro of the block is defined, undefined or used after it
  bool macrosChecked = false;  // BlockMacros has seen the whole build view
};

// The directives in a block, from its text: true when each one is #define,
// #undef or part of a nested conditional. Anything else (#include, #pragma,
// #line, ...) can change the code after the block.
inline bool onlyMacroDirectives(llvm::StringRef body) {
  static constexpr llvm::StringRef kAllowed[] = {"define", "undef", "if", "ifdef", "ifndef", "elif",
                                                 "elifdef", "elifndef", "else", "endif"};
  while (!body.empty()) {
    auto [line, rest] = body.split('\n');
    body = rest;
    llvm::StringRef t = line.ltrim(" \t");
    if (!t.consume_front("#")) continue;
    t = t.ltrim(" \t");
    llvm::StringRef word = t.take_while([](char c) { return std::isalpha(static_cast<unsigned char>(c)); });
    if (!llvm::is_contained(kAllowed, word)) return false;
  }
  return true;
}

// The build view of a unit (PORK_ANALYSIS not defined), where the blocks are
// present: a macro that a block defines or undefines stays so after the
// block, so the block leaves the analysed code unchanged only if no such
// macro is expanded or tested outside the block, and the block undefines no
// macro defined elsewhere.
class BlockMacros : public clang::PPCallbacks {
 public:
  BlockMacros(const clang::SourceManager& sm, std::vector<AnalysisBlock>& blocks) : sm_(sm), blocks_(blocks) {}
  void MacroDefined(const clang::Token& name, const clang::MacroDirective*) override {
    if (auto* b = blockAt(name.getLocation())) names_[name.getIdentifierInfo()->getName().str()].insert(b);
    else used(name, name.getLocation());
  }
  void MacroUndefined(const clang::Token& name, const clang::MacroDefinition& md, const clang::MacroDirective*) override {
    auto* b = blockAt(name.getLocation());
    if (b == nullptr) return used(name, name.getLocation());
    // Undefining a macro that was defined elsewhere changes the code after
    // the block.
    if (const clang::MacroInfo* mi = md.getMacroInfo(); mi != nullptr && blockAt(mi->getDefinitionLoc()) != b)
      b->macrosEscape = true;
    names_[name.getIdentifierInfo()->getName().str()].insert(b);
  }
  void MacroExpands(const clang::Token& name, const clang::MacroDefinition&, clang::SourceRange range,
                    const clang::MacroArgs*) override {
    used(name, range.getBegin());
  }
  void Defined(const clang::Token& name, const clang::MacroDefinition&, clang::SourceRange range) override {
    used(name, range.getBegin());
  }
  void Ifdef(clang::SourceLocation loc, const clang::Token& name, const clang::MacroDefinition&) override {
    used(name, loc);
  }
  void Ifndef(clang::SourceLocation loc, const clang::Token& name, const clang::MacroDefinition&) override {
    used(name, loc);
  }
  void Elifdef(clang::SourceLocation loc, const clang::Token& name, const clang::MacroDefinition&) override {
    used(name, loc);
  }
  void Elifndef(clang::SourceLocation loc, const clang::Token& name, const clang::MacroDefinition&) override {
    used(name, loc);
  }

 private:
  AnalysisBlock* blockAt(clang::SourceLocation loc) {
    if (loc.isInvalid()) return nullptr;
    loc = sm_.getExpansionLoc(loc);
    llvm::StringRef path = sm_.getFilename(loc);
    unsigned off = sm_.getFileOffset(loc);
    for (auto& b : blocks_)
      if (b.directives && b.path == path && b.first <= off && off < b.last) return &b;
    return nullptr;
  }
  // A name a block has defined or undefined, met after it outside the block.
  void used(const clang::Token& name, clang::SourceLocation at) {
    const clang::IdentifierInfo* id = name.getIdentifierInfo();
    if (id == nullptr) return;
    auto it = names_.find(id->getName().str());
    if (it == names_.end()) return;
    AnalysisBlock* here = blockAt(at);
    for (AnalysisBlock* b : it->second)
      if (b != here) b->macrosEscape = true;
  }
  const clang::SourceManager& sm_;
  std::vector<AnalysisBlock>& blocks_;
  std::map<std::string, std::set<AnalysisBlock*>> names_;
};

inline void checkWholeDefinitions(clang::ASTContext& ctx, std::vector<AnalysisBlock>& blocks) {
  using namespace clang;
  if (blocks.empty() || ctx.getDiagnostics().hasErrorOccurred()) return;
  auto& sm = ctx.getSourceManager();
  // Only accept file-scope definitions with their entire spelling in
  // the block. A statement, initializer, type or directive leaves tokens.
  for (auto& block : blocks) {
    if (block.whole || block.alternatives || block.macrosEscape) continue;
    if (block.directives && !block.macrosChecked) continue;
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
