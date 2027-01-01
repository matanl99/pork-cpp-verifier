// STN-270: a unit that declares a global operator delete of its own may
// have it replaced in a unit outside the run, and the library's sized form
// calls the unsized one ([new.delete.single]). No form is the library's
// there: the call stays a trusted call that may allocate.
void operator delete(void* storage) noexcept;

// rules: STN-270
// expect: stone: assuming operator delete; requires exclusive ownership of the first argument
// expect-allocates: operator delete(void *, __size_t) (may be the program's own) at
void drop_one(int* cell) noexcept { delete cell; }
