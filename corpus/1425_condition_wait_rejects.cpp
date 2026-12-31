// STN-266: what stays rejected around a condition variable: a wait without
// a predicate, wait_for, a predicate that writes or captures more than
// this, other uses of the guard, a wait in a helper, a loan of a field
// used after the wait, and a condition variable outside a self-locking
// class.
// std-trust: builtin
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>

class Bad {
 public:
  // rules: STN-266
  // reasons: STN-266 threads
  // expect: not-stone: waits on 'ready_' without a predicate (STN-266)
  int no_predicate() {
    std::unique_lock lock(m_);
    ready_.wait(lock);
    return q_.front();
  }
  // rules: STN-266
  // expect: not-stone: calls std::condition_variable::wait_for on 'ready_': only notify_one, notify_all and wait with a predicate (STN-266)
  int timed() {
    std::unique_lock lock(m_);
    ready_.wait_for(lock, std::chrono::milliseconds(1), [this] { return !q_.empty(); });
    return 0;
  }
  // rules: STN-266
  // expect: not-stone: calls std::condition_variable::wait_until on 'ready_': only notify_one, notify_all and wait with a predicate (STN-266)
  int until() {
    std::unique_lock lock(m_);
    ready_.wait_until(lock, std::chrono::steady_clock::now(), [this] { return !q_.empty(); });
    return 0;
  }
  // A wait inside a lambda: only the predicate may capture this.
  // rules: STN-266, STN-238
  // expect: not-stone: lambda captures this, which could leave the lock (STN-238)
  int in_lambda() {
    auto take = [this] {
      std::unique_lock lock(m_);
      ready_.wait(lock, [this] { return !q_.empty(); });
      return q_.front();
    };
    return take();
  }
  // The guard is moved into the library call: an explicit use.
  // rules: STN-266, STN-238
  // expect: not-stone: guard used explicitly (STN-238)
  void at_exit() {
    std::unique_lock lock(m_);
    std::notify_all_at_thread_exit(ready_, std::move(lock));
  }
  // rules: STN-266
  // expect: not-stone: the predicate of the wait on 'ready_' writes (STN-266)
  int writes() {
    std::unique_lock lock(m_);
    ready_.wait(lock, [this] { return ++count_ > 2; });
    return 0;
  }
  // rules: STN-266
  // expect: not-stone: the predicate of the wait on 'ready_' calls 'emplace_back': only const members of the fields' types (STN-266)
  int calls_writer() {
    std::unique_lock lock(m_);
    ready_.wait(lock, [this] { return q_.emplace_back(1) > 0; });
    return 0;
  }
  // rules: STN-266
  // expect: not-stone: the predicate of the wait on 'ready_' is not one return statement (STN-266)
  int two_statements() {
    std::unique_lock lock(m_);
    ready_.wait(lock, [this] {
      bool empty = q_.empty();
      return !empty;
    });
    return 0;
  }
  // rules: STN-266
  // expect: not-stone: the predicate of the wait on 'ready_' captures more than this (STN-266)
  int other_capture(int k) {
    std::unique_lock lock(m_);
    ready_.wait(lock, [this, k] { return count_ > k; });
    return 0;
  }
  // rules: STN-266, STN-238
  // expect: not-stone: guard used explicitly (STN-238)
  int unlocks() {
    std::unique_lock lock(m_);
    ready_.wait(lock, [this] { return !q_.empty(); });
    lock.unlock();
    return 0;
  }
  // A reference into a field taken before the wait is not used after it.
  // rules: STN-266
  // expect: not-stone: loans: changes '*this.q_' while 'f' borrows '*this.q_[*]' and is used later: the wait on 'ready_' releases the lock, so other threads may change it (STN-266)
  int view_after() {
    std::unique_lock lock(m_);
    ready_.wait(lock, [this] { return !q_.empty(); });
    const int& f = q_.front();
    ready_.wait(lock, [this] { return q_.size() > 1; });
    return f;
  }
  // A wait in a helper: the guard would be passed on (STN-238) and the
  // helper's parameter is not a value type.
  // rules: STN-266, STN-238
  // expect: not-stone: guard used explicitly (STN-238)
  int through_helper() {
    std::unique_lock lock(m_);
    return helper(lock);
  }

 private:
  // rules: STN-266
  // expect: not-stone: parameter 'lock' has type std::unique_lock<std::mutex> &
  int helper(std::unique_lock<std::mutex>& lock) {
    ready_.wait(lock, [this] { return !q_.empty(); });
    return 0;
  }
  std::mutex m_;
  std::condition_variable ready_;
  std::deque<int> q_;
  int count_ = 0;
};

// std::condition_variable_any is not the condition variable of the rule.
class Any {
 public:
  // rules: STN-266, STN-169
  // expect: not-stone: field 'ready_' of Any has type std::condition_variable_any (std::condition_variable_any, which holds a union
  void put(int v) {
    std::scoped_lock lock(m_);
    q_.push_back(v);
    ready_.notify_one();
  }

 private:
  std::mutex m_;
  std::condition_variable_any ready_;
  std::deque<int> q_;
};

// A local mutex and condition variable: no self-locking class.
// rules: STN-266, STN-169
// expect: not-stone: std::mutex
int local_condition() {
  std::mutex m;
  std::condition_variable cv;
  int x = 1;
  std::unique_lock lock(m);
  cv.wait(lock, [&] { return x != 0; });
  return x;
}
