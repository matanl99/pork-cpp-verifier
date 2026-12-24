#include <utility>
#include <cstddef>
class Storage {
  double* data_;
  std::size_t n_;
public:
  // rules: STN-106, STN-108, STN-62
  // expect: stone: assuming
  explicit Storage(std::size_t n) : data_(new double[n]{}), n_(n) {}
  Storage(const Storage&) = delete;
  Storage& operator=(const Storage&) = delete;
  // rules: STN-106, STN-108, STN-62
  // expect: stone: assuming
  Storage(Storage&& o) noexcept : data_(std::exchange(o.data_, nullptr)), n_(std::exchange(o.n_, 0)) {}
  // rules: STN-106, STN-108, STN-62
  // expect: stone: assuming
  Storage& operator=(Storage&& o) noexcept {
    if (this != &o) {
      delete[] data_;
      data_ = std::exchange(o.data_, nullptr);
      n_ = std::exchange(o.n_, 0);
    }
    return *this;
  }
  // rules: STN-106, STN-108, STN-62
  // expect: stone: assuming
  ~Storage() { delete[] data_; }
  // rules: STN-106, STN-108, STN-62
  // expect: stone: requires non-empty
  double& at(std::size_t i) { return data_[i]; }
  // rules: STN-106, STN-108, STN-62
  // expect: stone: requires non-empty
  double unchecked(std::size_t i) const {
    // analyzer: core.uninitialized.UndefReturn: 'new double[n]{}' value-initializes the storage, which the analyzer does not model for a parameter 'n'
    return data_[i];
  }
};
class Buffer {
  Storage data_;
  std::size_t count_;
public:
  // rules: STN-106, STN-108, STN-62
  // expect: stone: assuming
  explicit Buffer(std::size_t n) : data_(n), count_(n) {}
  // rules: STN-106, STN-108, STN-62
  // expect: stone: assuming
  Buffer(const Buffer& o) : data_(o.count_), count_(o.count_) {
    for (std::size_t i = 0; i < count_; ++i) data_.at(i) = o.data_.unchecked(i);
  }
  // rules: STN-106, STN-108, STN-62
  // expect: stone: assuming
  Buffer& operator=(const Buffer& other) {
    Buffer copy(other);
    data_ = std::move(copy.data_);
    count_ = copy.count_;
    return *this;
  }
  // rules: STN-106, STN-108, STN-62
  // expect: stone: requires non-empty
  double& at(std::size_t i) { return data_.at(i); }
  // rules: STN-106, STN-108, STN-62
  // expect: stone: assuming
  void replace(std::size_t n) {
    Storage next(n);
    data_ = std::move(next);
    count_ = n;
  }
};
// rules: STN-106, STN-108, STN-62
// expect: stone: assuming
double independent_buffer() {
  Buffer a(3);
  a.at(0) = 4;
  Buffer b(a);
  Buffer c(2);
  c = b;
  b.replace(1);
  a.replace(1);
  return c.at(0);
}
// rules: STN-106, STN-108, STN-62
// expect: stone: assuming
double before_replace() {
  Buffer a(3);
  const double& r = a.at(0);
  // analyzer: core.uninitialized.Assign: 'new double[n]{}' value-initializes the storage, which the analyzer does not model for a parameter 'n'
  double result = r;
  a.replace(1);
  return result;
}
// rules: STN-106, STN-108, STN-62
// expect: not-stone: changes 'a.data_.data_' while 'r' borrows
double expired_buffer() {
  Buffer a(3);
  const double& r = a.at(0);
  a.replace(1);
  return r;
}
class Shallow {
  double* data_;
  std::size_t n_;
public:
  // rules: STN-106, STN-108, STN-62
  // expect: not-stone: member of non-object type Shallow
  explicit Shallow(std::size_t n) : data_(new double[n]{}), n_(n) {}
  // rules: STN-106, STN-108, STN-62
  // expect: not-stone: member of non-object type Shallow
  Shallow(const Shallow&) = default;
  Shallow& operator=(const Shallow&) = delete;
  // rules: STN-106, STN-108, STN-62
  // expect: not-stone: member of non-object type Shallow
  ~Shallow() { delete[] data_; }
  // rules: STN-106, STN-108, STN-62
  // expect: not-stone: member of non-object type Shallow
  double& at(std::size_t i) { return data_[i]; }
  // rules: STN-106, STN-108, STN-62
  // expect: not-stone: member of non-object type Shallow
  double unchecked(std::size_t i) const { return data_[i]; }
};
// rules: STN-106, STN-108, STN-62
// expect: not-stone: local variable 'a' has type Shallow
void shallow_copy() {
  Shallow a(2);
  Shallow b(a);
}
// rules: STN-106, STN-108, STN-62
// expect: stone: assuming
void transfer() {
  Storage a(2);
  Storage b(std::move(a));
  Storage c(3);
  c = std::move(b);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"independent_buffer", [] { return independent_buffer() == 4 ? 0 : 1; }},
    {"before_replace", [] { return before_replace() == 0 ? 0 : 1; }},
    {"transfer", [] { transfer(); return 0; }})
#endif
