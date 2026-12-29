// std-trust: builtin
// STN-170: nested temporary copies of std::locale::classic() observed by
// equality and name(), with parentheses and with braces.
#include <locale>
#include <string>

using Loc = std::locale;

// rules: STN-170
// expect: stone
bool twice_copied() { return Loc::classic() == Loc(Loc(Loc::classic())); }

// rules: STN-170
// expect: stone
bool copied_on_the_left() { return Loc(Loc(Loc::classic())) == Loc::classic(); }

// rules: STN-170
// expect: stone: type std::basic_string
std::string copied_name() { return Loc(Loc(Loc::classic())).name(); }

// rules: STN-170
// expect: stone
bool braced_copies() { return Loc{Loc::classic()} == Loc{Loc{Loc::classic()}}; }

// rules: STN-170
// expect: stone: type std::basic_string
std::string mixed_name() { return Loc{Loc(Loc::classic())}.name(); }

// --- Rejected ---

// The global locale, read by the default constructor.
// rules: STN-170
// expect: not-stone: expression of type const std::locale
bool copied_global() { return Loc(Loc(Loc())) == Loc::classic(); }

// rules: STN-170
// expect: not-stone: expression of type const std::locale
bool braced_global() { return Loc{Loc{}} == Loc::classic(); }

// A named locale may throw when it is made.
// rules: STN-170
// expect: not-stone: expression of type const std::locale
bool copied_by_name() { return Loc(Loc(Loc("C"))) == Loc::classic(); }
