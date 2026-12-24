// STN-238 (experiment): with -fno-threadsafe-statics the first call of a
// function does not guard the initialization of its static local against
// another thread, so an object that is built there is not accepted. One
// with constant initialization is built before any call.

// std-trust: builtin
// pork-args: --extra-arg=-fno-threadsafe-statics
#include <map>
#include <mutex>
#include <string>

class Registry {
 public:
  // rules: STN-238
  // expect: not-stone: return type Registry &
  static Registry& instance() {
    static Registry r;
    return r;
  }
  // rules: STN-238
  // expect: stone: assuming std::map::size
  std::size_t count() const {
    std::scoped_lock lock(m_);
    return map_.size();
  }

 private:
  mutable std::mutex m_;
  std::map<std::string, int> map_;
};

// rules: STN-238
// expect: not-stone: calls non-stone 'Registry::instance'
std::size_t bad_first_call_unguarded() { return Registry::instance().count(); }

class Tally {
 public:
  // rules: STN-238
  // expect: stone: assuming shared state Tally::instance()::t
  static Tally& instance() {
    static Tally t;
    return t;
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
// expect: stone: assuming shared state Tally::instance()::t
int ok_constant_initialized() { return Tally::instance().get(); }
