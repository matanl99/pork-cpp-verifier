// STN-161: inne i en funktion är det en kontextreferens når ett annat objekt
// än en egen parameter vars typ når samma typ.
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
  // rules: STN-53
  // expect: stone: assuming
  char hit(Player& p) {
    game_.players.clear();
    p.x = 1;
    return p.name[0];
  }
};

// rules: STN-53, STN-161
// expect: stone: assuming
char clear_then_read(Spawner& s, const Player& p) {
  s.clear();
  return p.name[0];
}

// g är inte s.game_ (anroparen får inte ge båda).
// rules: STN-161, STN-62
// expect: stone: assuming
char from_other_game(Game& g, Spawner& s) { return clear_then_read(s, g.players[0]); }

// rules: STN-161, STN-62
// expect: stone: assuming
char hit_other_game(Spawner& s, Game& g) { return s.hit(g.players[0]); }

// --- avvisas -----------------------------------------------------------------

// q kan vara ett element i s.game_ (Player når inte Game).
// rules: STN-161, STN-62
// expect: not-stone: loans: operand 'q' of the call to 'Spawner::hit' may be changed by the call through a reference field ('game_.players')
char hit_player(Spawner& s, Player& q) { return s.hit(q); }

// Anroparen får inte ge g och s tillsammans.
// rules: STN-161, STN-53
// expect: not-stone: argument 'g' may refer to the same object as reference field 'Spawner::game_' of 's'
char call_from_other(Game& g, Spawner& s) { return from_other_game(g, s); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"from_other_game", [] {
                  Game a{{Player{LONG, 1}}};
                  Game b{{Player{LONG, 2}}};
                  Spawner s{a};
                  return from_other_game(b, s) == 'a' ? 0 : 1;
                }},
               {"hit_other_game", [] {
                  Game a{{Player{LONG, 1}}};
                  Game b{{Player{LONG, 2}}};
                  Spawner s{a};
                  return hit_other_game(s, b) == 'a' ? 0 : 1;
                }})
#endif
