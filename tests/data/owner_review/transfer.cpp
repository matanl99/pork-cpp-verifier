#include <utility>

struct Resource {
  int value;
};

class Owner {
 public:
  explicit Owner(int v) : r_(new Resource{v}) {}
  ~Owner() { delete r_; }
  Owner(const Owner&) = delete;
  Owner& operator=(const Owner&) = delete;
#ifdef LITERAL_CTOR
  Owner(Owner&& o) noexcept : r_(std::exchange(o.r_, nullptr)) {}
#else
  Owner(Owner&& o) noexcept : r_(std::exchange(o.r_, (o.unchecked() ? nullptr : nullptr))) {}
#endif
  Owner& operator=(Owner&& o) noexcept {
    if (this != &o) {
      delete r_;
      r_ = std::exchange(o.r_, (o.unchecked() ? nullptr : nullptr));
    }
    return *this;
  }
  int unchecked() const { return r_->value; }
  int read() const { return r_ ? r_->value : 0; }

 private:
  Resource* r_;
};
int probe(int v) { Owner a(v); Owner b(std::move(a)); Owner c(std::move(a)); return c.read(); }
int probeAssign(int v) { Owner a(v); Owner b(std::move(a)); Owner c(v); c=std::move(a); return c.read(); }
