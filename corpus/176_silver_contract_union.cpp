// pork-args: --silver
//
// Resultatet av ett kontraktsanrop är ett godtyckligt värde som uppfyller
// eftervillkoret. I C kommer det från en nondet-funktion, aldrig från en
// oinitierad variabel: att läsa en sådan är odefinierat beteende i C. Med ett
// oinitierat resultat gav kopian av det andra unionalternativet (std::variant
// blir en union) ett fynd i anroparen som inget C++-beteende motsvarar.

#include <pork/annotations.hpp>

#include <cassert>
#include <variant>

struct RunTo {
  int player{0};
  int target{0};
};
struct PassTo {
  int player{0};
  int receiver{0};
};
using Command = std::variant<RunTo, PassTo>;

// rules: SLV-18, SLV-25
// expect: silver: assuming
Command pass_cmd(int a, int b) {
  PORK_PRE(b >= 0 && b < 10);
  PORK_POST(Command r, std::holds_alternative<PassTo>(r) && std::get<PassTo>(r).receiver == b);
  return PassTo{a, b};
}

// Kopian av det andra alternativet ur kontraktets resultat.
// rules: SLV-18, SLV-25
// expect: silver: assuming
int receiver_of(int a) {
  const Command c = pass_cmd(a, 7);
  const PassTo p = std::get<PassTo>(c);
  assert(p.receiver == 7);
  return p.receiver;
}
