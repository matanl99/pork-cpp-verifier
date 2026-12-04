// STN-53, STN-62: ett referensargument kan självt vara ett element i det en
// kontextreferens når. Anropet som ändrar genom referensfältet får inte få
// det, inte bara lån in i ägd lagring.
#include <string>
#include <vector>

#define LONG "a string that is long enough to live on the heap, not inline"

struct Player {
  std::string name;
  int x;
};
struct Game {
  std::vector<Player> players;
};
struct Spawner {
  Game& game_;
  // rules: STN-53
  // expect: stone: assuming
  void clear() const { game_.players.clear(); }
};

// rules: STN-53
// expect: stone: assuming
char clear_then_read(Spawner& s, const Player& p) {
  s.clear();
  return p.name[0];
}

// q kan vara s.game_.players[0].
// rules: STN-53, STN-62
// expect: not-stone: loans: operand 'q' of the call to 'clear_then_read' may be changed by the call through a reference field ('game_.players')
char pass_player(Spawner& s, const Player& q) { return clear_then_read(s, q); }

// En kopia är oberoende.
// rules: STN-53, STN-62
// expect: stone: assuming
char pass_copy(Spawner& s, const Player& q) {
  Player c = q;
  return clear_then_read(s, c);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"pass_player", [] {
                  Game g{{Player{LONG, 1}}};
                  Spawner s{g};
                  return pass_player(s, g.players[0]) == 'a' ? 0 : 1;
                }},
               {"pass_copy", [] {
                  Game g{{Player{LONG, 1}}};
                  Spawner s{g};
                  return pass_copy(s, g.players[0]) == 'a' ? 0 : 1;
                }})
#endif
