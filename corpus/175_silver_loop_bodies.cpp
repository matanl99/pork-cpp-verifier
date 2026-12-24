// pork-args: --silver --unwind=100
//
// Loopar som är dyra för bevisaren (docs/provable_code.md): kroppen som egen
// funktion med kontrakt, och en konstant loopgräns.

#include <pork/annotations.hpp>

#include <algorithm>

struct Ball {
  float x;
  float v;
};

// Loopkroppen som egen funktion. Eftervillkoret är samma gränser som
// förvillkoret, så nästa varv kan anropa den igen. Gränsen för v (|v| <= 9.9)
// följer av förvillkoret: bevisaren härleder den, så inget skydd behövs. Clamp
// på x är beteende (bollen stannar vid kanten), inte ett skydd.
// rules: SLV-18
// expect: silver: assuming std::clamp
Ball tick(Ball b) {
  PORK_PRE(b.x >= -1000.0F && b.x <= 1000.0F && b.v >= -10.0F && b.v <= 10.0F);
  PORK_POST(Ball r, r.x >= -1000.0F && r.x <= 1000.0F && r.v >= -10.0F && r.v <= 10.0F);
  float v = b.v * 0.98F + 0.1F * b.x / 1000.0F;
  float x = std::clamp(b.x + v * 0.5F, -1000.0F, 1000.0F);
  return {x, v};
}

// Anroparen ser bara kontraktet: 60 varv är 60 antaganden, inte 60 kopior av
// flyttalsräkningen. Med kroppen direkt i loopen växer tiden med antalet varv
// (32 varv: minuter; 60: över 300 s), så den formen finns inte i korpusen.
// rules: SLV-4, SLV-18
// expect: silver: assuming std::clamp
Ball run(Ball b) {
  PORK_PRE(b.x >= -1000.0F && b.x <= 1000.0F && b.v >= -10.0F && b.v <= 10.0F);
  for (int t = 0; t < 60; ++t) b = tick(b);
  return b;
}

// Ett eftervillkor säger bara ett intervall: bevisaren måste anta att loopen
// kan gå 600 varv.
// rules: SLV-18
// expect: silver
int ticks() {
  PORK_POST(int r, r >= 1 && r <= 600);
  return 84;
}

// rules: SLV-16, SLV-18
// expect: stone: not silver: loop proof reached the unrolling limit of 100 steps (raise --unwind) at 175_silver_loop_bodies.cpp:54
int count_by_call(int n) {
  PORK_PRE(n >= 0 && n <= 10);
  int s = n;
  for (int t = 0; t < ticks(); ++t) s += 1;
  return s;
}

constexpr int kTicks = 84;

// Samma loop med en konstant gräns: 84 varv.
// rules: SLV-16
// expect: silver
int count_by_constant(int n) {
  PORK_PRE(n >= 0 && n <= 10);
  int s = n;
  for (int t = 0; t < kTicks; ++t) s += 1;
  return s;
}
