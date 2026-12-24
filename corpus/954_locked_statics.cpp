// STN-238 (experiment): an object of a self-locking class with static
// storage: at namespace scope, as a static data member, or as a static
// local that a function hands out (a singleton). Its member functions lock
// and lend nothing out, so the functions that reach it are as threads that
// share it. The verdict names it: `shared state <name>`.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class Tally {
 public:
  // rules: STN-238
  // expect: stone: assuming std::scoped_lock
  int get() const {
    std::scoped_lock lock(m_);
    return n_;
  }
  // rules: STN-238
  // expect: stone: assuming std::scoped_lock
  void add(int d) {
    std::scoped_lock lock(m_);
    n_ += d;
  }
  void twice();
  void other();
  // rules: STN-238
  // expect: not-stone: indirect call under lock (STN-238)
  void each(const std::function<void(int)>& f) {
    std::scoped_lock lock(m_);
    f(n_);
  }

 private:
  mutable std::mutex m_;
  int n_ = 0;
};

Tally tally;
Tally second;

// rules: STN-238, STN-22
// expect: stone: assuming shared state tally
int ok_read() { return tally.get(); }

// rules: STN-238, STN-26
// expect: stone: assuming shared state tally
void ok_write(int d) { tally.add(d); }

// The assumption follows the call.
// rules: STN-238
// expect: stone: assuming shared state tally
int ok_caller() {
  ok_write(1);
  return ok_read();
}

// rules: STN-238
// expect: stone: assuming std::scoped_lock
void ok_parameter(Tally& t, int d) { t.add(d); }

// rules: STN-238, STN-26
// expect: stone: assuming shared state tally
void ok_as_argument() { ok_parameter(tally, 1); }

// A function that only hands the object out.
// rules: STN-238
// expect: stone: assuming shared state instance()::t
Tally& instance() {
  static Tally t;
  return t;
}

// rules: STN-238
// expect: stone: assuming shared state instance()::t
int ok_singleton_read() { return instance().get(); }

// rules: STN-238, STN-26
// expect: stone: assuming shared state instance()::t
void ok_singleton_write(int d) { instance().add(d); }

// rules: STN-238
// expect: stone: assuming shared state tally
Tally& ok_hands_out_global() { return tally; }

// Fields that the library builds and destroys: a registry.
class Registry {
 public:
  // rules: STN-238
  // expect: stone: assuming shared state Registry::instance()::r
  static Registry& instance() {
    static Registry r;
    return r;
  }
  // rules: STN-238
  // expect: stone: assuming std::map::operator[]
  void put(const std::string& k, int v) {
    std::scoped_lock lock(m_);
    map_[k] = v;
  }
  // rules: STN-238
  // expect: stone: assuming std::map::end
  int get(const std::string& k) const {
    std::scoped_lock lock(m_);
    auto it = map_.find(k);
    return it == map_.end() ? 0 : it->second;
  }

 private:
  mutable std::mutex m_;
  std::map<std::string, int> map_;
  std::vector<std::string> names_;
  int limit_ = 10;
};

// rules: STN-238, STN-26
// expect: stone: assuming shared state Registry::instance()::r
void ok_registry_put(const std::string& k, int v) { Registry::instance().put(k, v); }

// rules: STN-238
// expect: stone: assuming shared state Registry::instance()::r
int ok_registry_get(const std::string& k) { return Registry::instance().get(k); }

// Its fields have destructors: the verdict says until when it holds.
// rules: STN-238
// expect: stone: assuming shared state Registry::instance()::r until it is destroyed at program exit
int ok_registry_lifetime(const std::string& k) { return Registry::instance().get(k) + 1; }

struct Quiet {
  int v = 0;
  std::string name;
};

// A class of the program's among the fields, built without its code.
class Quiets {
 public:
  // rules: STN-238
  // expect: stone: assuming shared state Quiets::instance()::q
  static Quiets& instance() {
    static Quiets q;
    return q;
  }
  // rules: STN-238
  // expect: stone: assuming std::map::size
  std::size_t count() const {
    std::scoped_lock lock(m_);
    return by_name_.size();
  }

 private:
  mutable std::mutex m_;
  std::map<std::string, Quiet> by_name_;
  Quiet first_;
  int limit_ = 2 * 5;
  std::string label_ = "quiets";
};

class Holder {
 public:
  // rules: STN-238, STN-26
  // expect: stone: assuming shared state Holder::shared_
  static void bump() { shared_.add(1); }

 private:
  static Tally shared_;
};
Tally Holder::shared_;

// Threads may reach it: its member functions lock.
// rules: STN-238, STN-190
// expect: stone: assuming shared state tally
void ok_worker() { tally.add(1); }

// The function that starts the threads reaches what they reach.
// rules: STN-238, STN-206
// expect: stone: assuming shared state tally
void ok_two_threads() {
  std::jthread a(ok_worker);
  std::jthread b(ok_worker);
}

// ---- locks ----

// rules: STN-238
// expect: stone: assuming shared state tally
int helper_read() { return tally.get(); }

// A second lock of the same mutex, through the global.
// rules: STN-238
// expect: not-stone: calls 'Tally::get', which takes the lock of Tally again, while holding it
void Tally::twice() {
  std::scoped_lock lock(m_);
  n_ = helper_read();
}

// rules: STN-238
// expect: not-stone: calls 'Tally::get', which takes the lock of Tally again, while holding it
void Tally::other() {
  std::scoped_lock lock(m_);
  n_ = second.get();
}

// rules: STN-238
// expect: not-stone: calls non-stone 'Tally::each'
void bad_reenters() {
  tally.each([](int) { tally.add(1); });
}

// ---- not such an object ----

int start_value();

