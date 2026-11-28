// Ett objekt som lånar ur sig självt får inte flyttas (STN-110): lånet följer
// med till målet men pekar in i det flytten ändrar.

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct Named {
  std::string name;
  std::string_view view;
};

struct Buf {
  std::vector<int> v;
  std::span<const int> s;
};

struct Outer {
  Named n;
  int k = 0;
};

// rules: STN-110
// expect: stone: assuming
int take(Named n) { return n.view.empty() ? 0 : n.view[0]; }

// rules: STN-110
// expect: stone: assuming
int borrow_self(std::string_view in) {
  Named n{std::string(in), {}};
  n.view = n.name;
  return n.view.empty() ? 0 : n.view[0];
}

// En kopia lånar källan, som lever.
// rules: STN-110
// expect: stone: assuming
int copy_self(std::string_view in) {
  Named n{std::string(in), {}};
  n.view = n.name;
  Named c{n};
  return c.view.empty() ? 0 : c.view[0];
}

// Lånet pekar utanför objektet: flytten ändrar det inte.
// rules: STN-110
// expect: stone: assuming
int move_foreign(const std::string& s) {
  Named n{"x", s};
  Named m{std::move(n)};
  return m.view.empty() ? 0 : m.view[0];
}

// rules: STN-110
// expect: stone: assuming
int move_assign_foreign(const std::string& s) {
  Named n{"x", s};
  Named m{};
  bool was = m.view.empty();
  m = std::move(n);
  return m.view.empty() || was ? 0 : m.view[0];
}

// rules: STN-110
// expect: not-stone: loans: moves 'n' while it borrows its own 'n.name[*]'
int move_self(std::string_view in) {
  Named n{std::string(in), {}};
  n.view = n.name;
  Named m{std::move(n)};
  return m.view.empty() ? 0 : m.view[0];
}

// rules: STN-110
// expect: not-stone: loans: moves 'n' while it borrows its own 'n.name[*]'
int move_assign_self(std::string_view in) {
  Named n{std::string(in), {}};
  n.view = n.name;
  Named m{};
  bool was = m.view.empty();
  m = std::move(n);
  return m.view.empty() || was ? 0 : m.view[0];
}

// Bufferten följer med till c; push_back frigör det c.s pekar på.
// rules: STN-110
// expect: not-stone: loans: moves 'b' while it borrows its own 'b.v[*]'
int move_then_grow(int x) {
  Buf b{{x, x}, {}};
  b.s = b.v;
  Buf c{std::move(b)};
  c.v.push_back(x);
  return c.s.empty() ? 0 : c.s[0];
}

// rules: STN-110
// expect: not-stone: loans: moves 'n' while it borrows its own 'n.name[*]'
int by_value(std::string_view in) {
  Named n{std::string(in), {}};
  n.view = n.name;
  return take(std::move(n));
}

// rules: STN-110
// expect: not-stone: loans: moves 'n' while it borrows its own 'n.name[*]'
Named returned(std::string_view in) {
  Named n{std::string(in), {}};
  n.view = n.name;
  return n;
}

// rules: STN-110
// expect: not-stone: loans: moves 'o' while it borrows its own 'o.n.name[*]'
int move_outer(std::string_view in) {
  Outer o{};
  o.n.name = std::string(in);
  o.n.view = o.n.name;
  Outer p{std::move(o)};
  return p.n.view.empty() ? 0 : p.n.view[0];
}

// rules: STN-110
// expect: not-stone: loans: passes 'n', which borrows its own 'n.name[*]', to 'std::vector<Named>::push_back', which may move it
int into_vector(std::string_view in) {
  std::vector<Named> v;
  Named n{std::string(in), {}};
  n.view = n.name;
  v.push_back(std::move(n));
  return v.empty() || v[0].view.empty() ? 0 : v[0].view[0];
}

// rules: STN-110
// expect: not-stone: loans: passes 'n', which borrows its own 'n.name[*]', to 'std::swap', which may move it
int swapped(std::string_view in) {
  Named n{std::string(in), {}};
  n.view = n.name;
  Named m{};
  std::swap(n, m);
  return m.view.empty() ? 0 : m.view[0];
}

// rules: STN-110
// expect: not-stone: loans: passes 'n', which borrows its own 'n.name[*]', to 'std::optional<Named>::optional', which may move it
int into_optional(std::string_view in) {
  Named n{std::string(in), {}};
  n.view = n.name;
  std::optional<Named> o{std::move(n)};
  return o && !o->view.empty() ? o->view[0] : 0;
}
