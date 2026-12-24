#include <cstdlib>
void scalar() {
  int* p = static_cast<int*>(std::malloc(sizeof(int)));
  if (!p) return;
  *p = 3;
  int* q = p;
  int x = *q;
  std::free(p);
}
void free_null() { std::free(nullptr); }
void mixed() {
  int* p = static_cast<int*>(std::malloc(sizeof(int)));
  if (!p) return;
  delete p;
}
void twice() {
  int* p = static_cast<int*>(std::malloc(sizeof(int)));
  if (!p) return;
  std::free(p);
  std::free(p);
}
void late() {
  int* p = static_cast<int*>(std::malloc(sizeof(int)));
  if (!p) return;
  *p = 1;
  int* q = p;
  std::free(p);
  int x = *q;
}
void uninitialized() {
  int* p = static_cast<int*>(std::malloc(sizeof(int)));
  if (!p) return;
  int x = *p;
  std::free(p);
}
void unchecked() {
  int* p = static_cast<int*>(std::malloc(sizeof(int)));
  *p = 3;
  std::free(p);
}
void wrong_family() {
  int* p = new int(1);
  std::free(p);
}
