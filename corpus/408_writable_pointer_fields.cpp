// STN-172: ett observerande pekarfält `T*` med muterbart mål. En
// skrivning genom fältet är en skrivning till det fältet lånar; en kopia
// bär samma lån. Körningarna visar att de underkända fallen läser frigjort
// minne och att de godkända inte gör det.
// std-trust: builtin

#include <memory>
#include <utility>
#include <vector>

namespace wp {

// Kontextpekare till en räknare.
class Counter {
 public:
  // rules: STN-172
  // expect: stone
  explicit Counter(int* t) : target_(t) {}
  // rules: STN-172
  // expect: stone
  void Bump() {
    if (target_ != nullptr) ++*target_;
  }
  // rules: STN-172
  // expect: stone
  int Read() const { return target_ != nullptr ? *target_ : 0; }
  // rules: STN-172
  // expect: stone
  void Retarget(int* t) { target_ = t; }
  // rules: STN-172
  // expect: not-stone: loans: dereferences a pointer, which may be null
  void BumpUnchecked() { ++*target_; }

 private:
  int* target_ = nullptr;
};

// Kontextpekare till en behållare som metoderna ändrar.
class Builder {
 public:
  // rules: STN-172
  // expect: stone: assuming
  explicit Builder(std::vector<int>* out) : out_(out) {}
  // rules: STN-172, STN-26
  // expect: stone: assuming
  void Add(int x) {
    if (out_ != nullptr) out_->push_back(x);
  }
  // rules: STN-172
  // expect: stone: assuming
  std::size_t Count() const { return out_ != nullptr ? out_->size() : 0; }
  // Skrivning genom fältet i en const-metod: const är grunt (STN-123).
  // rules: STN-172, STN-123
  // expect: not-stone: write access through pointer field 'out_' of a const object
  void AddConst(int x) const {
    if (out_ != nullptr) out_->push_back(x);
  }