class UserConstructed {
 public:
  // rules: STN-238
  // expect: not-stone: expression of type std::mutex
  UserConstructed() : n_(start_value()) {}
  // rules: STN-238
  // expect: stone: assuming std::scoped_lock
  int get() const {
    std::scoped_lock lock(m_);
    return n_;
  }

 private:
  mutable std::mutex m_;
  int n_;
};
UserConstructed user_constructed;

// Its constructor runs the program's code before main.
// rules: STN-238, STN-22
// expect: not-stone: uses variable 'user_constructed' with static storage
int bad_user_constructed() { return user_constructed.get(); }

// The first call would run the program's code, which may come back here.
// rules: STN-238
// expect: not-stone: return type UserConstructed &
UserConstructed& bad_user_constructed_local() {
  static UserConstructed u;
  return u;
}

class InitializerCalls {
 public:
  // rules: STN-238
  // expect: stone: assuming std::scoped_lock
  int get() const {
    std::scoped_lock lock(m_);
    return n_;
  }

 private:
  mutable std::mutex m_;
  int n_ = std::invoke(start_value);
};

// rules: STN-238
// expect: not-stone: return type InitializerCalls &
InitializerCalls& bad_initializer_calls() {
  static InitializerCalls c;
  return c;
}

int start_again();
constexpr auto start_pointer = &start_again;

// The library calls the program's function through a constant pointer,
// and that function comes back to instance() before c is built.
class ThroughPointer {
 public:
  // rules: STN-238
  // expect: not-stone: return type ThroughPointer &
  static ThroughPointer& instance() {
    static ThroughPointer c;
    return c;
  }
  // rules: STN-238
  // expect: stone: assuming std::scoped_lock
  int get() const {
    std::scoped_lock lock(m_);
    return n_;
  }

 private:
  mutable std::mutex m_;
  int n_ = std::invoke(start_pointer);
};

// rules: STN-9
// expect: not-stone: calls non-stone 'ThroughPointer::instance'
int start_again() { return ThroughPointer::instance().get(); }

struct Loud {
  // rules: STN-9
  // expect: not-stone: calls 'start_value' with no definition
  Loud() : v(start_value()) {}
  int v;
};

struct LoudLess {
  // rules: STN-9
  // expect: not-stone: calls 'start_value' with no definition
  LoudLess() : bias(start_value()) {}
  // rules: STN-4
  // expect: stone
  bool operator()(int a, int b) const { return a + bias < b; }
  int bias;
};

// The library builds two elements, and each runs the program's constructor.
class LoudElements {
 public:
  // rules: STN-238
  // expect: not-stone: return type LoudElements &
  static LoudElements& instance() {
    static LoudElements e;
    return e;
  }

 private:
  mutable std::mutex m_;
  std::array<Loud, 2> pair_;
};

// The map builds its comparator.
class LoudComparator {
 public:
  // rules: STN-238
  // expect: not-stone: return type LoudComparator &
  static LoudComparator& instance() {
    static LoudComparator e;
    return e;
  }

 private:
  mutable std::mutex m_;
  std::map<int, int, LoudLess> map_;
};

// The same comparator with an explicit initializer on the field.
class LoudComparatorBraced {
 public:
  // rules: STN-238
  // expect: not-stone: G1: 'LoudLess::LoudLess' runs here
  static LoudComparatorBraced& instance() {
    static LoudComparatorBraced e;
    return e;
  }

 private:
  mutable std::mutex m_;
  std::map<int, int, LoudLess> map_{};
};

// A vector that is built with one element runs its constructor.
class LoudFirstElement {
 public:
  // rules: STN-238
  // expect: not-stone: G1: 'Loud::Loud' runs here
  static LoudFirstElement& instance() {
    static LoudFirstElement e;
    return e;
  }

 private:
  mutable std::mutex m_;
  std::vector<Loud> items_ = std::vector<Loud>(1);
};

class UserDestroyed {
 public:
  // rules: STN-238
  // expect: stone
  ~UserDestroyed() { n_ = 0; }
  // rules: STN-238
  // expect: stone: assuming std::scoped_lock
  int get() const {
    std::scoped_lock lock(m_);
    return n_;
  }

 private:
  mutable std::mutex m_;
  int n_ = 0;
};
UserDestroyed user_destroyed;

// rules: STN-238, STN-22
// expect: not-stone: uses variable 'user_destroyed' with static storage
int bad_user_destroyed() { return user_destroyed.get(); }

struct Plain {
  int n = 0;
  // rules: STN-4
  // expect: stone
  void add(int d) { n += d; }
};
Plain plain;

// rules: STN-22
// expect: not-stone: uses variable 'plain' with static storage
void bad_plain() { plain.add(1); }

// rules: STN-14
// expect: not-stone: local variable 'p' has static storage
Plain& bad_plain_singleton() {
  static Plain p;
  return p;
}

thread_local Tally per_thread;

// rules: STN-238, STN-22
// expect: not-stone: uses variable 'per_thread' with static storage
int bad_thread_local() { return per_thread.get(); }

Tally& alias = tally;

// rules: STN-22
// expect: not-stone: uses variable 'alias' with static storage
int bad_alias() { return alias.get(); }

// rules: STN-238
// expect: not-stone: local variable 't' has type Tally &
int bad_local_reference() {
  Tally& t = tally;
  return t.get();
}

// rules: STN-238
// expect: not-stone: return type Tally *
Tally* bad_address() { return &tally; }

// One of two: not a function that only hands one object out.
// rules: STN-238
// expect: not-stone: return type Tally &
Tally& bad_pick(bool b) { return b ? tally : second; }

extern Tally elsewhere;

// Its definition is not in this unit.
// rules: STN-238, STN-22
// expect: not-stone: uses variable 'elsewhere' with static storage
int bad_elsewhere() { return elsewhere.get(); }
