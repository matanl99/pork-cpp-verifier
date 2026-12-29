# HLP-LOCALE-1: a change of the global locale (`std::setlocale`)

**When you see it:**

- `not-stone: calls 'setlocale' with no definition in the analysed sources`

**Why:** `std::setlocale` changes, or with a null pointer reads, the C locale of the whole
program. Every locale-dependent function reads that state in every thread: the `<cctype>`
classifiers, `std::strtod`, `std::printf` and the multibyte conversions. A change races
with each of them ([clocale.data.races]). The name it returns points into storage of the
library, which the next call may overwrite. The call has no effect that a local check can
see. Neither its failure (a null pointer) nor a later reset is something a reader may
assume. Stone has no model of this state. It leaves `std::setlocale` untrusted.

**Instead:** set the locale once, at the program's edge (in `main`, before any other
thread starts), and keep the code you want Stone free of it. Pass in whatever it should
know, such as the decimal separator, as an argument:

```cpp
// before
int price_in_local_style(int cents) {
  std::setlocale(LC_ALL, "en_US.utf8");
  ...
}

// after: main sets the locale, the Stone code never touches it
int price_shown(int cents) {
  std::ostringstream text;
  text << cents / 100 << '.' << cents % 100;
  return static_cast<int>(text.str().size());
}
```

A C++ stream keeps its own `std::locale` (the classic one, unless `std::locale::global`
changed it), so `std::setlocale` does not change what `<<` prints.

**Not a fix:** trusting `std::setlocale` in a trust file. The function then counts as
Stone, but the change is still a change of shared state. While any analysed function
changes the locale, no `std::async` call is Stone (STN-190 (e)).

**Read more:** STN-23 (transitive Stone) and STN-190 (e) in `spec/1_stone.txt`.
