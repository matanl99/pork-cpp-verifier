// STN-186: the initializer of a variable with static storage runs, but
// is no function. When it fills a std::unique_ptr<T> or std::shared_ptr<T>
// outside the owner model (directly, in a lambda it runs, or through the
// default member initializer of a class it constructs), it is reported as an
// entry of its own, not stone, and every Stone receiver of such an owner is
// rejected.
// std-trust: builtin
#include <memory>

struct Gauge { int reading = 1; };
struct Valve { int reading = 2; };
struct Pump { int reading = 3; };
struct Tank { int reading = 4; };

Gauge gauge;
Valve valve;
Pump pump;

// rules: STN-186
// expect: not-stone: takes ownership of a raw pointer
std::shared_ptr<Gauge> gauge_owner(&gauge);

// rules: STN-186
// expect: not-stone: takes ownership of a raw pointer
std::unique_ptr<Valve> valve_owner = [] { return std::unique_ptr<Valve>(&valve); }();

struct Station {
  std::shared_ptr<Pump> pump_owner{&pump};
};

// rules: STN-186
// expect: not-stone: takes ownership of a raw pointer
Station station;

// make_shared stays inside the owner model: no entry.
std::shared_ptr<Tank> tank_owner = std::make_shared<Tank>();

// rules: STN-186
// expect: not-stone: which takes ownership of a raw pointer (STN-186)
int gauge_reading(std::shared_ptr<Gauge> g) { return g ? g->reading : 0; }

// rules: STN-186
// expect: not-stone: which takes ownership of a raw pointer (STN-186)
int valve_reading(std::unique_ptr<Valve> v) { return v ? v->reading : 0; }

// rules: STN-186
// expect: not-stone: which takes ownership of a raw pointer (STN-186)
int pump_reading(std::shared_ptr<Pump> p) { return p ? p->reading : 0; }

// rules: STN-186
// expect: stone: assuming
int tank_reading(std::shared_ptr<Tank> t) { return t ? t->reading : 0; }
