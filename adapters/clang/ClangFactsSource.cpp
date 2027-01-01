#include "DeclaredEffect.hpp"
#include "DiamondBuffer.hpp"
#include "PorkHeader.hpp"
#include "Alignment.hpp"
#include "StrictConversions.hpp"
#include "ReservedNames.hpp"
#include "FloatingMode.hpp"
#include "TargetModel.hpp"
#include "Receipt.hpp"
#include "ReceiptTypes.hpp"
#include "ArrayOwnerCache.hpp"
#include "QueuePorts.hpp"
#include "LocalOwner.hpp"
#include "Allocation.hpp"
#include "CaughtThrows.hpp"
#include "StdFunction.hpp"
#include "ClangFactsSource.hpp"
#include <llvm/Support/SHA256.h>
#include <llvm/ADT/StringExtras.h>
#include "FunctionPointer.hpp"
#include "Lookup.hpp"
#include "CompositionRoot.hpp"
#include "Crtp.hpp"

#include "Assert.hpp"
#include "ProofCondition.hpp"
#include "CTranslate.hpp"
#include "Dispatch.hpp"
#include "FlowBuild.hpp"
#include "TemplateArgs.hpp"
#include "LocalCheck.hpp"
#include "NoReturn.hpp"
#include "MacroForms.hpp"
#include "IncludeGroup.hpp"
#include "StdintGroup.hpp"
#include "WindowsCondition.hpp"
#include "ViewType.hpp"
#include "LibraryOrigin.hpp"
#include "StackGraph.hpp"

#include <clang/AST/DeclFriend.h>
#include <clang/AST/ASTConsumer.h>
#include <clang/AST/ODRHash.h>
#include <clang/AST/Mangle.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/Driver/CreateInvocationFromArgs.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Frontend/FrontendAction.h>
#include <clang/Frontend/TextDiagnosticPrinter.h>
#include <clang/Lex/Lexer.h>
#include <clang/Lex/MacroInfo.h>
#include <clang/Lex/PPCallbacks.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Lex/PreprocessorOptions.h>
#include <clang/Lex/HeaderSearchOptions.h>
#include <clang/Sema/Sema.h>
#include <clang/Sema/SemaConsumer.h>
#include <clang/Tooling/ArgumentsAdjusters.h>
#include <clang/Tooling/Tooling.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/VirtualFileSystem.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <set>
#include <thread>

using namespace clang;
using namespace clang::tooling;

namespace pork {
bool cStorage(const FunctionDecl&, std::vector<const FunctionDecl*>&, std::string&);
bool cStorageForm(std::string_view reason);
bool closedRegion(const FunctionDecl&, std::vector<const FunctionDecl*>&);
namespace {

// SHD-15: the linker names of the functions fd's body (and a constructor's
// initializers) calls, as the analysis sees them: named calls, constructors, destructors of locals and
// temporaries, new and delete, and the global variables it names (a stream
// such as std::cout, which the library defines). The body of an always-inline callee is
// followed too: the always-inliner copies it, and what it calls, into fd.
std::set<std::string> calledSymbols(ASTContext& ctx, const FunctionDecl& fd) {
  struct Calls : DynamicRecursiveASTVisitor {
    ASTNameGenerator names;
    std::set<std::string> out;
    std::set<const FunctionDecl*> followed;
    explicit Calls(ASTContext& c) : names(c) { ShouldVisitImplicitCode = true; }
    void add(const FunctionDecl* f) {
      if (f == nullptr) return;
      if (isa<CXXConstructorDecl, CXXDestructorDecl>(f))
        for (const auto& n : names.getAllManglings(f)) out.insert(n);
      else
        out.insert(names.getName(f));
      const FunctionDecl* def = nullptr;
      if (f->hasAttr<AlwaysInlineAttr>() && f->hasBody(def) && followed.insert(def).second)
        TraverseStmt(def->getBody());
    }
    void destructorOf(QualType t) {
      if (const auto* rd = t->getBaseElementTypeUnsafe()->getAsCXXRecordDecl();
          rd != nullptr && rd->hasDefinition() && !rd->hasTrivialDestructor())
        add(rd->getDestructor());
    }
    bool VisitDeclRefExpr(DeclRefExpr* e) override {
      add(dyn_cast<FunctionDecl>(e->getDecl()));
      if (const auto* v = dyn_cast<VarDecl>(e->getDecl()); v != nullptr && v->hasGlobalStorage() && v->hasLinkage())
        out.insert(names.getName(v));
      return true;
    }
    bool VisitMemberExpr(MemberExpr* e) override {
      add(dyn_cast<FunctionDecl>(e->getMemberDecl()));
      return true;
    }
    bool VisitCXXConstructExpr(CXXConstructExpr* e) override {
      add(e->getConstructor());
      return true;
    }
    bool VisitCXXNewExpr(CXXNewExpr* e) override {
      add(e->getOperatorNew());
      add(e->getOperatorDelete());
      return true;
    }
    bool VisitCXXDeleteExpr(CXXDeleteExpr* e) override {
      add(e->getOperatorDelete());
      destructorOf(e->getDestroyedType());
      return true;
    }
    bool VisitCXXBindTemporaryExpr(CXXBindTemporaryExpr* e) override {
      add(e->getTemporary()->getDestructor());
      return true;
    }
    bool VisitVarDecl(VarDecl* v) override {
      if (v->hasLocalStorage()) destructorOf(v->getType());
      return true;
    }
  } calls(ctx);
  if (fd.hasBody()) calls.TraverseStmt(fd.getBody());
  // A constructor's member and base initializers are its code too, outside
  // the body; Stone checks them as it checks the body.
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd); ctor != nullptr && ctor->hasBody())
    for (const CXXCtorInitializer* init : ctor->inits())
      if (init->getInit() != nullptr) calls.TraverseStmt(init->getInit());
  return calls.out;
}

// STN-62: rounds of loan summaries over units (collect()): a chain of calls
// through this many units gets the summaries of all of them.
constexpr int kLoanRounds = 3;

// Visningslägets fil absolut mot kommandots katalog (ClangTool sätter
// filsystemets arbetskatalog till den), på samma form som --only i main.cpp.
std::string scopePath(const SourceManager& sm, const char* presumed) {
  llvm::SmallString<256> abs(presumed);
  sm.getFileManager().makeAbsolutePath(abs);
  llvm::sys::path::remove_dots(abs, /*remove_dot_dot=*/true);
  return std::string(abs);
}

// STN-131: kod som väljs med kompilatorns egna makron. pork förbehandlar som
// clang (`__clang__`, `__GNUC__` == 4), också med kommandon från ett bygge med en
// annan kompilator, så en sådan grupp (#if ... #endif) kan vara en annan i bygget
// än i analysen. Grupperna i projektfiler, och makron som definieras i dem.
struct CompilerCode {
  struct Group {
    FileID file;
    unsigned begin = 0, end = 0;
    std::string where;  // fil:rad för #if
    std::string macro;  // makrot som villkoret nämner
    bool sameReturns = false;
  };
  std::vector<Group> groups;
  // STN-228: <pork/annotations.hpp> is on the unit's search path, as it is
  // for a Shield library; a header may test for it with __has_include.
  bool porkInclude = false;
  struct Use {
    SourceLocation at;  // expansionsplatsen
    std::string where, macro, name;
    bool directive = false;  // in a preprocessor directive (`#if __GNUC__`)
  };
  std::vector<Use> uses;  // makron definierade i en grupp, där de används
  // STN-182: every definition of a macro in a group, the branches not taken
  // included (nullopt: one that could not be read). A fallback under
  // `#ifndef NAME` is in a group too (CF3).
  std::map<std::string, std::vector<std::optional<macro_forms::Definition>>> definitions;

  // CF4 (granskning 2026-12-04): också en plats i en fil som inkluderas
  // inne i en grupp (uppåt genom inkluderingskedjan).
  const Group* groupAt(const SourceManager& sm, SourceLocation loc) const {
    if (loc.isInvalid()) return nullptr;
    loc = sm.getExpansionLoc(loc);
    while (loc.isValid()) {
      FileID f = sm.getFileID(loc);
      unsigned off = sm.getFileOffset(loc);
      for (const Group& g : groups)
        if (g.file == f && g.begin <= off && off <= g.end) return &g;
      loc = sm.getIncludeLoc(f);
    }
    return nullptr;
  }
};

class CompilerMacros : public PPCallbacks {
 public:
  CompilerMacros(const SourceManager& sm, Preprocessor& pp, CompilerCode& out)
      : sm_(sm), pp_(pp), out_(out) {}
  void If(SourceLocation loc, SourceRange, ConditionValueKind) override { open(loc, inText(loc)); }
  void Ifdef(SourceLocation loc, const Token& name, const MacroDefinition&) override { open(loc, named(name)); }
  void Ifndef(SourceLocation loc, const Token& name, const MacroDefinition&) override { open(loc, named(name)); }
  void Elif(SourceLocation loc, SourceRange, ConditionValueKind, SourceLocation) override { mark(inText(loc)); }
  void Elifdef(SourceLocation, const Token& name, const MacroDefinition&) override { mark(named(name)); }
  void Elifndef(SourceLocation, const Token& name, const MacroDefinition&) override { mark(named(name)); }
  void Elifdef(SourceLocation, SourceRange, SourceLocation) override {}
  void Elifndef(SourceLocation, SourceRange, SourceLocation) override {}
  void Endif(SourceLocation loc, SourceLocation) override {
    if (open_.empty()) return;
    Open o = open_.back();
    // clang anropar Endif före SourceRangeSkipped för blocket det avslutar.
    justClosed_ = !o.macro.empty() && project(o.at);
    open_.pop_back();
    if (o.macro.empty() || !project(o.at)) return;
    SourceLocation b = sm_.getExpansionLoc(o.at), e = sm_.getExpansionLoc(loc);
    if (sm_.getFileID(b) != sm_.getFileID(e)) return;
    PresumedLoc p = sm_.getPresumedLoc(b);
    std::string where = std::string(p.getFilename()) + ":" + std::to_string(p.getLine());
    // STN-131: an outermost group that only provides the fixed-width integer
    // types (StdintGroup.hpp) is no code chosen by the compiler: forget what
    // it defined and named.
    if (innerCompilerGroup() == nullptr && fixedWidthGroup(b, e)) {
      std::erase_if(defined_, [&](const auto& kv) { return kv.second.where == where; });
      for (std::size_t k = o.configMark; k < configLog_.size(); ++k) config_.erase(configLog_[k]);
      configLog_.resize(o.configMark);
      return;
    }
    // STN-131: an outermost group whose branches only include guarded
    // headers that the file includes again right after it
    // (IncludeGroup.hpp) gives the same text in every branch: forget it, and
    // what the headers defined and used while it was open.
    if (innerCompilerGroup() == nullptr && repeatedIncludes(o, b, e)) {
      std::erase_if(defined_, [&](const auto& kv) { return kv.second.where == where; });
      std::erase_if(out_.uses, [&](const CompilerCode::Use& u) { return u.where == where; });
      for (std::size_t k = o.configMark; k < configLog_.size(); ++k) config_.erase(configLog_[k]);
      configLog_.resize(o.configMark);
      return;
    }
    out_.groups.push_back({sm_.getFileID(b), sm_.getFileOffset(b), sm_.getFileOffset(e), where, o.macro,
                           open_.empty() && sameFeatureReturns(o, b, e)});
  }
  // STN-131: an `#include` written directly in the innermost open group
  // (IncludeGroup.hpp).
  void InclusionDirective(SourceLocation hash, const Token&, StringRef, bool, CharSourceRange range,
                          OptionalFileEntryRef file, StringRef, StringRef, const Module*, bool,
                          SrcMgr::CharacteristicKind) override {
    if (open_.empty() || hash.isMacroID() || !file) return;
    Open& o = open_.back();
    if (o.at.isMacroID() || sm_.getFileID(hash) != sm_.getFileID(o.at)) return;
    bool bad = false;
    llvm::StringRef spelled = Lexer::getSourceText(range, sm_, LangOptions(), &bad);
    if (!bad) o.includes.emplace_back(spelled.str(), *file);
  }
  void MacroDefined(const Token& name, const MacroDirective* md) override {
    if (innerCompilerGroup() != nullptr && name.getIdentifierInfo() != nullptr)
      addConfig(name.getIdentifierInfo()->getName().str());
    // STN-182: the text of the definition in a group.
    if (const IdentifierInfo* id = name.getIdentifierInfo(); id != nullptr && md != nullptr && project(name.getLocation()))
      if (innerCompilerGroup() != nullptr) {
        const MacroInfo* mi = md->getMacroInfo();
        bool bad = false;
        llvm::StringRef text = Lexer::getSourceText(
            CharSourceRange::getTokenRange(mi->getDefinitionLoc(), mi->getDefinitionEndLoc()), sm_, LangOptions(), &bad);
        out_.definitions[id->getName().str()].push_back(bad ? std::nullopt : macro_forms::parse(joined(text)));
      }
    for (const Open& o : open_)
      if (!o.macro.empty() && md != nullptr && project(o.at)) {
        PresumedLoc p = sm_.getPresumedLoc(sm_.getExpansionLoc(o.at));
        defined_[md->getMacroInfo()] = {std::string(p.getFilename()) + ":" + std::to_string(p.getLine()), o.macro,
                                        name.getIdentifierInfo() ? name.getIdentifierInfo()->getName().str() : ""};
        return;
      }
  }
  void MacroExpands(const Token& name, const MacroDefinition& md, SourceRange range, const MacroArgs*) override {
    SourceLocation at = sm_.getExpansionLoc(range.getBegin());
    if (!open_.empty()) open_.back().expanded = true;
    // CF8 (granskning 2026-12-04): ett kompilatormakro direkt i koden
    // (`x + __GNUC__`).
    if (const IdentifierInfo* id = name.getIdentifierInfo(); id != nullptr && compilerMacro(id->getName()) && project(at)) {
      PresumedLoc p = sm_.getPresumedLoc(at);
      out_.uses.push_back({at, std::string(p.getFilename()) + ":" + std::to_string(p.getLine()), id->getName().str(),
                           id->getName().str(), inDirective(at)});
      return;
    }
    auto it = defined_.find(md.getMacroInfo());
    if (it == defined_.end()) return;
    out_.uses.push_back({at, it->second.where, it->second.macro, it->second.name, inDirective(at)});
  }
  // CF3: ett namn som definieras eller tas bort i en kompilatorgrupp, tagen
  // eller överhoppad, är självt kompilatorberoende: villkor på det är
  // kompilatorgrupper (transitivt, eftersom grupper på det också räknas).
  void MacroUndefined(const Token& name, const MacroDefinition&, const MacroDirective*) override {
    if (const Open* o = innerCompilerGroup(); o != nullptr && name.getIdentifierInfo() != nullptr)
      addConfig(name.getIdentifierInfo()->getName().str());
  }
  void SourceRangeSkipped(SourceRange range, SourceLocation) override {
    bool closed = justClosed_;
    justClosed_ = false;
    if ((innerCompilerGroup() == nullptr && !closed) || !project(range.getBegin())) return;
    bool bad = false;
    llvm::StringRef text = Lexer::getSourceText(CharSourceRange::getCharRange(range), sm_, LangOptions(), &bad);
    if (bad) return;
    // `#define NAME` och `#undef NAME` i det överhoppade blocket.
    std::string all = joined(text);
    text = all;
    std::size_t i = 0;
    while (i < text.size()) {
      std::size_t eol = text.find('\n', i);
      llvm::StringRef line = text.slice(i, eol == llvm::StringRef::npos ? text.size() : eol).ltrim();
      if (line.consume_front("#")) {
        line = line.ltrim();
        bool define = line.starts_with("define");
        if (line.consume_front("define") || line.consume_front("undef")) {
          line = line.ltrim();
          // STN-182: the definition in the branch not taken.
          if (define)
            if (std::optional<macro_forms::Definition> d = macro_forms::parse(line))
              out_.definitions[d->name].push_back(std::move(d));
          std::size_t n = 0;
          while (n < line.size() && (std::isalnum(static_cast<unsigned char>(line[n])) || line[n] == '_')) ++n;
          if (n > 0) addConfig(line.take_front(n).str());
        }
      }
      if (eol == llvm::StringRef::npos) break;
      i = eol + 1;
    }
  }

  // The place is on a directive's line, or a continuation of one.
  bool inDirective(SourceLocation at) const {
    if (at.isInvalid() || at.isMacroID()) return false;
    bool bad = false;
    llvm::StringRef buf = sm_.getBufferData(sm_.getFileID(at), &bad);
    if (bad) return false;
    std::size_t i = sm_.getFileOffset(at);
    while (true) {
      std::size_t start = buf.rfind('\n', i == 0 ? 0 : i - 1);
      start = start == llvm::StringRef::npos ? 0 : start + 1;
      llvm::StringRef line = buf.slice(start, buf.find('\n', start)).ltrim();
      if (line.starts_with("#")) return true;
      // The line before ends with a backslash: the same logical line.
      if (start < 2) return false;
      std::size_t prevEnd = start - 1;  // '\n'
      if (prevEnd > 0 && buf[prevEnd - 1] == '\r') --prevEnd;
      if (prevEnd == 0 || buf[prevEnd - 1] != '\\') return false;
      i = prevEnd - 1;
    }
  }

  // A definition's text without line continuations.
  static std::string joined(llvm::StringRef text) {
    std::string out;
    for (std::size_t k = 0; k < text.size(); ++k) {
      if (text[k] == '\\' && k + 1 < text.size() && (text[k + 1] == '\n' || text[k + 1] == '\r')) {
        k += text[k + 1] == '\r' && k + 2 < text.size() && text[k + 2] == '\n' ? 2 : 1;
        out += ' ';
        continue;
      }
      out += text[k];
    }
    return out;
  }

  // Kompilatorns identitet och förmågor; språk och plattform styrs av
  // kompileringskommandot och är desamma i analysen och bygget.
  // `__cpp_*` (språkfunktioner) varierar med kompilatorns version (CF8).
  static bool compilerMacro(llvm::StringRef n) {
    if (n.starts_with("__cpp_")) return true;
    static const std::set<std::string, std::less<>> names{
        "__clang__", "__clang_major__", "__clang_minor__", "__clang_patchlevel__", "__clang_version__",
        "__GNUC__", "__GNUC_MINOR__", "__GNUC_PATCHLEVEL__", "__GNUG__", "__VERSION__", "_MSC_VER",
        "_MSC_FULL_VER", "__INTEL_COMPILER", "__INTEL_LLVM_COMPILER", "__apple_build_version__",
        "__has_builtin", "__has_feature", "__has_extension", "__has_attribute", "__has_cpp_attribute",
        "__has_declspec_attribute", "__is_identifier"};
    return names.contains(n);
  }

 private:
  struct Open {
    SourceLocation at;
    std::string macro;
    std::size_t configMark = 0;  // configLog_'s size when it opened
    std::vector<std::pair<std::string, FileEntryRef>> includes;  // as spelled, in the branch taken
    bool expanded = false;
  };
  // Match a closed five-line group, including the branch Clang skipped.
  // Compare the actual spellings, never a tokenization that could merge
  // two operators. No directives or macro substitutions in either arm.
  bool sameFeatureReturns(const Open& o, SourceLocation b, SourceLocation e) const {
    if (!o.macro.starts_with("__cpp_") || o.expanded || config_.contains(o.macro)) return false;
    bool bad = false;
    llvm::StringRef buf = sm_.getBufferData(sm_.getFileID(b), &bad);
    unsigned lo = sm_.getFileOffset(b), hi = sm_.getFileOffset(e);
    if (bad || lo >= hi || hi >= buf.size()) return false;
    while (lo && buf[lo - 1] != '\n') --lo;
    llvm::SmallVector<llvm::StringRef, 5> lines;
    buf.slice(lo, buf.find('\n', hi)).split(lines, '\n', 5);
    if (lines.size() != 5) return false;
    for (auto& line : lines) line = line.trim(" \t\r");
    if (lines[2] != "#else" || lines[4] != "#endif" || lines[1] != lines[3]) return false;
    if (lines[0] == "#if " + o.macro) {
      // Only a bare feature flag, undefined or a single numeric token.
      const MacroInfo* mi = pp_.getMacroInfo(pp_.getIdentifierInfo(o.macro));
      if (mi && (mi->isFunctionLike() || mi->getNumTokens() != 1 || !mi->getReplacementToken(0).is(tok::numeric_constant)))
        return false;
    } else if (lines[0] != "#ifdef " + o.macro && lines[0] != "#ifndef " + o.macro) {
      return false;
    }
    llvm::StringRef arm = lines[1];
    if (!arm.starts_with("return ") || !arm.ends_with(";") || arm.contains("__") || arm.contains("//") ||
        arm.contains("/*") || arm.drop_back().find_first_not_of(
            " abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_()+-*/%~&|^!<>=") != llvm::StringRef::npos)
      return false;
    // A definition in an inactive compiler group might expand on a
    // different compiler, even if this build saw no macro expansion.
    auto words = macro_forms::tokens(arm.str());
    if (!words) return false;
    for (const auto& word : *words)
      if (dependent(word)) return false;
    return true;
  }
  void addConfig(std::string name) {
    if (config_.insert(name).second) configLog_.push_back(std::move(name));
  }
  // The group's text, from its `#if` through `#endif`, is StdintGroup's form.
  bool fixedWidthGroup(SourceLocation b, SourceLocation e) const {
    bool bad = false;
    llvm::StringRef buf = sm_.getBufferData(sm_.getFileID(b), &bad);
    unsigned lo = sm_.getFileOffset(b), hi = sm_.getFileOffset(e);
    if (bad || hi > buf.size() || lo >= hi) return false;
    while (lo > 0 && buf[lo - 1] != '\n') --lo;  // from the start of the #if line
    std::size_t end = buf.find('\n', hi);
    return stdint_group::fixedWidthIntegers(buf.slice(lo, end == llvm::StringRef::npos ? buf.size() : end));
  }
  // The group from `b` (its `#if`) to `e` (its `#endif`) is IncludeGroup's
  // form, and every header it names was included in the branch the analysis
  // took and has an include guard or #pragma once: then the includes after
  // the group are no-ops here and give the same text in every other branch.
  bool repeatedIncludes(const Open& o, SourceLocation b, SourceLocation e) const {
    bool bad = false;
    llvm::StringRef buf = sm_.getBufferData(sm_.getFileID(b), &bad);
    unsigned lo = sm_.getFileOffset(b), hi = sm_.getFileOffset(e);
    if (bad || hi > buf.size() || lo >= hi) return false;
    while (lo > 0 && buf[lo - 1] != '\n') --lo;
    std::size_t end = buf.find('\n', hi);
    if (end == llvm::StringRef::npos) return false;  // nothing after the group
    std::optional<std::vector<std::vector<std::string>>> branches =
        include_group::repeated(buf.slice(lo, end), buf.substr(end + 1));
    if (!branches) return false;
    for (const std::vector<std::string>& names : *branches)
      for (const std::string& name : names) {
        auto it = std::ranges::find(o.includes, name, &std::pair<std::string, FileEntryRef>::first);
        if (it == o.includes.end() || !pp_.getHeaderSearchInfo().isFileMultipleIncludeGuarded(it->second)) return false;
      }
    return true;
  }
  struct Def {
    std::string where, macro, name;
  };
  bool project(SourceLocation at) const {
    if (at.isInvalid() || pork::library::systemLocation(sm_, at)) return false;
    SourceLocation e = sm_.getExpansionLoc(at);
    PresumedLoc p = sm_.getPresumedLoc(e);
    return p.isValid() && !annotationHeader(p.getFilename(), sm_.getBufferData(sm_.getFileID(e)));
  }
  bool dependent(llvm::StringRef n) const { return compilerMacro(n) || config_.contains(n.str()); }
  std::string named(const Token& t) const {
    const IdentifierInfo* id = t.getIdentifierInfo();
    return id != nullptr && dependent(id->getName()) ? id->getName().str() : std::string();
  }
  // Den innersta öppna gruppen, om den eller någon omslutande är en
  // kompilatorgrupp i en projektfil.
  const Open* innerCompilerGroup() const {
    for (auto it = open_.rbegin(); it != open_.rend(); ++it)
      if (!it->macro.empty() && project(it->at)) return &*it;
    return nullptr;
  }
  // Direktivets rad (med fortsättningsrader) från platsen för `if`/`elif`.
  std::string inText(SourceLocation at) const {
    if (at.isInvalid() || at.isMacroID()) return {};
    bool bad = false;
    const char* p = sm_.getCharacterData(at, &bad);
    if (bad || p == nullptr) return {};
    std::string text;
    for (; *p != '\0'; ++p) {
      if (*p == '\\' && (p[1] == '\n' || (p[1] == '\r' && p[2] == '\n'))) {
        p += p[1] == '\r' ? 2 : 1;
        continue;
      }
      if (*p == '\n') break;
      text += *p;
    }
    // STN-194: `defined(_MSC_VER)` beside `defined(_WIN32)`.
    llvm::StringRef cond = llvm::StringRef(text).ltrim();
    if (cond.consume_front("elif") || cond.consume_front("if")) text = windows_condition::platformPart(cond);
    std::string word;
    auto flush = [&]() -> std::string {
      std::string w;
      if (dependent(word)) w = word;
      word.clear();
      return w;
    };
    for (char c : text) {
      if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') {
        word += c;
        continue;
      }
      if (std::string w = flush(); !w.empty()) return w;
    }
    return flush();
  }
  void open(SourceLocation at, std::string macro) { open_.push_back({at, std::move(macro), configLog_.size(), {}}); }
  void mark(std::string macro) {
    if (!open_.empty() && open_.back().macro.empty()) open_.back().macro = std::move(macro);
  }
  const SourceManager& sm_;
  Preprocessor& pp_;
  CompilerCode& out_;
  std::vector<Open> open_;
  std::map<const MacroInfo*, Def> defined_;
  std::set<std::string> config_;  // CF3: namn som kompilatorgrupper definierar
  std::vector<std::string> configLog_;  // config_'s names in the order added
  bool justClosed_ = false;       // Endif stängde nyss en kompilatorgrupp
};

