#include <algorithm>
#include <cmath>
#include <variant>
struct Run {
  int speed;
};
struct Pass {
  int from;
  int to;
};
using Command = std::variant<Run, Pass>;
// The second alternative holds the values that fail.
int pass_gap(const Command& c) {
  if (const Pass* p = std::get_if<Pass>(&c)) return 10 / ((p->from & 7) - (p->to & 7) - 3);
  return 0;
}
int run_speed(const Command& c) {
  if (const Run* r = std::get_if<Run>(&c)) return 6 / ((r->speed & 15) - 9);
  return 0;
}
int which(const Command& c, int n) {
  if (c.index() == 1 && n == 4) return 8 / (n - 4);
  return 0;
}
// Functions whose bodies are in the contract file.
float clamped(float x) { return 1.0f / (std::clamp(x, 0.0f, 10.0f) - 10.0f); }
float distance(float x) {
  if (x < -100.0f || x > 100.0f) return 0.0f;
  return 2.0f / (std::fabs(x) - 5.0f);
}
int safe_variant(const Command& c) { return int(c.index()) + 1; }
