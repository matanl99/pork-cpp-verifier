// The steps, with their contracts. The loops that call them are in
// loops.cpp: their bodies are not there.
#include "steps.hpp"

namespace other_unit {

// rules: SLV-17
// expect: silver: assuming std::array
void invert_at(Plane& p, std::size_t k) {
    PORK_PRE(k < p.size());
    PORK_POST(void, true);
    p[k] = static_cast<std::uint8_t>(255 - p[k]);
}

// rules: SLV-17
// expect: silver: assuming std::array
bool add_at(const Plane& p, std::size_t k, Total& t) {
    PORK_PRE(k < p.size() && t.sum <= (k << 8));
    PORK_POST(bool, t.sum <= ((k + 1) << 8));
    t.sum += p[k];
    return true;
}

// rules: SLV-17
// expect: silver: assuming
void stash(Shelf& shelf, int item) {
    PORK_PRE(shelf.used >= 0 && shelf.used < 24);
    PORK_POST(void, shelf.used == PORK_OLD(shelf.used) + 1);
    shelf.slots[static_cast<std::size_t>(shelf.used)] = item;
    shelf.used += 1;
}

// rules: SLV-17
// expect: silver
std::size_t tick(std::size_t ticks, int item) {
    PORK_PRE(ticks < 100);
    PORK_POST(std::size_t next, next == ticks + 1);
    (void)item;
    return ticks + 1;
}

// rules: SLV-17
// expect: silver: assuming std::vector size <= PTRDIFF_MAX
void clear_at(std::vector<std::uint8_t>& v, std::size_t k) {
    PORK_PRE(k < v.size());
    PORK_UNCHANGED(v.size());
    PORK_POST(void, true);
    v[k] = 0;
}

// rules: SLV-17
// expect: silver: assuming std::array
void Frame::invert_at(std::size_t k) {
    PORK_PRE(k < pixels_.size());
    PORK_POST(void, true);
    pixels_[k] = static_cast<std::uint8_t>(255 - pixels_[k]);
}

// rules: SLV-17
// expect: silver: assuming std::array
bool Frame::add_at(std::size_t k, Total& t) const {
    PORK_PRE(k < pixels_.size() && t.sum <= (k << 8));
    PORK_POST(bool, t.sum <= ((k + 1) << 8));
    t.sum += pixels_[k];
    return true;
}

}  // namespace other_unit