// STN-131: funktionen innehåller kod som beror på kompilatorn, använder ett
// makro som definieras sådan kod, eller nämner en deklaration som står där.
class CompilerDependence : public DynamicRecursiveASTVisitor {
 public:
  CompilerDependence(const SourceManager& sm, const CompilerCode& code) : sm_(sm), code_(code) {}
  // --reasons-out: every finding, the one of() returns first.
  std::vector<std::string> all(const FunctionDecl& fd) {
    all_.emplace();
    std::optional<std::string> first = of(fd);
    std::vector<std::string> out = std::move(*all_);
    all_.reset();
    if (first && (out.empty() || out.front() != *first)) out.insert(out.begin(), *first);
    return out;
  }
  std::optional<std::string> of(const FunctionDecl& fd) {
    if (code_.groups.empty()) {
      // No compiler groups: nothing to find, but the declarations the
      // function reaches are still wanted (declHashes, STN-94).
      found_.reset();
      reach(fd);
      return std::nullopt;
    }
    // With all_, a finding is recorded and the search goes on.
    auto keep = [&](std::string why) -> std::optional<std::string> {
      if (!all_) return why;
      if (std::ranges::find(*all_, why) == all_->end()) all_->push_back(why);
      if (!first_) first_ = why;
      return std::nullopt;
    };
    first_.reset();
    current_ = &fd;
    SourceRange r = fd.getSourceRange();
    SourceLocation b = sm_.getExpansionLoc(r.getBegin());
    if (const CompilerCode::Group* g = code_.groupAt(sm_, b))
      if (auto r = keep(said(*g, "is written in"))) return r;
    // Every declaration of the function, from the end of what comes before
    // it: attributes and an empty macro stand before the declaration's range,
    // and a declaration in a header may carry attributes the definition has.
    const FunctionDecl* base = fd.getTemplateInstantiationPattern();
    if (base == nullptr) base = &fd;
    for (const FunctionDecl* d : base->redecls()) {
      SourceRange dr = d->getSourceRange();
      SourceLocation db = sm_.getExpansionLoc(dr.getBegin()), de = sm_.getExpansionLoc(dr.getEnd());
      if (db.isInvalid() || pork::library::systemCodeAt(*d, db) || sm_.getFileID(db) != sm_.getFileID(de)) continue;
      FileID f = sm_.getFileID(db);
      unsigned lo = sm_.getFileOffset(db), hi = sm_.getFileOffset(de), from = leadOf(*d, f, lo);
      llvm::SmallVector<const CompilerCode::Group*, 2> equivalent;
      for (const CompilerCode::Group& g : code_.groups)
        if (g.file == f && g.begin <= hi && lo <= g.end) {
          if (plainReturn(g, *d)) equivalent.push_back(&g);
          else if (auto r = keep(said(g, "is written in"))) return r;
        }
      // Before the declaration: a group with code that belongs to the
      // declaration (an attribute, `inline`, in a branch taken or not). Whole
      // declarations (ending in `;` or `}`) and directives do not.
      for (const CompilerCode::Group& g : code_.groups)
        if (g.file == f && g.begin < lo && from < g.end && codeIn(f, std::max(g.begin, from), std::min(g.end, lo)))
          if (auto r = keep(said(g, "is written before it in"))) return r;
      for (const CompilerCode::Use& u : code_.uses)
        if (sm_.getFileID(u.at) == f && from <= sm_.getFileOffset(u.at) && sm_.getFileOffset(u.at) <= hi &&
            !(u.directive && sm_.getFileOffset(u.at) < lo) && !sameInEveryBranch(u, fd) &&
            !std::ranges::any_of(equivalent, [&](const CompilerCode::Group* g) {
              unsigned off = sm_.getFileOffset(u.at);
              return u.directive && u.name == g->macro && g->begin < off && off < g->end;
            }))
          if (auto r = keep(u.name == u.macro
                                ? "uses the compiler macro '" + u.name + "' (" + u.where +
                                      "): another compiler may see another value than the analysis"
                                : "uses macro '" + u.name + "', defined under a condition on " + u.macro + " (" +
                                      u.where + "): another compiler may see other code than the analysis"))
            return r;
    }
    found_.reset();
    reach(fd);
    return first_ ? first_ : found_;  // first_ is only set with all_
  }
  // The body, the member initializers, the parameters' and the return type:
  // every declaration outside the function they reach (texts_).
  void reach(const FunctionDecl& fd) {
    seen_.clear();
    texts_.clear();
    cFunctions_.clear();
    noteC(&fd);
    const_cast<FunctionDecl&>(fd).getBody() ? TraverseStmt(const_cast<FunctionDecl&>(fd).getBody()) : true;
    // CF5 (granskning 2026-12-04): konstruktorns medlemsinitierare.
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd))
      for (const CXXCtorInitializer* init : ctor->inits())
        if (init->getInit() != nullptr) TraverseStmt(init->getInit());
    for (const ParmVarDecl* p : fd.parameters()) note(declOfType(p->getType()));
    note(declOfType(fd.getReturnType()));
  }
  // STN-94: the declarations outside the function that the last of() or
  // all() reached, with a hash of their definition here: a class, a C
  // struct or an enum by clang's ODR hash, a typedef by its type, a constant
  // by its type and value. System headers are left out.
  std::map<std::string, std::pair<std::string, unsigned>> declHashes() const {
    std::map<std::string, std::pair<std::string, unsigned>> out;
    for (const Decl* d : texts_) {
      if (pork::library::systemDeclaration(*d)) continue;
      const auto* nd = dyn_cast<NamedDecl>(d);
      if (nd == nullptr || nd->getDeclName().isEmpty()) continue;
      std::optional<unsigned> h;
      if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(d)) {
        // An instance: its pattern's definition and the arguments. The
        // instance's own members depend on what the unit instantiated.
        const CXXRecordDecl* pattern = spec->getTemplateInstantiationPattern();
        if (pattern != nullptr && pattern->getDefinition() != nullptr) {
          std::string args;
          for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
            llvm::raw_string_ostream os(args);
            a.print(PrintingPolicy(spec->getASTContext().getLangOpts()), os, true);
            args += ",";
          }
          h = const_cast<CXXRecordDecl*>(pattern->getDefinition())->getODRHash() ^
              static_cast<unsigned>(std::hash<std::string>{}(args));
        }
      } else if (const auto* rd = dyn_cast<CXXRecordDecl>(d)) {
        if (const CXXRecordDecl* def = rd->getDefinition(); def != nullptr && !def->isLambda())
          h = const_cast<CXXRecordDecl*>(def)->getODRHash();
      } else if (const auto* rd = dyn_cast<RecordDecl>(d)) {
        if (const RecordDecl* def = rd->getDefinition()) h = const_cast<RecordDecl*>(def)->getODRHash();
      } else if (const auto* ed = dyn_cast<EnumDecl>(d)) {
        if (const EnumDecl* def = ed->getDefinition()) h = const_cast<EnumDecl*>(def)->getODRHash();
      } else if (const auto* td = dyn_cast<TypedefNameDecl>(d)) {
        h = static_cast<unsigned>(
            std::hash<std::string>{}(td->getUnderlyingType().getCanonicalType().getAsString()));
      } else if (const auto* vd = dyn_cast<VarDecl>(d)) {
        // the definition with its initializer, wherever it stands in
        // the unit (`static const unsigned N;` in the class, `= 12` later in
        // the .cpp). A unit that only declares the constant has no
        // definition to compare, and what it proves does not use the value.
        const VarDecl* def = nullptr;
        if (vd->getAnyInitializer(def) == nullptr || def == nullptr) continue;
        std::string text = def->getType().getCanonicalType().getAsString();
        if (const APValue* v = def->evaluateValue())
          text += "=" + v->getAsString(def->getASTContext(), def->getType());
        h = static_cast<unsigned>(std::hash<std::string>{}(text));
      }
      if (!h) continue;
      std::string usr = usrOf(*d);
      if (!usr.empty()) out[usr] = {nd->getQualifiedNameAsString(), *h};
    }
    // A function with C linkage has no mangled name: two units may declare
    // it with types that do not match (`double f(int)` here, `int f(int a)
    // { ... }` there, or `int f();` without a prototype) and the program
    // still links, with undefined behaviour (C11 6.2.7p2). Its type as this
    // unit sees it, with one spelling for C and C++.
    for (const FunctionDecl* f : cFunctions_) {
      ASTContext& ctx = f->getASTContext();
      QualType t = f->getType().getCanonicalType();
      // A definition `int f() { ... }` takes no parameters, as `int
      // f(void)` does; a declaration `int f();` says nothing of them.
      if (const auto* np = t->getAs<FunctionNoProtoType>(); np != nullptr && f->getDefinition() != nullptr &&
                                                           f->getDefinition()->param_empty())
        t = ctx.getFunctionType(np->getReturnType(), {}, FunctionProtoType::ExtProtoInfo()).getCanonicalType();
      if (t->getAs<FunctionProtoType>() != nullptr)
        t = ctx.getFunctionTypeWithExceptionSpec(t, FunctionProtoType::ExceptionSpecInfo()).getCanonicalType();
      PrintingPolicy pp{LangOptions()};
      pp.Bool = true;
      pp.UseVoidForZeroParams = true;
      std::string usr = usrOf(*f);
      if (!usr.empty()) out[usr] = {std::string(kCFunction) + f->getNameAsString(), static_cast<unsigned>(std::hash<std::string>{}(t.getAsString(pp)))};
    }
    return out;
  }
  // The prefix that marks a function's type in declHashes.
  static constexpr std::string_view kCFunction = "function ";

  bool VisitDeclRefExpr(DeclRefExpr* e) override {
    if (const auto* f = dyn_cast<FunctionDecl>(e->getDecl())) noteC(f);
    note(e->getDecl());
    return true;
  }
  bool VisitMemberExpr(MemberExpr* e) override { note(e->getMemberDecl()); return true; }
  bool VisitCXXConstructExpr(CXXConstructExpr* e) override { note(e->getConstructor()); return true; }
  bool VisitVarDecl(VarDecl* v) override { note(declOfType(v->getType())); return true; }
  // CF6: varje typ som skrivs i koden (kast, sizeof, new, mallargument).
  bool VisitTypeLoc(TypeLoc tl) override { note(declOfType(tl.getType())); return true; }

 private:
  static const Decl* declOfType(QualType t) {
    if (t.isNull()) return nullptr;
    t = t.getNonReferenceType();
    for (;;) {
      if (t->isPointerType()) t = t->getPointeeType();
      else if (const ArrayType* at = t->getAsArrayTypeUnsafe()) t = at->getElementType();
      else break;
    }
    if (const auto* td = t->getAs<TypedefType>()) return td->getDecl();
    return t->getAsTagDecl();
  }
  void noteC(const FunctionDecl* f) {
    if (f != nullptr && !f->isImplicit() && f->isExternC()) cFunctions_.insert(f->getMostRecentDecl());
  }
  void note(const Decl* d) {
    if ((found_ && !all_) || d == nullptr) return;
    if (const auto* fd = dyn_cast<FunctionDecl>(d))  // det anropade har egen dom
      if (fd->getDefinition() != nullptr) d = fd->getDefinition();
    // CF6: en egen post: fältens typer, arraygränser och initierare, baser
    // och mallargument (en gång per post).
    if (const auto* rd = dyn_cast<CXXRecordDecl>(d); rd != nullptr && rd->hasDefinition() &&
                                                     pork::library::projectDeclaration(*rd) &&
                                                     seen_.insert(rd->getDefinition()).second) {
      const CXXRecordDecl* def = rd->getDefinition();
      for (const FieldDecl* f : def->fields()) {
        note(f);  // Also the field's own text
        if (found_ && !all_) return;
      }
      for (const CXXBaseSpecifier& b : def->bases()) note(declOfType(b.getType()));
      if (found_ && !all_) return;
    }
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(d))
      for (QualType a : typeArguments(*spec)) note(declOfType(a));  // a pack too
    if (found_ && !all_) return;
    // A declaration outside the function whose text uses such a macro
    // (an array bound, a field's type, a typedef, a constant, an enumerator,
    // `constexpr` on a variable), and what its type and initializer name.
    if (!isa<FunctionDecl>(d) && d->getParentFunctionOrMethod() == nullptr && texts_.insert(d).second) {
      if (std::optional<std::string> why = macroInText(*d)) record(*why);
      if (found_ && !all_) return;
      if (const auto* v = dyn_cast<VarDecl>(d)) {
        if (const TypeSourceInfo* ts = v->getTypeSourceInfo()) TraverseTypeLoc(ts->getTypeLoc());
        if (v->getInit() != nullptr) TraverseStmt(const_cast<Expr*>(v->getInit()));
      } else if (const auto* f = dyn_cast<FieldDecl>(d)) {
        if (const TypeSourceInfo* ts = f->getTypeSourceInfo()) TraverseTypeLoc(ts->getTypeLoc());
        if (f->hasInClassInitializer() && f->getInClassInitializer() != nullptr)
          TraverseStmt(f->getInClassInitializer());
      } else if (const auto* t = dyn_cast<TypedefNameDecl>(d)) {
        if (const TypeSourceInfo* ts = t->getTypeSourceInfo()) TraverseTypeLoc(ts->getTypeLoc());
        note(declOfType(t->getUnderlyingType()));
      } else if (const auto* c = dyn_cast<EnumConstantDecl>(d)) {
        note(dyn_cast<Decl>(c->getDeclContext()));
        if (c->getInitExpr() != nullptr) TraverseStmt(const_cast<Expr*>(c->getInitExpr()));
      }
      if (found_ && !all_) return;
    }
    if (const CompilerCode::Group* g = code_.groupAt(sm_, d->getLocation())) {
      std::string what = "'" + (isa<NamedDecl>(d) ? cast<NamedDecl>(d)->getQualifiedNameAsString() : std::string("?")) + "'";
      std::string why = "uses " + what + ", declared under a condition on " + g->macro + " (" + g->where +
                        "): another compiler may see other code than the analysis";
      if (!found_) found_ = why;
      if (all_ && std::ranges::find(*all_, why) == all_->end()) all_->push_back(why);
    }
  }
  void record(const std::string& why) {
    if (!found_) found_ = why;
    if (all_ && std::ranges::find(*all_, why) == all_->end()) all_->push_back(why);
  }
  // The text of a declaration outside the function, from the end of
  // the declaration before it, uses a compiler macro or a macro defined in a
  // compiler group. A record's text is its head up to `{` (its fields are
  // checked one by one, its member functions have verdicts of their own) from
  // its keyword; an enum's is all of it. STN-182's attributes are the same in every branch,
  // unless one is `constexpr`: on a variable that decides whether it can be
  // written.
  std::optional<std::string> macroInText(const Decl& d) const {
    const Decl* text = &d;
    if (const auto* rd = dyn_cast<CXXRecordDecl>(text))
      if (const CXXRecordDecl* p = rd->getTemplateInstantiationPattern()) text = p;
    if (const auto* td = dyn_cast<TagDecl>(text); td != nullptr && td->getDefinition() != nullptr)
      text = td->getDefinition();
    SourceLocation b = sm_.getExpansionLoc(text->getBeginLoc());
    SourceLocation e = sm_.getExpansionRange(text->getEndLoc()).getEnd();
    if (const auto* rd = dyn_cast<RecordDecl>(text); rd != nullptr && rd->getBraceRange().getBegin().isValid())
      e = sm_.getExpansionLoc(rd->getBraceRange().getBegin());
    if (b.isInvalid() || e.isInvalid() || pork::library::systemLocation(sm_, b) || sm_.getFileID(b) != sm_.getFileID(e))
      return std::nullopt;
    FileID f = sm_.getFileID(b);
    // A class's or enum's own attributes come after its keyword; what stands
    // before it belongs to a variable declared with it (`M struct S {} s;`).
    unsigned lo = sm_.getFileOffset(b), hi = sm_.getFileOffset(e);
    unsigned from = isa<TagDecl>(text) ? lo : leadOf(*text, f, lo);
    for (const CompilerCode::Use& u : code_.uses) {
      if (sm_.getFileID(u.at) != f) continue;
      unsigned at = sm_.getFileOffset(u.at);
      if (at < from || at > hi || (u.directive && at < lo)) continue;
      if (u.name != u.macro) {
        auto it = code_.definitions.find(u.name);
        if (it != code_.definitions.end()) {
          macro_forms::Shape shape = macro_forms::shapeOf(it->second);
          if (shape.form == macro_forms::Form::attributes && !shape.constexprInSome &&
              (!shape.layoutInSome || (current_ != nullptr && !observesLayout(*current_))))
            continue;
        }
      }
      std::string what = isa<NamedDecl>(d) ? cast<NamedDecl>(&d)->getQualifiedNameAsString() : std::string("?");
      return "uses '" + what + "', whose declaration uses " +
             (u.name == u.macro ? "the compiler macro '" + u.name + "' (" + u.where + ")"
                                : "macro '" + u.name + "', defined under a condition on " + u.macro + " (" +
                                      u.where + ")") +
             ": another compiler may see other code than the analysis";
    }
    return std::nullopt;
  }
  // STN-131: exact spelling alone does not rule out location-dependent
  // default arguments, implicit calls or overloaded operators. Require
  // a direct return of built-in integer operations on ordinary values.
  bool plainReturn(const CompilerCode::Group& g, const FunctionDecl& fd) const {
    if (!g.sameReturns || !fd.getReturnType()->isIntegerType()) return false;
    const auto* body = dyn_cast_or_null<CompoundStmt>(fd.getBody());
    if (!body) return false;
    for (const Stmt* s : body->body()) {
      const auto* ret = dyn_cast<ReturnStmt>(s);
      if (!ret || !ret->getRetValue()) continue;
      SourceLocation loc = ret->getReturnLoc();
      if (!loc.isFileID() || sm_.getFileID(loc) != g.file) continue;
      unsigned off = sm_.getFileOffset(loc);
      if (off <= g.begin || off >= g.end) continue;
      llvm::SmallVector<const Expr*, 8> stack{ret->getRetValue()};
      while (!stack.empty()) {
        const Expr* x = stack.pop_back_val()->IgnoreParenImpCasts();
        if (!x->getType()->isIntegerType() || x->getType().isVolatileQualified()) return false;
        if (isa<IntegerLiteral, CXXBoolLiteralExpr>(x)) continue;
        if (const auto* d = dyn_cast<DeclRefExpr>(x)) {
          const auto* v = dyn_cast<VarDecl>(d->getDecl());
          if (!v || !v->hasLocalStorage() || !v->getType()->isIntegerType()) return false;
        } else if (const auto* op = dyn_cast<BinaryOperator>(x); op && !op->isAssignmentOp()) {
          stack.push_back(op->getLHS());
          stack.push_back(op->getRHS());
        } else if (const auto* u = dyn_cast<UnaryOperator>(x); u && !u->isIncrementDecrementOp()) {
          stack.push_back(u->getSubExpr());
        } else {
          return false;
        }
      }
      return true;
    }
    return false;
  }

  // STN-182: a macro whose every definition is attributes only (`inline`,
  // `constexpr`, attributes that change no meaning), or a hint about a
  // condition used as a whole condition.
  bool sameInEveryBranch(const CompilerCode::Use& u, const FunctionDecl& fd) const {
    if (u.name == u.macro) return false;  // a compiler macro itself (CF8)
    auto it = code_.definitions.find(u.name);
    if (it == code_.definitions.end()) return false;
    macro_forms::Shape shape = macro_forms::shapeOf(it->second);
    if (shape.form == macro_forms::Form::attributes)
      return (!shape.constexprInSome || !evaluatesConstantly(fd)) && (!shape.layoutInSome || !observesLayout(fd));
    if (shape.form == macro_forms::Form::hint) return wholeConditions(fd).contains(u.at.getRawEncoding());
    return false;
  }
  // `constexpr` in one branch: a call may be constant-evaluated in one build
  // only. Neither the function nor the program's own functions it calls
  // (transitively) may ask whether they run in a constant evaluation; std
  // gives the same result either way.
  bool evaluatesConstantly(const FunctionDecl& fd) const {
    struct Finder : DynamicRecursiveASTVisitor {
      const SourceManager& sm;
      bool found = false;
      std::set<const FunctionDecl*> seen;
      explicit Finder(const SourceManager& s) : sm(s) {}
      void body(const FunctionDecl& f) {
        const FunctionDecl* def = f.getDefinition();
        if (def == nullptr || def->getBody() == nullptr || pork::library::systemDeclaration(*def) ||
            !seen.insert(def).second)
          return;
        TraverseStmt(def->getBody());
      }
      bool VisitIfStmt(IfStmt* s) override {
        found = found || s->isConsteval();
        return !found;
      }
      bool VisitCallExpr(CallExpr* c) override {
        if (const FunctionDecl* f = c->getDirectCallee()) {
          std::string n = f->getNameAsString();
          found = found || n == "is_constant_evaluated" || n == "__builtin_is_constant_evaluated" ||
                  f->getBuiltinID() == Builtin::BI__builtin_is_constant_evaluated;
          if (!found) body(*f);
        }
        return !found;
      }
      bool VisitCXXConstructExpr(CXXConstructExpr* c) override {
        if (!found) body(*c->getConstructor());
        return !found;
      }
    } finder(sm_);
    finder.body(fd);
    return finder.found;
  }
  // STN-182: `[[no_unique_address]]` in one branch changes the layout only:
  // sizeof, alignof and offsetof can differ, and whether two members share an
  // address. Neither the function nor the program's own functions it calls
  // (transitively) may ask: no sizeof/alignof/offsetof, no == or != on
  // pointers. std code gives the same behaviour either way.
  bool observesLayout(const FunctionDecl& fd) const {
    struct Finder : DynamicRecursiveASTVisitor {
      const SourceManager& sm;
      bool found = false;
      std::set<const FunctionDecl*> seen;
      explicit Finder(const SourceManager& s) : sm(s) {}
      void body(const FunctionDecl& f) {
        const FunctionDecl* def = f.getDefinition();
        if (def == nullptr || def->getBody() == nullptr || pork::library::systemDeclaration(*def) ||
            !seen.insert(def).second)
          return;
        TraverseStmt(def->getBody());
        if (const auto* ctor = dyn_cast<CXXConstructorDecl>(def))
          for (const CXXCtorInitializer* init : ctor->inits())
            if (init->getInit() != nullptr) TraverseStmt(init->getInit());
      }
      bool VisitUnaryExprOrTypeTraitExpr(UnaryExprOrTypeTraitExpr*) override {
        found = true;
        return false;
      }
      bool VisitOffsetOfExpr(OffsetOfExpr*) override {
        found = true;
        return false;
      }
      bool VisitBinaryOperator(BinaryOperator* b) override {
        if (b->isEqualityOp() && b->getLHS()->getType()->isPointerType()) found = true;
        return !found;
      }
      bool VisitCallExpr(CallExpr* c) override {
        if (const FunctionDecl* f = c->getDirectCallee()) body(*f);
        return !found;
      }
      bool VisitCXXConstructExpr(CXXConstructExpr* c) override {
        if (!found) body(*c->getConstructor());
        return !found;
      }
    } finder(sm_);
    finder.body(fd);
    return finder.found;
  }
  // The places of macro expansions that are a whole condition: the condition
  // of if, while, do, for and ?:, an operand of &&, || and !.
  std::set<unsigned> wholeConditions(const FunctionDecl& fd) const {
    struct Finder : DynamicRecursiveASTVisitor {
      const SourceManager& sm;
      std::set<unsigned> out;
      explicit Finder(const SourceManager& s) : sm(s) {}
      void add(const Expr* e) {
        if (e == nullptr) return;
        e = e->IgnoreImpCasts();
        SourceLocation b = e->getBeginLoc(), en = e->getEndLoc(), mb, me;
        if (!b.isMacroID() || !en.isMacroID()) return;
        if (!Lexer::isAtStartOfMacroExpansion(b, sm, LangOptions(), &mb) ||
            !Lexer::isAtEndOfMacroExpansion(en, sm, LangOptions(), &me))
          return;
        if (sm.getExpansionRange(b).getAsRange() != sm.getExpansionRange(en).getAsRange()) return;
        out.insert(sm.getExpansionLoc(mb).getRawEncoding());
      }
      bool VisitIfStmt(IfStmt* s) override { add(s->getCond()); return true; }
      bool VisitWhileStmt(WhileStmt* s) override { add(s->getCond()); return true; }
      bool VisitDoStmt(DoStmt* s) override { add(s->getCond()); return true; }
      bool VisitForStmt(ForStmt* s) override { add(s->getCond()); return true; }
      bool VisitConditionalOperator(ConditionalOperator* c) override { add(c->getCond()); return true; }
      bool VisitBinaryOperator(BinaryOperator* b) override {
        if (b->isLogicalOp()) {
          add(b->getLHS());
          add(b->getRHS());
        }
        return true;
      }
      bool VisitUnaryOperator(UnaryOperator* u) override {
        if (u->getOpcode() == UO_LNot) add(u->getSubExpr());
        return true;
      }
    } finder(sm_);
    if (fd.getBody() != nullptr) finder.TraverseStmt(const_cast<Stmt*>(fd.getBody()));
    return finder.out;
  }
  // Code in [b, e) of the file that does not end, at the group's own
  // #elif, #else or #endif or at e, in `;` or `}`: it goes on into what
  // follows. Directives, comments and space are not code, and neither are
  // attributes that change no meaning (STN-182's list, without constexpr).
  bool codeIn(FileID f, unsigned b, unsigned e) const {
    bool bad = false;
    llvm::StringRef buf = sm_.getBufferData(f, &bad);
    if (bad || e > buf.size() || b >= e) return false;
    // A group starts at the word after `#`: from the start of its line.
    while (b > 0 && buf[b - 1] != '\n' && (buf[b - 1] == '#' || buf[b - 1] == ' ' || buf[b - 1] == '\t')) --b;
    llvm::StringRef t = buf.slice(b, e);
    std::string tail;  // code since the last `;` or `}`
    auto dangling = [&] {
      auto toks = macro_forms::tokens(tail);
      if (!toks) return true;
      macro_forms::Definition d{"", std::nullopt, std::move(*toks)};
      bool sawConstexpr = false;
      return !macro_forms::attributesOnly(d, sawConstexpr) || sawConstexpr;
    };
    int depth = 0;  // nested groups inside the region
    std::size_t i = 0;
    while (i < t.size()) {
      // One logical line.
      std::string line;
      while (i < t.size() && t[i] != '\n') {
        if (t[i] == '\\' && i + 1 < t.size() && (t[i + 1] == '\n' || t[i + 1] == '\r')) {
          i += t[i + 1] == '\r' && i + 2 < t.size() && t[i + 2] == '\n' ? 3 : 2;
          line += ' ';
          continue;
        }
        if (t[i] == '/' && i + 1 < t.size() && t[i + 1] == '/') {
          while (i < t.size() && t[i] != '\n') ++i;
          break;
        }
        if (t[i] == '/' && i + 1 < t.size() && t[i + 1] == '*') {
          std::size_t end = t.find("*/", i + 2);
          if (end == llvm::StringRef::npos) return true;
          i = end + 2;
          line += ' ';
          continue;
        }
        line += t[i++];
      }
      ++i;
      llvm::StringRef l = llvm::StringRef(line).trim();
      if (l.consume_front("#")) {
        l = l.ltrim();
        bool opens = l.starts_with("if");
        bool other = l.starts_with("el") || l.starts_with("endif");
        if (other && depth <= 0) {  // a branch of the group ends
          if (dangling()) return true;
          tail.clear();
        }
        if (opens) ++depth;
        if (l.starts_with("endif")) --depth;
        continue;
      }
      for (char c : l) {
        if (c == ';' || c == '}') tail.clear();
        else tail += c;
      }
      tail += ' ';
    }
    return dangling();
  }
  // Where the text that belongs to a declaration starts: after the end of
  // the declaration before it in the same context and file, or at the start
  // of the context.
  unsigned leadOf(const Decl& d, FileID f, unsigned lo) const {
    const Decl* outer = &d;
    if (const TemplateDecl* t = d.getDescribedTemplate()) outer = t;
    const DeclContext* dc = outer->getLexicalDeclContext();
    unsigned lead = 0;
    if (const auto* owner = dyn_cast<Decl>(dc); owner != nullptr && !isa<TranslationUnitDecl>(owner)) {
      SourceLocation b = sm_.getExpansionLoc(owner->getBeginLoc());
      if (b.isValid() && sm_.getFileID(b) == f && sm_.getFileOffset(b) <= lo) lead = sm_.getFileOffset(b);
    }
    for (const Decl* o : dc->decls()) {
      if (o == outer || o->isImplicit()) continue;
      SourceLocation e = sm_.getExpansionRange(o->getEndLoc()).getEnd();
      if (e.isInvalid() || sm_.getFileID(e) != f) continue;
      unsigned off = sm_.getFileOffset(e) + Lexer::MeasureTokenLength(e, sm_, LangOptions());
      if (off <= lo && off > lead) lead = off;
    }
    return lead;
  }
  static std::string said(const CompilerCode::Group& g, const char* how) {
    return std::string(how) + " code under a condition on " + g.macro + " (" + g.where +
           "): another compiler may see other code than the analysis";
  }
  const SourceManager& sm_;
  const CompilerCode& code_;
  std::optional<std::string> found_;
  std::optional<std::string> first_;                // with all_: the first finding before the body
  const FunctionDecl* current_ = nullptr;          // the function of() is judging (STN-182 layout)
  std::optional<std::vector<std::string>> all_;     // --reasons-out
  std::set<const Decl*> seen_;
  std::set<const Decl*> texts_;  // declarations whose text was read
  // STN-94: the functions with C linkage the function calls or names, and
  // itself, as this unit declares them.
  std::set<const FunctionDecl*> cFunctions_;
};

