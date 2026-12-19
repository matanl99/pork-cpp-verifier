// STN-238: a self-locking class takes its own std::mutex in every member
// function that is not private, and lets only values leave the lock. It may
// be written through a std::shared_ptr from several threads. While one holds
// its lock, nothing it calls takes a lock (deadlock, step 1).
// std-trust: builtin

#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

class Person {
 public:
  // rules: STN-238
  // expect: stone: assuming std::basic_string::basic_string, std::scoped_lock
  std::string name() const {
    std::scoped_lock lock(m_);
    return name_;
  }
  // rules: STN-238
  // expect: stone: assuming std::scoped_lock
  void set_age(int a) {
    std::scoped_lock lock(m_);
    age_ = a;
  }
  // rules: STN-238
  // expect: stone: assuming std::scoped_lock
  void birthday() {
    std::scoped_lock lock(m_);
    ++age_;
  }
  // rules: STN-238
  // expect: stone: assuming std::lock_guard
  int age() const {
    std::lock_guard<std::mutex> lock(m_);
    return age_;
  }

 private:
  mutable std::mutex m_;
  std::string name_;
  int age_ = 0;
};

// rules: STN-238, STN-88
// expect: stone: assuming
void grow_older(std::shared_ptr<Person> p) { p->birthday(); }

// Written through shared ownership from two threads at once.
// rules: STN-238, STN-206
// expect: stone: assuming
int two_threads() {
  auto p = std::make_shared<Person>();
  {
    std::jthread a(grow_older, p);
    std::jthread b(grow_older, p);
    p->set_age(4);
  }
  return p->age();
}

// rules: STN-238
// expect: stone: assuming
int through_reference(Person& p) {
  p.birthday();
  return p.age();
}

class Counter {
 public:
  // A private helper runs under the caller's lock.
  // rules: STN-238
  // expect: stone: assuming std::scoped_lock
  int doubled() const {
    std::scoped_lock lock(m_);
    return twice();
  }
  // rules: STN-238
  // expect: not-stone: member function of the self-locking class Counter does not take its lock first
  int peek() const { return n_; }
  // rules: STN-238
  // expect: not-stone: calls 'Counter::doubled', which takes the lock of Counter again, while holding it
  int quadrupled() const {
    std::scoped_lock lock(m_);
    return doubled() * 2;
  }
  // rules: STN-238
  // expect: not-stone: reaches field 'n_' of another Counter, whose lock it does not hold
  int sum(const Counter& o) const {
    std::scoped_lock lock(m_);
    return n_ + o.n_;
  }
  // rules: STN-238
  // expect: not-stone: uses the mutex 'm_' of the self-locking class Counter other than to lock it
  void reset() {
    std::scoped_lock lock(m_);
    n_ = 0;
    m_.unlock();
  }

 private:
  // rules: STN-238
  // expect: stone
  int twice() const { return n_ * 2; }
  mutable std::mutex m_;
  int n_ = 0;
};

class Names {
 public:
  // rules: STN-238
  // expect: not-stone: returns const std::string &: only values leave the lock
  const std::string& first() const {
    std::scoped_lock lock(m_);
    return first_;
  }
  // rules: STN-238
  // expect: not-stone: calls code it does not see while holding the lock of Names
  void visit(const std::function<void(const std::string&)>& f) const {
    std::scoped_lock lock(m_);
    f(first_);
  }
  // rules: STN-238
  // expect: not-stone: captures this, which could leave the lock
  std::size_t length() const {
    std::scoped_lock lock(m_);
    auto n = [this] { return first_.size(); };
    return n();
  }

 private:
  mutable std::mutex m_;
  std::string first_;
};

// rules: STN-238
// expect: stone
int answer() { return 42; }

// rules: STN-238
// expect: stone: assuming
int wait_for_answer() {
  auto f = std::async(answer);
  return f.get();
}

class Waiter {
 public:
  // rules: STN-238, STN-190
  // expect: not-stone: starts or waits for another thread while holding the lock of Waiter
  int direct() {
    std::scoped_lock lock(m_);
    auto f = std::async(answer);
    return f.get();
  }
  // rules: STN-238
  // expect: not-stone: calls 'wait_for_answer', which starts and waits for another thread, while holding the lock of Waiter
  int indirect() {
    std::scoped_lock lock(m_);
    return wait_for_answer();
  }

 private:
  std::mutex m_;
};

// Two classes that call each other under their locks: each direction is a
// lock taken while another is held.
class Right;
class Left {
 public:
  void copy_from(const Right& r);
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
class Right {
 public:
  // rules: STN-238
  // expect: not-stone: calls 'Left::get', which takes the lock of Left, while holding the lock of Right
  void copy_from(const Left& l) {
    std::scoped_lock lock(m_);
    n_ = l.get();
  }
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
// rules: STN-238
// expect: not-stone: calls 'Right::get', which takes the lock of Right, while holding the lock of Left
void Left::copy_from(const Right& r) {
  std::scoped_lock lock(m_);
  n_ = r.get();
}

// Two locks one after the other are no nesting.
// rules: STN-238
// expect: stone: assuming
int both(const Left& l, const Right& r) {
  const int a = l.get();
  const int b = r.get();
  return a + b;
}

// A nested class reaches the private fields without the lock: no
// self-locking class.
class Nested {
 public:
  // rules: STN-238
  // expect: not-stone
  int get() const {
    std::scoped_lock lock(m_);
    return n_;
  }

 private:
  struct Peek {
    // rules: STN-238
    // expect: not-stone
    static int of(const Nested& x) { return x.n_; }
  };
  mutable std::mutex m_;
  int n_ = 0;
};

// A public field: no self-locking class, and the mutex is rejected.
struct Open {
  std::mutex m;
  int n = 0;
};

// rules: STN-238, STN-169
// expect: not-stone
int read_open(const Open& o) { return o.n; }
