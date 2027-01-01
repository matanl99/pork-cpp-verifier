// STN-270: <new> first, then only the array form of the unit's own: a
// scalar delete may still reach a replacement, so it may allocate.
#include <new>
void operator delete[](void* storage) noexcept;

// rules: STN-270
// expect: stone: assuming operator delete; requires exclusive ownership of the first argument
// expect-allocates: operator delete(void *, std::size_t) (may be the program's own) at
void drop_scalar(int* cell) noexcept { delete cell; }