// Ett virtuellt anrop på *this i en konstruktors eller destruktors
// kropp är ett direkt anrop (Dispatch.hpp); varna ändå, eftersom overrides i
// härledda klasser inte anropas (C++ Core Guidelines C.82). Inte när klassen
// eller metoden är final: då finns inga sådana overrides.
std::vector<Warning> constructionCallWarnings(const FunctionDecl& fd, const SourceManager& sm) {
  struct Calls : DynamicRecursiveASTVisitor {
    const FunctionDecl& fd;
    const SourceManager& sm;
    std::vector<Warning> out;
    Calls(const FunctionDecl& f, const SourceManager& s) : fd(f), sm(s) {}
    bool TraverseLambdaExpr(LambdaExpr*) override { return true; }
    bool VisitCXXMemberCallExpr(CXXMemberCallExpr* c) override {
      const CXXMethodDecl* md = c->getMethodDecl();
      const auto* me = dyn_cast<MemberExpr>(c->getCallee()->IgnoreParens());
      if (md == nullptr || me == nullptr || me->hasQualifier() || !constructionCall(*c, *md, me->getBase()))
        return true;
      const CXXRecordDecl* rd = cast<CXXMethodDecl>(fd).getParent();
      if (rd->hasAttr<FinalAttr>() || md->hasAttr<FinalAttr>()) return true;
      PresumedLoc p = sm.getPresumedLoc(sm.getExpansionLoc(c->getBeginLoc()));
      if (p.isInvalid()) return true;
      out.push_back({p.getFilename(), p.getLine(), p.getColumn(),
                     "calls virtual '" + md->getNameAsString() + "' in a " +
                         (isa<CXXConstructorDecl>(fd) ? "constructor" : "destructor") +
                         "; overrides in derived classes are not called (C.82)"});
      return true;
    }
  } calls(fd, sm);
  calls.TraverseStmt(fd.getBody());
  return calls.out;
}

// Re-emit a closed integer expression from Clang's typed AST. No project
// includes, overload resolution, preprocessor choices or object constructors.
std::string integerProof(const FunctionDecl& fd, unsigned& paths, bool& sizes) {
  const auto& ctx = fd.getASTContext();
  for (const auto* attr : fd.attrs())
    if (!isa<WarnUnusedResultAttr>(attr)) return {};
  if (fd.getNumParams() > 8 || ctx.getTypeSize(ctx.IntTy) != 32 ||
      ctx.getTypeSize(ctx.LongTy) != 64 || ctx.getTypeSize(ctx.LongLongTy) != 64 ||
      ctx.getTypeSize(ctx.ShortTy) != 16 || ctx.getTypeSize(ctx.CharTy) != 8) return {};
  auto type = [](QualType t) -> std::string {
    if (t.isVolatileQualified()) return {};
    if (const auto* en = t->getAs<EnumType>()) {
      if (!en->getDecl()->isScoped()) return {};
      t = en->getDecl()->getIntegerType();
    }
    auto* b = t->getAs<BuiltinType>();
    if (!b) return {};
    switch (b->getKind()) {
      case BuiltinType::Bool: return "bool";
      case BuiltinType::SChar: return "signed char";
      case BuiltinType::UChar: return "unsigned char";
      case BuiltinType::Short: return "short";
      case BuiltinType::UShort: return "unsigned short";
      case BuiltinType::Int: return "int";
      case BuiltinType::UInt: return "unsigned int";
      case BuiltinType::Long: return "long";
      case BuiltinType::ULong: return "unsigned long";
      case BuiltinType::LongLong: return "long long";
      case BuiltinType::ULongLong: return "unsigned long long";
      default: return {};
    }
  };
  const bool isVoid = fd.getReturnType()->isVoidType();
  auto result = isVoid ? "void" : type(fd.getReturnType());
  auto* body = dyn_cast_or_null<CompoundStmt>(fd.getBody());
  if (result.empty() || !body || body->body_empty()) return {};
  std::string decls, types, args, sizeBounds;
  std::map<const ValueDecl*, std::string> inputs;
  auto input = [&](const ValueDecl* p, bool size = false) {
    auto t = size ? "unsigned long" : type(p->getType());
    if (t.empty() || p->hasAttrs() || inputs.size() >= 16) return false;
    auto id = std::to_string(inputs.size());
    auto name = "a" + id;
    inputs.emplace(p, name);
    if (size) sizeBounds += "__ESBMC_assume(" + name + " <= PORK_WITNESS_BOUND); ";
    decls += "extern \"C\" " + t + " nondet_pork_int_" + id + "();\n";
    if (!types.empty()) {
      types += ", ";
      args += ", ";
    }
    types += t + " " + name;
    args += "nondet_pork_int_" + id + "()";
    return true;
  };
  for (auto* p : fd.parameters())
    if (!input(p)) return {};
  const CXXRecordDecl* owner = nullptr;
  if (auto* m = dyn_cast<CXXMethodDecl>(&fd); m && !m->isStatic()) {
    owner = m->getParent();
    if (owner->getNumBases() || owner->isUnion() || owner->isPolymorphic() ||
        owner->hasAttrs()) return {};
  }
  // Only direct std::vector fields. Neither elements nor addresses can
  // escape this model. Allocation and object contracts stay with Pork.
  auto vectorSize = [&](const CXXMemberCallExpr* call, bool requireBool) -> std::string {
    const auto* obj = call->getImplicitObjectArgument();
    if (!owner || !obj || ctx.getTypeSize(ctx.getSizeType()) != 64) return {};
    auto* m = dyn_cast<MemberExpr>(obj->IgnoreParenImpCasts());
    if (!m || !isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts())) return {};
    auto* field = dyn_cast<FieldDecl>(m->getMemberDecl());
    if (!field || field->getParent() != owner || field->isMutable()) return {};
    auto* rec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(field->getType()->getAsCXXRecordDecl());
    if (!rec || rec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::vector" ||
        rec->getTemplateArgs().size() != 2 || !call->getMethodDecl() ||
        call->getMethodDecl()->getParent() != rec) return {};
    auto element = rec->getTemplateArgs()[0].getAsType();
    auto* alloc = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        rec->getTemplateArgs()[1].getAsType()->getAsCXXRecordDecl());
    if (!alloc || alloc->getSpecializedTemplate()->getQualifiedNameAsString() != "std::allocator" ||
        (requireBool && !element->isBooleanType())) return {};
    if (!inputs.contains(field) && !input(field, true)) return {};
    sizes = true;
    return inputs.at(field);
  };
  std::map<const ParmVarDecl*, std::string> params;
  unsigned helpers = 0;
  bool inHelper = false, inInvariant = false;
  auto emit = [&](this auto&& self, const Expr* e) -> std::string {
    e = e->IgnoreParens();
    auto t = type(e->getType());
    if (t.empty()) return {};
    if (auto* c = dyn_cast<ImplicitCastExpr>(e)) {
      if (c->getCastKind() == CK_LValueToRValue ||
          (c->getCastKind() == CK_NoOp && t == type(c->getSubExpr()->getType())))
        return self(c->getSubExpr());
      if (c->getCastKind() != CK_IntegralCast && c->getCastKind() != CK_IntegralToBoolean) return {};
      auto inner = self(c->getSubExpr());
      if (inner.empty()) return {};
      return "static_cast<" + t + ">(" + inner + ")";
    }
    if (auto* d = dyn_cast<DeclRefExpr>(e)) {
      if (auto* p = dyn_cast<ParmVarDecl>(d->getDecl()); p && params.contains(p)) return params.at(p);
      if (auto* v = dyn_cast<VarDecl>(d->getDecl()); v && v->isConstexpr()) {
        auto n = e->getIntegerConstantExpr(ctx);
        if (!n || n->getBitWidth() > 64) return {};
        return "static_cast<" + t + ">(" + std::to_string(n->getZExtValue()) + "ULL)";
      }
      if (auto* v = dyn_cast<EnumConstantDecl>(d->getDecl()))
        return "static_cast<" + t + ">(" + std::to_string(v->getInitVal().getZExtValue()) + "ULL)";
      return inputs.contains(d->getDecl()) ? inputs.at(d->getDecl()) : "";
    }
    if (auto* c = dyn_cast<CXXMemberCallExpr>(e)) {
      auto* method = c->getMethodDecl();
      if (!method || !method->getIdentifier() || method->getName() != "size" || c->getNumArgs()) return {};
      return vectorSize(c, false);
    }
    if (auto* call = dyn_cast<CallExpr>(e)) {
      // Preserve evaluation of every argument, including unused ones.
      auto* callee = call->getDirectCallee();
      if (!callee || inHelper || !isa<DeclRefExpr>(call->getCallee()->IgnoreParenImpCasts())) return {};
      callee = callee->getDefinition();
      if (!callee || isa<CXXMethodDecl>(callee) || callee->isVariadic() || callee->hasAttrs() ||
          callee->getNumParams() != call->getNumArgs() || callee->getNumParams() > 8 ||
          callee->getTemplatedKind() != FunctionDecl::TK_NonTemplate) return {};
      auto* block = dyn_cast_or_null<CompoundStmt>(callee->getBody());
      if (!block || block->size() != 1) return {};
      auto* r = dyn_cast<ReturnStmt>(*block->body_begin());
      if (!r || !r->getRetValue()) return {};
      auto name = "helper" + std::to_string(helpers++);
      std::string arguments, signature;
      for (unsigned i = 0; i < call->getNumArgs(); ++i) {
        auto* p = callee->getParamDecl(i);
        auto pt = type(p->getType());
        auto val = self(call->getArg(i));
        if (pt.empty() || val.empty() || p->hasAttrs()) return {};
        if (i) { arguments += ", "; signature += ", "; }
        signature += pt + " x" + std::to_string(i);
        arguments += val;
      }
      for (unsigned i = 0; i < callee->getNumParams(); ++i)
        params.emplace(callee->getParamDecl(i), "x" + std::to_string(i));
      inHelper = true;
      auto value = self(r->getRetValue());
      inHelper = false;
      params.clear();
      if (value.empty()) return {};
      decls += t + " " + name + "(" + signature + ") { return " + value + "; }\n";
      return name + "(" + arguments + ")";
    }
    if (auto* m = dyn_cast<MemberExpr>(e)) {
      if (!isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts())) return {};
      // Project onto directly read fields. All their values are possible
      // here, even if a constructor would normally restrict them.
      auto* field = dyn_cast<FieldDecl>(m->getMemberDecl());
      if (!field || field->getParent() != owner || field->isBitField() || field->isMutable()) return {};
      if (!inputs.contains(field) && !input(field)) return {};
      return inputs.at(field);
    }
    if (auto* n = dyn_cast<IntegerLiteral>(e))
      return "static_cast<" + t + ">(" + std::to_string(n->getValue().getZExtValue()) + "ULL)";
    if (auto* b = dyn_cast<CXXBoolLiteralExpr>(e)) return b->getValue() ? "true" : "false";
    if (auto* u = dyn_cast<UnaryOperator>(e)) {
      if (u->getOpcode() != UO_Minus && u->getOpcode() != UO_LNot && u->getOpcode() != UO_Not) return {};
      auto sub = self(u->getSubExpr());
      if (sub.empty()) return {};
      return "(" + UnaryOperator::getOpcodeStr(u->getOpcode()).str() + sub + ")";
    }
    auto* b = dyn_cast<BinaryOperator>(e);
    if (!b) return {};
    switch (b->getOpcode()) {
      case BO_LAnd: case BO_LOr:
        if (!inInvariant) return {};
        break;
      case BO_Add: case BO_Sub: case BO_Mul: case BO_Div: case BO_Rem:
      case BO_And: case BO_Or: case BO_Xor: case BO_EQ: case BO_NE:
      case BO_LT: case BO_LE: case BO_GT: case BO_GE: break;
      case BO_Shr: {
        auto* shift = dyn_cast<IntegerLiteral>(b->getRHS()->IgnoreParens());
        if (!shift || shift->getValue().uge(ctx.getTypeSize(b->getLHS()->getType()))) return {};
        break;
      }
      default: return {};
    }
    auto lhs = self(b->getLHS()), rhs = self(b->getRHS());
    if (lhs.empty() || rhs.empty()) return {};
    return "(" + lhs + " " + b->getOpcodeStr().str() + " " + rhs + ")";
  };
  std::string pre, post;
  if (owner && !cast<CXXMethodDecl>(&fd)->isConst()) {
    for (auto* method : owner->methods()) {
      if (!hasAnnotation(*method, Annotation::invariant)) continue;
      auto* block = dyn_cast_or_null<CompoundStmt>(method->getBody());
      if (!block || block->size() != 1 || !method->isConst() || !pre.empty()) return {};
      auto* ret = dyn_cast<ReturnStmt>(*block->body_begin());
      if (!ret || !ret->getRetValue()) return {};
      inInvariant = true;
      auto condition = emit(ret->getRetValue());
      inInvariant = false;
      if (condition.empty()) return {};
      decls += "extern \"C\" void __ESBMC_assume(bool);\n"
               "extern \"C\" void __ESBMC_assert(bool, const char*);\n";
      pre = "__ESBMC_assume(" + condition + "); ";
      post = "__ESBMC_assert(" + condition + ", \"receiver invariant\"); ";
    }
  }
  // Each leaf gets a unique return witness. Clone the remaining statements
  // after a branch so a common suffix cannot hide an unreachable arm.
  paths = 0;
  unsigned nodes = 0;
  using Pending = std::vector<const Stmt*>;
  auto statements = [&](this auto&& self, Pending rest) -> std::string {
    if (++nodes > 128 || paths >= 8) return {};
    if (rest.empty() && !isVoid) return {};
    const Stmt* s = rest.empty() ? nullptr : rest.back();
    if (s) rest.pop_back();
    if (auto* block = dyn_cast_or_null<CompoundStmt>(s)) {
      if (block->size() > 32) return {};
      for (auto it = block->body_end(); it != block->body_begin();) rest.push_back(*--it);
      return self(std::move(rest));
    }
    if (auto* branch = dyn_cast_or_null<IfStmt>(s)) {
      if (branch->getInit() || branch->getConditionVariable() || branch->isConstexpr() ||
          branch->isConsteval()) return {};
      auto cond = emit(branch->getCond());
      if (cond.empty()) return {};
      auto taken = rest;
      taken.push_back(branch->getThen());
      if (branch->getElse()) rest.push_back(branch->getElse());
      auto yes = self(std::move(taken));
      auto no = self(std::move(rest));
      if (yes.empty() || no.empty()) return {};
      return "if (" + cond + ") { " + yes + " } else { " + no + " }";
    }
    auto assignment = [&](const Expr* e) -> std::string {
      auto* b = dyn_cast<BinaryOperator>(e->IgnoreParenImpCasts());
      if (!b || b->getOpcode() != BO_Assign || !isa<MemberExpr>(b->getLHS()->IgnoreParens())) return {};
      auto lhs = emit(b->getLHS()), rhs = emit(b->getRHS());
      if (lhs.empty() || rhs.empty()) return {};
      return "(" + lhs + " = " + rhs + ")";
    };
    if (!s || isa<ReturnStmt>(s)) {
      // An early return skips the continuation of its enclosing branches.
      auto* value = s ? cast<ReturnStmt>(s)->getRetValue() : nullptr;
      if (isVoid != (value == nullptr)) return {};
      std::string out;
      if (value) {
        out = emit(value);
        if (out.empty()) out = assignment(value);
        if (out.empty()) return {};
      }
      std::string finish;
      if (!isVoid) finish = result + " answer = " + out + "; ";
      return finish + post + "path = " + std::to_string(++paths) +
             (isVoid ? "; return;" : "; return answer;");
    }
    auto* e = dyn_cast<Expr>(s);
    if (!e) return {};
    if (auto* clean = dyn_cast<ExprWithCleanups>(e)) e = clean->getSubExpr();
    if (auto* call = dyn_cast<CXXMemberCallExpr>(e)) {
      auto* method = call->getMethodDecl();
      if (!method || !method->getIdentifier()) return {};
      if (method->getName() == "clear" && !call->getNumArgs()) {
        auto dst = vectorSize(call, false);
        auto tail = self(std::move(rest));
        if (dst.empty() || tail.empty()) return {};
        return dst + " = 0; " + tail;
      }
      if (method->getName() != "assign" || call->getNumArgs() != 2) return {};
      auto* src = dyn_cast<CXXMemberCallExpr>(call->getArg(0)->IgnoreParenImpCasts());
      auto* temp = dyn_cast<MaterializeTemporaryExpr>(call->getArg(1));
      if (!src || !temp || !isa<CXXBoolLiteralExpr>(temp->getSubExpr()->IgnoreParenImpCasts())) return {};
      auto dst = vectorSize(call, true), count = emit(src);
      if (dst.empty() || count.empty()) return {};
      auto empty = self(rest);
      auto nonempty = self(std::move(rest));
      if (empty.empty() || nonempty.empty()) return {};
      return dst + " = " + count + "; if (" + dst + " == 0) { " + empty + " } else { " + nonempty + " }";
    }
    auto effect = assignment(e);
    if (effect.empty()) return {};
    auto tail = self(std::move(rest));
    if (tail.empty()) return {};
    return effect + "; " + tail;
  };
  auto code = statements(Pending{body});
  if (inputs.empty() || code.empty()) return {};
  if (sizes) {
    // All lengths for arithmetic safety, only bounded initial lengths for witnesses.
    decls += "extern \"C\" void __ESBMC_assume(bool);\n";
    pre = "\n#ifdef PORK_WITNESS_BOUND\n" + sizeBounds + "\n#endif\n" + pre;
  }
  std::string call = "checked(" + args + ");\n";
  if (!isVoid) call = "volatile " + result + " result = " + call + "  (void)result;\n";
  return decls + "static_assert(sizeof(short)==2 && sizeof(int)==4 && sizeof(long)==8 && "
         "sizeof(long long)==8 && __CHAR_BIT__==8);\nstatic int path;\n" +
         result + " checked(" + types + ") { " + pre + code + " }\n"
         "extern \"C\" int pork_cpp_probe() {\n  " + call + "  return 0;\n}\n";
}

