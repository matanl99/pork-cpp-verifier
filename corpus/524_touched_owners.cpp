// STN-186: the owners a function receives are those reachable from what
// it touches of its parameters and of *this. A member that reads a field
// beside the owners does not receive them; one that uses, empties, hands out
// or passes them on (to std code, a virtual function or by value) does.
// std-trust: builtin
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

struct Figure {
  // rules: STN-7
  // expect: stone
  virtual ~Figure() = default;
  // rules: STN-7
  // expect: stone
  virtual int sides() const { return 0; }
};
// Not a polymorphic value: a reference field.
struct Borrowed : Figure {
  // rules: STN-7
  // expect: stone
  explicit Borrowed(const int& n) : n_(n) {}
  const int& n_;
  // rules: STN-7
  // expect: stone
  int sides() const override { return n_; }
};

struct Tag {
  int code = 4;
  std::unique_ptr<Figure> shape;
};

class Drawing {
 public:
  // rules: STN-186
  // expect: stone: assuming
  const std::string& title() const { return title_; }
  // rules: STN-186
  // expect: stone: assuming
  void rename(const std::string& t) { title_ = t; }
  // rules: STN-186
  // expect: stone: assuming
  int tag_code() const { return tag_.code; }
  // rules: STN-186
  // expect: stone: assuming
  std::size_t title_length() const { return title().size(); }

  // rules: STN-186
  // expect: not-stone: may own an object from 'add_borrowed'
  int first_sides() const { return figures_.empty() ? 0 : figures_[0]->sides(); }
  // rules: STN-186
  // expect: not-stone: may own an object from 'add_borrowed'
  void clear() { figures_.clear(); }
  // rules: STN-186
  // expect: not-stone: may own an object from 'add_borrowed'
  std::size_t count() const { return figures_.size(); }
  // rules: STN-186
  // expect: not-stone: may own an object from 'add_borrowed'
  const std::vector<std::unique_ptr<Figure>>& shapes() const { return figures_; }
  // rules: STN-186
  // expect: not-stone: calls non-stone 'Drawing::first_sides'
  int first_twice() const { return 2 * first_sides(); }

  std::string title_ = "untitled";
  std::vector<std::unique_ptr<Figure>> figures_;
  Tag tag_;
};

// rules: STN-186
// expect: stone: assuming
std::size_t title_of(const Drawing& d) { return d.title().size(); }
// rules: STN-186
// expect: stone: assuming
int code_of(const Drawing* d) { return d->tag_.code; }
// rules: STN-186
// expect: not-stone: may own an object from 'add_borrowed'
int sides_through_pointer(const Drawing* d) { return d->figures_.empty() ? 0 : d->figures_[0]->sides(); }
// rules: STN-186
// expect: not-stone: may own an object from 'add_borrowed'
int sides_in_loop(const Drawing& d) {
  int s = 0;
  for (const auto& p : d.figures_) s += p->sides();
  return s;
}
// rules: STN-186
// expect: not-stone: may own an object from 'add_borrowed'
int tag_sides(const Drawing& d) { return d.tag_.shape ? d.tag_.shape->sides() : 0; }
// rules: STN-186
// expect: not-stone: may own an object from 'add_borrowed'
int sides_of(const std::vector<std::unique_ptr<Figure>>& v) { return v.empty() ? 0 : v[0]->sides(); }
// rules: STN-186
// expect: not-stone: calls non-stone 'sides_of'
int pass_on(const Drawing& d) { return sides_of(d.figures_); }

// A body that is not analysed here has no owner types of its own: passing
// the owners to it receives them.
// rules: STN-24
// expect: trusted
[[clang::annotate("pork::trusted")]] int trusted_sides(const Drawing& d) {
  return d.figures_.empty() ? 0 : d.figures_[0]->sides();
}
// rules: STN-186
// expect: not-stone: may own an object from 'add_borrowed'
int via_trusted(const Drawing& d) { return trusted_sides(d); }

// Passed by value: destroyed at the end, so all of it is touched.
struct Box {
  int size = 1;
  std::unique_ptr<Figure> content;
};
// rules: STN-186
// expect: not-stone: may own an object from 'add_borrowed'
int box_size(Box b) { return b.size; }
// rules: STN-186
// expect: stone: assuming
int box_size_ref(const Box& b) { return b.size; }

// rules: STN-186
// expect: not-stone: converts std::unique_ptr<Borrowed>
void add_borrowed(Drawing& d, const int& n) { d.figures_.push_back(std::make_unique<Borrowed>(n)); }
