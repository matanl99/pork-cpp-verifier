void pair_ok() {
  int* p = new int(42);
  delete p;
}
void missing() {
  int* p = new int(42);
}
void twice() {
  int* p = new int(42);
  delete p;
  delete p;
}
void overwrite() {
  int* p = new int(42);
  p = nullptr;
}
void parameter(int* p) { delete p; }
void array_form() {
  int* p = new int[2]{};
  delete[] p;
}
void wrong_delete() {
  int* p = new int(42);
  delete[] p;
}
