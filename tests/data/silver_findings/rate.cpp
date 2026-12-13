// SLV-145: three findings on one line; --silver-findings=all lists them.
#include <cstdint>

std::int32_t hit_rate(std::int32_t hits, std::int32_t lookups) {
  return hits * 100 / lookups;
}
