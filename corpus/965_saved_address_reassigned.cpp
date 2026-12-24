// STN-96: a saved address of a moved local stays valid over the move. Once
// the moved path, or an object that contains it, is assigned as a whole, a
// read through the pointer or reference sees the new value. That holds
// only when the assignment comes before every later occurrence of the
// holder, on every path, also the paths an exception takes. Without it the
// read stays rejected (STN-57).
// std-trust: builtin
#include <stdexcept>
#include <string>
#include <utility>

namespace saved_reassigned {

struct Person {
  std::string name;
  std::string city;
};

struct Custom {
  std::string text;
  // rules: STN-96
  // expect: stone: assuming
  Custom& operator=(const std::string& s) {
    if (!s.empty()) text = s;
    return *this;
  }
};

// rules: STN-175
// expect: stone: assuming
std::string fresh(int n) {
  if (n < 0) throw std::runtime_error("negative");
  return std::to_string(n);
}

// rules: STN-96
// expect: stone: assuming
std::string assigned_first(std::string v) {
  const auto* p = &v;
  auto x = std::move(v);
  v = "new";
  return *p;
}

// rules: STN-96
// expect: stone: assuming
std::string through_reference(std::string v) {
  const std::string& r = v;
  auto x = std::move(v);
  v = x + "!";
  return r;
}

// rules: STN-96
// expect: stone: assuming
std::string field_assigned(Person v) {
  const auto* p = &v;
  auto x = std::move(v.name);
  v.name = "new";
  return p->name;
}

// The whole object is assigned: that covers the moved field.
// rules: STN-96
// expect: stone: assuming
std::string object_assigned(Person v) {
  const auto* p = &v.name;
  auto x = std::move(v.name);
  v = Person{"a", "b"};
  return *p;
}

// rules: STN-96
// expect: stone: assuming
std::string both_branches(std::string v, bool c) {
  const auto* p = &v;
  auto x = std::move(v);
  if (c) {
    v = "one";
  } else {
    v = "two";
  }
  return *p;
}

// rules: STN-96
// expect: stone: assuming
std::string each_round(std::string v, int n) {
  const auto* p = &v;
  std::string all;
  for (int i = 0; i < n; ++i) {
    auto x = std::move(v);
    v = "next";
    all += *p;
  }
  return all;
}

// rules: STN-57
// expect: not-stone: moves 'v' while 'p' borrows 'v'
std::string not_assigned(std::string v) {
  const auto* p = &v;
  auto x = std::move(v);
  return *p;
}

// rules: STN-57, STN-96
// expect: not-stone: moves 'v' while 'p' borrows 'v'
std::string one_branch(std::string v, bool c) {
  const auto* p = &v;
  auto x = std::move(v);
  if (c) v = "one";
  return *p;
}

// rules: STN-57, STN-96
// expect: not-stone: moves 'v' while 'p' borrows 'v'
std::string read_first(std::string v) {
  const auto* p = &v;
  auto x = std::move(v);
  const std::size_t n = p->size();
  v = "new";
  return *p + std::to_string(n);
}

// The right-hand side reads the moved value through the pointer.
// rules: STN-57, STN-96
// expect: not-stone: moves 'v' while 'p' borrows 'v'
std::string read_in_assignment(std::string v) {
  const auto* p = &v;
  auto x = std::move(v);
  v = *p + "new";
  return *p;
}

// Only a sibling is assigned.
// rules: STN-57, STN-96
// expect: not-stone: moves 'v.name' while 'p' borrows 'v'
std::string sibling_assigned(Person v) {
  const auto* p = &v;
  auto x = std::move(v.name);
  v.city = "new";
  return p->name;
}

// A copy of the pointer made after the move is a use of it.
// rules: STN-57, STN-96
// expect: not-stone: moves 'v' while 'p' borrows 'v'
std::string copied_first(std::string v) {
  const auto* p = &v;
  auto x = std::move(v);
  const auto* q = p;
  v = "new";
  return *q;
}

// A user-provided operator= need not assign anything: it is a use.
// rules: STN-96
// expect: not-stone: 'v' is used after std::move(v)
std::string custom_assignment(Custom v) {
  const auto* p = &v;
  auto x = std::move(v);
  v = std::string();
  return p->text;
}

// clear() gives a defined value but is not an assignment here.
// rules: STN-57, STN-96
// expect: not-stone: moves 'v' while 'p' borrows 'v'
std::string cleared(std::string v) {
  const auto* p = &v;
  auto x = std::move(v);
  v.clear();
  return *p;
}

// The assignment throws before it has assigned: the handler reads the
// moved value.
// rules: STN-57, STN-96, STN-175
// expect: not-stone: moves 'v' while 'p' borrows 'v'
std::string handler_reads(std::string v, int n) {
  const auto* p = &v;
  auto x = std::move(v);
  try {
    v = fresh(n);
  } catch (const std::runtime_error&) {
    return *p;
  }
  return x;
}

// rules: STN-57, STN-96, STN-175
// expect: not-stone: moves 'v' while 'p' borrows 'v'
std::string after_handler(std::string v, int n) {
  const auto* p = &v;
  auto x = std::move(v);
  try {
    v = fresh(n);
  } catch (const std::runtime_error&) {
  }
  return *p;
}

// The handler assigns too: every path to the read has an assignment.
// rules: STN-96, STN-175
// expect: stone: assuming
std::string handler_assigns(std::string v, int n) {
  const auto* p = &v;
  auto x = std::move(v);
  try {
    v = fresh(n);
  } catch (const std::runtime_error&) {
    v = "none";
  }
  return *p;
}

// Each moved field needs its own assignment.
// rules: STN-57, STN-96
// expect: not-stone: moves 'v.city' while 'p' borrows 'v'
std::string two_moves_one_assigned(Person v) {
  const auto* p = &v;
  auto x = std::move(v.name);
  auto y = std::move(v.city);
  v.name = "new";
  return p->name + p->city;
}

// rules: STN-96
// expect: stone: assuming
std::string two_moves_both_assigned(Person v) {
  const auto* p = &v;
  auto x = std::move(v.name);
  auto y = std::move(v.city);
  v.name = "new";
  v.city = "new";
  return p->name + p->city;
}

// rules: STN-57, STN-96
// expect: not-stone: moves 'v' while 'p' borrows 'v'
std::string switch_with_gap(std::string v, int k) {
  const auto* p = &v;
  auto x = std::move(v);
  switch (k) {
    case 0:
      v = "zero";
      break;
    default:
      break;
  }
  return *p;
}

// A holder object keeps the stricter rule.
struct Holder {
  const std::string* ptr;
};

// rules: STN-57, STN-96
// expect: not-stone: borrows
std::string held_in_object(std::string v) {
  Holder h{&v};
  auto x = std::move(v);
  v = "new";
  return *h.ptr;
}

}  // namespace saved_reassigned
