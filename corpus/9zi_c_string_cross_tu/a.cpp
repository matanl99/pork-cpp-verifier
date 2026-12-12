// STN-170 across translation units: the callee (b.cpp) needs a C string; the
// callers here see only its declaration.
// std-trust: builtin
#include <string>
#include <array>

void show_label(const char* label);
void relay_label(const char* label);

// rules: STN-170
// expect: stone: assuming output std::cout
void labelled() { show_label("ready"); }

// rules: STN-170
// expect: stone: assuming output std::cout
void relayed(const std::string& s) { relay_label(s.c_str()); }

// rules: STN-170
// expect: not-stone: argument 1 of the call to 'show_label' must be a C string
void from_bytes(const std::array<char, 4>& v) { show_label(v.data()); }

// rules: STN-170
// expect: not-stone: argument 1 of the call to 'relay_label' must be a C string
void relayed_bytes(const std::array<char, 4>& v) { relay_label(v.data()); }
