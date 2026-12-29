// An exception can expose an intermediate state of a reference argument.
// std-trust: builtin
#include <memory>
#include <new>
#include <optional>
#include <utility>
#include <vector>

// rules: STN-175
// expect: stone: assuming std::make_unique, std::unique_ptr::reset, type std::default_delete, type std::unique_ptr
void clear_then_make(std::unique_ptr<int>& a) {
  a.reset();
  a = std::make_unique<int>(2);
}

// rules: STN-175
// expect: not-stone: loans: dereferences 'a', which may be empty (line 21)
int wrapper_std() {
  auto a = std::make_unique<int>(1);
  try { clear_then_make(a); } catch (const std::bad_alloc&) {}
  return *a;
}

// rules: STN-175
// expect: not-stone: loans: dereferences 'a', which may be empty (line 32)
int inline_std() {
  auto a = std::make_unique<int>(1);
  try {
    a.reset();
    a = std::make_unique<int>(2);
  } catch (const std::bad_alloc&) {}
  return *a;
}

// rules: STN-175
// expect: stone: assuming std::make_unique, type std::default_delete, type std::unique_ptr
void make_then_replace(std::unique_ptr<int>& a) {
  auto n = std::make_unique<int>(2);
  a = std::move(n);
}

// rules: STN-175
// expect: stone: assuming dispatch std::exception::~exception, std::make_unique, std::unique_ptr::operator*, type std::default_delete, type std::unique_ptr
int strong() {
  auto a = std::make_unique<int>(1);
  try { make_then_replace(a); } catch (const std::bad_alloc&) {}
  return *a;
}

// rules: STN-175
// expect: stone: assuming std::make_unique, std::unique_ptr::reset, type std::default_delete, type std::unique_ptr
void forward_change(std::unique_ptr<int>& a) { clear_then_make(a); }

// rules: STN-175
// expect: not-stone: loans: dereferences 'a', which may be empty (line 58)
int nested() {
  auto a = std::make_unique<int>(1);
  try { forward_change(a); } catch (...) { return *a; }
  return *a;
}

// rules: STN-175
// expect: stone: assuming std::make_unique, std::unique_ptr::operator*, std::unique_ptr::reset, type std::default_delete, type std::unique_ptr
int normal() {
  auto a = std::make_unique<int>(1);
  clear_then_make(a);
  return *a;
}

// rules: STN-175
// expect: stone: assuming std::make_unique, std::optional::optional, std::optional::reset, std::unique_ptr::operator*, type std::default_delete, type std::optional, type std::unique_ptr
void refill(std::optional<int>& a) {
  // A caller can see the empty optional if allocation fails.
  a.reset();
  auto n = std::make_unique<int>(2);
  a = *n;
}

// rules: STN-175
// expect: not-stone: loans: dereferences 'a', which may be empty (line 84)
int optional_after_catch() {
  std::optional<int> a(1);
  try { refill(a); } catch (...) {}
  return *a;
}

// rules: STN-175
// expect: stone: assuming std::vector::clear, std::vector::push_back, type std::allocator, type std::vector
void refill_vector(std::vector<int>& a) {
  a.clear();
  a.push_back(2);
}

// rules: STN-175
// expect: not-stone: loans: dereferences a pointer, which may be null (line 99)
int vector_after_catch(std::vector<int>& a) {
  if (a.empty()) return 0;
  try { refill_vector(a); } catch (...) {}
  return *a.data();
}

// rules: STN-175
// expect: stone: assuming dispatch std::exception::~exception, std::make_unique, std::optional::has_value, std::optional::operator*, std::optional::optional, std::optional::reset, std::unique_ptr::operator*, type std::default_delete, type std::optional, type std::unique_ptr
int optional_checked() {
  std::optional<int> a(1);
  try { refill(a); } catch (...) {}
  if (!a.has_value()) return 0;
  return *a;
}

// rules: STN-175
// expect: stone: assuming std::make_unique, std::optional::operator*, std::optional::optional, std::optional::reset, std::unique_ptr::operator*, type std::default_delete, type std::optional, type std::unique_ptr
int optional_normal() {
  std::optional<int> a(1);
  refill(a);
  return *a;
}

// rules: STN-175
// expect: stone: assuming dispatch std::exception::~exception, std::make_unique, std::unique_ptr::operator bool, std::unique_ptr::operator*, std::unique_ptr::reset, type std::default_delete, type std::unique_ptr
int checked_pointer() {
  auto a = std::make_unique<int>(1);
  try { clear_then_make(a); } catch (...) {}
  if (!a) return 0;
  return *a;
}

// rules: STN-175
// expect: not-stone: loans: dereferences 'a', which may be empty (line 137)
int optional_inline() {
  std::optional<int> a(1);
  try {
    a.reset();
    auto n = std::make_unique<int>(2);
    a = *n;
  } catch (...) {}
  return *a;
}

// rules: STN-175
// expect: stone: assuming std::optional::operator*, type std::optional; requires non-empty 'a'
int read_value(const std::optional<int>& a) { return *a; }

// rules: STN-175
// expect: not-stone: loans: passes 'a', which may be empty, to 'read_value', which assumes it is not (line 149)
int optional_indirect() {
  std::optional<int> a(1);
  try { refill(a); } catch (...) {}
  return read_value(a);
}
