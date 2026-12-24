#include <memory>
#include <utility>

class Source {
  int* p;
public:
  Source() : p(nullptr) {}
  explicit Source(int v) : p(new int(v)) {}
  Source(const Source&) = delete;
  Source& operator=(const Source&) = delete;
  ~Source() { delete p; }
  int* take() { return std::exchange(p, nullptr); }
  int read() const { return *p; }
  int& ref() { return *p; }
};

int acquire() { Source a(1); std::unique_ptr<int> b{a.take()}; return *b; }
int replace() { Source a(1); std::unique_ptr<int> b; b.reset(a.take()); return *b; }
int emptyAcquire() { Source a; std::unique_ptr<int> b{a.take()}; return *b; }
int emptyReplace() { Source a; std::unique_ptr<int> b; b.reset(a.take()); return *b; }
int sourceRead() { Source a(1); std::unique_ptr<int> b{a.take()}; return a.read(); }
int twice() { Source a(1); std::unique_ptr<int> b{a.take()}; b.reset(a.take()); return *b; }
int stale() { Source a(1); int& r = a.ref(); std::unique_ptr<int> b{a.take()}; return r; }
int unknown(Source& a) { std::unique_ptr<int> b{a.take()}; return *b; }
void arrayTarget() { Source a(1); std::unique_ptr<int[]> b{a.take()}; }
void wrongDelete() { Source a(1); std::unique_ptr<int, std::default_delete<int[]>> b{a.take()}; }
