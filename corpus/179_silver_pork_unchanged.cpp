// pork-args: --silver
//
// PORK_UNCHANGED(e) (SLV-49): e har samma värde vid varje return som vid
// ingången. Silver bevisar det i funktionen, och en anropare vet efter
// anropet att e är oförändrat (jämför 178, där bara en gräns står i
// eftervillkoret).

#include <pork/annotations.hpp>

#include <cstddef>
#include <vector>

struct Team {
  std::vector<int> stamina;  // en per spelare
};

// rules: SLV-49
// expect: silver: assuming
void tire(Team& t) {
  PORK_PRE(t.stamina.size() <= 8);
  PORK_UNCHANGED(t.stamina.size());
  for (int& s : t.stamina) s = s > 0 ? s - 1 : 0;
}

// Anroparen vet att storleken är densamma: n - 1 är fortfarande ett index.
// rules: SLV-49
// expect: silver: assuming
int last_player_stamina(Team& t) {
  PORK_PRE(t.stamina.size() >= 1 && t.stamina.size() <= 8);
  const std::size_t n = t.stamina.size();
  tire(t);
  return t.stamina[n - 1];
}

// Flera anrop i rad: likheten följer med genom varje kontrakt.
// rules: SLV-49
// expect: silver: assuming
int after_three_ticks(Team& t) {
  PORK_PRE(t.stamina.size() >= 1 && t.stamina.size() <= 8);
  const std::size_t n = t.stamina.size();
  for (int k = 0; k < 3; ++k) tire(t);
  return t.stamina[n - 1];
}

// Lovar för mycket: storleken ändras på en väg. Underkänns i funktionen.
// rules: SLV-49
// expect: stone: not silver: unchanged value of 'add_player': t.stamina.size()
void add_player(Team& t, bool join) {
  PORK_PRE(t.stamina.size() <= 8);
  PORK_UNCHANGED(t.stamina.size());
  if (join) t.stamina.push_back(10);
}

// Fält i *this och en bool.
class Clock {
 public:
  // rules: SLV-49
  // expect: silver
  void step() {
    PORK_PRE(now_ < 1000);
    PORK_UNCHANGED(limit_);
    PORK_UNCHANGED(paused_);
    if (!paused_ && now_ < limit_) ++now_;
  }

  // rules: SLV-49
  // expect: silver
  int left() {
    PORK_PRE(now_ >= 0 && now_ <= limit_ && limit_ < 1000);
    const int before = limit_;
    step();
    return before - limit_;  // 0; utan PORK_UNCHANGED vore limit_ godtyckligt
  }

 private:
  int now_ = 0;
  int limit_ = 100;
  bool paused_ = false;
};

// Inte ett heltal, bool eller enum: ingen likhet att jämföra.
// rules: SLV-49
// expect: not-stone: PORK_UNCHANGED needs an integer, bool or enum value
void reset_all(Team& t) {
  PORK_UNCHANGED(t.stamina);
  for (int& s : t.stamina) s = 10;
}

// Bara först i kroppen, som PORK_PRE och PORK_POST.
// rules: SLV-49
// expect: not-stone: PORK_UNCHANGED must come before all other statements
void late(Team& t) {
  t.stamina.clear();
  PORK_UNCHANGED(t.stamina.size());
}
