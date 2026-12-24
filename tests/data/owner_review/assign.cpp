#include <pork/annotations.hpp>
#include <utility>
#include <cstddef>
class Storage {
  double* data_;
  std::size_t n_;
public:
  explicit Storage(std::size_t n) : data_(new double[n]{}), n_(n) {}
  Storage(const Storage&) = delete;
  Storage& operator=(const Storage&) = delete;
  Storage(Storage&& o) noexcept : data_(std::exchange(o.data_, nullptr)), n_(std::exchange(o.n_, 0)) {}
  Storage& operator=(Storage&& o) noexcept {
    if (this != &o) {
      delete[] data_;
      data_ = std::exchange(o.data_, nullptr);
      n_ = std::exchange(o.n_, 0);
    }
    return *this;
  }
  ~Storage() { delete[] data_; }
  double& at(std::size_t i) { PORK_PRE(i < n_); return data_[i]; }
  double unchecked(std::size_t i) const { PORK_PRE(i < n_); return data_[i]; }
};
double last(){ Storage a(2); Storage b(4); b = std::move(a); return b.at(1); }
double end(){ Storage a(2); Storage b(4); b = std::move(a); return b.at(2); }
double direct_last() { Storage a(2); return a.at(1); }
double direct_end() { Storage a(2); return a.at(2); }
