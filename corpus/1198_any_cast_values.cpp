// std-trust: builtin
// STN-4, [any.nonmembers]: any_cast<T>(a) of a non-const std::any with T a
// value copies the held value and changes nothing in a, so it may stand
// inside an expression; any_cast<T&>(a) gives access into a, which the loan
// model follows.
#include <any>
#include <string>
#include <utility>

// rules: STN-4
// expect: stone: assuming
int twice_held(int x) {
  std::any box = x;
  return std::any_cast<int>(box) + std::any_cast<int>(box);
}

// rules: STN-4
// expect: stone: assuming
int compare_held(int x) {
  std::any box = x;
  std::any copy = box;
  return std::any_cast<int>(box) == std::any_cast<int>(copy) ? 1 : 0;
}

// rules: STN-4
// expect: stone: assuming
int write_held(int x) {
  std::any box = x;
  std::any_cast<int&>(box) = x + 1;
  return std::any_cast<int>(box);
}

// rules: STN-4
// expect: stone: assuming
std::string moved_out(const std::string& s) {
  std::any box = s;
  return std::any_cast<std::string>(std::move(box));
}

// A reference into the box ends when the box changes.
// rules: STN-4
// expect: kept_reference: not-stone: loans: changes 'box' while 'r' borrows 'box[*]' and is used later
int kept_reference(int x) {
  std::any box = x;
  int& r = std::any_cast<int&>(box);
  box.reset();
  return r;
}

// Writing through the reference inside an expression is still a write.
// rules: STN-4
// expect: bumped_inside: not-stone: side effect inside expression: ++
int bumped_inside(int x) {
  std::any box = x;
  return std::any_cast<int>(box) + std::any_cast<int&>(box)++;
}

// rules: STN-4
// expect: assigned_inside: not-stone: side effect inside expression: call to 'std::any::operator=<int>' modifies its arguments
int assigned_inside(int x) {
  std::any box = x;
  return std::any_cast<int>(box) + (box = x + 1, 0);
}
