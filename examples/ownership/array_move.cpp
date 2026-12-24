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
  double& at(std::size_t i) { return data_[i]; }
  double unchecked(std::size_t i) const { return data_[i]; }
};
void array_move() {
  Storage a(2);
  Storage b(std::move(a));
  Storage c(3);
  c = std::move(b);
}
double after_move() {
  Storage a(2);
  Storage b(std::move(a));
  return a.at(0);
}
void repeat_constructor() {
  Storage a(2);
  Storage b(std::move(a));
  Storage c(std::move(a));
}
void repeat_assignment() {
  Storage a(2);
  Storage b(3);
  b = std::move(a);
  Storage c(4);
  c = std::move(a);
}
double self_assignment() {
  Storage a(2);
  a = std::move(a);
  return a.at(0);
}
