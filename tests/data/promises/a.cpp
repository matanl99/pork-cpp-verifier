#include <cstdlib>
void stop() {}
void ordinary() {}
void terminate_now() { std::abort(); }
static void separate() {}
void normal_local() { separate(); }
