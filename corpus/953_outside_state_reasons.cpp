// Reasons that name the state outside the function: errno (STN-22), a lock
// of a mutex that is no field of a self-locking class (STN-238), and a
// write through a reference that a call without arguments returns (STN-26).

// std-trust: builtin
#include <cerrno>
#include <mutex>

// rules: STN-22
// expect: not-stone: uses errno, which is thread-local state outside the function (STN-22)
int bad_read_errno() { return errno; }

// rules: STN-22
// expect: not-stone: uses errno, which is thread-local state outside the function (STN-22)
void bad_clear_errno() { errno = 0; }

std::mutex guard;
int guarded = 0;

// rules: STN-238
// expect: not-stone: local variable 'lock' of type std::lock_guard locks a mutex that is not the mutex field of a self-locking class in one of its member functions (STN-238)
int bad_lock_guard() {
  std::lock_guard lock(guard);
  return guarded;
}

// rules: STN-238
// expect: not-stone: local variable 'lock' of type std::scoped_lock locks a mutex that is not the mutex field of a self-locking class in one of its member functions (STN-238)
int bad_scoped_lock() {
  std::scoped_lock lock(guard);
  return guarded;
}

// rules: STN-238
// expect: not-stone: local variable 'lock' of type std::unique_lock locks a mutex that is not the mutex field of a self-locking class in one of its member functions (STN-238)
int bad_unique_lock() {
  std::unique_lock lock(guard);
  return guarded;
}

class Settings {
 public:
  // rules: STN-14
  // expect: not-stone: local variable 's' has static storage
  static Settings& instance() {
    static Settings s;
    return s;
  }
  // rules: STN-4
  // expect: stone
  int level() const { return level_; }
  // rules: STN-4
  // expect: stone
  void set_level(int v) { level_ = v; }

 private:
  // rules: STN-4
  // expect: stone
  Settings() = default;
  int level_ = 0;
};

// rules: STN-26
// expect: not-stone: writes through the reference returned by 'Settings::instance', which takes no argument: the object is state outside the function (STN-26)
void bad_write_through_instance(int v) { Settings::instance().set_level(v); }

// rules: STN-9
// expect: not-stone: calls non-stone 'Settings::instance'
int bad_read_through_instance() { return Settings::instance().level(); }

struct Level {
  int v = 0;
  // rules: STN-4
  // expect: stone
  void set(int x) { v = x; }
};

// A parameter is a place of the caller's: nothing changes for it.
// rules: STN-26
// expect: stone
void ok_write_parameter(Level& l, int v) { l.set(v); }
