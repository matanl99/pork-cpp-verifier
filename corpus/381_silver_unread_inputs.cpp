// pork-args: --silver --vector-bound=4
//
// P-22 (SLV-85): testramen antar giltighet (storleksgränser, bool 0/1,
// enums, flyttal) bara för de fält som programmet kan läsa: funktionen,
// det den anropar (kroppar i samma TU), invarianter och kontrakt. Ett värde
// som når kod pork inte ser in i (en std-funktion som inte bara läser
// storleken eller väljer ut ett element) räknas som läst helt. Ett antagande
// som tas bort gör indata större, så ett bevis gäller fortfarande; fallen
// nedan visar att det som läses fortfarande är begränsat och att fynden
// finns kvar.

#include <string>
#include <vector>

struct Commodity {
  std::string name;
  int low = 0;
  std::vector<int> items;
};

struct Trade {
  std::vector<Commodity> commodities;
  std::vector<Commodity> special;
  int version = 0;
};

// Läser bara version: inga antaganden om vektorerna i testramen. Listan
// "assuming" räknas fortfarande ur typerna (försiktigt: den säger mer än
// beviset bygger på).
// rules: SLV-85, SLV-98
// expect: silver: assuming
int version(const Trade& t) { return t.version; }

// rules: SLV-85, SLV-98
// expect: silver: assuming
int count(const Trade& t) { return static_cast<int>(t.commodities.size()); }

// rules: SLV-85, SLV-98
// expect: silver: assuming
int first_low(const Trade& t) { return t.commodities.empty() ? 0 : t.commodities[0].low; }

// Fyndet finns kvar: elementet läses utan kontroll.
// rules: SLV-85, SLV-98
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size()
int first_low_unchecked(const Trade& t) { return t.commodities[0].low; }

// Namnet läses bara i en anropad funktion. Utan antagandet om dess storlek
// skulle back() läsa utanför strängens lagring.
// rules: SLV-85, SLV-98
// expect: silver: assuming
char last_of_name(const Commodity& c) { return c.name.empty() ? 'x' : c.name.back(); }

// rules: SLV-85, SLV-98
// expect: silver: assuming
char last_name(const Trade& t) { return t.commodities.empty() ? 'x' : last_of_name(t.commodities[0]); }

// Genom en lambda.
// rules: SLV-85, SLV-98
// expect: silver: assuming
char last_name_lambda(const Trade& t) {
  auto last = [](const Commodity& c) { return c.name.empty() ? 'x' : c.name.back(); };
  return t.commodities.empty() ? 'x' : last(t.commodities[0]);
}

// Ett nästlat fält som bara når en std-funktion: samma dom som förut.
// rules: SLV-85, SLV-98
// expect: silver: assuming
void add_item(Commodity& c, int x) { c.items.push_back(x); }

// rules: SLV-85, SLV-98
// expect: silver: assuming
int sum_items(const Trade& t) {
  int s = 0;
  for (const Commodity& c : t.commodities)
    for (int x : c.items) s = (s + x % 100) % 100;
  return s;
}
