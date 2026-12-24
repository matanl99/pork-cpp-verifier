#include <cstddef>
#include <pork/annotations.hpp>
class Samples {
  double* data_;
  std::size_t n_;
public:
  explicit Samples(std::size_t n) : data_(new double[n]{}), n_(n) {}
  Samples(const Samples&) = delete;
  Samples& operator=(const Samples&) = delete;
  ~Samples() { delete[] data_; }
  double& at(std::size_t i) { PORK_PRE(i < n_); return data_[i]; }
  double unchecked(std::size_t i) const { return data_[i]; }
};
double use(std::size_t n, std::size_t i) {
  Samples a(n);
  return a.at(i);
}
class Mismatch {
  double* data_;
  std::size_t n_;
public:
  explicit Mismatch(std::size_t n) : data_(new double[n]{}), n_(n) {}
  Mismatch(const Mismatch&) = delete;
  Mismatch& operator=(const Mismatch&) = delete;
  ~Mismatch() { delete data_; }
  double& at(std::size_t i) { PORK_PRE(i < n_); return data_[i]; }
  double unchecked(std::size_t i) const { return data_[i]; }
};
class Changed {
  double* data_;
  std::size_t n_;
public:
  explicit Changed(std::size_t n) : data_(new double[n]{}), n_(n) {}
  Changed(const Changed&) = delete;
  Changed& operator=(const Changed&) = delete;
  ~Changed() { delete[] data_; }
  void change() { n_ = 3; }
  double& at(std::size_t i) { PORK_PRE(i < n_); return data_[i]; }
  double unchecked(std::size_t i) const { return data_[i]; }
};
class Offset {
  double* data_;
  std::size_t n_;
public:
  explicit Offset(std::size_t n) : data_(new double[n]{}), n_(n) {}
  Offset(const Offset&) = delete;
  Offset& operator=(const Offset&) = delete;
  ~Offset() { delete[] (data_ + 1); }
  double& at(std::size_t i) { PORK_PRE(i < n_); return data_[i]; }
  double unchecked(std::size_t i) const { return data_[i]; }
};
void mismatch() { Mismatch a(3); }
void changed() { Changed a(3); }
void offset() { Offset a(3); }
