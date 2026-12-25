#pragma once

#include <map>
#include <set>

#include "Attributes.hpp"
#include "AnalysisBlock.hpp"
#include "CTranslate.hpp"
#include "LoanCheck.hpp"
#include "Ports.hpp"
#include "NativeInteger.hpp"

#include <clang/Tooling/CompilationDatabase.h>

#include <functional>
#include <string>
#include <vector>

namespace pork {

// Inkommande adapter: kör clang (LibTooling) över källfilerna och samlar
// FunctionFacts för varje funktionsdefinition utanför systemheaders.
// STN-4: namnen i användarens `type X` som en TU visar, i en systemheader
// eller i projektet.
// What a unit tells the whole program beyond its functions' facts.
struct ReceiptOut;
struct CppProbe {
  std::string program;
  std::vector<std::string> flags;
  std::string domain;
  std::string integerProgram;
  unsigned paths = 1;
  bool vectorSizes = false;
};

struct UnitNotes {
  std::set<unsigned> nativeMacroOffsets;
  bool collectNative = false;
  std::map<std::string, NativeDecision> nativeDecisions;
  bool collectCpp = false;
  bool cppProve = false;
  std::set<std::string> cppSlice;
  std::vector<std::string> cppFlags;
  std::map<std::string, CppProbe> cppProbes;
  std::vector<std::pair<std::string, Replacement>> replacements{};
  std::map<std::string, std::string> definitionFiles;
  std::vector<AnalysisBlock> analysisBlocks;
  std::map<std::string, std::string> analysisFailures;
  bool forDelivery = false;
  bool stoneStrict = false;
  std::map<std::string, std::set<std::string>> symbols;
  std::map<std::string, std::vector<std::string>> preconditions;
  std::map<std::string, std::string> definitionTexts;
  std::map<std::string, std::string> declaredEffects;
  std::map<std::string, std::set<std::string>> calledSymbols;
  std::set<std::string> projectCode;
  std::map<std::string, std::set<std::string>> memberSymbols;
  // STN-4: the names of the trust file's `type X` lines that name a class
  // template or class in a system header, and those that name the project's.
  std::set<std::string> system;
  std::set<std::string> project;
  // STN-7: for a CRTP base B (usr), what in the unit may make a B that is not
  // the base of a D (crtpBreaks).
  std::map<std::string, std::string> crtpBreaks;
  // STN-45: functions (usr) that a declaration without the body marks
  // pork::stone or pork::trusted; the body may be in another unit.
  std::map<std::string, std::string> proofLimits;
  bool multipleUnits = false;
  std::set<std::string> noReturnPromises;
  std::set<std::string> asmLabels;
  // STN-251: the unit's pragmas that are not on the list, and the functions
  // (usr) that they or an attribute on a declaration in the unit reject,
  // whichever unit comes first.
  std::vector<UnknownPragma> pragmas;
  std::map<std::string, std::string> pragmaRejects;
  std::set<std::string> reservedDefinitions;
  std::map<std::string, std::string> receiptProblems;
  std::set<std::string> normalExits;
  std::set<std::string> requiredByDeclaration;
  std::set<std::string> trustedByDeclaration;
};

class ClangFactsSource : public IFactsSource {
 public:
  // `trust.types` behövs redan här: om en typ är en värdetyp avgörs i adaptern.
  // `translate`: översätt lokalt godkända funktioner till C (för Silver).
  ClangFactsSource(const clang::tooling::CompilationDatabase& db,
                   std::vector<std::string> files, std::string resourceDir, TrustList trust,
                   std::optional<TranslateOptions> translate = std::nullopt, LoanOptions loans = {},
                   unsigned jobs = 1, bool flow = false)
      : db_(db), files_(std::move(files)), resourceDir_(std::move(resourceDir)),
        trust_(std::move(trust)), translate_(translate), loans_(std::move(loans)), jobs_(jobs), flow_(flow) {}

  std::expected<FactsMap, std::string> collect() override;
  ReceiptOut* receiptOut = nullptr;
  bool collectNative = false;
  std::map<std::string, NativeDecision> nativeDecisions;
  bool collectCpp = false;
  bool cppProve = false;
  std::set<std::string> cppSlice;
  std::map<std::string, CppProbe> cppProbes;
  bool forDelivery = false;
  bool stoneStrict = false;
  std::map<std::string, std::map<std::string, std::set<std::string>>> symbols;
  std::map<std::string, std::vector<std::string>> preconditions;
  // SHD-6, for a delivery: per delivered function (usr) the SHA-256 of the
  // spelled text of its definition, from the start of the declaration to
  // the closing brace, and what its PORK_EFFECT declares (STN-258).
  std::map<std::string, std::string> definitionTexts;
  std::map<std::string, std::string> declaredEffects;
  // SHD-15, for a delivery: per delivered function (usr) the linker names
  // of the functions the analysis sees it call, also those the bodies of
  // always-inline callees call (the always-inliner copies them into it).
  std::map<std::string, std::set<std::string>> calledSymbols;
  // SHD-15, for a delivery: the linker names of every function definition
  // the analysis gives a verdict, in the project's files (not a system
  // header): also methods, inline functions, template instances and
  // specializations the project defines in namespace std. A symbol of an
  // object that is not here is no code of the project.
  std::set<std::string> projectCode;
  // SHD-15, for a delivery: the linker names of the project's methods,
  // inline functions and template instances with a verdict, over all
  // units, each with the usr (one, or the name is ambiguous).
  std::map<std::string, std::set<std::string>> memberSymbols;
  // Called after each translation unit (done of total, the unit's file),
  // from the thread that analysed it.
  using Progress = std::function<void(std::size_t done, std::size_t total, const std::string& file)>;
  void setProgress(Progress progress) { progress_ = std::move(progress); }
  // Set: clang's own diagnostics for a unit (warnings in the analysed code)
  // are collected while it is parsed and handed over whole after it, from
  // the thread that analysed it, instead of written to stderr as they come
  // (where --progress keeps a line). colors: as clang's own on a terminal.
  using Diagnostics = std::function<void(const std::string& text)>;
  void setDiagnostics(Diagnostics diagnostics, bool colors) {
    diagnostics_ = std::move(diagnostics);
    diagnosticColors_ = colors;
  }
  std::vector<StrayRequirement> strayRequirements() const override { return stray_; }
  std::vector<std::string> hiddenCode() const override { return hidden_; }
  std::vector<std::string> trustWarnings() const override { return trustWarnings_; }

 private:
  bool runOne(const std::string& file, FactsMap& facts, std::vector<StrayRequirement>& stray,
              std::vector<std::string>& hidden, UnitNotes& names,
              const std::map<std::string, StepContract>* steps = nullptr,
              const std::map<std::string, std::string>* loanImports = nullptr, bool quiet = false,
              const std::map<std::string, StepContract>* retrySteps = nullptr) const;

  const clang::tooling::CompilationDatabase& db_;
  std::vector<std::string> files_;
  std::string resourceDir_;
  TrustList trust_;
  std::optional<TranslateOptions> translate_;
  LoanOptions loans_;
  unsigned jobs_;  // översättningsenheter som analyseras samtidigt
  bool flow_;      // --flow: bygg flödesgrafer
  Progress progress_;
  Diagnostics diagnostics_;
  bool diagnosticColors_ = false;
  std::vector<StrayRequirement> stray_;  // collect(): krav utanför funktionskroppar
  std::vector<std::string> hidden_;      // collect(): dold projektkod (STN-128)
  std::vector<std::string> trustWarnings_;  // collect(): `type X` som inte gör något (STN-4)
};

}  // namespace pork
