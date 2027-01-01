// STN-270: with <new>, the library's operator delete is a system
// declaration; still no allocation.
#include <new>

// rules: STN-270
// expect: stone: assuming operator delete; requires exclusive ownership of the first argument
// expect-allocates: nothing
void give_back_declared(int* cell) noexcept { delete cell; }
