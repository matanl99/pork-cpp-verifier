// pork-args: --silver --silver-eva=false --silver-hunt=0 --silver-fuzz-reach=false
// std-trust: builtin
#include <iostream>
#include <cassert>

// rules: STN-170, SLV-138
// expect: silver: assuming output std::cout
void separators(bool verbose) {
  char tag[]{0, ':', 0};
  std::cout << tag << 7;
  if (verbose) tag[0] = '+';
  std::cout << tag << 9;
  assert(tag[2] == 0);
}

// A trailing implicit zero is just as stable.
// rules: STN-170, SLV-138
// expect: silver: assuming output std::cerr
void padded() {
  char label[4]{'x', 'y'};
  label[2] = 'z';
  std::cerr << label;
  assert(label[3] == 0);
}

// rules: STN-170, SLV-138
// expect: silver: assuming output std::ostream&
void prefix(std::ostream& out) {
  char part[] = {'!', '\0'};
  out << part, *part = '?';
  out << part;
  assert(part[0] == '?');
}

// rules: STN-170, SLV-138
// expect: silver: assuming output std::cout
void items() {
  int ids[]{7, 9};
  for (char divider[]{0, '#', 0}; int n : ids)
    std::cout << divider << n, divider[0] = '|';
}

// rules: STN-170, SLV-138
// expect: silver: assuming output std::cout
void local_in_lambda() {
  auto print = [] {
    char text[]{'x', 0};
    std::cout << text;
  };
  print();
}

// rules: STN-170
// expect: not-stone: inserts a value of type const char *
void missing() {
  const char label[] = {'a', 'b'};
  std::cout << label;
}

// rules: STN-170
// expect: not-stone: inserts a value of type const char *
void clobber(bool changed) {
  char text[]{'x', 0};
  if (changed) text[1] = '!';
  std::cout << text;
}

// rules: STN-170
// expect: not-stone: inserts a value of type const char *
void uncertain(unsigned k) {
  char text[]{'x', 0};
  text[k] = '!';
  std::cout << text;
}

// rules: STN-170
// expect: not-stone: inserts a value of type const char *
void escape() {
  char text[]{'x', 0};
  char* first = &text[0];
  std::cout << text << *first;
}

// The result of a store is an lvalue of the element.
// rules: STN-170
// expect: not-stone: inserts a value of type const char *
void exposed_store() {
  char text[]{'x', 0};
  std::cout << text;
  char& alias = (text[0] = 'z');
  std::cout << alias;
}

void use(const char*);

// rules: STN-170
// expect: not-stone: inserts a value of type const char *
void passed() {
  char text[]{'x', 0};
  std::cout << text;
  use(text);
}

// rules: STN-170
// expect: not-stone: inserts a value of type const char *
void sole_byte() {
  char text[]{0};
  *text = 'x';
  std::cout << text;
}
