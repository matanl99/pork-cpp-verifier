// pork-args: --silver --vector-bound=4
//
// SLV-85: testramen antar giltighet (storleksgränser, bool 0/1,
// enums, flyttal) bara för de fält som programmet kan läsa: funktionen,
// det den anropar (kroppar i samma TU), invarianter och kontrakt. Ett värde
// som når kod pork inte ser in i (en std-funktion som inte bara läser
// storleken eller väljer ut ett element) räknas som läst helt. Ett antagande
// som tas bort gör indata större, så ett bevis gäller fortfarande; fallen
// nedan visar att det som läses fortfarande är begränsat och att fynden
// finns kvar.

#include <string>
#include <vector>

struct Part {
  std::string label;
  int weight = 0;
  std::vector<int> codes;
};

struct Order {
  std::vector<Part> parts;
  std::vector<Part> spares;
  int revision = 0;
};

// Läser bara revision: inga antaganden om vektorerna i testramen. Listan
// "assuming" räknas fortfarande ur typerna (försiktigt: den säger mer än
// beviset bygger på).
// rules: SLV-85, SLV-98
// expect: silver: assuming
int revision(const Order& t) { return t.revision; }

// rules: SLV-85, SLV-98
// expect: silver: assuming
int count(const Order& t) { return static_cast<int>(t.parts.size()); }

// rules: SLV-85, SLV-98
// expect: silver: assuming
int first_weight(const Order& t) { return t.parts.empty() ? 0 : t.parts[0].weight; }

// Fyndet finns kvar: elementet läses utan kontroll.
// rules: SLV-85, SLV-98
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size()
int first_weight_unchecked(const Order& t) { return t.parts[0].weight; }

// label läses bara i en anropad funktion. Utan antagandet om dess storlek
// skulle back() läsa utanför strängens lagring.
// rules: SLV-85, SLV-98
// expect: silver: assuming
char last_of_label(const Part& c) { return c.label.empty() ? 'x' : c.label.back(); }

// rules: SLV-85, SLV-98
// expect: silver: assuming
char last_label(const Order& t) { return t.parts.empty() ? 'x' : last_of_label(t.parts[0]); }

// Genom en lambda.
// rules: SLV-85, SLV-98
// expect: silver: assuming
char last_label_lambda(const Order& t) {
  auto last = [](const Part& c) { return c.label.empty() ? 'x' : c.label.back(); };
  return t.parts.empty() ? 'x' : last(t.parts[0]);
}

// Ett nästlat fält som bara når en std-funktion: samma dom som förut.
// rules: SLV-85, SLV-98
// expect: silver: assuming
void add_code(Part& c, int x) { c.codes.push_back(x); }

// rules: SLV-85, SLV-98
// expect: silver: assuming
int sum_codes(const Order& t) {
  int s = 0;
  for (const Part& c : t.parts)
    for (int x : c.codes) s = (s + x % 100) % 100;
  return s;
}
