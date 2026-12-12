// A local std::string_view reaches the string it views as that string is when
// the view is read: a write of an element while the view lives (Stone allows
// it, no reallocation) changes what the view reads. Reading the view as its
// value from when it was bound missed that write.
#include <string>
#include <string_view>

// flow: not computed: read of a local view or iterator, whose target is not a known place
char edit_seen(std::string o) {
  std::string_view v = o;
  o[0] = 'X';
  return v[0];
}

// flow: not computed: read of a local view or iterator, whose target is not a known place
bool edit_compared(std::string o) {
  std::string_view v = o;
  o[0] = 'X';
  return v == "Xbc";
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
