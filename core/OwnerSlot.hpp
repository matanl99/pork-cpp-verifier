#pragma once

#include <utility>

namespace pork {

// STN-106. One slot per distinct storage location, including temporary
// owners. Aliases refer to the same slot. A join keeps every possible state.
class OwnerSlot {
  enum State : unsigned { uninitialized = 1, empty = 2, owned = 4, released = 8 };
  unsigned states_ = uninitialized;

  explicit OwnerSlot(unsigned states) : states_(states) {}
  bool within(unsigned allowed) const { return (states_ & ~allowed) == 0; }

 public:
  OwnerSlot() = default;
  static OwnerSlot entry() { return OwnerSlot(empty | owned); }
  bool operator==(const OwnerSlot&) const = default;
  void join(OwnerSlot other) { states_ |= other.states_; }

  bool valid() const { return within(empty | owned); }
  bool canDereference() const { return states_ == owned; }
  bool destructorExit() const { return within(empty | released); }
  // Overwriting this slot on a normal path loses no live allocation.
  bool canDiscard() const { return !(states_ & owned); }
  bool mayBeReleased() const { return states_ & released; }
  bool mayBeUninitialized() const { return states_ & uninitialized; }

  enum class Edge { reachable, impossible, invalid };
  // Refine a copy for each edge. An invalid test is a diagnostic even
  // when the tested branch would otherwise appear unreachable.
  [[nodiscard]] Edge refine(bool nonnull) {
    if (!valid()) return Edge::invalid;
    const unsigned selected = nonnull ? owned : empty;
    if (!(states_ & selected)) return Edge::impossible;
    states_ = selected;
    return Edge::reachable;
  }

  [[nodiscard]] bool erase() {
    if (!valid()) return false;
    states_ = released;
    return true;
  }
  [[nodiscard]] bool clear() {
    if (!canDiscard()) return false;
    states_ = empty;
    return true;
  }
  // Only on the successful edge of a fresh allocation.
  [[nodiscard]] bool acquire() {
    if (!canDiscard()) return false;
    states_ = owned;
    return true;
  }
  [[nodiscard]] bool takeFrom(OwnerSlot& source) {
    if (!source.valid() || (this != &source && !canDiscard())) return false;
    if (this != &source) states_ = std::exchange(source.states_, static_cast<unsigned>(empty));
    return true;
  }
  [[nodiscard]] bool swapWith(OwnerSlot& other) {
    if (!valid() || !other.valid()) return false;
    std::swap(states_, other.states_);
    return true;
  }
};

}  // namespace pork
