// std-trust: builtin
#include <mutex>

class Counter {
  std::mutex key;
  int value = 0;

 public:
  // rules: STN-238
  // expect: stone: assuming std::lock_guard
  int guarded() {
    std::lock_guard hold(key);
    return value;
  }

  // A balanced straight-line example still lacks an ownership proof.
  // rules: STN-238
  // expect: not-stone: uncontrolled mutex use (STN-238)
  int explicit_pair() {
    key.lock();
    int snapshot = value;
    key.unlock();
    return snapshot;
  }

  // rules: STN-238
  // expect: not-stone: uncontrolled mutex use (STN-238)
  int conditional() {
    if (!key.try_lock()) return 0;
    int snapshot = value;
    key.unlock();
    return snapshot;
  }

  // Failure gives no right to unlock.
  // rules: STN-238
  // expect: not-stone: uncontrolled mutex use (STN-238)
  void failed() {
    if (!key.try_lock()) key.unlock();
  }

  // rules: STN-238
  // expect: not-stone: uncontrolled mutex use (STN-238)
  void recursive() {
    key.lock();
    key.lock();
    key.unlock();
    key.unlock();
  }

  // rules: STN-238
  // expect: not-stone: uncontrolled mutex use (STN-238)
  void exceptional(bool cancel) {
    key.lock();
    if (cancel) throw 1;
    key.unlock();
  }

  // rules: STN-238
  // expect: not-stone: uncontrolled mutex use (STN-238)
  void missed(bool stop) {
    key.lock();
    if (stop) return;
    key.unlock();
  }

  // rules: STN-238
  // expect: not-stone: unlocked field access (STN-238)
  int unguarded() { return value; }

  // A guard already owns this mutex.
  // rules: STN-238
  // expect: not-stone: uncontrolled mutex use (STN-238)
  void release_twice() {
    std::lock_guard hold(key);
    key.unlock();
  }
};

// rules: STN-238
// expect: not-stone
void wrong_object() {
  std::mutex first;
  std::mutex second;
  first.lock();
  second.unlock();
}

std::mutex external;
int shared;

// Acquiring a mutex cannot lift the rules on shared mutable state.
// rules: STN-238, STN-22
// expect: not-stone
void global_write() {
  external.lock();
  shared = 1;
  external.unlock();
}
