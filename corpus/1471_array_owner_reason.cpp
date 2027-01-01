// STN-106: a pointer field that its class allocates with new[] and that is
// no array owner gets a reason that names the array-owner form and why
// this class is not in it, not the scalar owner's check.
#include <cstddef>

class Bare {
 public:
  // rules: STN-106
  // expect: not-stone: member of non-object type Bare (field 'cells_' of Bare has type int * (not an array owner, STN-106: the class has no private std::size_t length field; an array owner is a closed class with one private pointer to arithmetic elements and one private std::size_t length, or use std::unique_ptr<T[]> or std::vector<T>))
  Bare() : cells_(new int[2]{}) {}
  // rules: STN-106
  // expect: not-stone: member of non-object type Bare (field 'cells_' of Bare has type int * (not an array owner, STN-106: the class has no private std::size_t length field
  ~Bare() { delete[] cells_; }
  Bare(const Bare&) = delete;
  Bare& operator=(const Bare&) = delete;

 private:
  int* cells_;
};

class Mismatch {
 public:
  // rules: STN-106
  // expect: not-stone: member of non-object type Mismatch (field 'data_' of Mismatch has type int * (not an array owner, STN-106: Mismatch::Mismatch: invalid array at normal exit;
  Mismatch() : data_(new int[4]{}), n_(3) {}
  // rules: STN-106
  // expect: not-stone: member of non-object type Mismatch (field 'data_' of Mismatch has type int * (not an array owner, STN-106: Mismatch::Mismatch: invalid array at normal exit;
  ~Mismatch() { delete[] data_; }
  Mismatch(const Mismatch&) = delete;
  Mismatch& operator=(const Mismatch&) = delete;

 private:
  int* data_;
  std::size_t n_;
};

class Computed {
 public:
  // rules: STN-106
  // expect: not-stone: member of non-object type Computed (field 'data_' of Computed has type int * (not an array owner, STN-106: Computed::Computed: unknown array extent or initializer;
  explicit Computed(std::size_t k) : data_(new int[k + 1]{}), n_(k + 1) {}
  // rules: STN-106
  // expect: not-stone: member of non-object type Computed (field 'data_' of Computed has type int * (not an array owner, STN-106: Computed::Computed: unknown array extent or initializer;
  ~Computed() { delete[] data_; }
  Computed(const Computed&) = delete;
  Computed& operator=(const Computed&) = delete;

 private:
  int* data_;
  std::size_t n_;
};

// A braced initializer of the field is the same allocation.
class Braced {
 public:
  // rules: STN-106
  // expect: not-stone: not an array owner, STN-106: the class has no private std::size_t length field
  Braced() : cells_{new int[3]{}} {}
  // rules: STN-106
  // expect: not-stone: not an array owner, STN-106: the class has no private std::size_t length field
  ~Braced() { delete[] cells_; }
  Braced(const Braced&) = delete;
  Braced& operator=(const Braced&) = delete;

 private:
  int* cells_;
};

// So is a default member initializer; the class is then not in the form.
class Defaulted {
 public:
  // rules: STN-106
  // expect: not-stone: not an array owner, STN-106: the pointer field is not private, or is mutable, volatile or has a default member initializer
  Defaulted() {}
  // rules: STN-106
  // expect: not-stone: not an array owner, STN-106: the pointer field is not private, or is mutable, volatile or has a default member initializer
  ~Defaulted() { delete[] cells_; }
  Defaulted(const Defaulted&) = delete;
  Defaulted& operator=(const Defaulted&) = delete;

 private:
  int* cells_ = new int[3]{};
  std::size_t n_ = 3;
};
