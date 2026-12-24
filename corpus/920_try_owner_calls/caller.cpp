#include <memory>

void forward_change(std::unique_ptr<int>&);
void make_then_replace(std::unique_ptr<int>&);

// rules: STN-175
// expect: not-stone: loans: dereferences 'a', which may be empty (line 11)
int imported_change() {
  auto a = std::make_unique<int>(1);
  try { forward_change(a); } catch (...) {}
  return *a;
}

// rules: STN-175
// expect: stone: assuming dispatch std::exception::~exception, std::make_unique, std::unique_ptr::operator*, type std::default_delete, type std::unique_ptr
int imported_strong() {
  auto a = std::make_unique<int>(1);
  try { make_then_replace(a); } catch (...) {}
  return *a;
}
