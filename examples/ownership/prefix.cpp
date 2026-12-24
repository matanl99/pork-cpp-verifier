#include <stdexcept>
struct Element {
  int value;
  Element() : value(0) {}
  ~Element() noexcept {}
};
void none() {
  Element* p = new Element[0];
  delete[] p;
}
void complete(unsigned n) {
  Element* p = new Element[n];
  delete[] p;
}
struct Fallible {
  int value;
  Fallible() : value(1) { throw std::runtime_error("construction"); }
  ~Fallible() noexcept {}
};
void failure(unsigned n) {
  Fallible* p = new Fallible[n];
  delete[] p;
}
struct BadDtor {
  BadDtor() {}
  ~BadDtor() noexcept(false) {}
};
void throwing_destructor() {
  BadDtor* p = new BadDtor[2];
  delete[] p;
}
struct Borrower {
  int value;
  int* ptr;
  Borrower() : value(0), ptr(&value) {}
  ~Borrower() noexcept { value = *ptr; }
};
void borrowed_field() {
  Borrower* p = new Borrower[2];
  delete[] p;
}
int observed;
struct Effect {
  Effect() {}
  ~Effect() noexcept { observed = 1; }
};
void global_effect() {
  Effect* p = new Effect[2];
  delete[] p;
}
struct Indexed {
  int index;
  Indexed(int i) : index(i) {
    if (i == 2) throw std::runtime_error("middle");
  }
  ~Indexed() noexcept {}
};
void middle() {
  Indexed* p = new Indexed[4]{0, 1, 2, 3};
  delete[] p;
}
