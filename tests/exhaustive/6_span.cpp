// Family 6: std::span parts of a small array: start and length vary, an
// empty part at the end included; writing a part leaves its neighbours.
#include <pork/annotations.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

using Row = std::array<std::uint8_t, 8>;

// reference: holds
void mark(Row& row, std::size_t start, std::size_t len) {
  PORK_PRE(start <= 8 && len <= 8 - start);
  PORK_POST(void, (start == 0 || row[start - 1] == PORK_OLD(row[start == 0 ? 0 : start - 1])) &&
                      (start + len == 8 || row[start + len] == PORK_OLD(row[start + len == 8 ? 0 : start + len])) &&
                      (len == 0 || row[start] == 0xAA));
  std::span<std::uint8_t> all(row);
  std::span<std::uint8_t> part = all.subspan(start, len);
  for (std::uint8_t& c : part) c = 0xAA;
}

// The first cell changes when the part starts there: the claim that it
// never does is false.
// reference: broken
void mark_wrong(Row& row, std::size_t start, std::size_t len) {
  PORK_PRE(start <= 8 && len <= 8 - start);
  PORK_POST(void, row[0] == PORK_OLD(row[0]));
  std::span<std::uint8_t> all(row);
  std::span<std::uint8_t> part = all.subspan(start, len);
  for (std::uint8_t& c : part) c = 0xAA;
}

// reference: holds
std::size_t count_part(const Row& row, std::size_t start, std::size_t len) {
  PORK_PRE(start <= 8 && len <= 8 - start);
  PORK_POST(std::size_t r, r <= len);
  std::size_t n = 0;
  std::span<const std::uint8_t> all(row);
  std::span<const std::uint8_t> part = all.subspan(start, len);
  for (std::uint8_t c : part)
    if (c % 2 == 1) ++n;
  return n;
}

#ifdef PORK_EXHAUSTIVE
#include <pork/exhaustive.hpp>
using pork_exhaustive::broken;
using pork_exhaustive::holds;
using pork_exhaustive::Log;
using pork_exhaustive::Outcome;
using pork_exhaustive::skip;

// a: start, b: length; the row holds 1, 2, ..., 8.
PORK_EXHAUSTIVE_CASES(
    {"mark",
     [](std::uint8_t start, std::uint8_t len, Log& log) -> Outcome {
       if (!(start <= 8 && len <= 8 - start)) return skip;
       Row row{1, 2, 3, 4, 5, 6, 7, 8};
       const Row old = row;
       mark(row, start, len);
       log.value("start", start);
       log.value("len", len);
       log.branch(len == 0 ? (start == 8 ? 0 : 1) : 2);
       for (std::size_t k = 0; k < 8; ++k) {
         bool inside = k >= start && k < start + len;
         if (inside ? row[k] != 0xAA : row[k] != old[k]) return broken;
       }
       return holds;
     }},
    {"mark_wrong",
     [](std::uint8_t start, std::uint8_t len, Log& log) -> Outcome {
       if (!(start <= 8 && len <= 8 - start)) return skip;
       Row row{1, 2, 3, 4, 5, 6, 7, 8};
       mark_wrong(row, start, len);
       log.value("start", start);
       log.value("len", len);
       log.value("row0", row[0]);
       log.branch(start == 0 && len > 0 ? 0 : 1);
       return row[0] == 1 ? holds : broken;
     }},
    {"count_part",
     [](std::uint8_t start, std::uint8_t len, Log& log) -> Outcome {
       if (!(start <= 8 && len <= 8 - start)) return skip;
       Row row{1, 2, 3, 4, 5, 6, 7, 8};
       std::size_t r = count_part(row, start, len);
       log.value("start", start);
       log.value("len", len);
       log.value("r", static_cast<long long>(r));
       log.branch(len == 0 ? 0 : 1);
       return r <= len ? holds : broken;
     }})
#endif