 private:
  std::vector<int>* out_ = nullptr;
};

// rules: STN-172
// expect: stone
int use_local() {
  int n = 0;
  Counter c(&n);
  c.Bump();
  return n;
}

// rules: STN-172
// expect: stone: assuming
int build_local() {
  std::vector<int> v;
  Builder b(&v);
  b.Add(1);
  b.Add(2);
  return static_cast<int>(v.size());
}

// rules: STN-172
// expect: stone
int two_counters() {
  int n = 0;
  Counter a(&n);
  Counter b(&n);
  a.Bump();
  b.Bump();
  return n;
}

// Ett lån av målets element lever över en skrivning genom fältet.
// rules: STN-172, STN-62
// expect: not-stone: loans: changes 'v' while 'e' borrows 'v[*]'
int element_across_write(std::vector<int>& v) {
  if (v.empty()) return 0;
  Builder b(&v);
  const int& e = v[0];
  for (int i = 0; i < 64; ++i) b.Add(i);
  return e;
}

// Samma sak genom en kopia.
// rules: STN-172, STN-62
// expect: not-stone: loans: changes 'v' while 'e' borrows 'v[*]'
int element_across_copy(std::vector<int>& v) {
  if (v.empty()) return 0;
  Builder b(&v);
  Builder c = b;
  const int& e = v[0];
  for (int i = 0; i < 64; ++i) c.Add(i);
  return e;
}

// rules: STN-172
// expect: stone: assuming
void fill(Builder b) {
  for (int i = 0; i < 64; ++i) b.Add(i);
}

// Genom en kopia som värdeargument.
// rules: STN-172, STN-62
// expect: not-stone: loans: changes 'v' while 'e' borrows 'v[*]'
int element_across_value_arg(std::vector<int>& v) {
  if (v.empty()) return 0;
  Builder b(&v);
  const int& e = v[0];
  fill(b);
  return e;
}

// Genom en flyttad kopia, ett element i en behållare och efter swap.
// rules: STN-172, STN-62
// expect: not-stone: loans: changes 'v' while 'e' borrows 'v[*]'
int element_across_move(std::vector<int>& v) {
  if (v.empty()) return 0;
  Builder b(&v);
  Builder c = std::move(b);
  const int& e = v[0];
  for (int i = 0; i < 64; ++i) c.Add(i);
  return e;
}

// rules: STN-172, STN-62
// expect: not-stone: loans: changes 'v' while 'e' borrows 'v[*]'
int element_across_container(std::vector<int>& v) {
  if (v.empty()) return 0;
  std::vector<Builder> bs;
  Builder b(&v);
  bs.push_back(std::move(b));
  const int& e = v[0];
  for (int i = 0; i < 64; ++i) bs[0].Add(i);
  return e;
}

// rules: STN-172, STN-62
// expect: not-stone: loans: changes 'v' while 'e' borrows 'v[*]'
int element_across_swap(std::vector<int>& v) {
  if (v.empty()) return 0;
  std::vector<int> w;
  Builder a(&v);
  Builder b(&w);
  std::swap(a, b);
  const int& e = v[0];
  for (int i = 0; i < 64; ++i) b.Add(i);
  return e;
}

// En iterator in i målet lever över en skrivning genom fältet.
// rules: STN-172, STN-62
// expect: not-stone: loans: changes 'v' while 'it' borrows 'v[*]'
int iterator_across_write(std::vector<int>& v) {
  if (v.empty()) return 0;
  Builder b(&v);
  const auto it = v.begin();
  for (int i = 0; i < 64; ++i) b.Add(i);
  return *it;
}

// Genom en lambda som fångar objektet med referens.
// rules: STN-172, STN-62
// expect: not-stone: loans: changes 'out_' while 'e' borrows 'v[*]'
int element_across_lambda(std::vector<int>& v) {
  if (v.empty()) return 0;
  Builder b(&v);
  const int& e = v[0];
  auto f = [&b] {
    for (int i = 0; i < 64; ++i) b.Add(i);
  };
  f();
  return e;
}

// The object and its target in one call (G3). In the callee b's target is
// distinct from v: a caller that passes b with what it points to is
// rejected (alias_call).
// rules: STN-172, STN-62
// expect: stone: assuming
int add_and_read(Builder& b, std::vector<int>& v) {
  if (v.empty()) return 0;
  const int& e = v[0];
  for (int i = 0; i < 64; ++i) b.Add(i);
  return e;
}
// rules: STN-172, STN-62
// expect: not-stone: loans: operand 'v' of the call to 'wp::add_and_read' may be changed by the call
int alias_call(std::vector<int>& v) {
  Builder b(&v);
  return add_and_read(b, v);
}

// Lånet lagras i *this och överlever målet.
// rules: STN-172, STN-92
// expect: not-stone: loans: may store a loan of 'n[*]', which does not outlive the function
void stored_in_this(Counter& c) {
  auto n = std::make_unique<int>(0);
  c.Retarget(n.get());
}

// Objektet med lånet lämnas ut.
// rules: STN-172, STN-62
// expect: not-stone: loans: returns a loan of 'v[*]', which does not outlive the function
Builder escaped() {
  auto v = std::make_unique<std::vector<int>>();
  Builder b(v.get());
  return b;
}

// The same through a member function: *this's target is distinct from v.
struct Log {
  Builder b;
  // rules: STN-172, STN-62
  // expect: stone: assuming
  int AddAndRead(std::vector<int>& v) {
    if (v.empty()) return 0;
    const int& e = v[0];
    for (int i = 0; i < 64; ++i) b.Add(i);
    return e;
  }
};
// rules: STN-172, STN-62
// expect: not-stone: loans: operand 'v' of the call to 'wp::Log::AddAndRead' may be changed by the call
int alias_member_call(std::vector<int>& v) {
  Log l{Builder(&v)};
  return l.AddAndRead(v);
}

// Behind another pointer field (b's pointer field, reached through o).
struct Outer {
  Builder* b;
};
// rules: STN-172, STN-62
// expect: stone: assuming
int add_through_outer(Outer& o, std::vector<int>& v) {
  if (v.empty() || o.b == nullptr) return 0;
  const int& e = v[0];
  for (int i = 0; i < 64; ++i) o.b->Add(i);
  return e;
}
// rules: STN-172, STN-62
// expect: not-stone: loans: operand 'v' of the call to 'wp::add_through_outer' may be changed by the call
int alias_outer_call(std::vector<int>& v) {
  Builder b(&v);
  Outer o{&b};
  return add_through_outer(o, v);
}

// The function makes a Builder itself: its target may be v, so the target
// of every Builder's field is not taken to be distinct here.
// rules: STN-172, STN-62
// expect: not-stone: loans: changes 'out_' while 'e' borrows 'v[*]'
int add_with_local(Builder& b, std::vector<int>& v) {
  if (v.empty()) return 0;
  Builder mine(&v);
  const int& e = v[0];
  for (int i = 0; i < 64; ++i) b.Add(i);
  mine.Add(0);
  return e;
}

// Pekararitmetik genom fältet.
struct Cursor {
  int* pos;
};
// rules: STN-172, STN-39
// expect: not-stone: side effect inside expression: ++
int next(Cursor& c) { return *++c.pos; }

}  // namespace wp

