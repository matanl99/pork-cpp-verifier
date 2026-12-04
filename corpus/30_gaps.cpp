// Kända luckor: idiomatisk C++ från rugby som är säker men inte Stone än.
// Förväntningarna beskriver dagens dom. När en lucka stängs ändras raden
// (och fallet flyttas till rätt korpusfil).

#include <algorithm>
#include <map>
#include <optional>
#include <variant>
#include <vector>

struct Pass { int from{0}; int to{0}; };
struct Run { int who{0}; };
using Cmd = std::variant<Run, Pass>;
struct Planned { int tick{0}; Cmd cmd; };

// 2. Täcks av STN-79 (lambda som argument): corpus/71_lambda_arguments.cpp.


// Luckor från porks egen core/Classify.cpp (självanalys, 1/7 Stone).

// 8. Elementet från map::operator[] som objekt i ett muterande anrop:
// insättningen sker före push_back, så ordningen är väldefinierad.
// Täcks av STN-133 (corpus/226_map_subscript.cpp).
// rules: STN-133
// expect: stone: assuming
void index_append(std::map<int, std::vector<int>>& index, int key) {
  index[key].push_back(key);
}

// 9. Tilldelning till map::operator[] (insättning, sedan tilldelning av elementet).
// Täcks av STN-133.
// rules: STN-133
// expect: stone: assuming
void index_assign(std::map<int, int>& index, int key) {
  index[key] = 1;
}

// 10. Täcks av STN-99 (statisk lokal konstant): corpus/148_static_sentinel.cpp.

// 11. Täcks av STN-98 (range-for över en const T& från ett anrop):
// corpus/147_call_results.cpp.

// 12. Vektor av pekare till const-element i en const&-parameter, som lever
// kortare än parametern (en lista av lån). Godtas (STN-160, korpus 294).
// rules: STN-14, STN-160
// expect: stone: assuming
int count_positive(const std::vector<Pass>& passes) {
  std::vector<const Pass*> positive;
  for (const Pass& p : passes)
    if (p.to > 0) positive.push_back(&p);
  return static_cast<int>(positive.size());
}

// 13. Täcks av STN-97 (fält i resultatet av det yttersta anropet):
// corpus/147_call_results.cpp.
