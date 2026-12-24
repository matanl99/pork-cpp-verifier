#include <new>
#include <cstddef>
#include <utility>
using std::size_t;

class Buffer {
  int* p;
  size_t len;
public:
  Buffer() : p(nullptr), len(0) {}
  explicit Buffer(size_t n) : p(new int[n]{}), len(n) {}
  Buffer(const Buffer&) = delete;
  Buffer& operator=(const Buffer&) = delete;
  ~Buffer() { delete[] p; }
  int& at(size_t i) { return p[i]; }
  int read(size_t i) const { return p[i]; }
  void clear() {
    delete[] p;
    p = nullptr;
    len = 0;
  }
  void resize(size_t n) {
    int* q = new int[n]{};
    delete[] p;
    p = q;
    len = n;
  }
  void swap(Buffer& o) {
    std::swap(p, o.p);
    std::swap(len, o.len);
  }
};

int afterClear() { Buffer a(1); a.clear(); return a.read(0); }
int afterResize() { Buffer a; a.resize(1); return a.read(0); }
int afterSwap() { Buffer a; Buffer b(1); a.swap(b); return a.read(0); }
int swapSource() { Buffer a; Buffer b(1); a.swap(b); return b.read(0); }
int swapEmpty() { Buffer a(1); Buffer b; a.swap(b); return a.read(0); }
int swapTarget() { Buffer a(1); Buffer b; a.swap(b); return b.read(0); }
int stillEmpty() { Buffer a; a.swap(a); return a.read(0); }
int stillFull() { Buffer a(1); a.swap(a); return a.read(0); }
int staleClear() { Buffer a(1); int& r = a.at(0); a.clear(); return r; }
int staleResize() { Buffer a(1); int& r = a.at(0); a.resize(2); return r; }
int staleSwap() { Buffer a(1); Buffer b(1); int& r = a.at(0); a.swap(b); return r; }
int stalePeer() { Buffer a(1); Buffer b(1); int& r = b.at(0); a.swap(b); return r; }
int separate() { Buffer a(1); Buffer b(1); int& r = a.at(0); b.clear(); return r; }
int throughAlias() { Buffer a(1); Buffer b; Buffer& r = b; a.swap(r); return a.read(0); }
int twice() { Buffer a(1); Buffer b; a.swap(b); a.swap(b); return a.read(0); }
int unknown(Buffer& o) { Buffer b; b.swap(o); return b.read(0); }
int indirectEmpty() { Buffer a; return unknown(a); }
void clearBuffer(Buffer& o) { o.clear(); }
int indirectClear() { Buffer a(1); clearBuffer(a); return a.read(0); }

class Transfer {
  int* p;
  size_t len;
public:
  Transfer() : p(nullptr), len(0) {}
  explicit Transfer(size_t n) : p(new int[n]{}), len(n) {}
  Transfer(const Transfer&) = delete;
  Transfer& operator=(const Transfer&) = delete;
  ~Transfer() { delete[] p; }
  Transfer& operator=(Transfer&& o) noexcept {
    if (&o == this) return *this;
    delete[] p;
    p = std::exchange(o.p, nullptr);
    len = std::exchange(o.len, 0);
    return *this;
  }
  int read(size_t i) const { return p[i]; }
};
int assigned() { Transfer a(1); Transfer b; b = std::move(a); return b.read(0); }
int movedFrom() { Transfer a(1); Transfer b; b = std::move(a); return a.read(0); }
int assignedEmpty() { Transfer a; Transfer b(1); b = std::move(a); return b.read(0); }

int catchEmpty() {
  Buffer a;
  try { a.resize(1); } catch (const std::bad_alloc&) {}
  return a.read(0);
}
int catchFull() {
  Buffer a(1);
  try { a.resize(1); } catch (const std::bad_alloc&) {}
  return a.read(0);
}
void renew(Buffer& a) { a.clear(); a.resize(1); }
int catchCleared() {
  Buffer a(1);
  try { renew(a); } catch (const std::bad_alloc&) {}
  return a.read(0);
}
