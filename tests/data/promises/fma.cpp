int fused(double a, double b) {
  if (!(a > 1.0 && a < 2.0 && b > 1.0 && b < 2.0)) return 0;
  double p = a * b;
  double e = a * b - p;
  int t[1] = {0};
  return t[e != 0.0];
}

double local_contract(double a, double b) {
#pragma clang fp contract(fast)
  return a * b - a;
}

double nested_reassociate(double a, double b) {
  {
#pragma clang fp reassociate(on)
    return a * b - a;
  }
}

double local_stdc(double a, double b) {
#pragma STDC FP_CONTRACT ON
  return a * b - a;
}

int integer_control(int n) { return n; }
