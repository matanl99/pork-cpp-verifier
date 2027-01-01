// pork-args: --silver
// STN-106: an array owner whose length is an integer literal, allocated
// with the same literal (`new int[4]{}` and `n_(4)`), keeps the array
// invariant as one sized by a parameter does. A different literal breaks
// it.
#include <cstddef>
#include <pork/annotations.hpp>

class Fixed {
 public:
  // rules: STN-106
  // expect: silver: assuming operator delete[], operator new[]
  Fixed() : data_(new int[4]{}), n_(4) {}
  // rules: STN-106
  // expect: silver: assuming operator delete[]
  ~Fixed() { delete[] data_; }
  Fixed(const Fixed&) = delete;
  Fixed& operator=(const Fixed&) = delete;
  // rules: STN-106
  // expect: silver: assuming owning array size <= 16; requires non-empty 'this->data_'
  int& at(std::size_t i) {
    PORK_PRE(i < n_);
    return data_[i];
  }

 private:
  int* data_;
  std::size_t n_;
};

// rules: STN-106, SLV-75
// expect: silver: assuming operator delete[], operator new[]
int last_cell() {
  PORK_POST(int r, r == 7);
  Fixed f;
  f.at(3) = 7;
  return f.at(3);
}

// The fifth cell of four: the accessor's precondition fails.
// rules: SLV-75
// expect: stone: not silver (error)
int past_the_end() {
  Fixed f;
  return f.at(4);
}

// The length stored is not the one allocated.
class Wrong {
 public:
  // rules: STN-106
  // expect: not-stone: member of non-object type Wrong (field 'data_' of Wrong has type int *
  Wrong() : data_(new int[4]{}), n_(3) {}
  // rules: STN-106
  // expect: not-stone: member of non-object type Wrong
  ~Wrong() { delete[] data_; }
  Wrong(const Wrong&) = delete;
  Wrong& operator=(const Wrong&) = delete;

 private:
  int* data_;
  std::size_t n_;
};
