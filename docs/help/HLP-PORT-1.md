# HLP-PORT-1: a view read after a call on a port

**When you see it:**

- `not-stone: loans: calls 'Log::write', which reaches a polymorphic object and may change
  'text[*]' while 'text' borrows it and is used later`
- `not-stone: loans: calls 'Log::write' on 'log_', which reaches a polymorphic object and may
  change 'text[*]' while 'text' borrows it and is used later`, when the port is a field

**Why:** `text` is a view (`std::string_view`, `std::span`, a reference into a container, an
iterator): it points into storage that another object owns. `Log::write` is virtual, and the
class behind `Log` is not known here. That object may hold a reference to the owner of the
storage and change it, also when `text` is not an argument of the call. The view would then
point at freed memory (STN-54). The verdict has to hold for every class behind the port and for
every caller, so the function that reads the view is the one rejected.

**Instead:** read the view before the call, or read a copy of your own after it.

```cpp
// before
bool starts_ok(std::string_view text, Log& log) {
  log.write("checking");
  return text.starts_with("ok");
}

// after: read first
bool starts_ok(std::string_view text, Log& log) {
  const bool good = text.starts_with("ok");
  log.write("checked");
  return good;
}

// after: a copy of one's own
bool starts_ok(std::string_view text, Log& log) {
  const std::string mine(text);
  log.write("checking");
  return mine.starts_with("ok");
}
```

A parameter that owns the text (`std::string text`) also works, and so does a function that
only decides and leaves the call on the port to its caller.

**Not a fix:** a separate class or a narrower interface for the port. An interface says which
functions an object has, not which memory the object behind it reaches.

**See also:** STN-54, STN-52, [what Stone sees](../what_stone_sees.md) for the program where
this goes wrong, [quick start](../quick_start.md).
