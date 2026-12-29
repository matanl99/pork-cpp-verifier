// std-trust: builtin
#include <algorithm>
#include <array>
#include <iterator>

// rules: STN-17
// expect: stone
int reading() { return 4; }

// rules: STN-17
// expect: stone: assuming
int generate_all() {
  std::array<int, 4> samples;
  std::generate(samples.begin(), samples.end(), reading);
  return samples[3];
}

// rules: STN-17
// expect: stone: assuming
int ranges_generate_all() {
  std::array<int, 4> samples;
  std::ranges::generate(samples, reading);
  return samples[0];
}

// rules: STN-17
// expect: stone: assuming
int generate_n_size() {
  std::array<int, 4> samples;
  std::ranges::generate_n(samples.begin(), samples.size(), reading);
  return samples[2];
}

// rules: STN-17
// expect: stone: assuming
int fill_n_c_array() {
  int totals[3];
  std::fill_n(totals, 3, 0);
  return totals[2];
}

// rules: STN-17
// expect: stone: assuming
int generate_n_std_size() {
  int totals[3];
  std::generate_n(std::begin(totals), std::size(totals), reading);
  return totals[1];
}

// One element short.
// rules: STN-17
// expect: not-stone: local variable 'samples' is not initialized: the function reads 'samples' before writing it
int generate_n_short() {
  std::array<int, 4> samples;
  std::generate_n(samples.begin(), 3, reading);
  return samples[3];
}

// A C array decayed to a pointer, with a short count.
// rules: STN-17
// expect: not-stone: local variable 'totals' is not initialized: the function reads 'totals' before writing it
int fill_n_decayed_short() {
  int totals[3];
  std::fill_n(totals, 2, 0);
  return totals[2];
}

// Not from the start.
// rules: STN-17
// expect: not-stone: local variable 'samples' is not initialized: the function reads 'samples' before writing it
int generate_n_offset() {
  std::array<int, 4> samples;
  std::generate_n(samples.begin() + 1, 3, reading);
  return samples[3];
}

// The generator reads the array it fills.
// rules: STN-17
// expect: not-stone: local variable 'samples' is not initialized: the function reads 'samples' before writing it
int generator_reads_target() {
  std::array<int, 4> samples;
  std::ranges::generate(samples, [&] { return samples[0]; });
  return samples[1];
}

// The count converted to the algorithm's count type is not N: a bool count
// is 1, and only the first element is written.
// rules: STN-17
// expect: not-stone: local variable 'totals' is not initialized: the function reads 'totals' before writing it
int fill_n_bool_count() {
  int totals[3];
  std::fill_n<int*, bool>(totals, 3, 0);
  return totals[2];
}

// rules: STN-17
// expect: not-stone: local variable 'samples' is not initialized: the function reads 'samples' before writing it
int generate_n_char_size() {
  std::array<int, 300> samples;
  std::generate_n<int*, unsigned char>(samples.begin(), samples.size(), reading);
  return samples[299];
}

// A constant wider than 64 bits whose low bits are N: 2^64 + 3 elements.
// rules: STN-17
// expect: not-stone: local variable 'samples' is not initialized: the function reads 'samples' before writing it
int fill_n_wide_count() {
  std::array<int, 3> samples;
  constexpr auto count = (static_cast<unsigned __int128>(1) << 64) + 3;
  std::fill_n(samples.begin(), count, 7);
  return samples[2];
}

// A bool count holds 1: one element of one.
// rules: STN-17
// expect: stone: assuming
int fill_n_bool_one() {
  int totals[1];
  std::fill_n<int*, bool>(totals, 1, 0);
  return totals[0];
}
