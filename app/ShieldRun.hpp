#pragma once
#include "ClangFactsSource.hpp"
#include "Shield.hpp"
#include "TextReport.hpp"

namespace pork::shield {
struct Run {
  struct Entry {
    std::string source, object, build, symbol;
    std::vector<std::string> calls{};     // SHD-15: what its code refers to outside the product
    std::vector<std::string> unlisted{};  // SHD-15, class 6: project code it reaches outside the inventory
    std::vector<std::string> stdCode{};   // the code with a name in std's namespaces it reaches
    bool exported = false;                // SHD-17: part of a library's interface
  };
  std::vector<Entry> entries;
  // SHD-15: the other functions of the product's objects that its code
  // reaches; those the analysis has a verdict for as the project's code
  // become product functions (one per usr, the first object's copy).
  std::vector<Entry> reachedCode;
  std::map<std::string, std::string> names;
  std::map<std::string, std::pair<Verdict, std::vector<std::string>>> results;
  // SHD-6: per function (usr) the SHA-256 of its definition's text and its
  // PORK_EFFECT, shown for the product's trusted functions.
  std::map<std::string, std::string> texts, effects;
  // SHD-13: the C name of each contract a --contracts file defines -> the
  // file, each file's SHA-256, and per trusted function (C++ name) whose
  // contract a product function's translation calls, the file.
  std::map<std::string, std::string> contractFiles, contractHashes, contractOf;
  // SHD-15: per function (usr) its library references and the calls the
  // analysis saw.
  std::map<std::string, std::vector<std::string>> references;
  std::map<std::string, std::set<std::string>> analysedCalls;
  std::map<std::string, std::vector<std::string>> unlisted;
  // SHD-15: code with a name in std's namespaces that the project defines
  // (a specialization of std::less): class 6, not the library's code.
  std::set<std::string> projectStd;
  std::set<std::string> interface;  // SHD-17: usr of each interface function of a library
  Inventory inventory;
  bool matched = false;
  void match(const ClangFactsSource& source);
};

class Report : public TextReport {
 public:
  using TextReport::TextReport;
  Run* delivery = nullptr;
  const ClangFactsSource* source = nullptr;
  void function(const FunctionFacts& f, const Verdict& v) override;
};

int runShield(int argc, const char** argv, int (*analyze)(int, const char**, Run*));
}  // namespace pork::shield
