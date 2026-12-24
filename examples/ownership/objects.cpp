#include <stdexcept>
struct Data {
  int value;
  explicit Data(int x) : value(x) {}
  ~Data() noexcept {}
};
int object_read(int x) {
  Data* p = new Data(x);
  int result = p->value;
  delete p;
  return result;
}
int object_expired(int x) {
  Data* p = new Data(x);
  const int& r = p->value;
  delete p;
  return r;
}
struct Bad {
  int value;
  Bad() : value(0) {}
  ~Bad() noexcept(false) {}
};
void unsafe_destructor() {
  Bad* p = new Bad();
  delete p;
}
struct Checked {
  int value;
  explicit Checked(int x) : value(x) {
    if (x < 0) throw std::runtime_error("negative");
  }
  ~Checked() noexcept {}
};
void constructor_failure(int x) {
  Checked* p = new Checked(x);
  delete p;
}
int global_value = 0;
struct WritesGlobal {
  int value;
  WritesGlobal() : value(0) {}
  ~WritesGlobal() noexcept { global_value = value; }
};
void rejected_effect() {
  WritesGlobal* p = new WritesGlobal();
  delete p;
}
struct T { int a; T(int v) : a(v) {} };
int a7() { T* p = new T(1); int x = p->a; delete p; return x; }
struct V { int a; V(int v) : a(v) {} ~V() = default; };
int a7c() { V* p = new V(1); int x = p->a; delete p; return x; }
struct S { int a; int b; };
int aggregate() { S* p = new S{1, 2}; int x = p->a; delete p; return x; }
struct MayThrow { int a; ~MayThrow() noexcept(false) = default; };
void default_throw() { MayThrow* p = new MayThrow{1}; delete p; }
struct NestedBad { Bad b; ~NestedBad() = default; };
void nested_throw() { NestedBad* p = new NestedBad(); delete p; }
