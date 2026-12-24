#include <memory>
int* make_value(int x) { return new int(x); }
void dispose(int* p) noexcept { delete p; }
void nested() { dispose(make_value(1)); }
int transfer(int x) {
  int* p = make_value(x);
  int result = *p;
  dispose(p);
  return result;
}
void stack(int x) { dispose(&x); }
void observe(std::unique_ptr<int>& p) { dispose(p.get()); }
void repeated() {
  int* p = make_value(1);
  dispose(p);
  dispose(p);
}
int expired() {
  int* p = make_value(1);
  int* q = p;
  dispose(p);
  return *q;
}