// STN-244: a local owner of an array of objects (object arrays); Silver
// reports a model limit for it (SLV-242).
bool localArrayOwner(const OwnershipFacts& owners) {
  const VarDecl* owner = owners.owner();
  const auto* n = owner != nullptr ? dyn_cast<CXXNewExpr>(owner->getInit()->IgnoreParenImpCasts()) : nullptr;
  return n != nullptr && n->isArray() && !n->getAllocatedType()->isArithmeticType();
}

// Experimental ESBMC observer. Include the source unit so internal
// linkage and overloads are resolved in their original context.
bool probeScope(const DeclContext* dc) {
  for (; !dc->isTranslationUnit(); dc = dc->getParent()) {
    if (isa<LinkageSpecDecl>(dc)) continue;
    auto* ns = dyn_cast<NamespaceDecl>(dc);
    if (!ns || ns->isAnonymousNamespace()) return false;
  }
  return true;
}

// Diagnostic only. Omit unreferenced sibling definitions, never their
// declarations. Keep every referenced method, including transitive calls.
std::string probeSource(const FunctionDecl& fd, const SourceManager& sm, const std::string& path,
                        std::vector<std::string>& flags, std::string& domain) {
  const auto* method = dyn_cast<CXXMethodDecl>(&fd);
  if (!method || path.contains('\\')) return {};
  const auto main = sm.getMainFileID();
  std::string text;
  unsigned omitted = 0;
  for (auto* other : method->getParent()->methods()) {
    if (other->getCanonicalDecl() == method->getCanonicalDecl() || !other->getIdentifier() ||
        other->isVirtual() || other->isReferenced() || other->isUsed() || other->hasAttrs() ||
        other->getTemplatedKind() != FunctionDecl::TK_NonTemplate) continue;
    const auto* def = other->getDefinition();
    if (!def || !def->isOutOfLine() || def->isReferenced() || def->isUsed() || def->hasAttrs() ||
        !isa_and_nonnull<CompoundStmt>(def->getBody())) continue;
    auto first = def->getBeginLoc(), last = def->getEndLoc();
    if (!first.isFileID() || !last.isFileID() || sm.getFileID(first) != main || sm.getFileID(last) != main)
      continue;
    if (text.empty()) text = sm.getBufferData(main).str();
    auto begin = sm.getFileOffset(first), end = sm.getFileOffset(last);
    if (end >= text.size() || begin >= end || text[end] != '}' ||
        text.find('#', begin) <= end) continue;
    for (auto i = begin; i <= end; ++i)
      if (text[i] != '\n' && text[i] != '\r') text[i] = ' ';
    ++omitted;
  }
  if (!omitted) return {};
  domain += " [omitted siblings=" + std::to_string(omitted) + "]";
  flags.insert(flags.begin(), {"-I", llvm::sys::path::parent_path(path).str()});
  return "#line 1 \"" + path + "\"\n" + text + "\n";
}

bool cppTarget(const FunctionDecl& fd, const SourceManager& sm) {
  if ((!fd.getIdentifier() && !fd.isOverloadedOperator()) || fd.isMain() || fd.isVariadic() ||
      fd.isDeleted() || fd.isConsteval() || fd.getTemplatedKind() != FunctionDecl::TK_NonTemplate ||
      !sm.isWrittenInMainFile(sm.getExpansionLoc(fd.getLocation()))) return false;
  auto* method = dyn_cast<CXXMethodDecl>(&fd);
  if (method) {
    if (method->getAccess() != AS_public || method->isVirtual() || method->isVolatile() ||
        method->getRefQualifier() != RQ_None || method->isExplicitObjectMemberFunction() ||
        !method->getParent()->getIdentifier() || !probeScope(method->getParent()->getDeclContext())) return false;
  } else if (!probeScope(fd.getDeclContext())) return false;

  return true;
}

std::string cppProbe(const FunctionDecl& fd, const SourceManager& sm, std::string& domain,
                     std::vector<std::string>& flags, bool slice) {
  auto* method = dyn_cast<CXXMethodDecl>(&fd);
  auto scalar = [&fd](QualType t) -> std::string {
    t = t.getCanonicalType().getUnqualifiedType();
    if (!t->isBuiltinType() || (!t->isIntegerType() && !t->isRealFloatingType())) return {};
    return t.getAsString(fd.getASTContext().getPrintingPolicy());
  };
  auto ret = fd.getReturnType()->isVoidType() ? "void" : scalar(fd.getReturnType());
  if (ret.empty()) return {};
  auto file = sm.getFileEntryRefForID(sm.getMainFileID());
  if (!file) return {};
  auto path = scopePath(sm, file->getName().str().c_str());
  if (path.find_first_of("\"\r\n") != std::string::npos) return {};
  std::string code;
  if (slice) code = probeSource(fd, sm, path, flags, domain);
  if (code.empty()) code = "#include \"" + path + "\"\n";
  unsigned next = 0;
  auto input = [&](const std::string& type) {
    std::string arg = "nondet_pork_arg_" + std::to_string(next++) + "()";
    code += "extern \"C\" " + type + " " + arg + ";\n";
    return arg;
  };
  std::string locals;
  auto object = [&](const CXXRecordDecl* record, const std::string& name) -> std::string {
    auto* def = record->getDefinition();
    if (!def || !def->getIdentifier() || !probeScope(def->getDeclContext()) || def->isUnion() ||
        def->getNumBases() || def->isPolymorphic() || isa<ClassTemplateSpecializationDecl>(def)) return {};
    auto type = "::" + def->getQualifiedNameAsString();
    std::string fields;
    if (def->isAggregate()) {
      for (auto* field : def->fields()) {
        auto t = scalar(field->getType());
        if (t.empty() || !field->getIdentifier() || field->isBitField()) return {};
        if (!fields.empty()) fields += ", ";
        fields += input(t);
      }
      domain += " [" + name + "=aggregate]";
    } else {
      bool available = def->needsImplicitDefaultConstructor();
      for (auto* ctor : def->ctors())
        if (ctor->isDefaultConstructor() && !ctor->isDeleted() && ctor->getAccess() == AS_public) available = true;
      if (!available) return {};
      domain += " [" + name + "=default state only]";
    }
    locals += "  " + type + " " + name + "{" + fields + "};\n";
    return type;
  };
  std::string pointer = "*", target = "target", qualifier;
  if (method && !method->isStatic()) {
    auto owner = object(method->getParent(), "receiver");
    if (owner.empty()) return {};
    pointer = owner + "::*";
    target = "(receiver.*target)";
    if (method->isConst()) qualifier = " const";
  }
  std::string types, args;
  bool references = false;
  for (unsigned i = 0; i < fd.getNumParams(); ++i) {
    auto param = fd.getParamDecl(i)->getType();
    auto value = param.getNonReferenceType();
    if (param->isRValueReferenceType() || value.isVolatileQualified()) return {};
    auto t = scalar(value);
    std::string arg = "arg" + std::to_string(i);
    if (t.empty()) {
      auto* record = value->getAsCXXRecordDecl();
      if (!record || (t = object(record, arg)).empty()) return {};
    } else if (param->isReferenceType()) {
      locals += "  " + t + " " + arg + " = " + input(t) + ";\n";
    } else {
      arg = input(t);
    }
    if (param->isReferenceType()) {
      references = true;
      t += value.isConstQualified() ? " const&" : "&";
    }
    if (i) {
      types += ", ";
      args += ", ";
    }
    types += t;
    args += arg;
  }
  if (references) domain += " [distinct reference objects]";
  return code + "extern \"C\" int pork_cpp_probe() {\n" + locals +
         "  using Target = " + ret + " (" + pointer + ")(" + types + ")" + qualifier + ";\n"
         "  auto target = static_cast<Target>(&::" + fd.getQualifiedNameAsString() + ");\n"
         "  (void)" + target + "(" + args + ");\n  return 0;\n}\n";
}

class Visitor : public DynamicRecursiveASTVisitor {
 public:
  Visitor(UnitNotes& notes, ASTContext& ctx, const TrustList& trust, std::optional<TranslateOptions> translate, const LoanOptions& loans, FactsMap& facts, std::vector<StrayRequirement>& stray, const CompilerCode& compiler)
      : notes_(notes), ctx_(ctx), trust_(trust), translate_(translate), loans_(loans), facts_(facts), stray_(stray),
        compiler_(compiler) {
    ShouldVisitTemplateInstantiations = true;
    loanContext_.setImports(loans.imports);
  }

  // Templates klassas per instans (som generics i SPARK): identity<int> och
  // identity<Vec2> är olika funktioner med egna besked.

  // BRZ-6: varje PORK_DEPENDS i TU:n, och de som en funktionskropp äger
  // (allRequirements, för varje definition: också mallmönster och
  // kontraktsfunktioner). Resten står utanför varje kropp (finish()).
  bool VisitCallExpr(CallExpr* c) override {
    if (isRequirementCall(*c)) everyRequirement_.push_back(c);
    return true;
  }

  // STN-186: the initializer of a variable with static storage is
  // code that runs, but no function. When it fills a std::unique_ptr<T> or
  // std::shared_ptr<T> outside the owner model, it is reported as an entry of
  // its own, not stone, and is an origin of T.
  bool VisitVarDecl(VarDecl* v) override {
    if (!v->hasGlobalStorage() || v->isStaticLocal() || v->getInit() == nullptr || v->isTemplated() ||
        v->getDeclContext()->isDependentContext() || isa<VarTemplateSpecializationDecl>(v))
      return true;
    const SourceManager& sm = ctx_.getSourceManager();
    SourceLocation loc = sm.getExpansionLoc(v->getLocation());
    if (pork::library::systemCodeAt(*v, loc)) return true;
    std::string usr = usrOf(*v);
    if (usr.empty()) return true;
    usr = "init:" + usr;
    if (facts_.contains(usr)) return true;
    FunctionFacts f;
    staticOwnerOrigins(*v, trust_, f);
    // STN-199: a conversion to std::function here is a target of its calls
    // that is not stone.
    for (const CXXMethodDecl* op : stdFunctionConversions(nullptr, v->getInit()))
      if (std::string u = usrOf(*op); !u.empty()) f.callableFor.insert(u);
    if (f.rawOwners.empty() && f.ownerConversions.empty() && f.callableFor.empty()) return true;
    PresumedLoc p = sm.getPresumedLoc(loc);
    f.usr = usr;
    f.name = "initializer of '" + v->getQualifiedNameAsString() + "'";
    f.file = p.getFilename();
    f.line = p.getLine();
    f.column = p.getColumn();
    f.path = scopePath(sm, p.getFilename());
    f.local = f.rawOwners.empty() ? std::string("the initializer of a variable with static storage is no function")
                                  : f.rawOwners.begin()->second;
    facts_.emplace(usr, std::move(f));
    return true;
  }

  // STN-217: a constructor inherited with `using Base::Base;` is implicit;
  // the compiler declares it in the derived class where it is used and
  // defines it there ([class.inhctor.init]). The visitor does not enter
  // implicit code, so it is reached from the class.
  bool VisitCXXRecordDecl(CXXRecordDecl* rd) override {
    if (rd->isDependentContext() || !rd->hasDefinition() || rd->getDefinition() != rd) return true;
    for (Decl* d : rd->decls())
      if (auto* c = dyn_cast<CXXConstructorDecl>(d); c != nullptr && c->isImplicit() && c->isInheritingConstructor())
        // One inherited from a library class (a std exception, STN-83) is
        // checked at its call, as before.
        if (const CXXConstructorDecl* base = c->getInheritedConstructor().getConstructor();
            base != nullptr && pork::library::projectDeclaration(*base))
          VisitFunctionDecl(c);
    // SHD-15: for a delivery, the special members the compiler defined for
    // a type of the project (VisitFunctionDecl takes those with a body).
    if (notes_.forDelivery && pork::library::projectDeclaration(*rd))
      for (Decl* d : rd->decls())
        if (auto* m = dyn_cast<CXXMethodDecl>(d); m != nullptr && m->isImplicit() && m->hasBody())
          VisitFunctionDecl(m);
    return true;
  }

