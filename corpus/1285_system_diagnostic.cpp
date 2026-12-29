// std-trust: builtin
// Static analysis only. No commands are run.
#include <cstdlib>

// rules: STN-23
// expect: not-stone: calls 'system' with no definition in the analysed sources (a null argument queries command processor availability, other arguments may execute external commands)
int probe() { return std::system(nullptr); }

// rules: STN-23
// expect: not-stone: calls 'system' with no definition in the analysed sources (a null argument queries command processor availability, other arguments may execute external commands)
int literal() { return std::system(""); }

// rules: STN-23
// expect: not-stone: calls 'system' with no definition in the analysed sources (a null argument queries command processor availability, other arguments may execute external commands)
int dynamic(const char* command) { return std::system(command); }

namespace app {
int system(int);

// rules: STN-23
// expect: not-stone: calls 'app::system' with no definition in the analysed sources (trust it with 'app::system' in a trust file)
int unrelated() { return app::system(1); }
}