#ifdef PORK_RUN
#include <pork/run.hpp>
#define V \
  std::vector<int> v{7}; \
  v.shrink_to_fit();
PORK_RUN_CASES(
    {"wp::Counter::Bump", [] { int n = 0; wp::Counter c(&n); c.Bump(); return n == 1 ? 0 : 1; }},
    {"wp::Counter::Read", [] { return wp::Counter(nullptr).Read(); }},
    {"wp::Counter::BumpUnchecked", [] { wp::Counter c(nullptr); c.BumpUnchecked(); return 0; }},
    {"wp::Builder::Add", [] { std::vector<int> v; wp::Builder b(&v); b.Add(1); return v.size() == 1 ? 0 : 1; }},
    {"wp::use_local", [] { return wp::use_local() == 1 ? 0 : 1; }},
    {"wp::build_local", [] { return wp::build_local() == 2 ? 0 : 1; }},
    {"wp::two_counters", [] { return wp::two_counters() == 2 ? 0 : 1; }},
    {"wp::element_across_write", [] { V return wp::element_across_write(v) == 7 ? 0 : 1; }},
    {"wp::element_across_copy", [] { V return wp::element_across_copy(v) == 7 ? 0 : 1; }},
    {"wp::element_across_value_arg", [] { V return wp::element_across_value_arg(v) == 7 ? 0 : 1; }},
    {"wp::element_across_move", [] { V return wp::element_across_move(v) == 7 ? 0 : 1; }},
    {"wp::element_across_container", [] { V return wp::element_across_container(v) == 7 ? 0 : 1; }},
    {"wp::element_across_swap", [] { V return wp::element_across_swap(v) == 7 ? 0 : 1; }},
    {"wp::iterator_across_write", [] { V return wp::iterator_across_write(v) == 7 ? 0 : 1; }},
    {"wp::element_across_lambda", [] { V return wp::element_across_lambda(v) == 7 ? 0 : 1; }},
    {"wp::add_and_read", [] { V std::vector<int> w; wp::Builder b(&w); return wp::add_and_read(b, v) == 7 && w.size() == 64 ? 0 : 1; }},
    {"wp::alias_call", [] { V return wp::alias_call(v) == 7 ? 0 : 1; }},
    {"wp::Log::AddAndRead", [] { V std::vector<int> w; wp::Log l{wp::Builder(&w)}; return l.AddAndRead(v) == 7 ? 0 : 1; }},
    {"wp::alias_member_call", [] { V return wp::alias_member_call(v) == 7 ? 0 : 1; }},
    {"wp::add_through_outer", [] { V std::vector<int> w; wp::Builder b(&w); wp::Outer o{&b}; return wp::add_through_outer(o, v) == 7 ? 0 : 1; }},
    {"wp::alias_outer_call", [] { V return wp::alias_outer_call(v) == 7 ? 0 : 1; }},
    {"wp::add_with_local", [] { V wp::Builder b(&v); return wp::add_with_local(b, v) == 7 ? 0 : 1; }},
    {"wp::stored_in_this", [] { wp::Counter c(nullptr); wp::stored_in_this(c); return c.Read(); }},
    {"wp::escaped", [] { wp::Builder b = wp::escaped(); b.Add(1); return 0; }},
    {"wp::next", [] { int a[1] = {0}; wp::Cursor c{a}; return wp::next(c); }})
#endif