  bool VisitFunctionDecl(FunctionDecl* fd) override {
    if (trust_.receipts && !fd->isTemplated() && fd->isExternallyVisible() &&
        pork::library::projectDeclaration(*fd)) {
      auto key = usrOf(*fd);
      if (const auto* entry = trust_.receipts->find(key)) {
        comparedReceipts_.insert(key);
        auto actual = ReceiptTypes(ctx_).collect(*fd);
        const auto& expected = entry->receiptTypes;
        auto compare = [&](const auto& a, const auto& b) {
          for (const auto& [name, value] : a) {
            auto it = b.find(name);
            if (it == b.end() || it->second != value)
              notes_.receiptProblems.try_emplace(
                  key, "receipt mismatch for '" + name + "'" +
                           (name == "target" || name == "signature" || compiler_.porkInclude
                                ? ""
                                : " (a Shield library is compiled with pork's include directory, this program is "
                                  "not: a header that tests for <pork/annotations.hpp> defines the type otherwise)"));
          }
        };
        compare(expected, actual);
        compare(actual, expected);
      }
    }
    // STN-214: the visitor does not enter implicit code; the operator==
    // that a defaulted operator<=> declares is reached from it.
    if (fd->isDefaulted() && !fd->isImplicit() && fd->getOverloadedOperator() == OO_Spaceship)
      if (const auto* rd = dyn_cast<CXXRecordDecl>(fd->getLexicalDeclContext()))
        for (Decl* d : rd->decls()) {
          auto* eq = dyn_cast<FunctionDecl>(d);
          if (const auto* f = dyn_cast<FriendDecl>(d)) eq = dyn_cast_or_null<FunctionDecl>(f->getFriendDecl());
          if (eq != nullptr && eq != fd && eq->isImplicit() && eq->isDefaulted() &&
              eq->getOverloadedOperator() == OO_EqualEqual)
            VisitFunctionDecl(eq);
        }
    if (fd->doesThisDeclarationHaveABody())
      for (const CallExpr* c : allRequirements(*fd)) owned_.insert(c);
    // BRZ-6: placeringen går att pröva på ett mallmönster, också om mallen
    // aldrig instansieras (flödet väntar på instanserna).
    if (fd->doesThisDeclarationHaveABody() && fd->isTemplated()) misplacedInPattern(*fd);
    // STN-214: the operator== that a defaulted operator<=> declares
    // ([class.compare.default]/5) is implicit, but has the body of a
    // written `bool operator==(const T&) const = default;` once used.
    const bool defaultedEquality =
        fd->isImplicit() && fd->isDefaulted() && fd->getOverloadedOperator() == OO_EqualEqual;
    const auto* ctor = dyn_cast<CXXConstructorDecl>(fd);
    const bool inheriting = ctor != nullptr && ctor->isImplicit() && ctor->isInheritingConstructor();  // STN-217
    // SHD-15: for a delivery, the implicit copy, move, destructor and
    // default constructor the compiler defined for a type of the project
    // are code of the product, with a verdict of their own: their body is
    // what Sema wrote (the members' constructors or assignments).
    const auto* method = dyn_cast<CXXMethodDecl>(fd);
    const bool implicitSpecial = notes_.forDelivery && method != nullptr && fd->isImplicit() &&
                                 (isa<CXXConstructorDecl>(fd) || isa<CXXDestructorDecl>(fd) ||
                                  method->isCopyAssignmentOperator() || method->isMoveAssignmentOperator()) &&
                                 !method->getParent()->isLambda();
    if (!fd->doesThisDeclarationHaveABody() ||
        (fd->isImplicit() && !defaultedEquality && !inheriting && !implicitSpecial))
      return true;
    if (fd->isTemplated()) return true;  // mönstret: bara instanserna rapporteras
    if (isContractHelper(*fd)) return true;  // kontraktens hjälpfunktioner

    const SourceManager& sm = ctx_.getSourceManager();
    SourceLocation loc = sm.getExpansionLoc(fd->getLocation());
    if (pork::library::systemCodeAt(*fd, loc)) return true;

    std::string usr = usrOf(*fd);
    if (usr.empty()) return true;
    ODRHash hash;
    hash.AddFunctionDecl(fd);
    // Clang can omit an instantiated body from the declaration hash.
    // Include it explicitly for both cross-unit and receipt comparisons.
    if (fd->isTemplateInstantiation() && fd->getBody()) hash.AddStmt(fd->getBody());
    // SHD-15: an implicit special member has no text of its own; what it
    // does follows from its class, whose definition is hashed instead.
    if (implicitSpecial) hash.AddCXXRecordDecl(method->getParent());
    const unsigned bodyHash = hash.CalculateHash();
    if (notes_.collectNative) {
      auto [it, unique] = notes_.nativeDecisions.try_emplace(usr, nativeInteger(*fd, notes_.nativeMacroOffsets));
      if (!unique) it->second = std::unexpected("duplicate_definition");
    }
    if (auto seen = facts_.find(usr); seen != facts_.end()) {  // inline i header: redan sedd
      // CF7 (granskning 2026-12-04): samma fil med ett annat
      // kompileringskommando (-D) kan ge en annan definition (STN-94).
      if (bodyHash != seen->second.definitionHash && !seen->second.trusted &&
          !hasAnnotation(*fd, Annotation::trusted))
        seen->second.local = "defined differently by two compile commands for the same file (one definition rule)";
      return true;
    }

    PresumedLoc p = sm.getPresumedLoc(loc);
    FunctionFacts f;
    f.usr = usr;
    f.definitionHash = bodyHash;
    if (trust_.writingReceipt && fd->isExternallyVisible())
      if (auto file = sm.getFileEntryRefForID(sm.getFileID(sm.getExpansionLoc(fd->getLocation()))))
        notes_.definitionFiles.emplace(usr, file->getFileEntry().tryGetRealPathName().str());
    if (notes_.forDelivery) {
      ASTNameGenerator names(ctx_);
      for (std::string& name : names.getAllManglings(fd)) notes_.delivery.projectCode.insert(std::move(name));
      if (!isa<CXXConstructorDecl>(fd) && !isa<CXXDestructorDecl>(fd))
        notes_.delivery.projectCode.insert(names.getName(fd));
    }
    // SHD-15: a method, an inline function or a template instance of the
    // project has no symbol of its own in the way a free function has; its
    // linker names (all of them, for a constructor or destructor) go in
    // memberSymbols, so that an object's copy of it is matched with its
    // verdict wherever the builder finds it.
    const bool member = isa<CXXMethodDecl>(fd) || fd->isInlined() || fd->isTemplateInstantiation();
    if (notes_.forDelivery && (!fd->isMain() || fd->getNumParams() == 0) && !fd->hasAttr<AlwaysInlineAttr>()) {
      ASTNameGenerator names(ctx_);
      if (!member) notes_.symbols[names.getName(fd)].insert(usr);
      else if (isa<CXXConstructorDecl, CXXDestructorDecl>(fd))
        for (std::string& name : names.getAllManglings(fd))
          notes_.delivery.memberSymbols[std::move(name)].insert(usr);
      else
        notes_.delivery.memberSymbols[names.getName(fd)].insert(usr);
      // A lambda's call operator has no verdict of its own: its body is read
      // as part of this function, captures included. Its linker names go
      // with this function's usr, so that its row covers the object's code
      // of the lambda. A generic lambda's instances are not recorded.
      //
      // The lambdas stay in the function when each is called right where it
      // is written, or is the initializer of a local variable (not a
      // reference) every use of which is a call of it: no other code can
      // then reach the closure. One lambda that leaves (returned, stored,
      // passed, copied, captured, converted to a function pointer), or a
      // generic one, and none of them stays.
      if (fd->doesThisDeclarationHaveABody()) {
        struct Lambdas : DynamicRecursiveASTVisitor {
          std::vector<const LambdaExpr*> found;
          bool generic = false;
          std::set<const LambdaExpr*> placed;
          std::set<const VarDecl*> vars;
          std::set<const DeclRefExpr*> called;
          std::vector<const DeclRefExpr*> refs;
          bool VisitLambdaExpr(LambdaExpr* l) override {
            if (l->isGenericLambda()) generic = true;
            else found.push_back(l);
            return true;
          }
          bool VisitVarDecl(VarDecl* v) override {
            if (v->getInit() != nullptr && !v->getType()->isReferenceType())
              if (const auto* l = dyn_cast<LambdaExpr>(v->getInit()->IgnoreImplicit())) {
                placed.insert(l);
                vars.insert(v);
              }
            return true;
          }
          bool VisitCXXOperatorCallExpr(CXXOperatorCallExpr* c) override {
            if (c->getOperator() != OO_Call || c->getNumArgs() == 0) return true;
            const Expr* callee = c->getArg(0)->IgnoreImplicit()->IgnoreParens()->IgnoreImplicit();
            if (const auto* l = dyn_cast<LambdaExpr>(callee)) placed.insert(l);
            if (const auto* r = dyn_cast<DeclRefExpr>(callee)) called.insert(r);
            return true;
          }
          bool VisitDeclRefExpr(DeclRefExpr* r) override {
            refs.push_back(r);
            return true;
          }
          bool stay() const {
            return !generic && std::ranges::all_of(found, [&](const LambdaExpr* l) { return placed.contains(l); }) &&
                   std::ranges::all_of(refs, [&](const DeclRefExpr* r) {
                     const auto* v = dyn_cast<VarDecl>(r->getDecl());
                     return v == nullptr || !vars.contains(v) || called.contains(r);
                   });
          }
        } lambdas;
        lambdas.TraverseStmt(fd->getBody());
        const bool stay = lambdas.stay();
        for (const LambdaExpr* l : lambdas.found)
          for (std::string& name : names.getAllManglings(l->getCallOperator())) {
            if (auto [it, fresh] = notes_.delivery.lambdaStays.try_emplace(name, stay); !fresh)
              it->second = it->second && stay;
            notes_.delivery.lambdaWriters[std::move(name)].insert(usr);
          }
      }
      DeliveredFunction& delivered = notes_.delivery.functions[usr];
      bool bad = false;
      llvm::StringRef text = Lexer::getSourceText(
          CharSourceRange::getTokenRange(sm.getExpansionRange(fd->getSourceRange()).getAsRange()), sm,
          ctx_.getLangOpts(), &bad);
      if (!bad) {
        llvm::SHA256 sha;
        sha.update(text);
        delivered.definitionText = llvm::toHex(sha.final(), /*LowerCase=*/true);
      }
      if (auto effect = declaredEffect(*fd); effect && *effect) delivered.declaredEffect = effectText(**effect);
      delivered.calledSymbols = calledSymbols(ctx_, *fd);
      {
        llvm::raw_string_ostream os(delivered.parameters);
        os << "(";
        for (unsigned i = 0; i < fd->getNumParams(); ++i)
          os << (i == 0 ? "" : ", ") << fd->getParamDecl(i)->getType().getAsString(ctx_.getPrintingPolicy());
        os << (fd->isVariadic() ? (fd->getNumParams() == 0 ? "..." : ", ...") : "") << ")";
      }
      if (const auto* body = dyn_cast<CompoundStmt>(fd->getBody()))
        for (const Stmt* stmt : body->body())
          if (const auto* condition = preCondition(stmt)) {
            std::string text;
            llvm::raw_string_ostream os(text);
            condition->printPretty(os, nullptr, ctx_.getPrintingPolicy());
            delivered.preconditions.push_back(os.str());
          }
    }
    if (reservedDefinition(*fd)) notes_.reservedDefinitions.insert(usr);
    f.name = displayName(*fd);
    if (notes_.collectCpp && cppTarget(*fd, sm)) {
      CppProbe probe;
      if (notes_.cppProve) {
        probe.integerProgram = integerProof(*fd, probe.paths, probe.vectorSizes);
      } else {
        probe.flags = notes_.cppFlags;
        probe.program = cppProbe(*fd, sm, probe.domain, probe.flags, notes_.cppSlice.contains(f.name));
      }
      if (!probe.program.empty() || !probe.integerProgram.empty())
        notes_.cppProbes.emplace(usr, std::move(probe));
    }
    f.file = p.getFilename();
    f.line = p.getLine();
    f.column = p.getColumn();
    f.path = scopePath(sm, p.getFilename());
    if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && !md->getParent()->isLambda()) {
      const CXXRecordDecl* rd = md->getParent();
      const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
      f.record = spec != nullptr ? spec->getSpecializedTemplate()->getQualifiedNameAsString()
                                 : rd->getQualifiedNameAsString();
    }
    // STN-228: callable from another unit, with this body.
    f.exported = [&] {
      if (!fd->isExternallyVisible() || fd->isInlined() || fd->isConstexpr()) return false;
      if (fd->isTemplateInstantiation() && fd->getTemplateSpecializationKind() != TSK_ExplicitInstantiationDefinition)
        return false;
      const auto* md = dyn_cast<CXXMethodDecl>(fd);
      return md == nullptr || (!md->getParent()->isLambda() && !md->getParent()->isLocalClass());
    }();
    if (f.exported) {
      PrintingPolicy pp = ctx_.getPrintingPolicy();
      pp.FullyQualifiedName = true;
      pp.SuppressScope = false;
      pp.PrintAsCanonical = true;
      f.signature = fd->getType().getAsString(pp);
      if (trust_.writingReceipt) {
        f.receiptTypes = ReceiptTypes(ctx_).collect(*fd);
        ASTNameGenerator names(ctx_);
        f.symbols = isa<CXXConstructorDecl, CXXDestructorDecl>(fd) ? names.getAllManglings(fd)
                                                                   : std::vector<std::string>{names.getName(fd)};
      }
    }
    // SLV-250: the names its frame has in the .su files; a pattern is not
    // emitted.
    if (notes_.linkNames && !fd->isDependentContext()) {
      ASTNameGenerator names(ctx_);
      f.linkNames = isa<CXXConstructorDecl, CXXDestructorDecl>(fd) ? names.getAllManglings(fd)
                                                                   : std::vector<std::string>{names.getName(fd)};
    }
    f.required = hasAnnotation(*fd, Annotation::stone);
    if (const FunctionTemplateDecl* pt = fd->getPrimaryTemplate()) f.patternUsr = usrOf(*pt);
    f.trusted = hasAnnotation(*fd, Annotation::trusted);
    f.noAlloc = hasAnnotation(*fd, Annotation::noAlloc) ||
                (fd->getPrimaryTemplate() != nullptr &&
                 hasAnnotation(*fd->getPrimaryTemplate()->getTemplatedDecl(), Annotation::noAlloc));
    if (!f.trusted) f.allocEvents = allocationEvents(*fd, trust_);  // STN-270
    f.isConsteval = fd->isConsteval();
    f.replacesAllocation = fd->isReplaceableGlobalAllocationFunction();
    // STN-188: what the whole program checks about composition roots.
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(fd); ctor != nullptr && fd->hasBody()) {
      f.rootBinding = rootConstructorProblem(*ctor).value_or("");
      f.rootBinds = f.rootBinding.empty();
    }
    if (fd->hasBody()) {
      struct Vars : DynamicRecursiveASTVisitor {
        std::vector<const VarDecl*> vars;
        bool VisitVarDecl(VarDecl* v) override {
          vars.push_back(v);
          return true;
        }
      } vars;
      vars.TraverseStmt(fd->getBody());
      for (const VarDecl* v : vars.vars)
        if (std::optional<RootForm> form = rootCandidate(*v, ctx_); form && rootLoans(*form))
          if (const CXXConstructorDecl* c = form->construct->getConstructor(); c->getDefinition() == nullptr)
            if (std::string u = usrOf(*c); !u.empty()) f.rootConstructors.insert(u);
    }
    if ((isa<CXXConstructorDecl>(fd) || isa<CXXDestructorDecl>(fd)) && fd->hasBody())
      f.warnings = constructionCallWarnings(*fd, sm);
    if (const auto* body = dyn_cast_or_null<CompoundStmt>(fd->getBody())) {
      const bool allowThis = !isa<CXXConstructorDecl>(fd);
      for (const Stmt* st : body->body()) {
        const auto* bound = proofCondition(st);
        if (!bound || ctranslate::validProofCondition(bound, ctx_, allowThis)) continue;
        PresumedLoc p = sm.getPresumedLoc(sm.getExpansionLoc(st->getBeginLoc()));
        if (p.isValid())
          f.warnings.push_back({p.getFilename(), p.getLine(), p.getColumn(),
                                "PORK_PROVED_FOR ignored: " + ctranslate::proofConditionProblem(bound, ctx_, allowThis)});
      }
      // A trusted body is not analysed: a PORK_PRE or PORK_POST in it is
      // neither checked at the calls nor assumed by the callers, which need
      // a C contract. Say so, so that no one takes it for the contract.
      if (hasAnnotation(*fd, Annotation::trusted))
        for (const Stmt* st : body->body()) {
          const char* what = exceptionalExit(st) ? "PORK_THROWS_IF" :
                             preCondition(st) ? "PORK_PRE" : postCondition(st) ? "PORK_POST" : nullptr;
          if (what == nullptr) continue;
          PresumedLoc p = sm.getPresumedLoc(sm.getExpansionLoc(st->getBeginLoc()));
          if (p.isValid())
            f.warnings.push_back({p.getFilename(), p.getLine(), p.getColumn(),
                                  std::string(what) + " in the trusted function '" + fd->getQualifiedNameAsString() +
                                      "' is not used: give its contract in a --contracts file"});
        }
    }
    if (const auto* md = dyn_cast<CXXMethodDecl>(fd)) {
      std::vector<const CXXMethodDecl*> todo(md->begin_overridden_methods(), md->end_overridden_methods());
      while (!todo.empty()) {
        const CXXMethodDecl* base = todo.back();
        todo.pop_back();
        if (std::string u = usrOf(*base); !u.empty() && f.overrides.insert(u).second)
          todo.insert(todo.end(), base->begin_overridden_methods(), base->end_overridden_methods());
      }
    }
    for (const CXXMethodDecl* op : stdFunctionConversions(fd))  // STN-199
      if (std::string u = usrOf(*op); !u.empty()) f.callableFor.insert(u);
    {  // STN-200
      CallableUses cu = callableUses(*fd);
      f.keptCallables = std::move(cu.kept);
      for (const auto& [i, callee, j] : cu.flows)
        f.callableFlows.push_back({i, usrOf(*callee->getCanonicalDecl()), j});
      for (const auto& [callee, j] : cu.borrowed)
        f.borrowedCallables.push_back({usrOf(*callee->getCanonicalDecl()), callee->getQualifiedNameAsString(), j});
    }
    if (isInterfaceContract(*fd))
      if (const CXXMethodDecl* m = contractedMethod(*fd)) f.contractFor = usrOf(*m);
    // Kontraktsinledningen som översättaren läser den: PORK_PRE, PORK_POST
    // och PORK_DEPENDS i valfri ordning (STN-56 ser hela inledningen).
    const bool collectPost = translate_ && translate_->gold;
    // SLV-249: a declared exit, wherever it stands (a misplaced one is
    // rejected by Stone): no consumer may treat the function as normal-only.
    if (const auto* body = dyn_cast_or_null<CompoundStmt>(fd->getBody()))
      f.declaresExit = std::ranges::any_of(body->body(), [](const Stmt* st) { return exceptionalExit(st).has_value(); });
    if (const auto* body = dyn_cast_or_null<CompoundStmt>(fd->getBody());
        body != nullptr && (isa<CXXMethodDecl>(fd) || collectPost))
      for (const Stmt* st : body->body()) {
        if (exceptionalExit(st) || proofCondition(st) || flowRequirement(st) != nullptr ||
            assertMacro(st, ctx_.getSourceManager(), ctx_.getLangOpts()) ||
            disabledAssert(st, ctx_.getSourceManager(), ctx_.getLangOpts()))
          continue;
        const bool post = postCondition(st).has_value();
        if (!post && preCondition(st) == nullptr && unchangedValue(st) == nullptr) break;
        if (isa<CXXMethodDecl>(fd)) f.declContract = true;
        if (!collectPost) break;
        if (post) {
          f.declaresPost = true;
          break;
        }
      }
    // BRZ-6: varje krav i funktionen, och om något står utanför inledningen.
    bool misplacedExit = false;
    if (fd->hasBody()) {
      const auto requirements = allRequirements(*fd, &misplacedExit);
      f.declaresDepends = !requirements.empty();
      const FunctionDecl* pattern = fd->getTemplateInstantiationPattern();
      for (const CallExpr* c : misplacedRequirements(*fd, requirements))
        f.misplacedAt.insert(occurrenceOf(c, pattern != nullptr ? usrOf(*pattern) : std::string()));
      f.misplacedDepends = !f.misplacedAt.empty();
    }
    // STN-131: kod som en annan kompilator ser annorlunda.
    if (!f.trusted && !loans_.allReasons) {
      CompilerDependence dep(ctx_.getSourceManager(), compiler_);
      f.local = dep.of(*fd);
      f.declHashes = dep.declHashes();
    }
    if (!f.trusted && loans_.allReasons) {
      CompilerDependence dep(ctx_.getSourceManager(), compiler_);
      f.reasons = dep.all(*fd);
      if (!f.reasons.empty()) f.local = f.reasons.front();
      f.declHashes = dep.declHashes();
    }
    if (!f.trusted && !f.local && misplacedExit)
      f.local = "PORK_THROWS_IF must come before all other statements";
    if (!f.trusted && !f.local) f.local = alignmentProblem(*fd);
    if (notes_.stoneStrict && !f.trusted && (!f.local || loans_.allReasons)) {
      if (auto problem = strictConversionProblem(*fd)) {
        if (loans_.allReasons) f.reasons.push_back(*problem);
        if (!f.local) f.local = *problem;
      }
    }
    // STN-251 after the other rules, so that a rule of its own gives its
    // reason; the pragma is noted for the other units either way.
    std::optional<std::string> unknownPragmaReason;
    if (!f.trusted) unknownPragmaReason = unknownPragma(*fd, notes_.pragmas);
    if (unknownPragmaReason) notes_.pragmaRejects[usr] = *unknownPragmaReason;
    auto unknownToStone = [&] {
      if (f.trusted || f.local) return;
      f.local = unknownAttribute(*fd, notes_.pragmas);
      if (!f.local) f.local = unknownPragmaReason;
      if (f.local && loans_.allReasons) f.reasons.push_back(*f.local);
    };
    // Keep only stable identifiers past the lifetime of this AST.
    if (((notes_.multipleUnits && fd->isExternallyVisible()) || !f.overrides.empty()) &&
        !f.trusted && !f.local &&
        !isa<CXXConstructorDecl, CXXDestructorDecl>(fd) && mayReturnNormally(*fd))
      notes_.normalExits.insert(usr);
    // Closed regions have no externally visible pointer parameters,
    // aliases or results. The region proof checks every operation and
    // hands the ordinary dependency pass all direct calls.
    // STN-244: a form local ownership does not cover keeps the ordinary
    // reason, with this one after it.
    std::optional<std::string> ownershipFailure;
    if (!f.trusted && !f.local && !declaredNoReturn(*fd)) {
      std::vector<const FunctionDecl*> direct;
      std::string reason;
      const bool region = cStorage(*fd, direct, reason) || closedRegion(*fd, direct);
      // A lifetime error in a covered form keeps this rule's reason alone.
      if (!reason.empty() && cStorageForm(reason)) ownershipFailure = "local ownership: " + reason;
      if (!reason.empty() && !cStorageForm(reason)) {
        f.local = "local ownership: " + reason;
        if (loans_.mode == LoanMode::report) f.rulesRejected = true;
        if (loans_.allReasons) f.reasons.push_back(*f.local);
      }
      if (region && reason.empty()) {
        f.localOwnership = true;
        for (const auto* target : direct) {
          const auto name = target->getQualifiedNameAsString();
          f.callees.emplace(usrOf(*target), Callee{name, name});
        }
        unknownToStone();
        f.flow.emplace().unsupported = "closed ownership region";
        if (translate_) f.c = std::unexpected(std::string(kModelLimit) + "closed ownership region");
        facts_.emplace(usr, std::move(f));
        return true;
      }
    }
    // STN-179, STN-180: what the method does with *this is the loan model's.
    const auto* selfMethod = dyn_cast<CXXMethodDecl>(fd);
    SelfUse selfUse = SelfUse::unknown;
    if (!f.trusted && selfMethod != nullptr && objectMember(selfMethod) &&
        !isa<CXXConstructorDecl, CXXDestructorDecl>(selfMethod))
      selfUse = !loanContext_.writesSelf(*fd)   ? SelfUse::readsOnly
                : !loanContext_.lendsSelf(*fd) ? SelfUse::writesOnly
                                               : SelfUse::unknown;
    const auto& owners = loanContext_.ownership(*fd);
    if (!f.trusted && (owners.owner() || owners.transfers())) f.localOwnership = true;
    if (!f.trusted && owners.transfers()) {
      if (owners.consumes()) f.ownershipContract = "requires exclusive ownership of the first argument";
      if (owners.produces()) f.ownershipContract = "requires an owner for the returned allocation";
      for (const auto* target : owners.callees()) f.ownershipCalls.insert(usrOf(*target));
      for (const auto* target : owners.lends()) f.lendCalls.emplace(usrOf(*target), target->getQualifiedNameAsString());
    }
    if (!f.trusted && !f.local && owners.failure && owners.lifetime) f.local = owners.failure;
    if (!f.trusted && !f.local && owners.failure && !owners.lifetime && !ownershipFailure)
      ownershipFailure = owners.failure;
    if (!f.trusted && !f.local) {  // betrodd: kroppen ignoreras
      std::vector<std::string> rules;
      f.local = checkFunction(*fd, trust_, f.callees, f.assumedTypes, &f.dispatchCalls, &loans_.summaries,
                              &f.writesHidden, &f.readOnlyCalls, &f.outCalls, loans_.allReasons ? &rules : nullptr,
                              selfUse, &f, owners);
      f.reasons.insert(f.reasons.end(), rules.begin(), rules.end());
      unknownToStone();
    } else if (!f.trusted && loans_.allReasons) {
      // The preprocessor rejected it: the rules run only for the list, with
      // their own maps, so that no fact the verdicts use changes.
      std::vector<std::string> rules;
      Assumptions types;
      (void)checkFunction(*fd, trust_, f.laterCallees, types, nullptr, &loans_.summaries, nullptr, nullptr, nullptr,
                          &rules, selfUse);
      f.reasons.insert(f.reasons.end(), rules.begin(), rules.end());
    }
    if (ownershipFailure && !f.trusted) {
      // Without an ordinary reason the failure alone (the form is still not covered).
      f.local = f.local ? *f.local + "; " + *ownershipFailure : *ownershipFailure;
      if (loans_.allReasons) f.reasons.push_back(*ownershipFailure);
    }
    if (!f.trusted) f.paramInit = parameterInitialization(*fd, &loans_.summaries, &f.paramWrites);
    if (!f.trusted && translate_) {  // SLV-43
      auto sites = caughtThrows(*fd);
      f.caughtThrows = std::move(sites.thrown);
      f.caughtModeledThrows = std::move(sites.modeled);
    }
    if (!f.trusted) ownerOrigins(*fd, trust_, f);
    if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && objectMember(md)) classShape(*md, trust_, f);
    if (!f.trusted) {
      // Stone kräver att både reglerna och modellen godkänner (docs/stone_model.md).
      Reason model = loanContext_.check(*fd);
      // Över enheter: underkänd bara för att en unique_ptr& till en
      // funktion i en annan enhet kan tömmas? Då villkor i stället (kärnan).
      if (model && !f.local)
        if (auto kept = loanContext_.checkAssumingKept(*fd)) {
          model = std::nullopt;
          for (const KeptOwnerCall& k : *kept)
            (k.nothingRequired ? f.unrequiredCalls : f.keptCalls).push_back({usrOf(*k.callee), k.index, k.what, std::nullopt});
        }
      if (loans_.mode == LoanMode::report) {
        f.loans = model;
        f.rulesRejected = f.local.has_value();
      }
      // Preserve the release and use locations even when a binding rule
      // independently rejects the same reference.
      if (model && owners.owner() && model->starts_with("local ownership: ")) {
        if (loans_.allReasons) f.reasons.insert(f.reasons.begin(), *model);
        f.local = *model;
      } else if (model) {
        if (loans_.allReasons) f.reasons.push_back("loans: " + *model);
        if (!f.local) f.local = "loans: " + *model;
      }
      // STN-207: a message of a queue port is valid only during the call.
      if (const auto* md = dyn_cast<CXXMethodDecl>(fd); !f.local && !model && md != nullptr)
        if (const CXXRecordDecl* q = queuePortOf(*md, trust_))
          if (std::optional<int> k = loanContext_.keptParameter(*fd))
            f.local = *k < 0 ? "cannot tell whether it keeps a loan of a message of the queue port '" +
                                   q->getQualifiedNameAsString() + "' after the call (STN-207)"
                             : "keeps a loan of '" + fd->getParamDecl(*k)->getNameAsString() +
                                   "' after the call: a message of the queue port '" + q->getQualifiedNameAsString() +
                                   "' is valid only during the call (STN-207)";
      if (!f.local) f.requirements = loanContext_.requirements(*fd);
      for (const auto& [line, column] : loanContext_.endsLeftToSilver(*fd))
        f.notes.push_back({line, column,
                           "the position a std algorithm returned may be the end of its range: Stone leaves that "
                           "to Silver, as for a class iterator (STN-39)"});
      if (!f.local && owners.consumes())
        f.requirements.push_back("exclusive ownership of the first argument");
      // STN-234: what the callers give a function pointer parameter whose
      // targets are not known.
      if (!f.local)
        for (const ParmVarDecl* p : fd->parameters())
          if (p->getType()->isFunctionPointerType() && openFunctionPointer(*p))
            f.requirements.push_back(
                (p->getName().empty() ? "parameter " + std::to_string(p->getFunctionScopeIndex() + 1)
                                      : "'" + p->getNameAsString() + "'") +
                " is a Stone function that does not throw");
      if (!f.local) f.keptOwners = loanContext_.keptOwnerParams(*fd);
      if (!f.local) f.unrequiredParams = loanContext_.unrequiredParams(*fd);
      // STN-62, over units: the summary for callers in other units; only of
      // a function that is accepted here and defined once in the program
      // (not inline, so that it is the body that runs). An instance of a
      // template only from an explicit instantiation definition (`template
      // int f<int>(int);`): another unit has at most the declaration
      // (`extern template`), or makes its own instance, which uses its own.
      auto once = [&] {
        if (f.local || fd->isInlined() || fd->isConstexpr()) return false;
        if (fd->isTemplateInstantiation() &&
            fd->getTemplateSpecializationKind() != TSK_ExplicitInstantiationDefinition)
          return false;
        const auto* md = dyn_cast<CXXMethodDecl>(fd);
        return md == nullptr || (!md->getParent()->isLambda() && !md->getParent()->isLocalClass());
      };
      if (once()) f.loanSummary = loanContext_.exportSummary(*fd);
      f.loanSummariesWanted = loanContext_.wanted(*fd);
    }
    if (translate_ && !f.trusted && !f.local && !f.isConsteval) {
      // The proof planner checks this model limit for the function itself
      // and for every translation that depends on its body.
      if (!supportedProofTarget(ctx_)) {
        auto reason = std::string(kModelLimit) + "target ABI does not fit the model (requires LP64 with signed 32-bit wchar_t and extended long double)";
        notes_.proofLimits.emplace(usr, reason);
        f.c = std::unexpected(reason);
      } else if (const char* flag = unsupportedProofLayout(ctx_.getLangOpts())) {
        auto reason = std::string(kModelLimit) + "target ABI does not fit the model with " + flag;
        notes_.proofLimits.emplace(usr, reason);
        f.c = std::unexpected(reason);
      } else if (const char* flag = unsupportedFloatingMode(*fd); flag && FloatingUse{}.function(*fd)) {
        auto reason = std::string(kModelLimit) + "floating-point arithmetic does not fit the model with " + flag;
        notes_.proofLimits.emplace(usr, reason);
        f.c = std::unexpected(reason);
      } else if (owners.reset() || localArrayOwner(owners))  // STN-244: Silver translates the others (SLV-242)
        f.c = std::unexpected(std::string(kModelLimit) + "local ownership does not fit the model");
      else {
        const auto params = loanContext_.nonNullParams(*fd);
        auto options = *translate_;
        if (owners.transfers()) options.localOwnership = &owners;  // SLV-242
        f.c = translateToC(*fd, options, params);
        if (translate_->retryGrowth) {
          auto retry = options;
          retry.vectorGrowth = retry.retryGrowth;
          // Cross-unit step summaries were translated for the first capacity.
          retry.steps = translate_->retrySteps;
          f.retryC = std::make_shared<const std::expected<CFunction, std::string>>(translateToC(*fd, retry, params));
        }
      }
    }
    // Flödet behövs för Bronze-kraven (BRZ-5) också utan --flow.
    if (!f.trusted) {
      f.flow = buildFlowGraph(*fd, &loans_.summaries);
      if (owners.transfers() && f.flow && f.flow->unsupported.empty())
        f.flow->unsupported = "local ownership effects";
    }
    facts_.emplace(usr, std::move(f));
    return true;
  }

 private:
  UnitNotes& notes_;
  ASTContext& ctx_;
  const TrustList& trust_;
  std::optional<TranslateOptions> translate_;
  const LoanOptions& loans_;
 public:
  // Efter genomgången: kraven ingen kropp äger, där de står.
  std::set<std::string> comparedReceipts_;
  void finish() {
    // A call must not inherit a receipt if its declaration was skipped.
    if (trust_.receipts)
      for (const auto& [usr, f] : facts_)
        for (const auto* calls : {&f.callees, &f.laterCallees})
          for (const auto& [key, c] : *calls)
            if (!comparedReceipts_.contains(key) && trust_.receipts->find(key))
              notes_.receiptProblems.try_emplace(key, "receipt has no checked declaration for '" + c.name + "'");
    const SourceManager& sm = ctx_.getSourceManager();
    for (const CallExpr* c : everyRequirement_) {
      if (owned_.contains(c)) continue;
      SourceLocation loc = sm.getExpansionLoc(c->getBeginLoc());
      if (pork::library::systemLocation(sm, loc)) continue;
      PresumedLoc p = sm.getPresumedLoc(loc);
      stray_.push_back({p.getFilename(), p.getLine(), p.getColumn(), placeOf(*c), "is outside a function body", false,
                        occurrenceOf(c, ""), scopePath(sm, p.getFilename())});
    }
  }

 private:
  // Kraven i kroppen som inte står i kontraktsinledningen.
  static std::vector<const CallExpr*> misplacedRequirements(const FunctionDecl& fd,
                                                            const std::vector<const CallExpr*>& requirements) {
    std::vector<const CallExpr*> leading = leadingRequirements(fd), out;
    for (const CallExpr* c : requirements)
      if (std::ranges::find(leading, c) == leading.end()) out.push_back(c);
    return out;
  }

  // Den verkliga filen (inte #line) och byteoffseten, med mallens usr först.
  std::string occurrenceOf(const CallExpr* c, const std::string& templateUsr) const {
    const SourceManager& sm = ctx_.getSourceManager();
    SourceLocation loc = sm.getExpansionLoc(c->getBeginLoc());
    std::string file;
    if (OptionalFileEntryRef fe = sm.getFileEntryRefForID(sm.getFileID(loc))) {
      file = fe->getFileEntry().tryGetRealPathName().str();
      if (file.empty()) file = fe->getName().str();
    }
    return templateUsr + '@' + file + ':' + std::to_string(sm.getFileOffset(loc));
  }

  void misplacedInPattern(const FunctionDecl& fd) {
    const SourceManager& sm = ctx_.getSourceManager();
    for (const CallExpr* c : misplacedRequirements(fd, allRequirements(fd))) {
      SourceLocation loc = sm.getExpansionLoc(c->getBeginLoc());
      if (pork::library::systemLocation(sm, loc)) continue;
      PresumedLoc p = sm.getPresumedLoc(loc);
      stray_.push_back({p.getFilename(), p.getLine(), p.getColumn(), "the body of '" + displayName(fd) + "'",
                        "must come before all other statements", true, occurrenceOf(c, usrOf(fd)),
                        scopePath(sm, p.getFilename())});
    }
  }

  // Den närmaste deklarationen kravet står i, för meddelandet.
  std::string placeOf(const CallExpr& c) {
    DynTypedNodeList parents = ctx_.getParents(c);
    for (int depth = 0; !parents.empty() && depth < 1000; ++depth) {
      const DynTypedNode& n = parents[0];
      if (const auto* d = n.get<Decl>()) {
        if (const auto* pd = dyn_cast<ParmVarDecl>(d)) {
          std::string of;
          if (const auto* f = dyn_cast_or_null<FunctionDecl>(pd->getDeclContext())) of = " of '" + displayName(*f) + "'";
          return "the default argument of parameter '" + pd->getNameAsString() + "'" + of;
        }
        if (const auto* fd = dyn_cast<FieldDecl>(d)) return "the initializer of field '" + fd->getQualifiedNameAsString() + "'";
        if (const auto* vd = dyn_cast<VarDecl>(d)) return "the initializer of variable '" + vd->getQualifiedNameAsString() + "'";
        if (const auto* ec = dyn_cast<EnumConstantDecl>(d)) return "the initializer of enumerator '" + ec->getQualifiedNameAsString() + "'";
        if (isa<StaticAssertDecl>(d)) return "a static_assert";
        if (const auto* nd = dyn_cast<NamedDecl>(d)) return "the declaration of '" + nd->getQualifiedNameAsString() + "'";
        return "a declaration";
      }
      parents = ctx_.getParents(n);
    }
    return "a declaration";
  }

  FactsMap& facts_;
  std::vector<StrayRequirement>& stray_;
  const CompilerCode& compiler_;
  std::vector<const CallExpr*> everyRequirement_;
  std::set<const CallExpr*> owned_;
  LoanContext loanContext_{loans_.summaries, loans_.dumpSummaries};  // Summaries for this translation unit.
};

