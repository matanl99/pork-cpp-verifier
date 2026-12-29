# HLP-FILE-1: a C stream handle (`FILE*`)

**When you see it:**

- `not-stone: local variable … has type std::FILE *`

The same for a parameter of that type, a field of that type in a parameter's class, and an
expression of it (`expression of type FILE *`).

**Why:** a `FILE*` from `std::fopen` or `std::tmpfile` is a handle to a stream that the
program has to close exactly once. The pointer may be null when the open failed. After
`std::fclose` it is invalid: any use of it, a second `fclose` included, is undefined
behaviour ([c.files], C 7.21.3). A copy of the pointer is closed with it. Stone follows
loans and owners, not whether a handle is still open, so it rejects the type rather than
accept a use after close that no check would see. A `std::unique_ptr<std::FILE, …>` with
`std::fclose` as its deleter is rejected too, because `FILE` is not a value type.

**Instead:** use a file stream. It closes itself, a failed open leaves it in a state you can
test, and `>>`, `<<`, `std::getline` and `put` are Stone (STN-170, STN-171):

```cpp
// before
int first_byte(const char* name) {
  std::FILE* f = std::fopen(name, "r");
  if (f == nullptr) return -1;
  int c = std::fgetc(f);
  std::fclose(f);
  return c;
}

// after
std::optional<char> first_byte(const std::string& name) {
  std::ifstream in(name, std::ios::binary);
  in >> std::noskipws;
  char c = 0;
  if (!(in >> c)) return std::nullopt;
  return c;
}
```

**Not a fix:** `std::unique_ptr<std::FILE, decltype(&std::fclose)>` (rejected as above),
or keeping the handle in a field or a global (a handle that outlives the function is
still a handle that Stone cannot follow).

**Read more:** STN-170 and STN-171 (file streams) in `spec/1_stone.txt`;
[HLP-BINARY-1](HLP-BINARY-1.md) for bytes rather than text.
