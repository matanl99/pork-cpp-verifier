#include <cstdint>
int reciprocal(std::uint16_t x, std::uint16_t y) { return 100 / (int(x) - int(y)); }
int same_expression(std::uint16_t x, std::uint16_t y) { return 100 / (int(x) - int(y)); }
int safe_expression(std::uint16_t x, std::uint16_t y) { return 100 / ((int(x) - int(y)) | 1); }
