# HLP-STREAMBUF-1: a stream buffer of your own

**When you see it:**

- `not-stone: member of non-object type CountingSink (CountingSink has base std::basic_streambuf<char> …)`

The same for a class derived from `std::stringbuf`, `std::filebuf`, `std::syncbuf`,
`std::spanbuf` or `std::strstreambuf`.

**Why:** a stream buffer is driven from inside the standard library. `sputc`, `<<` and
`>>` call your `overflow`, `underflow`, `sync` or `seekoff` through a virtual call,
whenever the library decides to. They call it inside a sentry object, and
an exception there becomes `badbit` ([ostream.formatted.reqmts]). The overrides work on
the get and put areas, which are three raw `char*` each (`setp`, `pbump`, `gptr`). Those
pointers point into a buffer that the class, its base or the caller owns, and `setbuf`
can swap that buffer at any time. Stone would have to check every override against
every call the library may make, and follow loans through those pointers. It accepts
only the streams of STN-170 and STN-171, which own their buffers.

**Instead:** let the code write to a `std::ostream&` parameter (or read from a
`std::istream&`). The caller passes a `std::ostringstream`, a `std::ofstream` or
`std::cout`, and works with what it holds afterwards:

```cpp
// before: a buffer that counts what it is given
struct CountingSink : std::streambuf {
  int written = 0;
  int_type overflow(int_type c) override { ++written; return c; }
};

// after: write to a stream, count the text the caller collected
void write_report(std::ostream& out, int total) { out << "total " << total; }

std::ostringstream text;
write_report(text, 42);
std::size_t written = text.str().size();
```

**Not a fix:** marking the class `final` or defining every virtual function. The library
still calls the overrides from its own code, and they still work on the raw buffer
pointers.

**Read more:** STN-170 and STN-171 (streams) in `spec/1_stone.txt`.
