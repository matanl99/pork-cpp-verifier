#pragma once
#include "Receipt.hpp"
#include "Shield.hpp"
#include "TextReport.hpp"

#include <llvm/Support/raw_ostream.h>

#include <map>
#include <optional>
#include <ostream>
#include <set>
#include <string>
#include <vector>

namespace pork::shield {
// What a Shield run found, once: the text report and the JSON report
// (--shield-json) are both rendered from it, and the receipt of a library
// product (SHD-11) is filled from it.
struct ShieldResult {
  std::string artifact;
  bool complete = false;
  std::optional<Level> level;
  // The run's highest level: with --gold the summary shows the Gold line,
  // with --diamond the Diamond line too, as an ordinary run's does.
  LevelName top = LevelName::silver;
  // SHD-17: a library product and the number of its interface functions.
  bool library = false;
  std::string archive;  // SHD-17: the library's file name
  std::size_t interfaceFunctions = 0;
  // SHD-6, SHD-10: the trusted functions, the trusted fields the product's
  // functions rest on and the declared effects (name -> effect).
  std::set<std::string> trustedFunctions, trustedFields;
  std::map<std::string, std::string> declaredEffects;
  // SHD-13: a trusted contract the product's proofs assumed, with its
  // --contracts file and that file's SHA-256 (none: the run does not know it).
  struct Contract {
    std::string file, sha256;
  };
  std::map<std::string, std::optional<Contract>> contracts;
  // SHD-15: the standard library the product links.
  struct Std {
    std::string library;
    std::vector<std::string> versions, members, implementation;
  };
  std::optional<Std> std;
  // SHD-15: a library function the product's analysed functions call -> its
  // callers.
  std::map<std::string, std::set<std::string>> libraryCalls;
  // SHD-5: each trust file the analysis read, with its SHA-256.
  std::vector<std::pair<std::string, std::string>> trustFiles;
  std::vector<std::string> external, specification, unused, gaps;
  // SHD-17: the compiler support functions a library product refers to,
  // which its client's link supplies (memcpy, __divti3).
  std::vector<std::string> support;
  // One product function.
  struct Row {
    std::string name, usr, object, build, status;  // status: a level, trusted or not-stone
    bool limiting = false;
    unsigned sizeBound = 0;
    std::string provedFor, reason, goldDetail;
    std::optional<std::string> flow;  // the Bronze flow check: empty when it held
    std::vector<std::string> preconditions, assumptions;
    bool assumesContract = false;
    bool interface = false;  // SHD-17: an interface function (JSON: in a library product)
    std::string exitType, exitGuard;  // SHD-18: a proved declared exit, on a Silver row or above
    std::optional<std::vector<std::string>> uncovered, unlisted;
    bool trusted = false;
    std::optional<std::string> definitionText, declaredEffect;
  };
  std::vector<Row> rows;
  // A function of pork's proved runtime (SHD-7): Silver, not product code.
  struct RuntimeRow {
    std::string usr, object, build, proved, notStone;
    bool limiting = false;
  };
  std::vector<RuntimeRow> runtime;
};

std::string label(Level level);

// The marks of the text report: as in an ordinary run (--color, NO_COLOR,
// a terminal on stdout), with the verdict words always shown.
std::string leading(bool color, TextReport::Badge badge);

// SHD-10: the trust a product with a level rests on, as the verdict line
// counts it: `, 1 trusted function, 1 declared effect`.
std::string trustCounts(const ShieldResult& result);

// The text report, from the verdict line to the verdict line again.
void writeText(std::ostream& os, const ShieldResult& result, bool color);

// The JSON report (--shield-json), one line.
void writeJson(llvm::raw_ostream& os, const ShieldResult& result);

// SHD-11: what the receipt of the product says about it (a product with a
// level only).
ReceiptShield receiptShield(const ShieldResult& result);
}  // namespace pork::shield
