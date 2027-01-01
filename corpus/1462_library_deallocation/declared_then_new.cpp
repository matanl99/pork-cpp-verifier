// STN-270: the unit's own declaration keeps the possible allocation also
// when <new> declares the library's forms, after it.
void operator delete(void* storage) noexcept;
#include <new>

// rules: STN-270
// expect: stone: assuming operator delete; requires exclusive ownership of the first argument
// expect-allocates: operator delete(void *, std::size_t) (may be the program's own) at
void drop_after(int* cell) noexcept { delete cell; }