class Consumer : public SemaConsumer {
  // STN-173: en trust-rad `view U S` som U bryter mot är ett fel.
  void checkViewLines(ASTContext& ctx) {
    struct Records : DynamicRecursiveASTVisitor {
      Records() { ShouldVisitTemplateInstantiations = true; }
      std::vector<CXXRecordDecl*> out;
      bool VisitCXXRecordDecl(CXXRecordDecl* rd) override {
        if (rd->isThisDeclarationADefinition() && !rd->isDependentContext()) out.push_back(rd);
        return true;
      }
    } records;
    records.TraverseDecl(ctx.getTranslationUnitDecl());
    DiagnosticsEngine& diag = ctx.getDiagnostics();
    unsigned id = diag.getCustomDiagID(DiagnosticsEngine::Error,
                                       "pork: the trust file line 'view %0 %1' does not hold: %2 (STN-173)");
    std::set<const CXXRecordDecl*> done;
    for (CXXRecordDecl* rd : records.out) {
      if (!done.insert(rd->getCanonicalDecl()).second) continue;
      auto it = trust_.views.find(view_detail::viewName(*rd));
      if (it == trust_.views.end()) continue;
      std::string problem;
      if (!viewOf(*rd, trust_, &problem) && !problem.empty())
        diag.Report(rd->getLocation(), id) << it->first << it->second << problem;
    }
  }

  // STN-259: a pork mark stands where a rule reads it. An unknown pork
  // annotation, or a mark on a declaration, statement or type no rule
  // reads it on, is an error at the mark: it would otherwise be accepted
  // without effect. Not in system headers.
  void checkMarkPlacement(ASTContext& ctx) {
    struct Marks : DynamicRecursiveASTVisitor {
      const SourceManager& sm;
      DiagnosticsEngine& diag;
      unsigned id;
      Marks(const SourceManager& s, DiagnosticsEngine& d, unsigned i) : sm(s), diag(d), id(i) {}
      bool mine(SourceLocation at) const { return at.isValid() && !pork::library::systemLocation(sm, at); }
      bool VisitDecl(Decl* d) override {
        for (const auto* a : d->specific_attrs<AnnotateAttr>())
          if (mine(a->getLocation()))
            if (auto why = markWithoutEffect(*d, *a)) diag.Report(a->getLocation(), id) << *why;
        return true;
      }
      // A lambda's class is implicit, and the walk does not visit its call
      // operator as a declaration.
      bool VisitLambdaExpr(LambdaExpr* l) override {
        if (const FunctionTemplateDecl* t = l->getDependentCallOperator()) VisitDecl(t->getTemplatedDecl());
        else if (CXXMethodDecl* op = l->getCallOperator()) VisitDecl(op);
        return true;
      }
      bool VisitAttributedStmt(AttributedStmt* st) override {
        for (const Attr* a : st->getAttrs())
          if (mine(a->getLocation()) && porkMark(*a))
            diag.Report(a->getLocation(), id) << "a pork mark on a statement has no effect";
        return true;
      }
      bool VisitAttributedTypeLoc(AttributedTypeLoc tl) override {
        if (const Attr* a = tl.getAttr(); a != nullptr && mine(a->getLocation()) && porkMark(*a))
          diag.Report(a->getLocation(), id) << "a pork mark on a type has no effect";
        return true;
      }
    };
    DiagnosticsEngine& diag = ctx.getDiagnostics();
    Marks marks(ctx.getSourceManager(), diag, diag.getCustomDiagID(DiagnosticsEngine::Error, "pork: %0 (STN-259)"));
    marks.TraverseDecl(ctx.getTranslationUnitDecl());
  }

  // STN-258: a PORK_EFFECT that does not hold (on a function pork
  // analyses, an unknown word, a form it cannot say) is an error at the mark.
  void checkEffectMarks(ASTContext& ctx) {
    struct Functions : DynamicRecursiveASTVisitor {
      std::vector<FunctionDecl*> out;
      bool VisitFunctionDecl(FunctionDecl* fd) override {
        if (fd->isFirstDecl() && !fd->isDependentContext()) out.push_back(fd);
        return true;
      }
    } functions;
    functions.TraverseDecl(ctx.getTranslationUnitDecl());
    DiagnosticsEngine& diag = ctx.getDiagnostics();
    unsigned id = diag.getCustomDiagID(DiagnosticsEngine::Error, "pork: %0 (STN-258)");
    for (FunctionDecl* fd : functions.out)
      if (auto effect = declaredEffect(*fd); effect && !*effect)
        diag.Report(effectMarks(*fd).front().at, id) << effect->error();
  }

 public:
  Consumer(const TrustList& trust, std::optional<TranslateOptions> translate, const LoanOptions& loans, FactsMap& facts,
           std::vector<StrayRequirement>& stray, const CompilerCode& compiler, UnitNotes& names)
      : trust_(trust), translate_(translate), loans_(loans), facts_(facts), stray_(stray), compiler_(compiler),
        names_(names) {}
  void InitializeSema(Sema& sema) override { sema_ = &sema; }
  void ForgetSema() override { sema_ = nullptr; }
  // SLV-19: a member of a class template is instantiated only where it is
  // used, and nothing calls pork_invariant; without its body Silver can
  // neither assume nor check the invariant of Box<int>. Queue it as soon as
  // a specialization is instantiated. Sema instantiates what is queued (and
  // what that needs) at the end of the unit, before it looks for unused
  // functions, so a helper that only the invariant calls counts as used
  // (-Wunused-function), as with an explicit instantiation. An invariant
  // that does not compile for a specialization is a compilation error.
  void HandleTagDeclDefinition(TagDecl* d) override {
    auto* rd = dyn_cast<ClassTemplateSpecializationDecl>(d);
    if (sema_ == nullptr || rd == nullptr || rd->isDependentContext()) return;
    for (CXXMethodDecl* m : rd->methods())
      if (!m->hasBody() && m->getTemplateInstantiationPattern() != nullptr && hasAnnotation(*m, Annotation::invariant))
        sema_->PendingInstantiations.emplace_back(m, m->getLocation());
  }
  void HandleTranslationUnit(ASTContext& ctx) override {
    // Efter ett kompileringsfel är AST:n ofullständig (typer saknas): den
    // analyseras inte, och körningen slutar med "compilation failed".
    if (ctx.getDiagnostics().hasErrorOccurred()) return;
    checkViewLines(ctx);
    checkEffectMarks(ctx);
    checkMarkPlacement(ctx);
    if (ctx.getDiagnostics().hasErrorOccurred()) return;
    collectTypeNames(ctx);
    if (names_.linkNames) names_.stackGraph = pork::collectStackGraph(ctx);  // SLV-251
    names_.crtpBreaks = crtpBreaks(ctx);
    {  // STN-45: marks on declarations whose body this unit does not have.
      struct Marks : DynamicRecursiveASTVisitor {
        UnitNotes& names;
        Sema* sema;
        Marks(UnitNotes& n, Sema* s) : names(n), sema(s) { ShouldVisitTemplateInstantiations = true; }
        // Resolve deferred cleanup promises while Sema still owns this AST.
        bool VisitCXXNewExpr(CXXNewExpr* expr) override {
          if (!sema || expr->isTypeDependent() || expr->getAllocatedType()->isDependentType() ||
              pork::library::systemLocation(sema->getSourceManager(), expr->getExprLoc())) return true;
          const auto* rd = expr->getAllocatedType()->getAsCXXRecordDecl();
          if (!rd || !rd->hasDefinition() || rd->isDependentContext()) return true;
          const auto* dtor = rd->getDefinition()->getDestructor();
          if (!dtor || dtor->isDeleted() || dtor->isTrivial()) return true;
          const auto* proto = dtor->getType()->getAs<FunctionProtoType>();
          if (proto && isUnresolvedExceptionSpec(proto->getExceptionSpecType()))
            sema->ResolveExceptionSpec(expr->getExprLoc(), proto);
          return true;
        }
        bool VisitFunctionDecl(FunctionDecl* fd) override {
          for (const auto* attr : fd->specific_attrs<AnnotateAttr>()) {
            if (!isAnnotation(*attr, Annotation::equivalent) || attr->isInherited()) continue;
            Replacement b;
            auto& ctx = fd->getASTContext();
            {
              const SourceManager& sm = ctx.getSourceManager();
              PresumedLoc at = sm.getPresumedLoc(sm.getExpansionLoc(attr->getLocation()));
              b.location = at.isValid() ? std::string(at.getFilename()) + ":" + std::to_string(at.getLine()) + ":" +
                                              std::to_string(at.getColumn())
                                        : std::string("<unknown>");
            }
            b.signature = fd->getType().getCanonicalType().getAsString();
            const Expr* e = attr->args_size() == 1 ? *attr->args_begin() : nullptr;
            if (auto* ce = dyn_cast_or_null<ConstantExpr>(e)) e = ce->getSubExpr();
            if (e) e = e->IgnoreParenImpCasts();
            if (auto* cast = dyn_cast_or_null<CXXStaticCastExpr>(e)) e = cast->getSubExpr()->IgnoreParenImpCasts();
            if (auto* op = dyn_cast_or_null<UnaryOperator>(e); op && op->getOpcode() == UO_AddrOf)
              e = op->getSubExpr()->IgnoreParenImpCasts();
            auto* d = dyn_cast_or_null<DeclRefExpr>(e);
            auto* ref = d ? dyn_cast<FunctionDecl>(d->getDecl()) : nullptr;
            auto* method = dyn_cast<CXXMethodDecl>(fd);
            auto* other = dyn_cast_or_null<CXXMethodDecl>(ref);
            if (!ref || (method != nullptr) != (other != nullptr) ||
                (method && (method->getParent() != other->getParent() || method->isStatic() != other->isStatic())))
              b.error = "expected a named function with the same receiver";
            else {
              b.reference = usrOf(*ref);
              b.name = ref->getQualifiedNameAsString();
              if (!b.reference.empty() && diamondBufferPair(*fd, *ref))
                b.bufferReferenceSignature = ref->getType().getCanonicalType().getAsString();
              else if (b.reference.empty() || !ctx.hasSameType(fd->getType(), ref->getType()))
                b.error = "reference signature mismatch";
              if (b.reference == usrOf(*fd)) b.error = "self reference";
            }
            names.replacements.emplace_back(usrOf(*fd), std::move(b));
          }
          if (const auto* label = fd->getAttr<AsmLabelAttr>(); label &&
              !pork::library::systemLocation(fd->getASTContext().getSourceManager(), label->getLocation()))
            if (auto key = usrOf(*fd); !key.empty()) names.asmLabels.insert(key);
          const auto* md = dyn_cast<CXXMethodDecl>(fd);
          if (fd->isNoReturn() && ((names.multipleUnits && fd->isExternallyVisible()) ||
                                   (md && md->isVirtual()))) {
            if (auto key = usrOf(*fd); !key.empty()) names.noReturnPromises.insert(key);
          }
          if (fd->getDefinition() != nullptr) return true;
          // A function template marked where its body is not: the mark
          // holds for every specialization (by the template's usr), also
          // one only instantiated in another unit.
          const Decl* named = fd;
          if (fd->isTemplated()) {
            named = fd->getDescribedFunctionTemplate();
            if (named == nullptr) return true;
          }
          bool stone = hasAnnotation(*fd, Annotation::stone);
          bool trusted = hasAnnotation(*fd, Annotation::trusted);
          bool noAlloc = hasAnnotation(*fd, Annotation::noAlloc);
          if (const FunctionTemplateDecl* pt = fd->getPrimaryTemplate()) {
            stone = stone || hasAnnotation(*pt->getTemplatedDecl(), Annotation::stone);
            trusted = trusted || hasAnnotation(*pt->getTemplatedDecl(), Annotation::trusted);
            noAlloc = noAlloc || hasAnnotation(*pt->getTemplatedDecl(), Annotation::noAlloc);
          }
          if (!stone && !trusted && !noAlloc) return true;
          if (std::string u = usrOf(*named); !u.empty()) {
            if (stone) names.requiredByDeclaration.insert(u);
            if (trusted) names.trustedByDeclaration.insert(u);
            if (noAlloc) names.noAllocByDeclaration.insert(u);
          }
          return true;
        }
      } marks(names_, sema_);
      marks.TraverseDecl(ctx.getTranslationUnitDecl());
      if (ctx.getDiagnostics().hasErrorOccurred()) return;
    }
    checkWholeDefinitions(ctx, names_.analysisBlocks);
    placeIgnoredAttributes(ctx, names_.pragmas);
    for (auto& [key, reason] : declarationAttributes(ctx, names_.pragmas)) names_.pragmaRejects.try_emplace(key, reason);
    ArrayOwnerCache arrays(ctx);
    Visitor v(names_, ctx, trust_, translate_, loans_, facts_, stray_, compiler_);
    v.TraverseDecl(ctx.getTranslationUnitDecl());
    v.finish();
  }

