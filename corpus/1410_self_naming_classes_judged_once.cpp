// STN-190, STN-250: a class that names itself through a CRTP base is
// looked at once: its own "no" holds once it is closed. A pointer below
// such a class still borrows.

// std-trust: builtin
#include <future>

template <class Self>
struct Tagged {
  int tag = 0;
};

struct Bud : Tagged<Bud> {
  int v = 0;
};
struct Ring1 : Tagged<Ring1> {
  Bud a;
  Bud b;
};
struct Ring2 : Tagged<Ring2> {
  Ring1 a;
  Ring1 b;
};
struct Ring3 : Tagged<Ring3> {
  Ring2 a;
  Ring2 b;
};
struct Ring4 : Tagged<Ring4> {
  Ring3 a;
  Ring3 b;
};
struct Ring5 : Tagged<Ring5> {
  Ring4 a;
  Ring4 b;
};
struct Ring6 : Tagged<Ring6> {
  Ring5 a;
  Ring5 b;
};
struct Ring7 : Tagged<Ring7> {
  Ring6 a;
  Ring6 b;
};
struct Ring8 : Tagged<Ring8> {
  Ring7 a;
  Ring7 b;
};
struct Ring9 : Tagged<Ring9> {
  Ring8 a;
  Ring8 b;
};
struct Ring10 : Tagged<Ring10> {
  Ring9 a;
  Ring9 b;
};

// rules: STN-250
// expect: stone
int first_bud(Ring10 r) { return r.a.a.a.a.a.a.a.a.a.a.v; }

// rules: STN-190, STN-250
// expect: stone: assuming std::async
int rings_to_task() {
  Ring10 r;
  auto f = std::async(std::launch::async, first_bud, r);
  return f.get();
}

struct Thorn : Tagged<Thorn> {
  const int* at = nullptr;
};
struct Stem : Tagged<Stem> {
  Thorn a;
  Thorn b;
};
struct Briar : Tagged<Briar> {
  Stem a;
  Stem b;
};

// rules: STN-250
// expect: stone
int pointed(Briar b) { return b.a.a.at != nullptr ? 1 : 0; }

// rules: STN-190, STN-250
// expect: not-stone: calls std::async with the argument b of type Briar, which may not change thread: it borrows
int briar_to_task() {
  Briar b;
  auto f = std::async(std::launch::async, pointed, b);
  return f.get();
}
