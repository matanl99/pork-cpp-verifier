// std-trust: builtin
#include <sstream>
#include <string>
#include <string_view>

// The stream remains local. The returned string owns its text.
// rules: STN-170, STN-230
// expect: stone: assuming
std::string snapshot(int n) {
  std::ostringstream s;
  s << n;
  return s.str();
}

// rules: STN-230
// expect: not-stone: borrows
char invalidated() {
  std::ostringstream s;
  s << 'x';
  auto text = s.view();
  s << 'y';
  return text[0];
}

// rules: STN-230
// expect: not-stone: returns a loan
std::string_view expired() {
  std::ostringstream s;
  s << 7;
  return s.view();
}

class Label {
  std::ostringstream text;
public:
  // rules: STN-170, STN-230
  // expect: not-stone: field 'text'
  void append(int n) { text << n; }

  // rules: STN-170, STN-230
  // expect: not-stone: field 'text'
  std::string copy() const { return text.str(); }
};

class Exposed {
  std::ostringstream text;
public:
  // rules: STN-170, STN-230
  // expect: not-stone
  std::stringbuf* buffer() { return text.rdbuf(); }

  // rules: STN-170, STN-230
  // expect: not-stone
  std::string_view borrow() const { return text.view(); }

  // rules: STN-170, STN-230
  // expect: not-stone
  char stale() {
    text << 'a';
    auto old = text.view();
    text << 'b';
    return old[0];
  }

  // rules: STN-170, STN-230
  // expect: not-stone
  void install(std::ios_base::event_callback callback) {
    text.register_callback(callback, 1);
  }
};

class Shared {
  mutable std::ostringstream text;
public:
  // rules: STN-170
  // expect: not-stone
  void change() const { text << 'x'; }
};
