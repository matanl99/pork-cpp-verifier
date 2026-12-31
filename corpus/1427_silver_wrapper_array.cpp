// pork-args: --silver
// std-trust: builtin
// SLV-98: a proof that reads only another field needs no port targets.
#include <array>
#include <cstddef>
#include <functional>

struct Sensor {
  // rules: STN-51
  // expect: silver
  virtual ~Sensor() = default;
  virtual int value() const = 0;
  virtual void pair(Sensor&) = 0;
};

class Panel {
 public:
  // rules: SLV-98
  // expect: silver
  int channel() const { return channel_; }

  // The field that is read must still have its full input domain.
  // rules: SLV-98
  // expect: stone: not silver: division by zero
  int ratio() const { return 12 / channel_; }

  // A dispatch must never skip the evaluation of its receiver.
  // rules: SLV-98, SLV-34
  // expect: stone: not silver (not supported yet): Silver does not handle type std::reference_wrapper
  int read(std::size_t i) const { return sensors_[i].get().value(); }

  // rules: SLV-98, SLV-34
  // expect: stone: not silver (not supported yet): Silver does not handle type std::reference_wrapper
  int first() const { return sensors_[0].get().value(); }

  // rules: SLV-98, SLV-34
  // expect: stone: not silver (not supported yet): Silver does not handle type std::reference_wrapper
  int indirect(std::size_t i) const { return read(i); }

  // The only path to get() uses an out-of-range index.
  // rules: SLV-98, SLV-34
  // expect: stone: not silver (not supported yet): Silver does not handle type std::reference_wrapper
  int past(std::size_t i) const {
    if (i < 2) return 0;
    return sensors_[i].get().value();
  }

  // Distinct slots can still refer to the same sensor.
  // rules: STN-51
  // expect: not-stone: loans: operands 'sensors_' and 'sensors_' of the call to 'Sensor::pair' may be the same object
  void pair() { sensors_[0].get().pair(sensors_[1].get()); }

 private:
  std::array<std::reference_wrapper<Sensor>, 2> sensors_;
  int channel_ = 0;
};

// A target with data is not an interface. Stone can still check an
// independent read (STN-179). A second, ordinary array keeps its checks.
struct Meter : Sensor {
  int bias;
};

class Readings {
 public:
  // rules: SLV-98, STN-179
  // expect: silver: assuming type std::array
  bool ready() const { return ready_; }

  // rules: SLV-98, SLV-35
  // expect: stone: not silver (error): precondition of 'std::array::operator[]': index < size()
  int sample(std::size_t i) const { return values_[i]; }

  // rules: SLV-98, SLV-35
  // expect: silver: assuming std::array::operator[], type std::array
  int guarded(std::size_t i) const { return i < 2 ? values_[i] : 0; }

 private:
  std::array<std::reference_wrapper<Meter>, 2> meters_;
  std::array<int, 2> values_;
  bool ready_ = false;
};
