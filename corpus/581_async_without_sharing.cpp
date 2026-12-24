// STN-190: std::async that shares nothing with the task. The function and
// the arguments are copied in the calling thread ([futures.async]/3.1), so a
// task that gets only copies of value types, and reaches only Stone code and
// std without shared state, cannot race with its caller. std::ref, a capture
// by reference, output, a function from the trust file and a virtual call
// are rejected (std::cref and other loans that only read: STN-192, 595). A std::future is allowed only on its own, made
// by std::async, and get() empties it, as std::move does.
// std-trust: builtin
#include <cstdlib>
#include <functional>
#include <future>
#include <iostream>
#include <span>
#include <tuple>
#include <variant>
#include <vector>

// rules: STN-190
// expect: stone: assuming
long total(std::vector<int> values) {
  long sum = 0;
  for (int v : values) sum += v;
  return sum;
}
// rules: STN-190
// expect: stone: assuming
long total_ref(const std::vector<int>& values) {
  long sum = 0;
  for (int v : values) sum += v;
  return sum;
}
// rules: STN-190
// expect: stone: assuming
void fill(std::vector<int>& values, int k) {
  for (int& v : values) v = k;
}
// rules: STN-190
// expect: stone: assuming output std::cout
long noisy(int k) {
  std::cout << k << '\n';
  return k;
}
// rules: STN-190
// expect: stone: assuming output std::cout
long via_noisy(int k) { return noisy(k) + 1; }
// rules: STN-190
// expect: stone: assuming std::rand
long dice(int k) { return std::rand() % k; }
long remote_count();
// rules: STN-190
// expect: stone: assuming
const long& first_of(const std::vector<long>& values) { return values[0]; }

// rules: STN-190
// expect: stone: assuming std::async
long two_tasks(std::vector<int>& a, const std::vector<int>& b) {
  std::future<long> fa = std::async(std::launch::async, total, a);
  auto fb = std::async(std::launch::async, total, b);
  a[0] = 7;
  long ra = fa.get();
  return ra + fb.get();
}
// Two get() in one expression: STN-21, as for any two calls with side effects.
// rules: STN-21
// expect: not-stone: two calls with side effects in one expression
long two_gets_one_expression(const std::vector<int>& a, const std::vector<int>& b) {
  auto fa = std::async(std::launch::async, total, a);
  auto fb = std::async(std::launch::async, total, b);
  return fa.get() + fb.get();
}
// rules: STN-190
// expect: stone: assuming std::async
long lambda_copy(std::vector<int>& a) {
  auto f = std::async(std::launch::async, [a] {
    long sum = 0;
    for (int v : a) sum += v;
    return sum;
  });
  a[0] = 7;
  return f.get();
}
// rules: STN-190
// expect: stone: assuming std::async
long const_ref_parameter(const std::vector<int>& a) { return std::async(total_ref, a).get(); }
// rules: STN-190
// expect: stone: assuming std::async
long deferred_wait(std::vector<int> a) {
  auto f = std::async(std::launch::deferred, total, a);
  f.wait();
  if (!f.valid()) return 0;
  return f.get();
}
// rules: STN-190
// expect: stone: assuming std::async
long again_after_assign(std::vector<int> a) {
  auto f = std::async(total, a);
  long r = f.get();
  f = std::async(total, a);
  return r + f.get();
}
// rules: STN-190
// expect: stone: assuming std::async
long moved_on(std::vector<int> a) {
  auto f = std::async(total, a);
  auto g = std::move(f);
  return g.get();
}
// rules: STN-190
// expect: stone: assuming std::async
std::future<long> handed_out(std::vector<int> a) { return std::async(std::launch::async, total, a); }
// rules: STN-190
// expect: stone: assuming std::async
void no_result(std::vector<int> a) {
  auto f = std::async([a] { return total(a); });
  f.wait();
}

