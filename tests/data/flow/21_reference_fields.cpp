// STN-158: flödet följer inte referensfält i rena dataaggregat. En läsning
// genom fältet är en läsning av något annat än objektet, så funktionen
// räknas inte (i stället för en falsk "no effect").
#include <string>

struct RefHolder {
  const std::string& s;
};
struct Outer {
  RefHolder h;
};

// flow: not computed: object with a reference field
int read_after_clear(std::string a) {
  RefHolder h{a};
  a.clear();
  return static_cast<int>(h.s.size());
}

// flow: not computed: object with a reference field
int nested(const std::string& a) {
  Outer o{RefHolder{a}};
  return static_cast<int>(o.h.s.size());
}

int size_of(RefHolder h);

// flow: not computed: call of 'size_of' can write through an iterator, pointer or view argument
int through_temporary(const std::string& a) { return size_of(RefHolder{a}); }

// flow: not computed: parameter 'h' can write elsewhere (pointer, iterator or view)
int size_of(RefHolder h) { return static_cast<int>(h.s.size()); }