 private:
  Sema* sema_ = nullptr;
  const TrustList& trust_;
  std::optional<TranslateOptions> translate_;
  const LoanOptions& loans_;
  FactsMap& facts_;
  std::vector<StrayRequirement>& stray_;
  const CompilerCode& compiler_;
  UnitNotes& names_;

  // STN-4: vilka `type X` i användarens trust-filer som namnger något. En
  // klassmall eller vanlig klass i en systemheader räknas; en klass i
  // projektet noteras för varningens text.
  void collectTypeNames(ASTContext& ctx) {
    if (trust_.userTypes.empty()) return;
    struct Names : DynamicRecursiveASTVisitor {
      const SourceManager& sm;
      const std::set<std::string>& wanted;
      UnitNotes& out;
      Names(const SourceManager& s, const std::set<std::string>& w, UnitNotes& o) : sm(s), wanted(w), out(o) {}
      bool VisitClassTemplateDecl(ClassTemplateDecl* t) override {
        note(t->getQualifiedNameAsString(), t->getLocation());
        return true;
      }
      bool VisitCXXRecordDecl(CXXRecordDecl* rd) override {
        if (!isa<ClassTemplateSpecializationDecl>(rd) && rd->getDescribedClassTemplate() == nullptr)
          note(rd->getQualifiedNameAsString(), rd->getLocation());
        return true;
      }
      void note(const std::string& n, SourceLocation at) {
        if (!wanted.contains(n)) return;
        (pork::library::systemLocation(sm, at) ? out.system : out.project).insert(n);
      }
    } names(ctx.getSourceManager(), trust_.userTypes, names_);
    names.TraverseDecl(ctx.getTranslationUnitDecl());
  }
};

// STN-128: projektkod som analysen inte ser för att ett villkor på
// PORK_ANALYSIS (som pork definierar) hoppar över den. Annoteringsheadern
// (`pork/annotations.hpp`) och systemheaders räknas inte.
class HiddenCode : public PPCallbacks {
 public:
  HiddenCode(const SourceManager& sm, std::vector<std::string>& out, UnitNotes& notes)
      : sm_(sm), out_(out), notes_(notes) {}
  void Ifdef(SourceLocation loc, const Token& name, const MacroDefinition&) override { enter(loc, mine(name)); }
  void Ifndef(SourceLocation loc, const Token& name, const MacroDefinition&) override { enter(loc, mine(name)); }
  void Defined(const Token& name, const MacroDefinition&, SourceRange) override { pending_ |= mine(name); }
  void MacroExpands(const Token& name, const MacroDefinition&, SourceRange range, const MacroArgs*) override {
    auto at = sm_.getExpansionLoc(range.getBegin());
    if (notes_.collectNative && at.isValid() && sm_.isWrittenInMainFile(at))
      notes_.nativeMacroOffsets.insert(sm_.getFileOffset(at));
    if (mine(name)) expansion_ = at;
  }
  bool depends(SourceRange cond) {
    auto loc = expansion_;
    expansion_ = {};
    bool expanded = loc.isValid() && cond.isValid() &&
                    sm_.isPointWithin(loc, sm_.getExpansionLoc(cond.getBegin()), sm_.getExpansionLoc(cond.getEnd()));
    return std::exchange(pending_, false) || expanded || mentions(cond);
  }
  void If(SourceLocation loc, SourceRange cond, ConditionValueKind) override { enter(loc, depends(cond)); }
  void Elif(SourceLocation loc, SourceRange cond, ConditionValueKind, SourceLocation) override {
    branch(loc, depends(cond));
  }
  void Elifdef(SourceLocation loc, const Token& name, const MacroDefinition&) override { branch(loc, mine(name)); }
  void Elifndef(SourceLocation loc, const Token& name, const MacroDefinition&) override { branch(loc, mine(name)); }
  void Elifdef(SourceLocation loc, SourceRange cond, SourceLocation) override { branch(loc, depends(cond)); }
  void Elifndef(SourceLocation loc, SourceRange cond, SourceLocation) override { branch(loc, depends(cond)); }
  void Else(SourceLocation loc, SourceLocation) override { branch(loc, false); }
  void Endif(SourceLocation loc, SourceLocation) override {
    if (open_.empty()) return;
    auto group = open_.back();
    open_.pop_back();
    last_ = group.at.isValid();
    if (!last_ || pork::library::systemLocation(sm_, group.at)) return;
    const auto path = sm_.getFilename(group.at);
    auto buf = sm_.getBufferData(sm_.getFileID(group.at));
    if (annotationHeader(path, buf)) return;
    unsigned begin = sm_.getFileOffset(group.at);
    auto first = buf.find('\n', begin);
    auto last = buf.rfind('#', sm_.getFileOffset(loc));
    bool uncertain = first == llvm::StringRef::npos || last == llvm::StringRef::npos || first >= last;
    // Directives inside the block: only macro definitions and nested
    // conditionals, whose macros the build view checks (BlockMacros).
    bool directives = !uncertain && buf.slice(first + 1, last).contains('#');
    if (directives && !onlyMacroDirectives(buf.slice(first + 1, last))) uncertain = true;
    auto where = path.str() + ":" + std::to_string(sm_.getSpellingLineNumber(group.at));
    AnalysisBlock block{path.str(), where, unsigned(first + 1), unsigned(last), group.alternatives || uncertain};
    block.directives = directives;
    notes_.analysisBlocks.push_back(block);
  }
  void SourceRangeSkipped(SourceRange range, SourceLocation) override {
    if (!last_) return;
    SourceLocation at = range.getBegin();
    if (at.isInvalid() || pork::library::systemLocation(sm_, at)) return;
    SourceLocation e = sm_.getExpansionLoc(at);
    PresumedLoc p = sm_.getPresumedLoc(e);
    if (p.isInvalid()) return;
    std::string file = p.getFilename();
    if (annotationHeader(file, sm_.getBufferData(sm_.getFileID(e)))) return;
    out_.push_back(file + ":" + std::to_string(p.getLine()));
  }

 private:
  struct Group { SourceLocation at; bool alternatives = false; };
  void enter(SourceLocation loc, bool relevant) {
    open_.push_back({relevant ? loc : SourceLocation{}});
  }
  void branch(SourceLocation loc, bool relevant) {
    if (open_.empty()) return;
    auto& group = open_.back();
    last_ = group.at.isValid();
    if (last_) group.alternatives = true;
    else if (relevant) group.at = loc;
  }
  bool mentions(SourceRange cond) const {
    if (cond.isInvalid()) return false;
    llvm::StringRef text = Lexer::getSourceText(CharSourceRange::getTokenRange(cond), sm_, LangOptions());
    for (std::size_t at = text.find("PORK_ANALYSIS"); at != llvm::StringRef::npos;
         at = text.find("PORK_ANALYSIS", at + 1)) {
      auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
      std::size_t end = at + std::strlen("PORK_ANALYSIS");
      if ((at == 0 || !word(text[at - 1])) && (end >= text.size() || !word(text[end]))) return true;
    }
    return false;
  }
  static bool mine(const Token& name) {
    const IdentifierInfo* id = name.getIdentifierInfo();
    return id != nullptr && id->getName() == "PORK_ANALYSIS";
  }
  const SourceManager& sm_;
  std::vector<std::string>& out_;
  UnitNotes& notes_;
  SourceLocation expansion_;
  std::vector<Group> open_;
  bool pending_ = false;
  bool last_ = false;
};

// Before the unit is parsed: clang's diagnostics and its "N warnings
// generated" go to `out` instead of stderr, formatted with the unit's own
// diagnostic options (-fdiagnostics-show-option and the like) and colours
// resolved against stderr, as clang would write them there.
struct DiagnosticsTo {
  llvm::raw_ostream& out;
  bool colors;
  std::unique_ptr<DiagnosticOptions> options;  // outlives the compiler instance
  void begin(CompilerInstance& ci) {
    options = std::make_unique<DiagnosticOptions>(ci.getDiagnosticOpts());
    bool show = options->showColors(colors);
    options->setShowColors(show ? ShowColorsKind::On : ShowColorsKind::Off);
    out.enable_colors(show);
    ci.getDiagnostics().setClient(new TextDiagnosticPrinter(out, *options), /*ShouldOwnClient=*/true);
    ci.setVerboseOutputStream(out);
  }
};

class Action : public ASTFrontendAction {
 public:
  Action(const TrustList& trust, std::optional<TranslateOptions> translate, const LoanOptions& loans, FactsMap& facts,
         std::vector<StrayRequirement>& stray, std::vector<std::string>& hidden, UnitNotes& names,
         DiagnosticsTo* diagnostics)
      : trust_(trust), translate_(translate), loans_(loans), facts_(facts), stray_(stray), hidden_(hidden),
        names_(names), diagnostics_(diagnostics) {}
  bool BeginInvocation(CompilerInstance& ci) override {
    // -w suppresses even a diagnostic promoted by the annotation header.
    // Ignore warnings by default instead so its scoped pragma can still
    // reject a discarded requirement.
    auto& diags = ci.getDiagnostics();
    if (diags.getIgnoreAllWarnings()) {
      diags.setIgnoreAllWarnings(false);
      diags.setSeverityForAll(diag::Flavor::WarningOrError, diag::Severity::Ignored);
    }
    if (diagnostics_ != nullptr) diagnostics_->begin(ci);
    return true;
  }
  bool BeginSourceFileAction(CompilerInstance& ci) override {
    // STN-67: the implementation's headers are those under the directories
    // the driver added (the adjuster above); the unit's other system
    // directories are the program's. A job that could not be built gives
    // no such directory: then no system header is the implementation's,
    // and std code is analysed, never trusted unseen.
    if (auto& h = pork::library::implementationHeaders; h.analysed) {
      h.sm = &ci.getSourceManager();
      h.dirs.clear();
      h.namedDirs.clear();
      h.files.clear();
      FileManager& fm = ci.getFileManager();
      auto add = [&](std::vector<std::string>& to, llvm::StringRef path) {
        if (auto dir = fm.getOptionalDirectoryRef(path)) to.push_back(fm.getCanonicalName(*dir).str() + "/");
      };
      for (const std::string& path : h.internal) add(h.dirs, path);
      for (const auto& entry : ci.getHeaderSearchOpts().UserEntries)
        if (entry.Group != frontend::Quoted && entry.Group != frontend::Angled &&
            std::ranges::find(h.internal, entry.Path) == h.internal.end())
          add(h.namedDirs, entry.Path);
    }
    if (names_.collectCpp) {
      for (const auto& entry : ci.getHeaderSearchOpts().UserEntries)
        if (entry.Group == frontend::Angled)
          names_.cppFlags.insert(names_.cppFlags.end(), {"-I", scopePath(ci.getSourceManager(), entry.Path.c_str())});
      for (const auto& [macro, undef] : ci.getPreprocessorOpts().Macros)
        if (!undef && macro != "PORK_ANALYSIS" && !macro.starts_with("PORK_ANALYSIS="))
          names_.cppFlags.insert(names_.cppFlags.end(), {"-D", macro});
    }
    ci.getPreprocessor().addPPCallbacks(std::make_unique<HiddenCode>(ci.getSourceManager(), hidden_, names_));
    ci.getPreprocessor().addPPCallbacks(
        std::make_unique<PragmaWatch>(ci.getSourceManager(), ci.getPreprocessor(), ci.getLangOpts().OpenMP != 0,
                                      names_.pragmas));
    watchIgnoredAttributes(ci, names_.pragmas);
    ci.getPreprocessor().addPPCallbacks(std::make_unique<CompilerMacros>(ci.getSourceManager(), ci.getPreprocessor(), compiler_));
    for (const DirectoryLookup& d : ci.getPreprocessor().getHeaderSearchInfo().search_dir_range())
      if (auto dir = d.getDirRef()) {
        llvm::SmallString<256> header(dir->getName());
        llvm::sys::path::append(header, "pork", "annotations.hpp");
        compiler_.porkInclude = compiler_.porkInclude || llvm::sys::fs::exists(header);
      }
    return true;
  }
  std::unique_ptr<ASTConsumer> CreateASTConsumer(CompilerInstance&, StringRef) override {
    return std::make_unique<Consumer>(trust_, translate_, loans_, facts_, stray_, compiler_, names_);
  }

 private:
  const TrustList& trust_;
  std::optional<TranslateOptions> translate_;
  const LoanOptions& loans_;
  FactsMap& facts_;
  std::vector<StrayRequirement>& stray_;
  std::vector<std::string>& hidden_;
  CompilerCode compiler_;  // STN-131, per översättningsenhet
  UnitNotes& names_;
  DiagnosticsTo* diagnostics_;
};

class Factory : public FrontendActionFactory {
 public:
  Factory(const TrustList& trust, std::optional<TranslateOptions> translate, const LoanOptions& loans, FactsMap& facts,
          std::vector<StrayRequirement>& stray, std::vector<std::string>& hidden, UnitNotes& names,
          DiagnosticsTo* diagnostics)
      : trust_(trust), translate_(translate), loans_(loans), facts_(facts), stray_(stray), hidden_(hidden),
        names_(names), diagnostics_(diagnostics) {}
  std::unique_ptr<FrontendAction> create() override {
    return std::make_unique<Action>(trust_, translate_, loans_, facts_, stray_, hidden_, names_, diagnostics_);
  }

 private:
  const TrustList& trust_;
  std::optional<TranslateOptions> translate_;
  const LoanOptions& loans_;
  FactsMap& facts_;
  std::vector<StrayRequirement>& stray_;
  std::vector<std::string>& hidden_;
  UnitNotes& names_;
  DiagnosticsTo* diagnostics_;
};

}  // namespace