// rules: STN-190, STN-208
// expect: stone: assuming std::async, std::future::get, std::ref
void shared_ref(std::vector<int>& a) {
  auto f = std::async(std::launch::async, fill, std::ref(a), 1);
  f.get();
}
// rules: STN-190, STN-192
// expect: stone: assuming std::async, std::cref
long shared_cref(const std::vector<int>& a) { return std::async(total_ref, std::cref(a)).get(); }
// rules: STN-190, STN-209
// expect: stone: assuming std::async
long capture_ref() {
  long t = 0;
  auto f = std::async(std::launch::async, [&t] { return t + 1; });
  return f.get();
}
// rules: STN-190
// expect: not-stone: calls std::async with a mutable lambda: the task would share its state (STN-190)
long mutable_lambda(int k) {
  auto f = std::async([k]() mutable { return ++k; });
  return f.get();
}
// rules: STN-190, STN-250
// expect: not-stone: calls std::async with the argument values.data() of type int *, which may not change thread: it is not a value type
long pointer_argument(std::vector<int>& values) {
  auto f = std::async([](const int* p) { return *p + 0L; }, values.data());
  return f.get();
}
// rules: STN-190, STN-192
// expect: stone: assuming std::async
long span_argument(const std::vector<int>& values) {
  auto f = std::async([](std::span<const int> s) { return s.size(); }, std::span<const int>(values));
  return static_cast<long>(f.get());
}
// rules: STN-190
// expect: not-stone: calls std::async with 'noisy', which runs in another thread and does input or output ('std::cout') (STN-190)
long output_task() { return std::async(noisy, 3).get(); }
// rules: STN-190
// expect: not-stone: calls std::async with 'via_noisy', which runs in another thread and does input or output ('std::cout') (STN-190)
long output_deeper() { return std::async(via_noisy, 3).get(); }
// rules: STN-190
// expect: not-stone: calls std::async with 'lambda at line 161', which runs in another thread and does input or output ('std::cout') (STN-190)
void output_lambda() {
  auto f = std::async([] { std::cout << "x\n"; });
  f.get();
}
// rules: STN-190
// expect: not-stone: calls std::async with 'remote_count', which runs in another thread and has no definition in the analysed sources
long trusted_task() { return std::async(remote_count).get(); }
// The program's own function called from a lambda runs in the task too.
// rules: STN-190
// expect: not-stone: calls std::async with 'lambda at line 171', which runs in another thread and does input or output ('std::cout') (STN-190)
long lambda_calls_noisy(int k) {
  auto f = std::async([k] { return noisy(k); });
  return f.get();
}
// rules: STN-190
// expect: not-stone: calls std::async with 'dice', which runs in another thread and calls 'rand', which uses state shared by every thread (STN-190)
long random_task() { return std::async(dice, 6).get(); }
// rules: STN-190
// expect: not-stone: of const long &, which is not a value type
long reference_result(const std::vector<long>& values) { return std::async(first_of, values).get(); }

// get() empties the future ([futures.unique.future]/3).
// rules: STN-190
// expect: not-stone: 'f' is used after f.get() (STN-190)
long get_twice(std::vector<int> a) {
  auto f = std::async(total, a);
  long r = f.get();
  return r + f.get();
}
// rules: STN-190
// expect: not-stone: 'f' is used after f.get() (STN-190)
long wait_after_get(std::vector<int> a) {
  auto f = std::async(total, a);
  long r = f.get();
  f.wait();
  return r;
}
// valid() needs no shared state: it is false after get() or a move.
// rules: STN-190
// expect: stone: assuming std::async
bool valid_after_get(std::vector<int> a) {
  auto f = std::async(total, a);
  long r = f.get();
  return r > 0 && !f.valid();
}
// rules: STN-190
// expect: stone: assuming std::async
bool valid_after_move(std::vector<int> a) {
  auto f = std::async(total, a);
  auto g = std::move(f);
  g.wait();
  return f.valid();
}
// rules: STN-190
// expect: not-stone: a std::future that std::async did not make holds no shared state (STN-190)
long default_future() {
  std::future<long> f;
  return f.get();
}
// rules: STN-190
// expect: not-stone: parameter 'f' has type std::future<long>, which may hold no shared state (STN-190)
long future_parameter(std::future<long> f) { return f.get(); }
// rules: STN-190
// expect: not-stone: local variable 'tasks' of type std::vector<std::future<long>> is used other than by push_back(std::async(...))
long future_in_vector(std::vector<int> a) {
  std::vector<std::future<long>> tasks;
  tasks.push_back(std::async(total, a));
  return tasks[0].get();
}

