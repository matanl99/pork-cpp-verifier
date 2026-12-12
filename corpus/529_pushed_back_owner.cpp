// STN-89: the element a push_back or emplace_back appends is the back of the
// container. After appending an owner that is not empty, `c.back()` is
// non-empty until c changes, also when c is a parameter whose other elements
// are not known.
// std-trust: builtin
#include <deque>
#include <list>
#include <memory>
#include <utility>
#include <vector>

struct Part {
  int size = 3;
};
using Parts = std::vector<std::unique_ptr<Part>>;

// rules: STN-112
// expect: stone: requires non-null 'p'
int size_of(const Part* p) { return p->size; }

// rules: STN-89
// expect: stone: assuming
int appended_then_read(Parts& c) {
  c.push_back(std::make_unique<Part>());
  return c.back()->size;
}

// rules: STN-89, STN-112
// expect: stone: assuming
int appended_pointer(Parts& c) {
  c.push_back(std::make_unique<Part>());
  const Part* p = c.back().get();
  return size_of(p);
}

// rules: STN-89
// expect: stone: assuming
int appended_moved(Parts& c) {
  auto made = std::make_unique<Part>();
  c.push_back(std::move(made));
  return (*c.back()).size;
}

// rules: STN-89
// expect: stone: assuming
int emplaced_in_deque(std::deque<std::unique_ptr<Part>>& c) {
  c.emplace_back(std::make_unique<Part>());
  return c.back()->size;
}

// rules: STN-89
// expect: stone: assuming
int appended_to_list(std::list<std::unique_ptr<Part>>& c) {
  c.push_back(std::make_unique<Part>());
  return c.back()->size;
}

// ---- the back is not known -----------------------------------------------------

// rules: STN-89
// expect: not-stone: loans: dereferences 'c[*]', which may be empty
int appended_empty(Parts& c) {
  c.push_back(nullptr);
  return c.back()->size;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'c[*]', which may be empty
int emplaced_nothing(Parts& c) {
  c.emplace_back();
  return c.back()->size;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'c[*]', which may be empty
int appended_then_reset(Parts& c) {
  c.push_back(std::make_unique<Part>());
  c.back().reset();
  return c.back()->size;
}

// rules: STN-89, STN-90
// expect: not-stone: loans: dereferences 'c[*]', which may be empty
int appended_then_moved_out(Parts& c) {
  c.push_back(std::make_unique<Part>());
  const auto taken = std::move(c.back());
  return c.back()->size + taken->size;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'c[*]', which may be empty
int pushed_front_after(std::deque<std::unique_ptr<Part>>& c) {
  c.push_back(std::make_unique<Part>());
  c.push_front(nullptr);
  return c.back()->size;
}

// The element before it: the requirement stays.
// rules: STN-89
// expect: stone: requires non-empty 'c[*]'
int appended_then_popped(Parts& c) {
  c.push_back(std::make_unique<Part>());
  c.pop_back();
  if (c.empty()) return 0;
  return c.back()->size;
}

// rules: STN-89
// expect: stone: requires non-empty 'c[*]'
int appended_on_one_path(Parts& c, const bool add) {
  if (add) c.push_back(std::make_unique<Part>());
  if (c.empty()) return 0;
  return c.back()->size;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"appended_then_read", [] { Parts c; return appended_then_read(c) == 3 ? 0 : 1; }},
    {"appended_pointer", [] { Parts c; c.emplace_back(); return appended_pointer(c) == 3 ? 0 : 1; }},
    {"appended_moved", [] { Parts c; return appended_moved(c) == 3 ? 0 : 1; }},
    {"emplaced_in_deque", [] { std::deque<std::unique_ptr<Part>> c; return emplaced_in_deque(c) == 3 ? 0 : 1; }},
    {"appended_to_list", [] { std::list<std::unique_ptr<Part>> c; return appended_to_list(c) == 3 ? 0 : 1; }},
    {"appended_empty", [] { Parts c; return appended_empty(c) == 3 ? 0 : 1; }},
    {"emplaced_nothing", [] { Parts c; return emplaced_nothing(c) == 3 ? 0 : 1; }},
    {"appended_then_reset", [] { Parts c; return appended_then_reset(c) == 3 ? 0 : 1; }},
    {"appended_then_moved_out", [] { Parts c; return appended_then_moved_out(c) == 6 ? 0 : 1; }},
    {"pushed_front_after", [] { std::deque<std::unique_ptr<Part>> c; return pushed_front_after(c) == 3 ? 0 : 1; }},
    {"appended_then_popped", [] { Parts c; c.push_back(std::make_unique<Part>()); return appended_then_popped(c) == 3 ? 0 : 1; }},
    {"appended_on_one_path", [] { Parts c; c.push_back(std::make_unique<Part>()); return appended_on_one_path(c, false) == 3 ? 0 : 1; }})
#endif
