# HLP-STRSTREAM-1: a legacy char array stream (`std::strstream`)

**When you see it:**

- `not-stone: local variable … has type std::ostrstream (std::ostrstream is polymorphic)`

The same for `std::strstream` and `std::istrstream`, for a parameter of these types or a
reference to one (`has virtual base classes`), and for an expression of them.

**Why:** `std::strstream`, `std::istrstream` and `std::ostrstream` are deprecated since
C++98 ([depr.str.strstreams]) and removed in C++26. Their buffer is a raw `char` array. In
the dynamic form the stream allocates it, and `str()` hands it to the caller, who has to
`freeze(false)` the stream before it is destroyed or the buffer leaks. In the fixed form
the stream writes into the caller's array, which must outlive it, and `str()` is a
pointer into that array, ended by `std::ends` only if the program wrote one. Stone would
have to follow who owns the array and how far it is written. It rejects the types
instead, as a polymorphic class.

**Instead:** a string stream. It owns its `std::string`, `str()` returns a copy, and `<<`
and `>>` are Stone (STN-170, STN-171):

```cpp
// before
std::ostrstream line;
line << "code " << code << std::ends;
std::string text = line.str();
line.freeze(false);

// after
std::ostringstream line;
line << "code " << code;
std::string text = line.str();
```

Read with `std::istringstream` in the same way.

**Not a fix:** a fixed buffer given to the stream (`std::ostrstream line(buf, sizeof buf)`),
or `std::ospanstream` (C++23). Stone supports neither as a stream yet.

**Read more:** STN-170 and STN-171 (streams) in `spec/1_stone.txt`.
