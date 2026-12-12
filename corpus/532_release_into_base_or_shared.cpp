// STN-90: `o.release()` of a std::unique_ptr<D> (std::default_delete)
// handed straight to a new owner: a std::shared_ptr<D> (constructor, reset,
// std code that makes one), or an owner of a base B of D. The base must be
// public and unambiguous and have a virtual destructor, else deleting the
// object as a B is undefined. A std::unique_ptr<int[]> is handed over only
// to an owner of int[].
// std-trust: builtin
#include <map>
#include <memory>
#include <vector>

struct Figure {
  // rules: STN-90
  // expect: stone
  virtual ~Figure() = default;
  int sides = 0;
};
struct Square : Figure {
  int edge = 2;
};

struct Plain {
  int tag = 0;
};
struct Wide : Plain {
  int extra[4] = {1, 2, 3, 4};
};

struct Cell {
  int edge = 2;
};
// Its own type: an owner made from a raw pointer makes every owner of the
// type suspect (STN-186).
struct Note {
  int edge = 2;
};

// rules: STN-90
// expect: stone: assuming
int share_released() {
  auto src = std::make_unique<Cell>();
  std::shared_ptr<Cell> s(src.release());
  return s->edge;
}

// rules: STN-90
// expect: stone: assuming
int reset_shared() {
  auto src = std::make_unique<Cell>();
  std::shared_ptr<Cell> s;
  s.reset(src.release());
  return s->edge;
}

// rules: STN-90
// expect: stone: assuming
int to_base() {
  auto src = std::make_unique<Square>();
  std::unique_ptr<Figure> s(src.release());
  return s->sides;
}

// rules: STN-90
// expect: stone: assuming
int reset_base() {
  auto src = std::make_unique<Square>();
  std::unique_ptr<Figure> s;
  s.reset(src.release());
  return s->sides;
}

// rules: STN-90
// expect: stone: assuming
std::size_t map_of_base(std::map<int, std::unique_ptr<Figure>>& out) {
  auto src = std::make_unique<Square>();
  out.emplace(1, src.release());
  return out.size();
}

// rules: STN-90
// expect: stone: assuming
std::size_t shared_in_vector(std::vector<std::shared_ptr<Cell>>& out) {
  auto src = std::make_unique<Cell>();
  out.emplace_back(src.release());
  return out.size();
}

// rules: STN-90
// expect: stone: assuming
int array_as_itself() {
  auto src = std::make_unique<int[]>(3);
  std::unique_ptr<int[]> a(src.release());
  return a[0];
}

// The destructor of Plain is not virtual: deleting a Wide as a Plain.
// rules: STN-69
// expect: not-stone: takes ownership of a raw pointer
int to_plain_base() {
  auto src = std::make_unique<Wide>();
  std::unique_ptr<Plain> p(src.release());
  return p->tag;
}

// rules: STN-69
// expect: not-stone: takes ownership of a raw pointer (std code makes an owner of it)
std::size_t vector_of_plain(std::vector<std::unique_ptr<Plain>>& out) {
  auto src = std::make_unique<Wide>();
  out.emplace_back(src.release());
  return out.size();
}

// The released pointer kept in a variable first.
// rules: STN-69
// expect: not-stone: releases ownership to a raw pointer
int kept_then_shared() {
  auto src = std::make_unique<Note>();
  Note* raw = src.release();
  std::shared_ptr<Note> s(raw);
  return s->edge;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"share_released", [] { return share_released() == 2 ? 0 : 1; }},
    {"reset_shared", [] { return reset_shared() == 2 ? 0 : 1; }},
    {"to_base", [] { return to_base(); }},
    {"reset_base", [] { return reset_base(); }},
    {"map_of_base", [] { std::map<int, std::unique_ptr<Figure>> m; return map_of_base(m) == 1 ? 0 : 1; }},
    {"shared_in_vector", [] { std::vector<std::shared_ptr<Cell>> v; return shared_in_vector(v) == 1 ? 0 : 1; }},
    {"array_as_itself", [] { static_cast<void>(array_as_itself()); return 0; }},
    {"to_plain_base", [] { return to_plain_base(); }},
    {"vector_of_plain", [] { std::vector<std::unique_ptr<Plain>> v; return vector_of_plain(v) == 1 ? 0 : 1; }},
    {"kept_then_shared", [] { return kept_then_shared() == 2 ? 0 : 1; }})
#endif
