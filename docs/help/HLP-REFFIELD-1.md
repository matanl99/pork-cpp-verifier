# HLP-REFFIELD-1: a reference to a port as a field

**When you see it:**

- `not-stone: local variable 'l' has type Logger (field 'out' of Logger has type Sink & (Sink is
  polymorphic))`, at the function that creates the object

**Why:** a reference field to a value type is a loan (STN-158): a local object of the class holds
it, and the loan model follows what it refers to. A reference to something that is not a value
type (a polymorphic class, a port, a stream) is not a loan. A class with such a field is an object
type (STN-3, STN-53): a function may get it as a parameter, but cannot create it as a local.

**Instead:** pass the port as a parameter to each call that needs it.

```cpp
// before
struct Logger {
  Sink& out;
  void log(const std::string& s) { out.put(s); }
};

// after
struct Logger {
  void log(Sink& out, const std::string& s) const { out.put(s); }
};
```

The port is now visible at each call (`logger.log(sink, "x")`) and is used only for that call.
A field `std::vector<std::string>& out` needs no change: a local `Logger l{lines};` holds the
loan of `lines`.

**Not a fix:** a trust entry for the class.

**See also:** STN-3, STN-14, STN-53, STN-158, [quick start](../quick_start.md) section 3.
