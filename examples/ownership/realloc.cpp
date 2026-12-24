#include <cstdlib>
void grow() {
  int* p = static_cast<int*>(std::malloc(sizeof(int)));
  if (!p) return;
  *p = 4;
  int* q = static_cast<int*>(std::realloc(p, 2 * sizeof(int)));
  if (!q) { std::free(p); return; }
  int x = q[0];
  q[1] = 2;
  int y = q[1];
  std::free(q);
}
void overwrite() {
  int* p = static_cast<int*>(std::malloc(sizeof(int)));
  if (!p) return;
  p = static_cast<int*>(std::realloc(p, sizeof(int)));
  std::free(p);
}
void stale() {
  int* p = static_cast<int*>(std::malloc(sizeof(int)));
  if (!p) return;
  *p = 3;
  int* r = p;
  int* q = static_cast<int*>(std::realloc(p, sizeof(int)));
  if (!q) { std::free(p); return; }
  int x = *r;
  std::free(q);
}
void lost_failure() {
  int* p = static_cast<int*>(std::malloc(sizeof(int)));
  if (!p) return;
  int* q = static_cast<int*>(std::realloc(p, sizeof(int)));
  if (!q) return;
  std::free(q);
}
void zero() {
  int* p = static_cast<int*>(std::malloc(sizeof(int)));
  if (!p) return;
  int* q = static_cast<int*>(std::realloc(p, 0));
  if (!q) { std::free(p); return; }
  std::free(q);
}
void uninitialized_tail() {
  int* p = static_cast<int*>(std::calloc(1, sizeof(int)));
  if (!p) return;
  int* q = static_cast<int*>(std::realloc(p, sizeof(int) * 2));
  if (!q) { std::free(p); return; }
  int x = q[1];
  std::free(q);
}
void wrong_failure() {
  int* p = static_cast<int*>(std::malloc(sizeof(int)));
  if (!p) return;
  int* q = static_cast<int*>(std::realloc(p, sizeof(int)));
  if (!q) { std::free(q); return; }
  std::free(q);
}
void shrink_and_grow() {
  int* p = static_cast<int*>(std::calloc(2, sizeof(int)));
  if (!p) return;
  int* q = static_cast<int*>(std::realloc(p, sizeof(int)));
  if (!q) { std::free(p); return; }
  int* r = static_cast<int*>(std::realloc(q, 2 * sizeof(int)));
  if (!r) { std::free(q); return; }
  int x = r[1];
  std::free(r);
}
void shrink_initialized() {
  int* p = static_cast<int*>(std::calloc(2, sizeof(int)));
  if (!p) return;
  int* q = static_cast<int*>(std::realloc(p, sizeof(int)));
  if (!q) { std::free(p); return; }
  int x = *q;
  std::free(q);
}
