// BRZ-12: a const member of a standard iterator and a comparison or
// difference of such iterators only read: `*s.begin()` reads s, as
// `*s.cbegin()` does. A write through the reference it gives needs a
// known place.
#include <string>
#include <vector>

// flow: return <- p
bool first_is(const std::string& p) {
  std::string s = p;
  return *s.begin() == 'A';
}

// flow: return <- p
bool last_is(const std::string& p) {
  std::string s = p;
  return *s.rbegin() == 'A';
}

// flow: return <- p
bool not_empty(const std::string& p) {
  std::string s = p;
  return s.end() != s.begin();
}

// flow: return <- p
long length(const std::string& p) {
  std::string s = p;
  return s.end() - s.begin();
}

// flow: not computed: assignment to something that is not a known place
char written(char c) {
  std::string s("AB");
  *s.begin() = c;
  return s[0];
}

struct P {
  int x;
  // flow: this.x <- v (always written)
  void set(int v) { x = v; }
};

// flow: not computed: call of 'P::set' changes an object that is not a known place
int set_through(int c) {
  std::vector<P> v(2);
  v.begin()->set(c);
  return v[0].x;
}

// A local iterator keeps BRZ-3.
// flow: not computed: read of a local view or iterator, whose target is not a known place
char local_iterator(const std::string& p) {
  std::string s = p;
  auto it = s.begin();
  return *it;
}