// A local std::vector<std::future<R>>, built empty, filled only by
// push_back or emplace_back of std::async, and emptied by one range-for over
// std::future<R>&, after which it is not named again: each element is reached
// by one turn of one loop, and get() empties it there once.
// rules: STN-190
// expect: stone: assuming std::async
long futures_in_loop(std::vector<int> a, int n) {
  std::vector<std::future<long>> tasks;
  for (int i = 0; i < n; ++i) tasks.push_back(std::async(std::launch::async, total, a));
  long sum = 0;
  for (std::future<long>& f : tasks) sum += f.get();
  return sum;
}
// rules: STN-190
// expect: stone: assuming std::async
long futures_emplaced(std::vector<int> a, int n) {
  std::vector<std::future<long>> tasks;
  for (int i = 0; i < n; ++i) tasks.emplace_back(std::async([a] { return total(a); }));
  if (tasks.empty()) return 0;
  long sum = static_cast<long>(tasks.size());
  for (auto& f : tasks) {
    f.wait();
    sum += f.get();
  }
  return sum;
}
// rules: STN-190
// expect: stone: assuming std::async
long futures_break(std::vector<int> a, int n) {
  std::vector<std::future<long>> tasks;
  for (int i = 0; i < n; ++i) tasks.push_back(std::async(total, a));
  long sum = 0;
  for (auto& f : tasks) {
    long v = f.get();
    if (v < 0) break;
    sum += v;
  }
  return sum;
}
// rules: STN-190
// expect: stone: assuming std::async
long futures_each_turn(std::vector<int> a, int n) {
  long sum = 0;
  for (int r = 0; r < n; ++r) {
    std::vector<std::future<long>> tasks;
    tasks.push_back(std::async(total, a));
    for (auto& f : tasks) sum += f.get();
  }
  return sum;
}
// rules: STN-190
// expect: stone: assuming std::async
void futures_void(std::vector<int> a, int n) {
  std::vector<std::future<void>> tasks;
  for (int i = 0; i < n; ++i) tasks.push_back(std::async([a] { (void)total(a); }));
  for (auto& f : tasks) f.get();
}
// rules: STN-190
// expect: not-stone: 'f' is used in the same expression as f.get() (STN-190)
long futures_get_twice(std::vector<int> a) {
  std::vector<std::future<long>> tasks;
  tasks.push_back(std::async(total, a));
  long sum = 0;
  for (auto& f : tasks) sum += f.get() + f.get();
  return sum;
}
// rules: STN-190
// expect: not-stone: f.get() in a loop (STN-190)
long futures_get_inner_loop(std::vector<int> a) {
  std::vector<std::future<long>> tasks;
  tasks.push_back(std::async(total, a));
  long sum = 0;
  for (auto& f : tasks)
    for (int k = 0; k < 2; ++k) sum += f.get();
  return sum;
}
// rules: STN-190
// expect: not-stone: 'tasks' is used after the range-for that empties its futures (STN-190)
long futures_two_loops(std::vector<int> a) {
  std::vector<std::future<long>> tasks;
  tasks.push_back(std::async(total, a));
  long sum = 0;
  for (auto& f : tasks) f.wait();
  for (auto& f : tasks) sum += f.get();
  return sum;
}
// rules: STN-190
// expect: not-stone: 'tasks' is used after the range-for that empties its futures (STN-190)
long futures_outer_loop(std::vector<int> a, int n) {
  std::vector<std::future<long>> tasks;
  long sum = 0;
  for (int r = 0; r < n; ++r) {
    tasks.push_back(std::async(total, a));
    for (auto& f : tasks) sum += f.get();
  }
  return sum;
}
// rules: STN-190
// expect: not-stone: 'tasks' is used after the range-for that empties its futures (STN-190)
long futures_nested_same(std::vector<int> a) {
  std::vector<std::future<long>> tasks;
  tasks.push_back(std::async(total, a));
  long sum = 0;
  for (auto& f : tasks)
    for (auto& g : tasks) sum += f.get() + g.get();
  return sum;
}
// rules: STN-190
// expect: not-stone: gets a future that std::async did not make in push_back (STN-190)
long futures_moved_in(std::vector<int> a) {
  std::vector<std::future<long>> tasks;
  std::future<long> g = std::async(total, a);
  tasks.push_back(std::move(g));
  long sum = 0;
  for (auto& f : tasks) sum += f.get();
  return sum;
}
// rules: STN-190
// expect: not-stone: is not built empty: it may then hold a future that std::async did not make (STN-190)
long futures_sized() {
  std::vector<std::future<long>> tasks(3);
  long sum = 0;
  for (auto& f : tasks) sum += f.get();
  return sum;
}
// rules: STN-190
// expect: not-stone: local variable 'tasks' of type std::vector<std::future<long>> is used other than by push_back(std::async(...))
long futures_resized(std::vector<int> a) {
  std::vector<std::future<long>> tasks;
  tasks.push_back(std::async(total, a));
  tasks.resize(2);
  long sum = 0;
  for (auto& f : tasks) sum += f.get();
  return sum;
}
// rules: STN-190
// expect: not-stone: range-for variable 'f' over 'tasks' is not std::future<long>& (STN-190)
long futures_const_loop(std::vector<int> a) {
  std::vector<std::future<long>> tasks;
  tasks.push_back(std::async(total, a));
  long n = 0;
  for (const auto& f : tasks) n += f.valid() ? 1 : 0;
  return n;
}
// rules: STN-190
// expect: not-stone: local variable 'tasks' of type std::vector<std::future<long>> is captured by a lambda (STN-190)
long futures_captured(std::vector<int> a) {
  std::vector<std::future<long>> tasks;
  auto add = [&tasks, &a] { tasks.push_back(std::async(total, a)); };
  add();
  long sum = 0;
  for (auto& f : tasks) sum += f.get();
  return sum;
}
// rules: STN-190
// expect: not-stone: local variable 'tasks' of type std::vector<std::future<long>> is used other than by push_back(std::async(...))
long futures_aliased(std::vector<int> a) {
  std::vector<std::future<long>> tasks;
  std::vector<std::future<long>>& alias = tasks;
  alias.push_back(std::async(total, a));
  long sum = 0;
  for (auto& f : tasks) sum += f.get();
  return sum;
}
// rules: STN-190, STN-208
// expect: not-stone: calls std::async with the argument std::ref(a), which lends the task what it borrows: only a local std::future initialized by the call
long futures_sharing(std::vector<int> a) {
  std::vector<std::future<long>> tasks;
  tasks.push_back(std::async(total_ref, std::ref(a)));
  long sum = 0;
  for (auto& f : tasks) sum += f.get();
  return sum;
}
// rules: STN-190
// expect: not-stone: std::shared_future
long shared_future(std::vector<int> a) {
  auto f = std::async(total, a);
  return f.share().get();
}

