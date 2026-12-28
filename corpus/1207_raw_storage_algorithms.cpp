// std-trust: builtin
#include <array>
#include <memory>

// STN-263: the algorithms of [specialized.algorithms] begin or end the
// lifetime of objects; Stone does not follow lifetimes, so each call is
// rejected with one reason that names it and points to a container.

// rules: STN-263
// expect: not-stone: calls std::uninitialized_fill, a raw-storage algorithm ([specialized.algorithms])
int fill_storage() {
  std::array<int, 4> store{};
  std::uninitialized_fill(store.begin(), store.begin() + 3, 7);
  return store[0];
}

// rules: STN-263
// expect: not-stone: calls std::destroy, a raw-storage algorithm ([specialized.algorithms])
int read_after_destroy() {
  std::array<int, 4> store{};
  std::destroy(store.begin(), store.begin() + 3);
  return store[0];
}

// rules: STN-263
// expect: not-stone: calls std::construct_at, a raw-storage algorithm ([specialized.algorithms])
int make_in_place() {
  std::array<int, 4> store{};
  std::construct_at(&store[0], 5);
  return store[0];
}

// rules: STN-263
// expect: not-stone: calls std::destroy_at, a raw-storage algorithm ([specialized.algorithms])
int end_one() {
  std::array<int, 4> store{};
  std::destroy_at(&store[1]);
  return store[0];
}

// rules: STN-263
// expect: not-stone: calls std::ranges::uninitialized_value_construct, a raw-storage algorithm ([specialized.algorithms])
int ranges_value_construct() {
  std::array<int, 4> store{};
  std::ranges::uninitialized_value_construct(store);
  return store[3];
}

// rules: STN-263
// expect: not-stone: calls std::uninitialized_copy_n, a raw-storage algorithm ([specialized.algorithms])
int copy_into_storage() {
  const std::array<int, 4> from{1, 2, 3, 4};
  std::array<int, 4> store{};
  std::uninitialized_copy_n(from.begin(), 4, store.begin());
  return store[2];
}
