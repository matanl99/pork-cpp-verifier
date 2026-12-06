#pragma once

#include "Ports.hpp"

#include <ostream>

namespace pork {

// Utgående adapter, kompilatorlikt format.
//
// out, en rad per funktion:
//   fil:rad:kolumn: namn: stone
//   fil:rad:kolumn: namn: stone: assuming a, b
//   fil:rad:kolumn: namn: trusted
//   fil:rad:kolumn: namn: not-stone: orsak
// err, varningar och brutna krav:
//   fil:rad:kolumn: warning: the condition has no effect
//   fil:rad:kolumn: error: 'namn' is marked pork::stone but is not-stone: orsak
class TextReport : public IReport {
 public:
  // colorOut/colorErr: färg på domordet och på error:/warning: (--color),
  // var för sig per ström. Av: samma text som utan färg.
  TextReport(std::ostream& out, std::ostream& err, bool colorOut = false, bool colorErr = false)
      : out_(out), err_(err), colorOut_(colorOut), colorErr_(colorErr) {}
  void function(const FunctionFacts& f, const Verdict& v) override;
  void violation(const FunctionFacts& f, const Verdict& v) override;
  void strayRequirement(const StrayRequirement& s) override;
  void warning(const Warning& w) override;
  void error(const std::string& message) override;

 private:
  std::ostream& out_;
  std::ostream& err_;
  bool colorOut_;
  bool colorErr_;
};

}  // namespace pork