// The copies are moved into the task's parameters, and destroyed, in the
// task's thread: the program's constructors, destructors and conversions
// of the copied types (arguments, captures, the result) are part of the task.
void record_use();
struct Counted {
  int k = 0;
  // rules: STN-190
  // expect: stone
  Counted() = default;
  // rules: STN-190
  // expect: stone
  Counted(const Counted& other) : k(other.k) {}
  // rules: STN-190
  // expect: stone: assuming record_use
  Counted(Counted&& other) noexcept : k(other.k) { record_use(); }
};
struct Logged {
  int k = 0;
  // rules: STN-190
  // expect: stone: assuming record_use
  ~Logged() { record_use(); }
};
struct Plain {
  int k = 0;
};
struct Widened {
  long v;
  // rules: STN-190
  // expect: stone: assuming record_use
  Widened(int x) : v(x) { record_use(); }
};
// rules: STN-190
// expect: stone
long take_counted(Counted c) { return c.k; }
// rules: STN-190
// expect: stone: assuming record_use
long take_logged(Logged l) { return l.k; }
// rules: STN-190
// expect: stone
long take_plain(Plain p) { return p.k; }
// rules: STN-190
// expect: stone
long take_widened(Widened w) { return w.v; }
// rules: STN-190
// expect: stone: assuming record_use
Counted make_counted(int k) {
  Counted c;
  c.k = k;
  return c;
}
// rules: STN-190
// expect: not-stone: calls std::async with 'take_counted' (whose thread runs 'Counted::Counted'), which runs in another thread and calls 'record_use'
long move_constructor_in_task(Counted c) {
  auto f = std::async(std::launch::async, take_counted, c);
  return f.get();
}
// rules: STN-190
// expect: not-stone: calls std::async with 'take_logged', which runs in another thread and calls 'record_use'
long destructor_in_task(Logged l) {
  auto f = std::async(take_logged, l);
  return f.get();
}
// rules: STN-190
// expect: not-stone: (whose thread runs 'Counted::Counted'), which runs in another thread and calls 'record_use'
long capture_moved_in_task(Counted c) {
  auto f = std::async([c] { return c.k + 0L; });
  return f.get();
}
// rules: STN-190
// expect: not-stone: calls std::async with 'make_counted'
long result_moved_in_task(int k) {
  auto f = std::async(make_counted, k);
  return f.get().k;
}
// rules: STN-190
// expect: not-stone: calls std::async with 'take_widened' (whose thread runs 'Widened::Widened'), which runs in another thread and calls 'record_use'
long conversion_in_task(int k) {
  auto f = std::async(take_widened, k);
  return f.get();
}
// rules: STN-190
// expect: stone: assuming std::async
long plain_copy(Plain p) {
  auto f = std::async(take_plain, p);
  return f.get();
}
// A lambda's parameters too: the stored int initializes a Widened in the
// task's thread.
// rules: STN-190
// expect: not-stone: (whose thread runs 'Widened::Widened'), which runs in another thread and calls 'record_use'
long lambda_parameter_conversion() {
  auto f = std::async(std::launch::async, [](Widened w) { return w.v; }, 3);
  return f.get();
}
// rules: STN-190
// expect: not-stone: (whose thread runs 'Widened::Widened'), which runs in another thread and calls 'record_use'
long lambda_const_ref_conversion() {
  return std::async(std::launch::async, [](const Widened& w) { return w.v; }, 4).get();
}
// A default argument of the lambda is evaluated in the task's thread.
// rules: STN-190
// expect: stone: assuming record_use
long counted_side() {
  record_use();
  return 1;
}
// rules: STN-190
// expect: not-stone: calls std::async with 'lambda at line 519', which has a default argument for 'b', evaluated in the task's thread (STN-190)
long lambda_default_argument() {
  auto f = std::async(std::launch::async, [](int a, long b = counted_side()) { return a + b; }, 3);
  return f.get();
}
// An inherited (or implicit, or defaulted) constructor evaluates the
// fields' default member initializers in the task's thread; a constructor's
// default argument too. A constant initializer and `= default` are fine.
struct Based {
  int k;
  // rules: STN-190
  // expect: stone
  Based(int v) : k(v) {}
};
struct Initialized : Based {
  // rules: STN-190, STN-217
  // expect: stone: assuming record_use
  using Based::Based;
  long v = counted_side();
};
struct WithDefault {
  long v;
  // rules: STN-190
  // expect: stone
  WithDefault(int x, long y = counted_side()) : v(x + y) {}
};
struct Defaulted {
  int k = 4;
  // rules: STN-190
  // expect: stone
  Defaulted(int v) : k(v) {}
  Defaulted() = default;
};
// rules: STN-190
// expect: stone
long take_with_default(WithDefault w) { return w.v; }
// rules: STN-190
// expect: stone
long take_defaulted(Defaulted d) { return d.k; }
// rules: STN-190
// expect: not-stone: (whose thread evaluates the initializer of 'v'), which runs in another thread and calls 'record_use'
long inherited_constructor_initializer() {
  auto f = std::async(std::launch::async, [](Initialized i) { return i.k + i.v; }, 3);
  return f.get();
}
// rules: STN-190
// expect: not-stone: (whose thread evaluates a default argument of 'WithDefault::WithDefault'), which runs in another thread and calls 'record_use'
long constructor_default_argument() { return std::async(take_with_default, 3).get(); }
// rules: STN-190
// expect: stone: assuming std::async
long defaulted_constructor() { return std::async(take_defaulted, 3).get(); }
// The elements of std::tuple and std::variant are a template parameter
// pack: they are checked like any other template argument.
// rules: STN-190
// expect: stone: assuming
long bump_through_tuple(std::tuple<long*> t) {
  long* p = std::get<0>(t);
  if (p != nullptr) *p += 1;
  return 0;
}
// rules: STN-190
// expect: stone: assuming
long sum_tuple_span(std::tuple<std::span<long>> t) {
  long sum = 0;
  for (long v : std::get<0>(t)) sum += v;
  return sum;
}
// rules: STN-190
// expect: stone: assuming
long take_counted_tuple(std::tuple<int, Counted> t) { return std::get<0>(t); }
// rules: STN-190
// expect: not-stone: borrow
long tuple_pointer_argument() {
  long n = 0;
  std::tuple<long*> t{&n};
  auto f = std::async(std::launch::async, bump_through_tuple, t);
  long r = f.get();
  return r + n;
}
// rules: STN-190
// expect: not-stone: borrow
long tuple_pointer_capture() {
  long n = 0;
  std::tuple<long*> t{&n};
  auto f = std::async(std::launch::async, [t] {
    long* p = std::get<0>(t);
    if (p != nullptr) *p += 1;
    return 0L;
  });
  long r = f.get();
  return r + n;
}
// rules: STN-190
// expect: not-stone: borrow
long tuple_span_argument(std::span<long> s) {
  std::tuple<std::span<long>> t{s};
  return std::async(std::launch::async, sum_tuple_span, t).get();
}
// rules: STN-190
// expect: not-stone: borrow
long variant_span_argument(std::span<long> s) {
  std::variant<int, std::span<long>> v{s};
  auto f = std::async(std::launch::async, [](std::variant<int, std::span<long>> w) { return w.index() + 0L; }, v);
  return f.get();
}
// rules: STN-190
// expect: not-stone: (whose thread runs 'Counted::Counted'), which runs in another thread and calls 'record_use'
long tuple_move_constructor(Counted c) {
  std::tuple<int, Counted> t{1, c};
  return std::async(std::launch::async, take_counted_tuple, t).get();
}
// rules: STN-190
// expect: not-stone: (whose thread runs 'Counted::Counted'), which runs in another thread and calls 'record_use'
long variant_move_constructor(Counted c) {
  std::variant<int, Counted> v{c};
  auto f = std::async(std::launch::async, [v] { return v.index() + 0L; });
  return f.get();
}
struct Convertible {
  int k = 2;
  // rules: STN-190
  // expect: stone
  template <class T> operator T() const { return T(k); }
};
// rules: STN-190
// expect: stone
long take_long(long x) { return x; }
// rules: STN-190
// expect: stone: assuming std::async
long conversion_template_unused() { return std::async(std::launch::async, take_long, Convertible{}).get(); }
// A used specialization runs in the task's thread even without a body in
// this translation unit (`extern template`: the body is in another one).
struct ExternConvertible {
  int k = 2;
  template <class T> operator T() const;
};
template <class T> ExternConvertible::operator T() const {
  record_use();
  return T(k);
}
extern template ExternConvertible::operator long() const;
struct ExternBuilt {
  long k;
  template <class U> ExternBuilt(U u);
};
template <class U> ExternBuilt::ExternBuilt(U u) : k(u) { record_use(); }
extern template ExternBuilt::ExternBuilt(int);
// rules: STN-190
// expect: not-stone: (whose thread runs 'ExternConvertible::operator long<long>'), which runs in another thread and has no definition in the analysed sources
long extern_conversion_template() { return std::async(std::launch::async, take_long, ExternConvertible{}).get(); }
// rules: STN-190
// expect: not-stone: (whose thread runs 'ExternBuilt::ExternBuilt<int>'), which runs in another thread and has no definition in the analysed sources
long extern_constructor_template() {
  auto f = std::async(std::launch::async, [](ExternBuilt b) { return b.k; }, 3);
  return f.get();
}

// reserve(n) before the first push_back, and again between them.
// rules: STN-190
// expect: stone: assuming std::async
long futures_reserved(std::vector<int> a, int n) {
  std::vector<std::future<long>> tasks;
  tasks.reserve(4);
  for (int i = 0; i < n; ++i) {
    tasks.push_back(std::async(std::launch::async, total, a));
    tasks.reserve(tasks.size() * 2);
  }
  long sum = 0;
  for (std::future<long>& f : tasks) sum += f.get();
  return sum;
}
