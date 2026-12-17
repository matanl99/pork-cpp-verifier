#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <vector>

namespace other_unit {

constexpr std::size_t kSize = 4096;
using Plane = std::array<std::uint8_t, kSize>;

struct Total {
    std::uint64_t sum;
};

struct Shelf {
    std::array<int, 24> slots;
    int used;
};

void invert_at(Plane& p, std::size_t k);
bool add_at(const Plane& p, std::size_t k, Total& t);
void stash(Shelf& shelf, int item);
std::size_t tick(std::size_t ticks, int item);
void clear_at(std::vector<std::uint8_t>& v, std::size_t k);

class Frame {
public:
    void invert();
    std::uint64_t brightness() const;

private:
    void invert_at(std::size_t k);
    bool add_at(std::size_t k, Total& t) const;
    Plane pixels_{};
};

}  // namespace other_unit
