// What a Stone verdict says about a class (STN-178): a Stone member function
// has no error itself, but it may break an invariant that a member function
// that is not Stone relies on. The error is then in that function. The
// verdicts below are what pork says; the comments say what they mean.

#include <cstddef>
#include <vector>

// set breaks i_ < v_.size(), which get relies on.
class Inv {
 public:
  // rules: STN-178
  // expect: stone: assuming type std::allocator, type std::vector
  void set(std::size_t i) { i_ = i; }
  // The error after set(9) is here, in a function that is not Stone.
  // rules: STN-178
  // expect: not-stone: pointer arithmetic or ordering: +
  int get() const { return *(v_.data() + i_); }

 private:
  std::vector<int> v_ = std::vector<int>(4);
  std::size_t i_ = 0;
};

// A size next to a pointer to an array (set_len): data_ is an observing
// pointer field (STN-172), so the class is a value type; grow breaks
// n_ <= the length of the array, which at relies on.
class Buf {
 public:
  // rules: STN-178
  // expect: stone
  std::size_t size() const { return n_; }
  // rules: STN-178
  // expect: stone
  void grow() { ++n_; }
  // rules: STN-178
  // expect: not-stone: pointer arithmetic or ordering: +
  int at(std::size_t i) const { return *(data_ + i); }

 private:
  const int* data_ = nullptr;
  std::size_t n_ = 0;
};

// A pointer into the object's own storage, which Stone code cannot store
// (STN-172) but a function that is not Stone can: add may move the buffer.
class Cursor {
 public:
  // rules: STN-178
  // expect: not-stone: initializer of 'cur_' uses *this
  Cursor() : buf_(1, 7), cur_(buf_.data()) {}
  // rules: STN-178
  // expect: stone: assuming std::vector::push_back, type std::allocator, type std::vector
  void add(int x) { buf_.push_back(x); }
  // rules: STN-178
  // expect: not-stone: loans: dereferences a pointer, which may be null
  int read() const { return *cur_; }

 private:
  std::vector<int> buf_;
  int* cur_;
};
