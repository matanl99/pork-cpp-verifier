// Inputs for the experimental STN-106 caller analysis. Negative cases are
// analyzed only. Names deliberately differ from the standard library.
#include <utility>

class Box {
  int* p;
public:
  Box() : p(nullptr) {}
  explicit Box(int v) : p(new int(v)) {}
  Box(const Box&) = delete;
  Box& operator=(const Box&) = delete;
  ~Box() { if (p) delete p; }
  Box(Box&& o) noexcept : p(std::exchange(o.p, nullptr)) {}
  Box& operator=(Box&& o) noexcept {
    std::swap(p, o.p);
    return *this;
  }
  void flip(Box& o) noexcept { std::swap(p, o.p); }
  void clear() { delete p; p = nullptr; }
  int* take() { return std::exchange(p, nullptr); }
  int read() const { return *p; }
  int& ref() { return *p; }
};

// Both directions matter, including the old destination after assignment.
int swapGood() { Box a; Box b(1); a.flip(b); return a.read(); }
int swapBad() { Box a; Box b(1); a.flip(b); return b.read(); }
int assignGood() { Box a; Box b(1); b = std::move(a); return a.read(); }
int assignBad() { Box a; Box b(1); b = std::move(a); return b.read(); }
int twiceGood() { Box a(1); Box b; a.flip(b); a.flip(b); return a.read(); }
int twiceBad() { Box a(1); Box b; a.flip(b); a.flip(b); return b.read(); }
int viaAlias() { Box a(1); Box b; Box& r = b; a.flip(r); return a.read(); }
int clearBad() { Box a(1); a.clear(); return a.read(); }
int beforeClear() { Box a(1); int& r = a.ref(); int k = r; a.clear(); return k; }
int staleClear() { Box a(1); int& r = a.ref(); a.clear(); return r; }
int staleSwap() { Box a(1); Box b; int& r = a.ref(); a.flip(b); return r; }
int stalePeer() { Box a; Box b(1); int& r = b.ref(); a.flip(b); return r; }
int staleAssign() { Box a; Box b(1); int& r = b.ref(); a = std::move(b); return r; }
int staleTake() { Box a(1); int& r = a.ref(); delete a.take(); return r; }

void consumed() { Box a(1); delete a.take(); }
void named() { Box a(1); int* p = a.take(); delete p; }
void repeated() { Box a(1); delete a.take(); delete a.take(); }
void lost() { Box a(1); a.take(); }
void lostLocal() { Box a(1); int* p = a.take(); }
void mixed() { Box a(1); delete a.take(); a.take(); }
void wrongDelete() { Box a(1); delete[] a.take(); }
void doubleDelete() { Box a(1); int* p = a.take(); delete p; delete p; }
int useAfterDelete() { Box a(1); int* p = a.take(); delete p; return *p; }
int emptyAfterTake() { Box a(1); delete a.take(); return a.read(); }
int emptyAfterLocal() { Box a(1); int* p = a.take(); delete p; return a.read(); }
void consume(Box& a) { delete a.take(); }
int emptyAfterCall() { Box a(1); consume(a); return a.read(); }
void flipBoth(Box& a, Box& b) { a.flip(b); }
int emptyAfterFlip() { Box a(1); Box b; flipBoth(a,b); return a.read(); }

class Temp {
  int* p = nullptr;
public:
  Temp() = default;
  Temp(const Temp&) = delete;
  Temp& operator=(const Temp&) = delete;
  ~Temp() { delete p; }
  explicit Temp(int v) : p(new int(v)) {}
  int read() const { return *p; }
  int& ref() { return *p; }
  void reset(int v) {
    int* n = new int(v);
    delete p;
    p = n;
  }
  Temp& operator=(Temp&& o) noexcept {
    int* t = std::exchange(o.p, nullptr);
    delete p;
    p = t;
    return *this;
  }
};

int resetGood() { Temp a; a.reset(7); return a.read(); }
int staleReset() { Temp a(1); int& r = a.ref(); a.reset(7); return r; }
int moveGood() { Temp a; Temp b(1); a = std::move(b); return a.read(); }
int moveBad() { Temp a; Temp b(1); a = std::move(b); return b.read(); }
int moveEmpty() { Temp a(1); Temp b; a = std::move(b); return a.read(); }
int defaultEmpty() { Temp a; return a.read(); }
int explicitGood() { Temp a; Temp b(1); a.operator=(std::move(b)); return a.read(); }
int explicitBad() { Temp a; Temp b(1); a.operator=(std::move(b)); return b.read(); }
int explicitEmpty() { Temp a(1); Temp b; a.operator=(std::move(b)); return a.read(); }

int sameFlip() { Box a(1); a.flip(a); return a.read(); }
int sameAssign() { Box a(1); a = std::move(a); return a.read(); }
int sameMove() { Temp a(1); a = std::move(a); return a.read(); }
int sameEmpty() { Temp a; a = std::move(a); return a.read(); }
int sameViaRef() { Temp a(1); Temp& r = a; a = std::move(r); return a.read(); }
