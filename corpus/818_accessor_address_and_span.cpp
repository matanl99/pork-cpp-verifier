// The address of an element an accessor gives (&v[0], &v.front()) and a
// std::span of a std::array in an expression: access, not a call that
// changes the container (STN-21). What changes the container in the same
// expression, or while the pointer lives, stays rejected.

#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

struct Person {
  std::string name;
  int age = 0;
};

// rules: STN-21
// expect: stone: assuming type std::allocator, type std::basic_string; requires non-null 'x'
void birthday(Person* x) { x->age = x->age < 200 ? x->age + 1 : x->age; }

// rules: STN-21
// expect: stone: assuming type std::span
void fill_span(std::span<int> out) {
  for (std::size_t i = 0; i < out.size(); ++i) out[i] = static_cast<int>(i % 1000);
}

// rules: STN-21
// expect: stone: assuming std::vector::empty, std::vector::operator[], type std::allocator, type std::basic_string, type std::vector
int address_in_call(std::vector<Person>& p) {
  if (p.empty()) return 0;
  birthday(&p[0]);
  return p[0].age;
}

// rules: STN-21
// expect: stone: assuming std::vector::empty, std::vector::front, std::vector::operator[], type std::allocator, type std::basic_string, type std::vector
int front_in_call(std::vector<Person>& p) {
  if (p.empty()) return 0;
  birthday(&p.front());
  return p[0].age;
}

// rules: STN-21
// expect: stone: assuming std::allocator::allocator, std::vector::operator[], std::vector::vector, type std::allocator, type std::basic_string, type std::vector
int address_into_local() {
  std::vector<Person> p(2);
  Person* x = &p[0];
  birthday(x);
  return p[0].age;
}

// rules: STN-21, STN-62
// expect: not-stone: loans: changes 'p' while 'x' borrows 'p[*]' and is used later
int pointer_then_grow(std::vector<Person>& p) {
  if (p.empty()) return 0;
  Person* x = &p[0];
  p.push_back(Person{"Cy", 30});
  birthday(x);
  return p[0].age;
}

// rules: STN-21
// expect: not-stone: side effect inside expression
int address_twice(std::vector<Person>& p) {
  if (p.size() < 2) return 0;
  return p[1].age + (birthday(&p[0]), 1);
}

// rules: STN-21
// expect: stone: assuming std::array::operator[], type std::array, type std::span
int span_of_array_in_expression() {
  std::array<int, 6> a{};
  fill_span(std::span<int>(a).subspan(2));
  return a[5];
}

// rules: STN-21
// expect: stone: assuming type std::span
int span_of_builtin_array() {
  int a[6]{};
  std::span<int> part = std::span<int>(a).first(3);
  fill_span(part);
  return a[0];
}

// rules: STN-21
// expect: stone: assuming std::array::operator[], type std::array
void clear_first(std::array<int, 6>& a) { a[0] = 0; }

// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'clear_first' modifies its arguments (two calls with side effects in one expression
int span_and_change(std::array<int, 6>& a) {
  fill_span(std::span<int>(a).first((clear_first(a), 3)));
  return a[0];
}
