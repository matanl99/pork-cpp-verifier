// STN-170: wide and byte output on the standard streams in one
// program follow the C rules for a FILE's orientation; byte output on a
// wide-oriented stream is undefined. The wide side is rejected. stdout and
// stderr are separate FILEs: wide output to stderr next to byte output to
// stdout only is fine.
#include <cstdio>
#include <iostream>

// rules: STN-170
// expect: not-stone: writes to a wide standard stream while
void banner() { std::wcout << L"== report ==" << L'\n'; }

// rules: STN-170
// expect: stone: assuming output std::wcerr
void warn(int line) { std::wcerr << L"bad line " << line << L'\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout
void total(int n) { std::cout << "total " << n << '\n'; }

// rules: STN-170
// expect: stone: assuming output printf
void footer(int pages) { std::printf("%d pages\n", pages); }

// rules: STN-170
// expect: not-stone: calls non-stone 'banner'
void report(int n) {
  banner();
  total(n);
}
