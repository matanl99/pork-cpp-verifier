// pork-args: --silver
//
// SLV-125: a for loop that walks a std::span parameter part by part,
//   for (std::size_t k = K0; k + M <= data.size(); k += M)
//     st = step(st, k, data.subspan(k).first<M>());
// where step has PORK_POST, is proved by induction over step's contract
// instead of being unrolled: step's precondition is the loop invariant. It
// holds before the first round, a round from any state where it holds keeps
// it, and after the loop the state is any valid value. A span that the
// function uses only through size() and such loops has any size.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>

namespace induct {

constexpr std::size_t kMax = std::size_t{1} << 20;

struct Total {
    std::uint32_t value;
};

// rules: SLV-67
// expect: silver: assuming
Total add_eight(Total acc, std::size_t done, std::span<const std::uint8_t, 8> piece) {
    PORK_PRE(done <= kMax && acc.value <= (done << 8));
    PORK_POST(Total r, r.value <= ((done + 8) << 8));
    for (std::uint8_t b : piece) {
        acc.value += b;
    }
    return acc;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
std::uint32_t total_of(std::span<const std::uint8_t> bytes) {
    PORK_PRE(bytes.size() <= kMax);
    Total acc{0};
    for (std::size_t done = 0; done + 8 <= bytes.size(); done += 8) {
        acc = add_eight(acc, done, bytes.subspan(done).first<8>());
    }
    return acc.value;
}

// The same with subspan(k, M) and the counter as a later argument.
// rules: SLV-17
// expect: silver: assuming
Total add_some(std::size_t done, std::span<const std::uint8_t> piece, Total acc) {
    PORK_PRE(done <= kMax && piece.size() == 8 && acc.value <= (done << 8));
    PORK_POST(Total r, r.value <= ((done + 8) << 8));
    for (std::uint8_t b : piece) {
        acc.value += b;
    }
    return acc;
}

// add_some's own proof has no size bound (its range-for goes by
// induction), so none comes along.
// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
std::uint32_t total_by_count(std::span<const std::uint8_t> bytes) {
    PORK_PRE(bytes.size() <= kMax);
    Total acc{0};
    for (std::size_t done = 0; done + 8 <= bytes.size(); done += 8) {
        acc = add_some(done, bytes.subspan(done, 8), acc);
    }
    return acc.value;
}

// An invariant that does not need the position: no counter argument and no
// bound on the size.
// rules: SLV-67
// expect: silver: assuming
std::uint8_t fold_xor(std::uint8_t acc, std::span<const std::uint8_t, 4> piece) {
    PORK_POST(std::uint8_t r, true);
    for (std::uint8_t b : piece) {
        acc = static_cast<std::uint8_t>(acc ^ b);
    }
    return acc;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
std::uint8_t xor_of(std::span<const std::uint8_t> bytes) {
    std::uint8_t acc = 0;
    for (std::size_t done = 0; done + 4 <= bytes.size(); done += 4) {
        acc = fold_xor(acc, bytes.subspan(done).first<4>());
    }
    return acc;
}

// Without the bound on the size the invariant breaks: past kMax the
// precondition of the next round does not follow within the induction proof.
// The unrolled retry cannot reach that round in 64 iterations.
// rules: SLV-125
// expect: stone: not silver (model limit): loop proof reached the unrolling limit of 64 steps
std::uint32_t total_unbounded(std::span<const std::uint8_t> bytes) {
    Total acc{0};
    for (std::size_t done = 0; done + 8 <= bytes.size(); done += 8) {
        acc = add_eight(acc, done, bytes.subspan(done).first<8>());
    }
    return acc.value;
}

// The invariant does not hold before the first round.
// rules: SLV-125
// expect: stone: not silver: precondition of 'induct::add_eight'
std::uint32_t total_from_one(std::span<const std::uint8_t> bytes) {
    PORK_PRE(bytes.size() <= kMax);
    Total acc{1};
    for (std::size_t done = 0; done + 8 <= bytes.size(); done += 8) {
        acc = add_eight(acc, done, bytes.subspan(done).first<8>());
    }
    return acc.value;
}

// The state after the loop is any valid value: a division by it is a
// finding (the contract says nothing about a zero).
// rules: SLV-125
// expect: stone: not silver: division by zero
std::uint32_t per_total(std::span<const std::uint8_t> bytes) {
    PORK_PRE(bytes.size() <= kMax);
    Total acc{0};
    for (std::size_t done = 0; done + 8 <= bytes.size(); done += 8) {
        acc = add_eight(acc, done, bytes.subspan(done).first<8>());
    }
    return 1000u / acc.value;
}

// The elements are read elsewhere: the loop is still proved by induction,
// and the span, read in place, has any size in model B (SLV-130).
// rules: SLV-125, SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
std::uint32_t total_and_first(std::span<const std::uint8_t> bytes) {
    PORK_PRE(bytes.size() <= kMax);
    Total acc{0};
    for (std::size_t done = 0; done + 8 <= bytes.size(); done += 8) {
        acc = add_eight(acc, done, bytes.subspan(done).first<8>());
    }
    return bytes.empty() ? acc.value : acc.value + bytes[0];
}

// A condition that lets the last part run past the end is not the form:
// the loop is unrolled as before and the part is out of range.
// rules: SLV-120
// expect: stone: not silver: precondition of 'std::span::first': count <= size()
std::uint32_t total_overrun(std::span<const std::uint8_t> bytes) {
    PORK_PRE(bytes.size() <= kMax);
    Total acc{0};
    for (std::size_t done = 0; done < bytes.size(); done += 8) {
        acc = add_eight(acc, done, bytes.subspan(done).first<8>());
    }
    return acc.value;
}

// Without the counter as an argument, a precondition on the state cannot
// follow the position (the count lives in the state, not in k): the loop is
// unrolled within the bound as before, which proves it.
struct Counted {
    std::uint32_t seen;
    std::uint32_t value;
};
// rules: SLV-67
// expect: silver: assuming
Counted add_counted(Counted acc, std::span<const std::uint8_t, 8> piece) {
    PORK_PRE(acc.seen <= kMax && acc.value <= (acc.seen << 8));
    PORK_POST(Counted r, r.seen == acc.seen + 8 && r.value <= (r.seen << 8));
    for (std::uint8_t b : piece) {
        acc.value += b;
    }
    acc.seen += 8;
    return acc;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= 16
std::uint32_t counted_total(std::span<const std::uint8_t> bytes) {
    PORK_PRE(bytes.size() <= kMax);
    Counted acc{0, 0};
    for (std::size_t done = 0; done + 8 <= bytes.size(); done += 8) {
        acc = add_counted(acc, bytes.subspan(done).first<8>());
    }
    return acc.value;
}

}  // namespace induct
