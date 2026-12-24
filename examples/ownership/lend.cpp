#include <stdexcept>

int* create(int x) { return new int(x); }
void destroy(int* p) noexcept { delete p; }
int read(const int* p) { return *p; }
const int* echo(const int* p) { return p; }
void bump(int* p) noexcept { *p += 1; }
int nested_read(const int* p) { return read(p) + 1; }

int transfer(int x) {
  int* p = create(x);
  int result = read(p);
  destroy(p);
  return result;
}

int local(int x) {
  int* p = new int(x);
  bump(p);
  int result = nested_read(p);
  delete p;
  return result;
}

int returned(int x) {
  int* p = create(x);
  const int* q = echo(p);
  destroy(p);
  return *q;
}

int late(int x) {
  int* p = create(x);
  destroy(p);
  return read(p);
}

int live(int x) {
  int* p = create(x);
  return read(p);
}

int checked_read(const int* p) {
  if (*p < 0) throw std::runtime_error("negative");
  return *p;
}

int throws(int x) {
  int* p = create(x);
  int result = checked_read(p);
  destroy(p);
  return result;
}

int sneaky(int* p) {
  int result = *p;
  destroy(p);
  return result;
}

int freed_inside(int x) {
  int* p = create(x);
  int result = sneaky(p);
  destroy(p);
  return result;
}

int declared_only(const int* p);

int undefined(int x) {
  int* p = create(x);
  int result = declared_only(p);
  destroy(p);
  return result;
}