std::expected<FactsMap, std::string> ClangFactsSource::collect() {
  // ClangTool byter till kompileringskommandots katalog och avbryter hela
  // processen (report_fatal_error) om den saknas, t.ex. ett build-katalog som
  // inte finns i en kopia av projektet. Kontrollera först och ge ett vanligt fel.
  for (const std::string& file : files_)
    for (const CompileCommand& cc : db_.getCompileCommands(file))
      if (!llvm::sys::fs::is_directory(cc.Directory))
        return std::unexpected("compile command for " + file + " uses directory " + cc.Directory +
                               ", which does not exist");
  // En ClangTool per översättningsenhet, upp till jobs_ samtidigt. Varje TU
  // analyseras för sig (fakta per TU); fixpunkten körs först över alla.
  // Eget fysiskt filsystem per verktyg: ClangTool byter till kommandots
  // katalog, och med det delade getRealFileSystem() vore det ett chdir för
  // hela processen (som clangs AllTUsToolExecutor).
  std::vector<FactsMap> perFile(files_.size());
  std::vector<std::vector<StrayRequirement>> strayPerFile(files_.size());
  std::vector<std::vector<std::string>> hiddenPerFile(files_.size());
  std::vector<UnitNotes> namesPerFile(files_.size());
  std::vector<char> failed(files_.size(), 0);
  std::atomic<std::size_t> next{0};
  std::atomic<std::size_t> done{0};
  auto work = [&] {
    for (std::size_t i; (i = next.fetch_add(1)) < files_.size();) {
      failed[i] = runOne(files_[i], perFile[i], strayPerFile[i], hiddenPerFile[i], namesPerFile[i]) ? 0 : 1;
      if (progress_) progress_(++done, files_.size(), files_[i]);
    }
  };
  unsigned n = static_cast<unsigned>(std::min<std::size_t>(std::max(jobs_, 1u), files_.size()));
  if (n <= 1) {
    work();
  } else {
    std::vector<std::thread> threads;
    for (unsigned t = 0; t < n; ++t) threads.emplace_back(work);
    for (std::thread& t : threads) t.join();
  }
  if (std::ranges::any_of(failed, [](char f) { return f != 0; }))
    return std::unexpected("compilation failed, no classification produced");
  // SLV-125: an induction loop whose step is defined in another unit needs
  // what the step's contract says (its body is only there). Each unit gave
  // the contracts of its steps; a unit that wants one of them is translated
  // again with them. Only such units: most programs have none.
  // SLV-249, in the same pass: a call of a function with a declared exit
  // defined in another unit needs that exit's type (the body is only
  // there). Each unit gave its translated exits; a unit that calls one of
  // them without its definition is translated again with them, keyed by
  // the callee's USR. The receipts' exits were known from the start.
  std::map<std::string, StepContract> steps, retrySteps;
  std::map<std::string, std::string> exits;
  const std::map<std::string, std::string>* exitsGiven = nullptr;
  if (translate_) {
    if (translate_->externalExits != nullptr) exits = *translate_->externalExits;
    std::set<std::string> unitExits;
    for (const FactsMap& m : perFile)
      for (const auto& [usr, f] : m) {
        if (f.c && *f.c && (*f.c)->step) steps.try_emplace(usr, *(*f.c)->step);
        if (f.retryC && *f.retryC && (*f.retryC)->step) retrySteps.try_emplace(usr, *(*f.retryC)->step);
        if (f.c && *f.c && !(*f.c)->exitType.empty() && exits.try_emplace(usr, (*f.c)->exitType).second)
          unitExits.insert(usr);
      }
    if (!unitExits.empty()) exitsGiven = &exits;
    std::vector<std::size_t> again;
    for (std::size_t i = 0; i < perFile.size(); ++i) {
      bool wants = false;
      for (const auto& [usr, f] : perFile[i]) {
        if (f.c && *f.c) {
          for (const std::string& s : (*f.c)->stepsWanted) wants = wants || steps.contains(s);
          for (const std::string& s : (*f.c)->exitsWanted) wants = wants || unitExits.contains(s);
        }
        if (f.retryC && *f.retryC) {
          for (const std::string& s : (*f.retryC)->stepsWanted) wants = wants || retrySteps.contains(s);
          for (const std::string& s : (*f.retryC)->exitsWanted) wants = wants || unitExits.contains(s);
        }
      }
      if (wants) again.push_back(i);
    }
    for (std::size_t i : again) {
      perFile[i].clear();
      strayPerFile[i].clear();
      hiddenPerFile[i].clear();
      namesPerFile[i] = UnitNotes{};
      if (!runOne(files_[i], perFile[i], strayPerFile[i], hiddenPerFile[i], namesPerFile[i], &steps, nullptr, false,
                  &retrySteps, exitsGiven))
        return std::unexpected("compilation failed, no classification produced");
    }
  }
  // STN-62, over units: a call of a function defined in another unit gets
  // the summary the loan model derived from its body there, instead of the
  // default for a call without a summary. Each unit gave the summaries of
  // the functions it accepts and defines once (FunctionFacts::loanSummary)
  // and the functions without a definition whose summary it looked for; a
  // unit that looked for one that another unit gave is run again with them.
  // A summary is sound in every round (each one assumes only sound
  // summaries of its callees, the first none), so the rounds may stop
  // before nothing changes. A function defined in more than one unit gives
  // none.
  {
    std::vector<std::map<std::string, std::string>> given(files_.size());
    for (int round = 0; round < kLoanRounds; ++round) {
      std::map<std::string, std::string> summaries;
      std::set<std::string> twice;
      for (const FactsMap& m : perFile)
        for (const auto& [usr, f] : m)
          if (f.loanSummary && !summaries.try_emplace(usr, *f.loanSummary).second) twice.insert(usr);
      for (const std::string& usr : twice) summaries.erase(usr);
      // Only where it can change a verdict: a function the loan model
      // rejects that looked for one of the summaries, and, for its sake,
      // the functions of those summaries that look for others themselves
      // (their own summaries may get better).
      std::map<std::string, std::pair<std::size_t, const FunctionFacts*>> where;
      for (std::size_t i = 0; i < perFile.size(); ++i)
        for (const auto& [usr, f] : perFile[i]) where.try_emplace(usr, i, &f);
      auto looksForOne = [&](const FunctionFacts& f) {
        return std::ranges::any_of(f.loanSummariesWanted, [&](const std::string& w) { return summaries.contains(w); });
      };
      std::set<std::string> needed;
      std::vector<std::string> todo;
      for (const auto& [usr, at] : where)
        if (const FunctionFacts& f = *at.second;
            ((f.local && f.local->starts_with("loans:")) || !f.keptCalls.empty() || !f.unrequiredCalls.empty()) &&
            looksForOne(f)) {
          needed.insert(usr);
          todo.push_back(usr);
        }
      while (!todo.empty()) {
        std::string usr = std::move(todo.back());
        todo.pop_back();
        for (const std::string& w : where.at(usr).second->loanSummariesWanted)
          if (auto it = where.find(w); it != where.end() && summaries.contains(w) && looksForOne(*it->second.second) &&
                                       needed.insert(w).second)
            todo.push_back(w);
      }
      std::vector<std::size_t> again;
      std::vector<std::map<std::string, std::string>> next(files_.size());
      for (std::size_t i = 0; i < perFile.size(); ++i) {
        bool wanted = false;
        for (const auto& [usr, f] : perFile[i]) {
          wanted = wanted || needed.contains(usr);
          for (const std::string& w : f.loanSummariesWanted)
            if (auto it = summaries.find(w); it != summaries.end()) next[i].insert(*it);
        }
        if (wanted && next[i] != given[i]) again.push_back(i);
      }
      if (again.empty()) break;
      std::atomic<std::size_t> nextAgain{0};
      auto rerun = [&] {
        for (std::size_t k; (k = nextAgain.fetch_add(1)) < again.size();) {
          std::size_t i = again[k];
          given[i] = std::move(next[i]);
          perFile[i].clear();
          strayPerFile[i].clear();
          hiddenPerFile[i].clear();
          namesPerFile[i] = UnitNotes{};
          failed[i] = runOne(files_[i], perFile[i], strayPerFile[i], hiddenPerFile[i], namesPerFile[i],
                             translate_ ? &steps : nullptr, &given[i], true, &retrySteps, exitsGiven)
                          ? 0
                          : 1;
        }
      };
      unsigned m = static_cast<unsigned>(std::min<std::size_t>(std::max(jobs_, 1u), again.size()));
      if (m <= 1) {
        rerun();
      } else {
        std::vector<std::thread> threads;
        for (unsigned t = 0; t < m; ++t) threads.emplace_back(rerun);
        for (std::thread& t : threads) t.join();
      }
      if (std::ranges::any_of(failed, [](char f) { return f != 0; }))
        return std::unexpected("compilation failed, no classification produced");
    }
  }
  // I filordning, första TU:n vinner (en inline-funktion i en header ses i
  // flera TU:er): samma resultat som en körning i en tråd.
  FactsMap facts;
  std::map<std::string, std::size_t> firstFile;
  // STN-94: a class, enum, typedef or constant defined differently in two
  // units (another array bound under another -D). A function that reaches
  // it is proved against one definition and runs with the other.
  struct DeclSeen {
    unsigned hash;
    std::size_t file;
  };
  std::map<std::string, DeclSeen> declSeen;
  std::map<std::string, std::string> declDiffers;  // usr -> reason
  for (std::size_t i = 0; i < perFile.size(); ++i)
    for (auto& [usr, f] : perFile[i]) {
      for (const auto& [d, nameHash] : f.declHashes) {
        auto [s, fresh] = declSeen.try_emplace(d, DeclSeen{nameHash.second, i});
        if (!fresh && s->second.hash != nameHash.second && !declDiffers.contains(d))
          declDiffers[d] =
              nameHash.first.starts_with(CompilerDependence::kCFunction)
                  ? "uses '" + nameHash.first.substr(CompilerDependence::kCFunction.size()) +
                        "', a function with C linkage declared with different types in the translation units " +
                        files_[s->second.file] + " and " + files_[i] + " (C11 6.2.7)"
                  : "uses '" + nameHash.first + "', defined differently in the translation units " +
                        files_[s->second.file] + " and " + files_[i] + " (one definition rule)";
      }
      auto [it, added] = facts.try_emplace(usr, std::move(f));
      if (added) {
        firstFile[usr] = i;
        continue;
      }
      // STN-94: en annan definition i en annan TU (ODR, [basic.def.odr]):
      // vilken som körs avgör länkaren, så ingen av dem får ge domen.
      FunctionFacts& kept = it->second;
      // STN-45: a mark in any unit holds for the function, whichever unit
      // comes first.
      kept.required = kept.required || f.required;
      kept.trusted = kept.trusted || f.trusted;
      // Ett annat visningsläge (#line) för samma definition: Analyse väljer efter --only.
      if (FunctionFacts::Site site{f.file, f.line, f.column, f.path};
          site != FunctionFacts::Site{kept.file, kept.line, kept.column, kept.path} &&
          !std::ranges::contains(kept.otherSites, site))
        kept.otherSites.push_back(std::move(site));
      if (kept.definitionHash != f.definitionHash && !kept.trusted && !f.trusted)
        kept.local = "defined differently in the translation units " + files_[firstFile[usr]] + " and " + files_[i] +
                     " (one definition rule)";
    }
  // STN-94: every function that reaches a declaration defined differently.
  if (!declDiffers.empty())
    for (auto& [usr, f] : facts) {
      if (f.trusted || f.local) continue;
      for (const auto& [d, nameHash] : f.declHashes)
        if (auto it = declDiffers.find(d); it != declDiffers.end()) {
          f.local = it->second;
          break;
        }
    }
  // En header ses i flera TU:er (och en mall per instans): en gång per plats.
  // Sorterat: mönstret ("Tmpl::v") före instanserna ("Tmpl<int>::v").
  std::set<StrayRequirement> stray;
  for (auto& v : strayPerFile) stray.insert(v.begin(), v.end());
  // Bara identiska rader slås ihop här. Samma förekomst kan visas på flera
  // sätt (#line i olika TU:er, mönstret och instanserna): vilken som skrivs
  // ut avgör Analyse efter --only.
  stray_.assign(stray.begin(), stray.end());
  std::set<std::string> hidden;
  for (auto& v : hiddenPerFile) hidden.insert(v.begin(), v.end());
  hidden_.assign(hidden.begin(), hidden.end());
  // STN-4: en `type X` som ingen TU visar som bibliotekstyp gör ingenting.
  UnitNotes names;
  for (const UnitNotes& n : namesPerFile) {
    for (const auto& [key, b] : n.replacements) {
      auto it = facts.find(key);
      if (key.empty() || it == facts.end())
        return std::unexpected(b.location + ": PORK_EQUIVALENT requires an implementation body");
      auto& slot = it->second.replacement;
      if (!slot) slot = b;
      else if (slot->reference != b.reference || slot->signature != b.signature ||
               slot->bufferReferenceSignature != b.bufferReferenceSignature || !b.error.empty())
        slot->error = "conflicting declarations at " + b.location;
    }
    // An inline body may have been compiled with different options in
    // different units. Preserve the limit regardless of merge order.
    for (const auto& [key, reason] : n.proofLimits)
      if (auto it = facts.find(key); it != facts.end()) {
        it->second.c = std::unexpected(reason);
        it->second.retryC.reset();
      }
    names.receiptProblems.insert(n.receiptProblems.begin(), n.receiptProblems.end());
    names.analysisFailures.insert(n.analysisFailures.begin(), n.analysisFailures.end());
    names.reservedDefinitions.insert(n.reservedDefinitions.begin(), n.reservedDefinitions.end());
    names.asmLabels.insert(n.asmLabels.begin(), n.asmLabels.end());
    // STN-251: a pragma in one unit holds for the function, whichever unit
    // comes first.
    for (const auto& [key, reason] : n.pragmaRejects)
      if (auto it = facts.find(key); it != facts.end() && !it->second.trusted && !it->second.local)
        it->second.local = reason;
    names.noReturnPromises.insert(n.noReturnPromises.begin(), n.noReturnPromises.end());
    names.normalExits.insert(n.normalExits.begin(), n.normalExits.end());
    names.system.insert(n.system.begin(), n.system.end());
    names.project.insert(n.project.begin(), n.project.end());
    names.crtpBreaks.insert(n.crtpBreaks.begin(), n.crtpBreaks.end());
    names.requiredByDeclaration.insert(n.requiredByDeclaration.begin(), n.requiredByDeclaration.end());
    names.noAllocByDeclaration.insert(n.noAllocByDeclaration.begin(), n.noAllocByDeclaration.end());
    names.trustedByDeclaration.insert(n.trustedByDeclaration.begin(), n.trustedByDeclaration.end());
  }
  if (translate_ && std::ranges::any_of(facts, [](const auto& entry) { return entry.second.replacement.has_value(); })) {
    std::vector<std::string> models;
    for (const auto& file : files_) {
      llvm::SHA256 hash;
      for (const auto& command : db_.getCompileCommands(file))
        for (const auto& flag : command.CommandLine) {
          hash.update(std::to_string(flag.size()) + ":");
          hash.update(flag);
        }
      models.push_back(llvm::toHex(hash.final()));
    }
    for (auto& [id, f] : facts)
      if (f.c && *f.c && firstFile.contains(id)) (**f.c).comparison.model = models.at(firstFile.at(id));
  }
  // STN-45: a declaration in one unit marks the definition in another.
  for (const std::string& usr : names.requiredByDeclaration)
    if (auto it = facts.find(usr); it != facts.end()) it->second.required = true;
  for (const std::string& usr : names.trustedByDeclaration)
    if (auto it = facts.find(usr); it != facts.end()) it->second.trusted = true;
  for (const std::string& usr : names.noAllocByDeclaration)  // STN-272
    if (auto it = facts.find(usr); it != facts.end()) it->second.noAlloc = true;
  for (auto& [usr, f] : facts)  // a mark on the template holds for its specializations
    if (!f.patternUsr.empty()) {
      if (names.noAllocByDeclaration.contains(f.patternUsr)) f.noAlloc = true;
      if (names.requiredByDeclaration.contains(f.patternUsr)) f.required = true;
      if (names.trustedByDeclaration.contains(f.patternUsr)) f.trusted = true;
    }
  // STN-228: a mismatching declaration in any unit invalidates the call.
  if (!names.receiptProblems.empty())
    for (auto& [usr, f] : facts) {
      if (f.trusted || f.local) continue;
      for (const auto* calls : {&f.callees, &f.laterCallees})
        for (const auto& [key, c] : *calls)
          if (auto it = names.receiptProblems.find(key); it != names.receiptProblems.end() && !facts.contains(key))
            f.local = it->second;
    }
  // STN-228: a linker may choose either copy of an inline definition.
  if (receiptOut && !receiptOut->inputHeaders.empty()) {
    receiptOut->headerBodies.clear();
    for (const auto& unit : namesPerFile)
      for (const auto& [usr, path] : unit.definitionFiles)
        if (receiptOut->inputHeaders.contains(path))
          if (auto it = facts.find(usr); it != facts.end())
            receiptOut->headerBodies.emplace(usr, it->second.definitionHash);
  }
  if (trust_.receipts)
    for (const auto& receipt : trust_.receipts->all)
      for (const auto& [usr, hash] : receipt.headerBodies)
        if (auto it = facts.find(usr); it != facts.end() && it->second.definitionHash != hash) {
          it->second.trusted = false;
          it->second.local = "header definition differs from receipt of " + receipt.library;
        }
  for (const auto& [usr, where] : names.analysisFailures)
    if (auto it = facts.find(usr); it != facts.end()) {
      it->second.trusted = false;
      std::string reason = "PORK_ANALYSIS changes project code at " + where + " (STN-128)";
      // The file is named as pork's header but is not the one this pork was built with.
      if (annotationHeaderName(llvm::StringRef(where).rsplit(':').first))
        reason += ": a pork/annotations header other than the one this pork was built with; include pork's own";
      it->second.local = reason;
    }
  for (const auto& usr : names.reservedDefinitions)
    if (auto it = facts.find(usr); it != facts.end()) {
      it->second.trusted = false;
      it->second.local = "reserved compiler or runtime function name (STN-248)";
    }
  // STN-247: an assembler name can bypass the definition selected by USR.
  if (!names.asmLabels.empty())
    for (auto& [usr, f] : facts) {
      if (names.asmLabels.contains(usr)) {
        f.trusted = false;
        f.local = "function has an asm label";
      } else if (!f.local) {
        for (const auto& [key, c] : f.callees)
          if (names.asmLabels.contains(key)) {
            f.local = "calls function with an asm label";
            break;
          }
      }
    }
  // STN-113 must hold before the call graph propagates local failures.
  for (const auto& key : names.noReturnPromises) {
    auto it = facts.find(key);
    if (it != facts.end() && !it->second.trusted && !it->second.local && names.normalExits.contains(key))
      it->second.local = "[[noreturn]] function may return";
  }
  // A virtual call uses the promise of the statically selected method.
  // The override set already includes every transitive base method.
  for (const auto& key : names.normalExits) {
    auto it = facts.find(key);
    if (it == facts.end() || it->second.trusted || it->second.local) continue;
    for (const auto& base : it->second.overrides)
      if (names.noReturnPromises.contains(base)) {
        it->second.local = "overrides a [[noreturn]] function but may return";
        break;
      }
  }
  // STN-7: a cast of *this to D in a CRTP base B holds only if every B in
  // the program is the base of a D; a unit that may make another B rejects
  // the function, wherever it is defined.
  if (!names.crtpBreaks.empty())
    for (auto& [usr, f] : facts) {
      if (f.trusted || f.local) continue;
      for (const auto& [key, c] : f.callees)
        if (key.starts_with(kCrtpPrefix))
          if (auto it = names.crtpBreaks.find(key.substr(kCrtpPrefix.size())); it != names.crtpBreaks.end()) {
            f.local = "casts *this to its derived class (" + c.qualifiedName + "), but " + it->second +
                      ", so a " + c.name + " may be no such object (STN-7)";
            break;
          }
    }
  trustWarnings_.clear();
  for (const std::string& t : trust_.userTypes) {
    if (names.system.contains(t)) continue;
    trustWarnings_.push_back(
        names.project.contains(t)
            ? "the trust file entry 'type " + t + "' names a class of the project; 'type' applies only to library "
                  "types (in a system header), so it has no effect (STN-4)"
            : "the trust file entry 'type " + t + "' names no class template and no class in a system header in "
                  "the analysed sources, so it has no effect (STN-4)");
  }
  if (linkNames) {
    linkGraph_.clear();
    for (UnitNotes& n : namesPerFile) mergeStackGraph(linkGraph_, std::move(n.stackGraph));
  }
  if (forDelivery) {
    symbols.clear();
    delivery = {};
    for (std::size_t i = 0; i < files_.size(); ++i) {
      symbols[files_[i]] = std::move(namesPerFile[i].symbols);
      delivery.merge(std::move(namesPerFile[i].delivery));
    }
  }
  nativeDecisions.clear();
  if (collectNative)
    for (auto& unit : namesPerFile)
      for (auto& [id, decision] : unit.nativeDecisions) {
        auto [it, unique] = nativeDecisions.try_emplace(id, std::move(decision));
        if (!unique) it->second = std::unexpected("duplicate_definition");
      }
  cppProbes.clear();
  if (collectCpp)
    for (auto& unit : namesPerFile) cppProbes.merge(unit.cppProbes);
  return facts;
}

bool ClangFactsSource::runOne(const std::string& file, FactsMap& facts, std::vector<StrayRequirement>& stray,
                              std::vector<std::string>& hidden, UnitNotes& names,
                              const std::map<std::string, StepContract>* steps,
                              const std::map<std::string, std::string>* loanImports, bool quiet,
                              const std::map<std::string, StepContract>* retrySteps,
                              const std::map<std::string, std::string>* exits) const {
  names.collectNative = collectNative;
  names.collectCpp = collectCpp;
  names.cppProve = cppProve;
  names.cppSlice = cppSlice;
  names.forDelivery = forDelivery;
  names.stoneStrict = stoneStrict;
  names.linkNames = linkNames;
  names.multipleUnits = files_.size() > 1;
  std::optional<TranslateOptions> translate = translate_;
  if (translate) {
    translate->steps = steps;
    translate->retrySteps = retrySteps;
    if (exits != nullptr) translate->externalExits = exits;
  }
  std::optional<LoanOptions> withImports;
  std::map<std::string, std::string> merged;  // STN-228: the receipts' summaries and those of other units
  if (loanImports != nullptr) {
    withImports = loans_;
    withImports->imports = loanImports;
    if (loans_.imports != nullptr) {
      merged = *loans_.imports;
      for (const auto& [usr, text] : *loanImports) merged.insert_or_assign(usr, text);
      withImports->imports = &merged;
    }
  }
  const LoanOptions& loans = withImports ? *withImports : loans_;
  ClangTool tool(db_, {file}, std::make_shared<PCHContainerOperations>(), llvm::vfs::createPhysicalFileSystem());
  if (forceDiagnosticColor)
    tool.appendArgumentsAdjuster(getInsertArgumentAdjuster(
        *forceDiagnosticColor ? "-fcolor-diagnostics" : "-fno-color-diagnostics", ArgumentInsertPosition::END));
  // Utan detta letar LibTooling efter clangs inbyggda headers relativt
  // pork-binären och hittar inte t.ex. stddef.h.
  tool.appendArgumentsAdjuster(
      getInsertArgumentAdjuster(("-resource-dir=" + resourceDir_).c_str(),
                                ArgumentInsertPosition::BEGIN));
  // compile_commands.json från ett GCC-bygge: flaggorna för C++-modulsökning
  // (CMake lägger till dem för C++20 och senare) känner clang inte till, och
  // kompileringen avbryts. De påverkar inte analysen.
  tool.appendArgumentsAdjuster([](const CommandLineArguments& args, llvm::StringRef) {
    static constexpr llvm::StringRef kPrefixes[] = {"-fmodule-mapper=", "-fdeps-format=",
                                                    "-fdeps-file=", "-fdeps-target="};
    CommandLineArguments out;
    for (const std::string& a : args) {
      llvm::StringRef arg(a);
      if (arg == "-fmodules-ts" || arg == "-fmodule-only" ||
          llvm::any_of(kPrefixes, [&](llvm::StringRef p) { return arg.starts_with(p); }))
        continue;
      out.push_back(a);
    }
    return out;
  });
  // Varningar är inte analysfel: projektets -Werror (och varningsflaggor som
  // bara GCC har) ska inte stoppa analysen. -Werror=<grupp> och
  // -pedantic-errors befordrar per grupp, oberoende av -Wno-error (CF10).
  tool.appendArgumentsAdjuster([](const CommandLineArguments& args, llvm::StringRef) {
    CommandLineArguments out;
    for (const std::string& a : args)
      if (!llvm::StringRef(a).starts_with("-Werror=") && a != "-pedantic-errors") out.push_back(a);
    return out;
  });
  tool.appendArgumentsAdjuster(getInsertArgumentAdjuster(
      CommandLineArguments{"-Wno-error", "-Wno-unknown-warning-option"}, ArgumentInsertPosition::END));
  // STN-67: the implementation's include directories are those the driver
  // adds itself for the toolchain, which it passes to cc1 as
  // -internal-isystem and -internal-externc-isystem (the C++ library, the
  // C library, the compiler's own headers). Every other system directory
  // (-isystem, CPLUS_INCLUDE_PATH, -iwithprefix, -Xclang -isystem, ...) is
  // the program's. clang's header search keeps them in one group, so the
  // driver's job for this command is built here to read them. A directory
  // the command itself spells anywhere (as an argument, or after '=' or
  // ',') is not the toolchain's, whatever flag carried it to cc1
  // (-Xclang -internal-isystem). The adjuster runs right before each
  // compile, on this thread.
  tool.appendArgumentsAdjuster([](const CommandLineArguments& args, llvm::StringRef) {
    std::vector<const char*> argv;
    for (const std::string& a : args) argv.push_back(a.c_str());
    std::vector<std::string> cc1;
    DiagnosticOptions options;
    IgnoringDiagConsumer ignore;
    CreateInvocationOptions create;
    create.Diags = CompilerInstance::createDiagnostics(*llvm::vfs::getRealFileSystem(), options, &ignore,
                                                       /*ShouldOwnClient=*/false);
    create.RecoverOnError = true;
    create.CC1Args = &cc1;
    createInvocation(argv, std::move(create));
    std::set<std::string> spelled;
    for (const std::string& a : args) {
      llvm::SmallVector<llvm::StringRef, 4> parts;
      llvm::StringRef(a).split(parts, ',');
      for (llvm::StringRef part : parts) {
        spelled.insert(part.str());
        if (auto eq = part.find('='); eq != llvm::StringRef::npos) spelled.insert(part.drop_front(eq + 1).str());
      }
    }
    auto& h = pork::library::implementationHeaders;
    h = {};
    h.analysed = true;
    for (std::size_t i = 0; i + 1 < cc1.size(); ++i)
      if (cc1[i] == "-internal-isystem" || cc1[i] == "-internal-externc-isystem")
        if (const std::string& dir = cc1[++i]; !spelled.contains(dir)) h.internal.push_back(dir);
    return args;
  });
  // PORK_PRE blir ett anrop som pork ser (se include/pork/annotations.hpp).
  tool.appendArgumentsAdjuster(
      getInsertArgumentAdjuster("-DPORK_ANALYSIS", ArgumentInsertPosition::END));

  auto checked = [&](Factory& factory) {
    if (tool.run(&factory) != 0) return false;
    auto& blocks = names.analysisBlocks;
    if (blocks.empty()) return true;
    // A skipped definition has no AST in the analysis configuration.
    // Parse the build view only when it could establish the exception.
    if (!forDelivery && std::ranges::any_of(blocks, [](const auto& b) { return !b.whole && !b.alternatives; })) {
      tool.appendArgumentsAdjuster(getInsertArgumentAdjuster("-UPORK_ANALYSIS", ArgumentInsertPosition::END));
      IgnoringDiagConsumer ignore;
      tool.setDiagnosticConsumer(&ignore);
      tool.setPrintErrorMessage(false);
      // The build view, with the macros of blocks that hold directives
      // followed through the whole unit (BlockMacros).
      struct BuildView : ASTFrontendAction {
        std::vector<AnalysisBlock>& blocks;
        explicit BuildView(std::vector<AnalysisBlock>& b) : blocks(b) {}
        bool BeginSourceFileAction(CompilerInstance& ci) override {
          ci.getPreprocessor().addPPCallbacks(std::make_unique<BlockMacros>(ci.getSourceManager(), blocks));
          return true;
        }
        std::unique_ptr<ASTConsumer> CreateASTConsumer(CompilerInstance&, llvm::StringRef) override {
          struct Check : ASTConsumer {
            std::vector<AnalysisBlock>& blocks;
            explicit Check(std::vector<AnalysisBlock>& b) : blocks(b) {}
            void HandleTranslationUnit(ASTContext& ctx) override {
              for (auto& b : blocks) b.macrosChecked = true;
              checkWholeDefinitions(ctx, blocks);
            }
          };
          return std::make_unique<Check>(blocks);
        }
      };
      struct BuildViewFactory : FrontendActionFactory {
        std::vector<AnalysisBlock>& blocks;
        explicit BuildViewFactory(std::vector<AnalysisBlock>& b) : blocks(b) {}
        std::unique_ptr<FrontendAction> create() override { return std::make_unique<BuildView>(blocks); }
      } buildView(blocks);
      tool.run(&buildView);
    }
    for (const auto& block : blocks) {
      if (!forDelivery && block.whole) continue;
      for (const auto& [usr, f] : facts) names.analysisFailures.emplace(usr, block.where);
      break;
    }
    return true;
  };

  // A unit run again (STN-62) has shown its warnings already.
  if (quiet) {
    std::string text;
    llvm::raw_string_ostream os(text);
    DiagnosticsTo to{os, false, nullptr};
    Factory factory(trust_, translate, loans, facts, stray, hidden, names, &to);
    tool.setPrintErrorMessage(false);
    return checked(factory);
  }
  if (!diagnostics_) {
    Factory factory(trust_, translate, loans, facts, stray, hidden, names, nullptr);
    return checked(factory);
  }
  std::string text;
  llvm::raw_string_ostream os(text);
  DiagnosticsTo to{os, diagnosticColors_, nullptr};
  bool ok;
  {
    Factory factory(trust_, translate, loans, facts, stray, hidden, names, &to);
    // ClangTool's own line for a unit that fails, in the same place.
    tool.setPrintErrorMessage(false);
    ok = checked(factory);
  }
  if (!ok) {
    llvm::SmallString<256> path(file);
    llvm::sys::fs::make_absolute(path);
    os << "Error while processing " << path << ".\n";
  }
  os.flush();
  if (!text.empty()) diagnostics_(text);
  return ok;
}

}  // namespace pork
