// STN-170: the wide standard streams. Only wide output in this file:
// mixing it with byte output on the standard streams is undefined.
// std-trust: builtin
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>

// rules: STN-170
// expect: stone: assuming output std::wcout
void show_count(int n) { std::wcout << L"count = " << n << L'\n'; }

// rules: STN-170
// expect: stone: assuming output std::wcout
void show_name(const std::wstring& first, std::wstring_view last) { std::wcout << first << L' ' << last << std::endl; }

// Ordinary literals and chars are widened.
// rules: STN-170
// expect: stone: assuming output std::wcerr
void warn_ratio(double r) { std::wcerr << "ratio " << ':' << std::setw(8) << std::fixed << r << L"\n"; }

// rules: STN-170
// expect: stone: assuming output std::wclog
void log_flag(bool on) { std::wclog << std::boolalpha << on << L'\n'; }

// rules: STN-170
// expect: not-stone: inserts a value of type const wchar_t *
void show_pointer(const wchar_t* text) { std::wcout << text << L'\n'; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"show_count", [] { show_count(3); return 0; }},
               {"show_name", [] { show_name(L"Ada", L"Lovelace"); return 0; }},
               {"warn_ratio", [] { warn_ratio(0.25); return 0; }},
               {"log_flag", [] { log_flag(true); return 0; }})
#endif
