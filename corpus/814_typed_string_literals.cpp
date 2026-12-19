// std-trust: builtin
//
// Wide, UTF-8, UTF-16 and UTF-32 literals given to std::basic_string and
// std::basic_string_view of their own character type (STN-229).

#include <string>
#include <string_view>

// rules: STN-229
// expect: stone: assuming
int wide_string() {
  std::wstring w = L"abc";
  return w.size() == 3 && w[1] == L'b';
}

// Two code units for one code point.
// rules: STN-229
// expect: stone: assuming
int utf8_string() {
  std::u8string u = u8"å";
  return u.size() == 2;
}

// rules: STN-229
// expect: stone: assuming
int utf8_view() {
  std::u8string_view v = u8"å";
  return v.size() == 2;
}

// rules: STN-229
// expect: stone: assuming
int utf16_and_utf32() {
  std::u16string u = u"ab";
  std::u32string t = U"ab";
  return static_cast<int>(u.size() + t.size());
}

// rules: STN-229
// expect: stone: assuming
int wide_members_and_operators() {
  std::wstring w(L"ab");
  w += L"c";
  return w == L"abc" && w.find(L"b") == 1;
}

// The view borrows the literal's static array.
// rules: STN-229
// expect: stone: assuming
std::wstring_view wide_view_returned() {
  std::wstring_view v = L"ab";
  return v;
}

// A view of a string borrows the string.
// rules: STN-229, STN-10
// expect: not-stone: loans: returns a loan of 'w[*]', which does not outlive the function
std::wstring_view wide_view_of_local() {
  std::wstring w = L"ab";
  return w;
}

// rules: STN-229, STN-62
// expect: not-stone: loans: changes 'w' while 'v' borrows 'w[*]'
int wide_view_after_growth() {
  std::wstring w = L"ab";
  std::wstring_view v = w;
  w += L"cdefgh";
  return static_cast<int>(v.size());
}

void takes_wide(const wchar_t* p);

// Not to an own function.
// rules: STN-229
// expect: not-stone: unsupported cast: ArrayToPointerDecay
void wide_to_own_function() { takes_wide(L"ab"); }
