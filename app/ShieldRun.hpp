#pragma once
#include <map>
#include <string>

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
    bool stdName = false;                 // reached code with a name in std's namespaces
  };
  std::vector<Entry> entries;
  // SHD-15: the other functions of the product's objects that its code
  // reaches; those the analysis has a verdict for as the project's code
  // become product functions (one per usr, the first object's copy).
  std::vector<Entry> reachedCode;
  // SHD-15: per object, the thunks whose code only forwards to a function
  // (thunk name -> that function's linker name), checked by the builder.
  std::map<std::string, std::map<std::string, std::string>> thunks;
  // What the run knows of one function of the product, by usr.
  struct Function {
    std::string name;
    // The verdict and the preconditions, once the analysis reported it.
    std::optional<std::pair<Verdict, std::vector<std::string>>> result;
    // SHD-6: the SHA-256 of its definition's text and its PORK_EFFECT,
    // shown for the product's trusted functions.
    std::optional<std::string> text, effect;
    // SHD-15: the object's code of a lambda it writes joined its row. The
    // analysis checked the lambda's body as part of it, which holds for
    // Stone whatever the lambda is called with; a proof (Bronze, Silver,
    // Gold) covers only the calls this function makes, so the row is
    // Stone at most.
    bool lambdaCode = false;
    // Its parameter types, "(const Row &)", for telling overloads apart.
    std::string parameters;
    // SHD-15: its library references, the calls the analysis saw, and the
    // project code outside the inventory it reaches (class 6).
    std::vector<std::string> references;
    std::set<std::string> analysedCalls;
    std::vector<std::string> unlisted;
  };
  std::map<std::string, Function> functions;
  // SHD-13: a --contracts file and its SHA-256.
  struct ContractFile {
    std::string file, sha256;
  };
  // The file of each contract a --contracts file defines, by C name, and
  // per trusted function (C++ name) whose contract a product function's
  // translation calls, its file.
  std::map<std::string, ContractFile> contractFiles, contractOf;
  // SHD-15: code with a name in std's namespaces that the project defines
  // (a specialization of std::less): class 6, not the library's code.
  std::set<std::string> projectStd;
  // SHD-15, classes 3 and 5: the std code covered std code reaches.
  std::set<std::string> implementation;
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
