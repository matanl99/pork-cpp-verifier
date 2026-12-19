// A local std::string_view reaches the string it views as that string is when
// the view is read: a write of an element while the view lives (Stone allows
// it, no reallocation) changes what the view reads. Reading the view as its
// value from when it was bound missed that write. BRZ-11: a view whose
// targets are known reads them when it is read.
#include <string>
#include <string_view>
#include <utility>

// flow: return <- o, o[*]
char edit_seen(std::string o) {
  std::string_view v = o;
  o[0] = 'X';
  return v[0];
}

// flow: return <- o, o[*]
bool edit_compared(std::string o) {
  std::string_view v = o;
  o[0] = 'X';
  return v == "Xbc";
}

// A copy of the view and substr() view the same string.
// flow: return <- a, p[*]
char edit_through_copy(const std::string& p, int a) {
  std::string o(3, static_cast<char>(a));
  std::string_view v = o;
  std::string_view u = v.substr(1);
  o[1] = p[0];
  return u[0];
}

// A view of a literal depends on what moved it.
// flow: return <- n
int literal_moved(unsigned n) {
  std::string_view v("abc");
  v.remove_prefix(n);
  return static_cast<int>(v.size());
}

// An assigned view reads what it was last given.
// flow: return <- c, p, q
char chosen(bool c, const std::string& p, const std::string& q) {
  std::string_view v = p;
  if (c) v = q;
  return v[0];
}

// The same through a field of a local struct.
struct D {
  std::string_view v;
  int n;
};
// flow: not computed: read of a local view or iterator, whose target is not a known place
char via_struct(std::string o) {
  D d{o, 1};
  o[0] = 'X';
  return d.v[0];
}

// swap() gives the view another string's characters.
// flow: not computed: call of 'std::basic_string_view<char>::swap' changes an object that is not a known place
char swapped(const std::string& p, const std::string& q) {
  std::string_view v = p;
  std::string_view w = q;
  v.swap(w);
  return v[0];
}

// A range for reads through the compiler's iterators.
// flow: not computed: read of a local view or iterator, whose target is not a known place
int ranged(const std::string& p) {
  std::string_view v = p;
  int s = 0;
  for (char c : v) s += c;
  return s;
}
