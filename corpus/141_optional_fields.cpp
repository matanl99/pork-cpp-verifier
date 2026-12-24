// std-trust: builtin
#include <string>
#include <optional>
#include <utility>
struct Pair { std::string name; std::string value; };

// rules: STN-96
// expect: stone: assuming std::basic_string::operator=
Pair take(std::optional<Pair> p) {
  Pair a;
  if (p) {
    a.name = std::move(p->name);
    a.value = std::move(p->value);
  }
  return a;
}

// rules: STN-96
// expect: not-stone: used after std::move(p->name)
Pair repeat(std::optional<Pair> p) {
  Pair a;
  if (p) {
    a.name = std::move(p->name);
    a.value = std::move(p->name);
  }
  return a;
}

// rules: STN-96
// expect: not-stone: used after std::move(p->name)
Pair whole(std::optional<Pair> p) {
  Pair a;
  if (p) {
    a.name = std::move(p->name);
    return *p;
  }
  return a;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"take", [] {
       Pair a = take(Pair{"key", "text"});
       return a.name == "key" && a.value == "text" ? 0 : 1;
    }})
#endif
