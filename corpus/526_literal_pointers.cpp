// STN-29 (e), (f): an ordinary string literal is constant text in static
// storage. It may be the value of a const char* (a local, a return value, a
// field's initial value) and may be read by index, and so may a literal
// choice; arithmetic stays rejected, and other literal kinds do not decay.
// std-trust: builtin

// rules: STN-112
// expect: stone
int first_char(const char* p) { return p != nullptr ? *p : 0; }

// (e) The value of a local, passed on, read, assigned later.
// rules: STN-29
// expect: stone
int local_passed() {
  const char* p = "north";
  return first_char(p);
}
// rules: STN-29
// expect: stone
int local_read() {
  const char* const p = "south";
  return *p;
}
// rules: STN-29
// expect: stone
int local_auto() {
  auto p = "east";
  return *p;
}
// rules: STN-29
// expect: stone
int assigned_later() {
  const char* p = nullptr;
  p = "west";
  return *p;
}
// Static storage outlives the function.
// rules: STN-29
// expect: stone
const char* direction_name() { return "up"; }
// rules: STN-29
// expect: stone
const char* via_local() {
  const char* p = "down";
  return p;
}
// rules: STN-39
// expect: stone
bool same_address() {
  const char* p = "x";
  const char* q = "x";
  return p == q;
}

// After another value is assigned, that value's nullness applies.
// rules: STN-29, STN-112
// expect: not-stone: which may be null
int after_null() {
  const char* p = "left";
  p = nullptr;
  return *p;
}
// rules: STN-29, STN-39
// expect: not-stone: pointer arithmetic or ordering
int arithmetic() {
  const char* p = "right";
  return first_char(p + 1);
}

// (f) Read by index, or the address of an element.
// rules: STN-29, STN-75
// expect: stone
char digit(unsigned v) { return "0123456789"[v % 10u]; }
// rules: STN-29, STN-75
// expect: stone
int element_address() { return first_char(&"abc"[1]); }

// A literal choice as a value and as an argument.
// rules: STN-29, STN-170
// expect: stone
int choice_value(bool b) {
  const char* p = b ? "on" : "off";
  return *p;
}
// rules: STN-29, STN-170
// expect: stone
const char* choice_returned(bool b) { return b ? "on" : "off"; }
// rules: STN-29, STN-170
// expect: stone
int choice_argument(bool b) { return first_char(b ? "yes" : "no"); }
// Branches of the same length decay as a whole.
// rules: STN-29, STN-170
// expect: stone
int same_length_value(bool b) {
  const char* p = b ? "up" : "on";
  return *p;
}
// rules: STN-29, STN-170
// expect: stone
const char* same_length_returned(int i) { return i > 1 ? "a" : (i > 0 ? "b" : "c"); }
// rules: STN-29, STN-170
// expect: stone
int same_length_argument(bool b) { return first_char(b ? "x" : "y"); }
// The conditions run code and are checked.
int counter = 0;
// rules: STN-29, STN-20
// expect: not-stone: side effect inside expression
int same_length_counted() { return first_char(++counter > 1 ? "x" : "y"); }
// Arrays that are not literals stay rejected.
// rules: STN-29, STN-172
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int array_choice(bool b) {
  const char x[] = "ab";
  const char y[] = "cd";
  return first_char(b ? x : y);
}

// Other literal kinds do not decay, not even as an argument.
// rules: STN-112
// expect: stone
int first_wide(const wchar_t* p) { return p != nullptr ? static_cast<int>(*p) : 0; }
// rules: STN-29
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int wide_argument() { return first_wide(L"x"); }
// rules: STN-29
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int utf8_value() {
  const char8_t* p = u8"x";
  return p != nullptr ? *p : 0;
}

// A char array initialised from a literal is a C string Stone knows: it
// may decay to a `const char*` argument, as the literal itself may.
// rules: STN-172, STN-170
// expect: stone
int array_passed() {
  const char a[] = "abc";
  return first_char(a);
}

// (e) through a field's initial value.
struct Label {
  // rules: STN-172
  // expect: stone
  Label() = default;
  const char* text = "none";
  // rules: STN-172
  // expect: stone
  int initial() const { return text != nullptr ? *text : 0; }
};
// rules: STN-172
// expect: stone
int label_initial() {
  const Label l;
  return l.initial();
}
