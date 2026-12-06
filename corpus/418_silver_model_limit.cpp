// pork-args: --silver
// std-trust: builtin
//
// SLV-105: en vektor eller sträng med ett konstant antal element större än
// modellens plats (16 + 8) avböjs utan bevisaren, med raden och gränsen som
// räcker. Under gränsen: som förut.
#include <string>
#include <vector>

// rules: SLV-105
// expect: stone: not silver: std::vector of 256 elements at 418_silver_model_limit.cpp:13 is larger than the model (24; raise --vector-bound to 256)
int count_ctor_over() {
  std::vector<int> v(256);
  return static_cast<int>(v.size());
}

// rules: SLV-105
// expect: stone: not silver: std::vector of 100 elements at
int count_value_ctor_over() {
  std::vector<int> v(100, 1);
  return v[0];
}

// rules: SLV-105
// expect: stone: not silver: std::string of 300 elements at
int string_fill_over() {
  std::string s(300, 'x');
  return static_cast<int>(s.size());
}

// rules: SLV-105
// expect: stone: not silver: std::vector of 30 elements at
int resize_over() {
  std::vector<int> v;
  v.resize(30);
  return static_cast<int>(v.size());
}

// rules: SLV-105
// expect: stone: not silver: std::vector of 25 elements at
int assign_over() {
  // expect-warning: the initialisation of 'v' has no effect
  std::vector<int> v;
  v.assign(25, 7);
  return v[0];
}

// rules: SLV-105
// expect: stone: not silver: std::vector of 25 elements at
int list_over() {
  std::vector<int> v{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25};
  return v[0];
}

// Under gränsen: oförändrat.
// rules: SLV-105
// expect: silver: assuming
int count_ctor_under() {
  std::vector<int> v(10);
  return static_cast<int>(v.size());
}

// rules: SLV-105
// expect: silver: assuming
int count_value_ctor_under() {
  std::vector<int> v(10, 1);
  return v[0];
}

// rules: SLV-105
// expect: silver: assuming
int string_fill_under() {
  std::string s(12, 'x');
  return static_cast<int>(s.size());
}

// rules: SLV-105
// expect: silver: assuming
int resize_under() {
  std::vector<int> v;
  v.resize(5);
  return static_cast<int>(v.size());
}

// rules: SLV-105
// expect: silver: assuming
int assign_under() {
  // expect-warning: the initialisation of 'v' has no effect
  std::vector<int> v;
  v.assign(5, 7);
  return v[0];
}

// rules: SLV-105
// expect: silver: assuming
int list_under() {
  std::vector<int> v{1, 2, 3};
  return v[0];
}

// reserve ändrar inget i modellen och prövas inte.
// rules: SLV-105
// expect: silver: assuming
int reserve_large() {
  std::vector<int> v;
  v.reserve(1000);
  return static_cast<int>(v.size());
}
