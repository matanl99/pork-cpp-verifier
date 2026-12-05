// P-49 (STN-29 c): formatsträngen i std::format är en consteval
// std::format_string från en vanlig literal. Den lånar bara literalens
// statiska lagring och körs inte när programmet körs.

#include <format>
#include <string>

// rules: STN-29
// expect: stone: assuming std::format
std::string number(int n) { return std::format("n = {}", n); }

// rules: STN-29
// expect: stone: assuming std::format
std::string pair_of(int a, int b) { return std::format("({}, {})", a, b); }

// rules: STN-29
// expect: stone: assuming std::format
std::string no_arguments() { return std::format("klart"); }

// rules: STN-29
// expect: stone: assuming std::format, std::operator+
std::string caller(int n) { return number(n) + no_arguments(); }

// En bred literal är inte vanlig (STN-29 c gäller bara vanliga literaler).
// rules: STN-29
// expect: not-stone: expression of type const wchar_t[7] (StringLiteral)
std::wstring wide(int n) { return std::format(L"n = {}", n); }
