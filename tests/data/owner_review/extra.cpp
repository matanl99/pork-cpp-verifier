#include <utility>
class Buffer {
  int* data_;
  int size_ = 0;
public:
  Buffer(int n) : data_(new int(n)), size_(n) {}
  Buffer(const Buffer&) = delete;
  Buffer& operator=(const Buffer&) = delete;
  Buffer(Buffer&& o) noexcept : data_(std::exchange(o.data_, nullptr)), size_(std::exchange(o.size_, 0)) {}
  Buffer& operator=(Buffer&& o) noexcept {
    if (this != &o) {
      delete data_;
      data_ = std::exchange(o.data_, nullptr);
#ifdef TRANSFORM_LENGTH
      size_ = o.size_ + 1;
#else
      size_ = std::exchange(o.size_, 0); ++size_;
#endif
    }
    return *this;
  }
  ~Buffer() { delete data_; }
  int read() const { return data_ ? *data_ : 0; }
  int size() const { return size_; }
};
int moved(int n) {
  Buffer a(n);
  Buffer b(std::move(a));
  return a.read() + b.size();
}
int assigned(int n) {
  Buffer a(n);
  Buffer b(1);
  b = std::move(a);
  return a.read() + b.size();
}
