# HLP-REFFIELD-1: a reference as a field

**When you see it:**

- `not-stone: local variable 'l' has type Logger (field 'out' of Logger has type
  std::vector<std::string> &)`, at the function that creates or uses the object

**Why:** a reference is not a value (STN-3). The object may outlive what the field refers to,
and the loan is hidden in the field instead of visible at the call.

**Instead:** pass the object as a parameter to each call that needs it.

```cpp
// before
struct Logger {
  std::vector<std::string>& out;
  void log(const std::string& s) { out.push_back(s); }
};

// after
struct Logger {
  void log(std::vector<std::string>& out, const std::string& s) const {
    out.push_back(s);
  }
};
```

The loan is now visible at each call (`logger.log(lines, "x")`) and lasts only for that
call.

**Not a fix:** a trust entry for the class.

**See also:** STN-3, STN-14, [quick start](../quick_start.md) section 3.
