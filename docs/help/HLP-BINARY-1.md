# HLP-BINARY-1: reading or writing a binary file

**When you see it:**

- `not-stone: calls 'read' on input stream …`
- `not-stone: calls 'get' on input stream …`
- `not-stone: calls 'seekg' on input stream …`
- `not-stone: calls 'write' on output stream …`
- `not-stone: calls 'put' on output stream …`
- `not-stone: expression of type std::istreambuf_iterator<char> …`
- `not-stone: … has type pos_type …std::fpos<__mbstate_t>…`

**Why:** Stone reads a stream only through `>>` and `std::getline`, and writes one only
through `<<` (STN-170, STN-171). These fill named places of known type, so a failed read
leaves them as they were and nothing points into the stream afterwards. `read` and `write`
take a `char*` and a count that Stone cannot tie to the buffer. An iterator over the
stream's buffer is a view of the stream. The position from `tellg` is a `std::fpos`, which
holds a union in libstdc++.

**Instead:** read the bytes one at a time with `>>` after `std::noskipws`. Without it, `>>`
skips whitespace bytes. Count them in the loop instead of asking for the size first, and
stop at a limit. Write each byte back with `<<`:

```cpp
// before
std::ifstream in(name, std::ios::binary | std::ios::ate);
auto size = in.tellg();
std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
in.seekg(0);
in.read(reinterpret_cast<char*>(bytes.data()), size);

// after
std::optional<std::vector<unsigned char>> read_file(const std::string& name, std::size_t limit) {
  std::ifstream in(name, std::ios::binary);
  if (!in.is_open()) return std::nullopt;
  in >> std::noskipws;
  std::vector<unsigned char> out;
  char c = 0;
  while (in >> c) {
    if (out.size() == limit) return std::nullopt;  // longer than the limit
    out.push_back(static_cast<unsigned char>(c));
  }
  if (!in.eof()) return std::nullopt;  // stopped for another reason than the end
  return out;
}

bool write_file(const std::string& name, std::span<const unsigned char> bytes) {
  std::ofstream out(name, std::ios::binary);
  for (unsigned char b : bytes) out << static_cast<char>(b);
  out.close();
  return !out.fail();
}
```

Both are Stone. `char c` is initialised because a failed read leaves it as it was (STN-171).
The loop reads every byte, also zero and whitespace bytes. With clang at `-O2` it is about
eight times slower than one `read` (a 50 MB file in 0.3 s): fine at the edge of a program,
not in a loop over many files.

**Not a fix:** `std::getline(in, s, '\0')` is Stone too, but it stops at the first zero
byte. `in.unsetf(std::ios::skipws)` is not a stream call that Stone accepts; write
`in >> std::noskipws`.

**See also:** STN-170, STN-171, [quick start](../quick_start.md) section 2 (I/O at the edge).
