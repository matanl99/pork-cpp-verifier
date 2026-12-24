#include <cstdlib>
void both() {
  int* p = static_cast<int*>(std::calloc(2, sizeof(int)));
  if (!p) return;
  int a = p[0];
  p[1] = 3;
  int b = p[1];
  std::free(p);
}
void dynamic_count(std::size_t n) {
  int* p = static_cast<int*>(std::calloc(n, sizeof(int)));
  if (!p) return;
  if (n) { int x = p[0]; }
  std::free(p);
}
void zero_size() {
  int* p = static_cast<int*>(std::calloc(0, sizeof(int)));
  if (!p) return;
  std::free(p);
}
void zero_read() {
  int* p = static_cast<int*>(std::calloc(0, sizeof(int)));
  if (!p) return;
  int x = *p;
  std::free(p);
}
struct Object { int value; Object() : value(1) {} };
void wrong_type() {
  Object* p = static_cast<Object*>(std::calloc(2, sizeof(Object)));
  if (!p) return;
  std::free(p);
}
void interior_free() {
  int* p = static_cast<int*>(std::calloc(2, sizeof(int)));
  if (!p) return;
  std::free(&p[1]);
}
void wrong_size() {
  int* p = static_cast<int*>(std::calloc(2, sizeof(char)));
  if (!p) return;
  std::free(p);
}
void conditional(std::size_t n) {
  int* p = static_cast<int*>(std::calloc(n, sizeof(int)));
  if (!p) return;
  if (n) { std::free(p); }
}
