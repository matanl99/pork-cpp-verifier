float scale(float x, int n) {
  float s = 0.0f;
  for (int i = 0; i < (n & 3); ++i) s += x;
  return 1.0f / (s - 6.0f);
}
struct Vec { float x; float y; };
float ratio(Vec v) {
  if (v.x > 1.0f && v.y > 1.0f) return v.x / (v.x - v.y);
  return 0.0f;
}
int to_int(float f) {
  if (f < 0.0f || f > 100.0f) return 0;
  int k = int(f);
  return 10 / (k - 7);
}
double widen(float f, int n) {
  double d = f;
  if (n == 3) return d / (d - 2.0);
  return 0.0;
}
float from_int(int n) {
  if (n < 0 || n > 50) return 0.0f;
  float f = float(n) * 0.5f;
  return 1.0f / (f - 4.0f);
}
float big(float x, int n) {
  if (n != 2) return 0.0f;
  return x * 3.0e38f;
}
float safe_float(float x, int n) {
  if (n == 1 && x >= 0.0f && x <= 10.0f) return x + 1.0f;
  return 0.0f;
}
