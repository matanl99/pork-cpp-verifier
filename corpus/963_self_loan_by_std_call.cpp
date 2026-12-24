// STN-92: a loan of an object's own storage is not stored in the same
// object, also when a std call stores it (push_back, emplace_back, insert,
// assign). A copy of the object would hold views of the original's storage.
// An iterator into the object as a position, or as a range of its own
// elements, stores no new loan of it, and neither do views that another
// object holds.
// std-trust: builtin
#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <vector>

struct Entry {
  std::string_view text;
};

class Index {
 public:
  // rules: STN-92
  // expect: not-stone: stores a loan of '*this.buffer_[*]' in '*this.entries_', which may be the same object
  void add_entry(std::size_t n) {
    const std::string_view all = buffer_;
    Entry e;
    e.text = all.substr(0, n);
    entries_.push_back(e);
  }

  // rules: STN-92
  // expect: not-stone: stores a loan of '*this.buffer_[*]' in '*this.views_', which may be the same object
  void add_view(std::size_t n) {
    const std::string_view all = buffer_;
    views_.emplace_back(all.substr(0, n));
  }

  // rules: STN-92
  // expect: not-stone: stores a loan of '*this.buffer_[*]' in '*this.views_', which may be the same object
  void add_first(std::size_t n) {
    const std::string_view all = buffer_;
    views_.insert(views_.begin(), all.substr(0, n));
  }

  // rules: STN-92
  // expect: not-stone: stores a loan of '*this.buffer_[*]' in '*this.views_', which may be the same object
  void fill() { views_.assign(3, std::string_view(buffer_)); }

  // rules: STN-92
  // expect: not-stone: stores a loan of '*this.buffer_[*]' in '*this.by_key_', which may be the same object
  void add_key(int k) { by_key_.insert({k, std::string_view(buffer_)}); }

  // insert_or_assign inserts its arguments as insert does.
  // rules: STN-92
  // expect: not-stone: stores a loan of '*this.buffer_[*]' in '*this.by_key_', which may be the same object
  void set_key(int k) { by_key_.insert_or_assign(k, std::string_view(buffer_)); }

  // rules: STN-92
  // expect: not-stone: may store a loan of 'local[*]', which does not outlive the function
  void set_key_local(int k) {
    std::string local = "gone at the end of the function";
    by_key_.insert_or_assign(k, local);
  }

  // What another object holds is not this object's storage. A caller
  // that gives an object holding views of *this is stopped at the call.
  // rules: STN-92
  // expect: stone: assuming
  void take_over(const Index& other) { views_.insert(views_.end(), other.views_.begin(), other.views_.end()); }

  // The views come from outside the object.
  // rules: STN-92
  // expect: stone: assuming
  void add_outside(std::string_view v) { views_.push_back(v); }

  // rules: STN-92
  // expect: stone: assuming
  void add_outside_first(std::string_view v) { views_.insert(views_.begin(), v); }

  // rules: STN-92
  // expect: stone: assuming
  void add_literal() { views_.push_back("fixed"); }

  // Elements of the object, copied within it: they hold what they held.
  // rules: STN-92
  // expect: stone: assuming
  void twice() { names_.insert(names_.end(), more_.begin(), more_.end()); }

 private:
  std::string buffer_;
  std::vector<Entry> entries_;
  std::vector<std::string_view> views_;
  std::map<int, std::string_view> by_key_;
  std::vector<std::string> names_;
  std::vector<std::string> more_;
};

struct Text {
  std::string buffer;
  std::vector<std::string_view> views;
};

// rules: STN-92
// expect: not-stone: stores a loan of 't.buffer[*]' in 't.views', which may be the same object
void add_whole(Text& t) { t.views.push_back(t.buffer); }
