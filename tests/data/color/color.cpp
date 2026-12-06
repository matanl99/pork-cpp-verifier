// Ett fall per sorts dom på stdout och en varning från pork på stderr (BRZ-7).
int global = 0;

int ok(int a) { return a; }

int bad() { return global; }

int warn(int a) {
  int i = 0;
  i = a;  // skrivs aldrig läst: varning
  return a;
}
