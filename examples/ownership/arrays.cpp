void zero() {
  int* p = new int[0]{};
  delete[] p;
}
void dynamic(unsigned n) {
  int* p = new int[n]{};
  delete[] p;
}
void mismatch(unsigned n) {
  int* p = new int[n]{};
  delete p;
}
void interior() {
  int* p = new int[2]{};
  delete[] (p + 1);
}
void free_scalar(int* p) noexcept { delete p; }
void wrong_transfer() {
  int* p = new int[1]{};
  free_scalar(p);
}
int* escape_array() { return new int[2]{}; }
