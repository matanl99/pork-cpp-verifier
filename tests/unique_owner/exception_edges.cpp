// The catch handler can observe the intermediate state on allocation failure.
#include <new>
#include <utility>

class Renew {
  int* p;
public:
  explicit Renew(int v) : p(new int(v)) {}
  ~Renew() { delete p; }
  Renew(const Renew&) = delete;
  Renew& operator=(const Renew&) = delete;
  void renew(int v) {
    delete p;
    p = nullptr;
    p = new int(v);
  }
  int read() const { return *p; }
};

int after_failed_renew() {
  Renew a(1);
  try { a.renew(2); } catch (const std::bad_alloc&) {}
  return a.read();
}
void renew_or_throw(Renew& a) { a.renew(2); }
int through_a_call() {
  Renew a(1);
  try { renew_or_throw(a); } catch (const std::bad_alloc&) {}
  return a.read();
}

class Conditional {
  int* p;
public:
  explicit Conditional(int v) : p(new int(v)) {}
  ~Conditional() { delete p; }
  Conditional(const Conditional&) = delete;
  Conditional& operator=(const Conditional&) = delete;
  void again() {
    if (p) { delete p; p = nullptr; }
    p = new int(0);
  }
  int read() const { return *p; }
};
int f3() {
  Conditional a(1);
  try { a.again(); } catch (const std::bad_alloc&) {}
  return a.read();
}

class Stable {
  int* p;
public:
  explicit Stable(int v) : p(new int(v)) {}
  ~Stable() { delete p; }
  Stable(const Stable&) = delete;
  Stable& operator=(const Stable&) = delete;
  void reset(int v) {
    int* next = new int(v);
    delete p;
    p = next;
  }
  Stable& clear() {
    delete p;
    p = nullptr;
    return *this;
  }
  void takeFrom(Stable& other) {
    if (this != &other) {
      delete p;
      p = std::exchange(other.p, nullptr);
    }
  }
  int read() const { return *p; }
};
int safe_reset() {
  Stable a(1);
  try { a.reset(2); } catch (const std::bad_alloc&) {}
  return a.read();
}
int after_clear() { Stable a(1); a.clear(); return a.read(); }
int after_transfer() { Stable a(1), b(2); a.takeFrom(b); return b.read(); }
int transferred() { Stable a(1), b(2); a.takeFrom(b); return a.read(); }

class Peer {
  int* p;
public:
  explicit Peer(int v) : p(new int(v)) {}
  ~Peer() { delete p; }
  Peer(const Peer&) = delete;
  Peer& operator=(const Peer&) = delete;
  void replace(Peer& other) {
    if (this != &other) {
      delete p;
      p = std::exchange(other.p, nullptr);
      int* next = new int(1);
      delete p;
      p = next;
    }
  }
};

// A wrapper can lose occupancy between two individually safe calls.
void clearThenReset(Stable& a) { a.clear(); a.reset(2); }
void forwardReset(Stable& a) { clearThenReset(a); }
int wrappedReset() {
  Stable a(1);
  try { clearThenReset(a); } catch (const std::bad_alloc&) {}
  return a.read();
}
int forwardedReset() {
  Stable a(1);
  try { forwardReset(a); } catch (const std::bad_alloc&) {}
  return a.read();
}
int inlineReset() {
  Stable a(1);
  try { a.clear(); a.reset(2); } catch (const std::bad_alloc&) {}
  return a.read();
}
int normalReset() {
  Stable a(1);
  clearThenReset(a);
  return a.read();
}
