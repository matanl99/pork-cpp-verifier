// std-trust: builtin
#include <algorithm>
#include <initializer_list>

struct Sensor {
  virtual ~Sensor() = default;
  virtual int volts() const = 0;
};

// rules: STN-40, STN-147, STN-54
// expect: stone: assuming dispatch Sensor::volts
int sample(const Sensor& input) {
  return [&input] { return input.volts(); }();
}

// rules: STN-147, STN-75
// expect: stone
int last(const int (&code)[6]) {
  return [&] { return code[5]; }();
}

// rules: STN-147, STN-75
// expect: stone
void mark(int (&code)[6]) {
  [&code] { code[2] = 9; }();
}

// rules: STN-147, STN-71
// expect: stone: assuming std::initializer_list::begin
int first(std::initializer_list<int> data) {
  return [&] { return data.size() > 0 ? *data.begin() : 0; }();
}

// rules: STN-40, STN-54
// expect: not-stone: lambda captures
int keep(const Sensor& input) {
  auto f = [&] { return input.volts(); };
  return f();
}

// rules: STN-40, STN-75
// expect: not-stone: lambda captures
int keep_array(const int (&code)[6]) {
  auto f = [&code] { return code[5]; };
  return f();
}

// rules: STN-40, STN-71
// expect: not-stone: lambda captures
int copy_list(std::initializer_list<int> data) {
  return [data] { return static_cast<int>(data.size()); }();
}

// rules: STN-40, STN-71
// expect: not-stone: lambda captures
int local_list() {
  const auto data = {7, 8};
  return [&] { return static_cast<int>(data.size()); }();
}

// rules: STN-40, STN-147
// expect: not-stone: mutable lambda
int mutable_call(const int (&code)[6]) {
  return [&]() mutable { return code[5]; }();
}

// rules: STN-147, STN-71, STN-89
// expect: not-stone: dereferences a pointer
int unguarded(std::initializer_list<int> data) {
  return [&] { return *data.begin(); }();
}

// rules: STN-147, STN-71
// expect: stone: assuming
int length(std::initializer_list<int> data) {
  return [&] { return static_cast<int>(data.size()); }();
}

// rules: STN-40, STN-75
// expect: not-stone: lambda captures
void passed(const int (&code)[6], int (&out)[3]) {
  std::generate(out, out + 3, [&code] { return code[1]; });
}

// rules: STN-147, STN-75
// expect: not-stone: lambda returns
const int* escape(const int (&code)[6]) {
  return [&code] { return &code[0]; }();
}

// rules: STN-147, STN-62
// expect: not-stone: loans
int conflict(int (&cells)[6]) {
  return [&cells](const int& before) {
    cells[3] = 8;
    return before;
  }(cells[3]);
}
