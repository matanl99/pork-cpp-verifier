// pork-args: --silver
//
// Ett kontrakt säger bara det som står i det: anroparen vet inte att en
// storlek är oförändrad om eftervillkoret inte säger det
// (docs/provable_code.md, "Say what stays the same"). En värdeparameter är i
// PORK_POST ingångsvärdet, så storleken före anropet kan skickas med.

#include <pork/annotations.hpp>

#include <cstddef>
#include <vector>

struct Team {
  std::vector<int> stamina;  // en per spelare
};

// Eftervillkoret säger en gräns, inte att antalet spelare är detsamma.
// rules: SLV-18
// expect: silver: assuming
void tire(Team& t) {
  PORK_PRE(t.stamina.size() <= 8);
  PORK_POST(void, t.stamina.size() <= 8);
  for (int& s : t.stamina) s = s > 0 ? s - 1 : 0;
}

// rules: SLV-18
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size() at 178_silver_unchanged.cpp:32
int last_player_stamina(Team& t) {
  PORK_PRE(t.stamina.size() >= 1 && t.stamina.size() <= 8);
  const std::size_t n = t.stamina.size();
  tire(t);
  return t.stamina[n - 1];
}

// Storleken före anropet som värdeparameter: eftervillkoret kan säga att den
// är oförändrad.
// rules: SLV-18
// expect: silver: assuming
void tire_keeping(Team& t, std::size_t n) {
  PORK_PRE(n <= 8 && t.stamina.size() == n);
  PORK_POST(void, t.stamina.size() == n);
  for (int& s : t.stamina) s = s > 0 ? s - 1 : 0;
}

// rules: SLV-18
// expect: silver: assuming
int last_player_stamina_kept(Team& t) {
  PORK_PRE(t.stamina.size() >= 1 && t.stamina.size() <= 8);
  const std::size_t n = t.stamina.size();
  tire_keeping(t, n);
  return t.stamina[n - 1];
}
