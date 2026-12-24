void zero() {
  for (int i = 0; i < 0; ++i) {
    int* p = new int(i);
    delete p;
  }
}
void paths(int n, bool skip, bool stop) {
  for (int i = 0; i < n; ++i) {
    int* p = new int(i);
    int* q = p;
    int x = *q;
    delete p;
    if (skip) continue;
    if (stop) break;
    if (x) return;
  }
}
void broken(bool run) {
  while (run) {
    int* p = new int(1);
    break;
  }
}
void retained(int n) {
  int* saved = nullptr;
  for (int i = 0; i < n; ++i) {
    int* p = new int(i);
    if (saved) { int x = *saved; }
    saved = p;
    delete p;
  }
}
