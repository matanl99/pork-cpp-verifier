#include <cstdlib>
__attribute__((noreturn)) void stop(); int caller() { stop(); return 1; } int falls(int x) { if (x) return 1; stop(); }
void ordinary();
[[noreturn]] void terminate_now();
static void separate() __attribute__((noreturn));
static void separate() { std::abort(); }
void use_ordinary() { ordinary(); }
void throwing() { terminate_now(); }
void throwing_local() { separate(); }
