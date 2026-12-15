// std::make_unique<T>(T{...}) with a part that may be empty (STN-89): an
// implicit copy or move carries the empty part into the new object, where
// the loan model follows it as after any other construction.
// std-trust: builtin

#include <memory>
#include <utility>

struct Link {
  int value = 0;
  std::unique_ptr<Link> next;
};

// rules: STN-89
// expect: stone: assuming
std::unique_ptr<Link> make_link(int v) { return std::make_unique<Link>(Link{v, nullptr}); }

// rules: STN-89
// expect: stone: assuming
std::unique_ptr<Link> make_link_fields(int v) { return std::make_unique<Link>(v, nullptr); }

// rules: STN-89
// expect: stone: assuming
std::unique_ptr<Link> make_from_local(int v) {
  Link l{v, nullptr};
  return std::make_unique<Link>(std::move(l));
}

// rules: STN-89
// expect: not-stone: dereferences 'r[*].next', which may be empty
int next_value(int v) {
  auto r = std::make_unique<Link>(Link{v, nullptr});
  return r->next->value;
}

struct Counted {
  std::unique_ptr<int> count;
  // rules: STN-89
  // expect: stone: assuming
  Counted() = default;
  // rules: STN-89
  // expect: stone: requires non-empty 'other.count'
  Counted(Counted&& other) : count(std::move(other.count)) { *count += 1; }
};

// A user-provided move constructor may rely on the part being non-empty.
// rules: STN-89
// expect: not-stone: passes 'c', which may be empty, to 'std::make_unique'
std::unique_ptr<Counted> make_counted() {
  Counted c;
  return std::make_unique<Counted>(std::move(c));
}

struct Wrapper {
  int key;
  Counted counted;
};

// rules: STN-89
// expect: not-stone: passes 'a temporary', which may be empty, to 'std::make_unique'
std::unique_ptr<Wrapper> make_wrapper(int k) { return std::make_unique<Wrapper>(Wrapper{k, Counted{}}); }

struct FromLink {
  int value;
  // rules: STN-89
  // expect: stone: requires non-empty 'l.next'
  explicit FromLink(const Link& l) : value(l.next->value) {}
};

// A constructor of another class that takes the argument may dereference it.
// rules: STN-89
// expect: not-stone: passes 'a temporary', which may be empty, to 'std::make_unique'
std::unique_ptr<FromLink> make_from_link(int v) { return std::make_unique<FromLink>(Link{v, nullptr}); }
