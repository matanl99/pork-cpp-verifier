#pragma once

// Bronze steg 1 (docs/bronze.md): det härledda flödet, utan dom. Adaptern
// översätter en funktionskropp till en liten flödesgraf (FlowGraph); kärnan
// räknar ut vad varje utdata kan bero på och vad som skrivs garanterat, och
// sätter ihop sammanfattningarna över anrop och översättningsenheter.
//
// Platser är vägar från en parameter eller en lokal: "price", "result.total",
// "this.total", "v[*]" (något element: varje skrivning dit är svag, det gamla
// innehållet finns kvar). Ingångsvärdet av en plats heter som platsen. Ett
// fältsteg kan bära sin klass, "total@Totals": identiteten, medan utskriften
// visar "total" (eller "Totals::total" om två fält annars ser lika ut).

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace pork {

// En källa i ett uttryck: en plats som läses eller resultatet av ett anrop.
struct FlowValue {
  enum class Kind { place, call };
  Kind kind = Kind::place;
  std::string place;
  unsigned call = 0;  // FlowCall::id

  static FlowValue read(std::string p) { return {Kind::place, std::move(p), 0}; }
  static FlowValue result(unsigned id) { return {Kind::call, {}, id}; }
  bool operator==(const FlowValue&) const = default;
};
using FlowValues = std::vector<FlowValue>;

// SLV-249, BRZ-2: the place prefix of a value that is what decides whether
// call n throws ("!raised#n"): the condition of a try dispatch whose
// handlers run when the call throws.
inline constexpr const char* kRaisedPrefix = "!raised#";

// Ett anrop. Argumenten står i den anropade funktionens parameterordning;
// för en metod är argument 0 objektet (`this`).
struct FlowCall {
  unsigned id = 0;
  std::string usr;  // tom: okänd kod, konservativt
  std::string name;
  std::vector<FlowValues> args;   // argumentets värde (för en referens: platsens innehåll)
  std::vector<std::string> refs;  // platsen en skrivbar referens binds till, "" annars
  std::vector<FlowValues> refIndex;  // per referens: indexet när platsen är ett element (v[i])
  // BRZ-2: anropet når en port (dispatch). Implementationen kan hålla
  // referenser till allt utanför funktionen och skriva det.
  bool port = false;
  // Argumenten som är platsen själv (objektet, en referens) eller en
  // trivial kopia av den: den anropades flöde får läsas del för del i dem.
  std::set<unsigned> partwise;
  // Standardbiblioteket (BRZ-7, F4): okänd kod, men ingen verkan utanför
  // programmets egna objekt som gör en oanvänd initiering meningsfull.
  bool library = false;
  // BRZ-2: a std function whose exception its arguments and object decide
  // (`v.at(i)`, `o.value()`): a caller that catches it sees the outputs as
  // they are there, as for a call of the program's own that may throw.
  bool throws = false;
  bool operator==(const FlowCall&) const = default;
};

// BRZ-7: en sats eller ett villkor i meddelanden. Tom `what`: dold, rapporteras inte.
struct FlowNote {
  std::string what;  // "the call of 'f'", "the condition"
  unsigned line = 0;
  unsigned column = 0;
  // BRZ-8: suppress only the warning, preserving the BRZ-7 requirement check.
  bool visibleOnThrow = false;
  bool operator==(const FlowNote&) const = default;
};

struct FlowStmt {
  enum class Kind { assign, weak, call, ret };
  Kind kind = Kind::assign;
  std::string target;  // assign, weak (weak: det gamla värdet kan finnas kvar)
  FlowValues values;   // assign, weak, ret
  FlowCall call;       // call
  FlowNote note;       // BRZ-7
  // assign: en kopia av en trivialt kopierbar typ, som flödet får
  // kopiera del för del. Annars kan en egen kopieringskonstruktor blanda delarna.
  bool partwise = false;
  // En del av närmast föregående sats utan part (ett fält i en
  // klammerinitiering). BRZ-7 ser satsen och dess delar som en: den har
  // verkan om någon av dem har det, och bara den första rapporteras.
  bool part = false;
  bool operator==(const FlowStmt&) const = default;
};

struct FlowBlock {
  std::vector<FlowStmt> stmts;
  FlowValues cond;              // villkoret som väljer efterföljare
  std::vector<unsigned> succs;  // index i FlowGraph::blocks
  FlowNote condNote;            // BRZ-7: villkoret
  // BRZ-7: a switch without a case label: the condition is evaluated and
  // chooses nothing, so it has no effect even with a single successor.
  bool condChoosesNothing = false;
  // BRZ-8: calls that can expose outputs to a handler, by the number of
  // statements already evaluated. Some constructors have no call statement.
  std::set<std::size_t> unwindAfter = {};
  bool operator==(const FlowBlock&) const = default;
};

// Bronze (spec/3_bronze.txt): PORK_DEPENDS(output, allowed...) eller
// PORK_DEPENDS_RESULT(allowed...) (output "return"). error: kravet själv är
// felskrivet (då håller det inte).
struct FlowRequirement {
  std::string output;
  std::vector<std::string> allowed;
  std::string error;
  // Utdatan och de av dess fält som är structar, med sina fält (platser
  // i flödets namn). En plats vars fält alla skrivs på varje normal returväg
  // är skriven i sin helhet. Tom: typen delas inte upp (union, referensfält,
  // namnlösa medlemmar, inga fält).
  std::map<std::string, std::vector<std::string>> parts;
  bool operator==(const FlowRequirement&) const = default;
};

struct FlowGraph;

// En lokal lambdas kropp under anropsoperatorns USR. `body` har alltid
// ett element: std::vector får ha en ofullständig elementtyp (FlowGraph är
// inte färdig här), std::pair får inte. clang avvisar
// `std::vector<std::pair<std::string, FlowGraph>>` i FlowGraph, och då går
// pork inte att analysera med pork.
struct FlowClosure {
  std::string usr;
  std::vector<FlowGraph> body;
  bool operator==(const FlowClosure&) const;
};

struct FlowGraph {
  std::vector<FlowBlock> blocks;
  unsigned entry = 0;
  unsigned exit = 0;  // normal retur
  // Parametrarna i ordning (`this` först för en metod) och vilka som är
  // utdata: icke-const referenser, `this` i en icke-const metod.
  std::vector<std::string> params;
  std::vector<bool> outputs;
  // Parametrar utanför funktionen (referenser, också const, och `this`): det
  // en port kan nå (BRZ-2).
  std::vector<bool> outside;
  bool returnsValue = false;
  // noexcept: an exception that would leave the function ends the program
  // instead (std::terminate), so no caller sees it (BRZ-2).
  bool noThrow = false;
  std::string unsupported;  // inte tom: flödet räknas inte ut, och varför
  std::vector<FlowRequirement> requirements;
  // Lokala lambdors kroppar, under anropsoperatorns USR. Fångster per
  // referens är utdataparametrar, fångster per värde och lambdans egna
  // parametrar indata. Ett anrop med den USR:en använder kroppens sammanfattning.
  std::vector<FlowClosure> closures;
  bool operator==(const FlowGraph&) const = default;
};

inline bool FlowClosure::operator==(const FlowClosure&) const = default;

// Det härledda flödet för en funktion, uttryckt i dess parametrar.
struct FlowSummary {
  bool known = false;      // false: okänd kod (konservativ vid anrop)
  std::string why;         // !known: varför
  std::vector<std::string> params;  // som i FlowGraph (för att översätta vid anrop)
  // utdata ("return" eller en plats under en utdataparameter) -> ingångsvärden
  std::map<std::string, std::set<std::string>> deps;
  std::set<std::string> always;  // platser som skrivs på varje normal returväg
  // Verkan utanför utdata: anrop av okänd kod (eller av en funktion med sådan
  // verkan), eller ett kast. Ett sådant anrop har alltid verkan (BRZ-7).
  bool external = false;
  // BRZ-2: funktionen anropar (kanske genom andra) en port; ett anrop av den
  // kan skriva allt utanför anroparen.
  bool port = false;
  // BRZ-7, F4: funktionen kan (kanske genom andra) nå egen kod utan kropp
  // (betrodd), en port eller ett kast: verkan utanför programmets objekt.
  // Ett anrop av den gör en oanvänd initiering av resultatet meningsfull.
  bool outside = false;
  // BRZ-2: the function may throw (a throw, or a call of a function of the
  // program that may): the outputs' flow includes those exits.
  bool mayThrow = false;
  // BRZ-2: the inputs that decide whether it throws (what led to each throw
  // and to each call that may throw, with that call's own), when known. A
  // write of the caller after the call depends on these, translated to its
  // arguments; without them (a receipt) on all the arguments.
  std::optional<std::set<std::string>> throwDeps;
  // BRZ-7: satser och villkor vars värde inte når någon utdata. Räknas efter
  // fixpunkten (inte en del av den).
  std::vector<FlowNote> noEffect;
  bool operator==(const FlowSummary&) const = default;
};

// Ett flöde per funktion (usr). Funktioner utan graf (betrodda, ingen
// definition) är okända. Anrop använder den anropades sammanfattning;
// rekursion löses med fixpunkt.
// `fixed`: the flows of functions without a graph here that are known from
// elsewhere (a receipt, STN-228); a call of one uses it as a summary. They are
// not in the result.
std::map<std::string, FlowSummary> computeFlows(const std::map<std::string, FlowGraph>& graphs,
                                                const std::map<std::string, FlowSummary>& fixed = {});

// BRZ-7: fyller FlowSummary::noEffect för varje funktion med känt flöde.
// "the condition at line 5"
std::string describe(const FlowNote& n);

void findNoEffect(const std::map<std::string, FlowGraph>& graphs, std::map<std::string, FlowSummary>& flows,
                  const std::map<std::string, FlowSummary>& fixed = {});

// En funktion för sig, med givna sammanfattningar för de anropade.
FlowSummary summarize(const FlowGraph& g, const std::map<std::string, FlowSummary>& callees);

// BRZ-2: tomt om kravet håller mot flödet, annars varför inte
// ("audit depends on discount, which PORK_DEPENDS does not allow").
std::string checkRequirement(const FlowSummary& s, const FlowRequirement& r);

// Raderna i rapporten: "return <- discounted, price",
// "audit <- price (always written)".
std::vector<std::string> flowLines(const FlowSummary& s);

}  // namespace pork
