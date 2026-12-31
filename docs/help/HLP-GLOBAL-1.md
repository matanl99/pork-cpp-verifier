# HLP-GLOBAL-1: state in a global

**When you see it:**

- `not-stone: uses variable 'counter' with static storage`
- `not-stone: side effect inside expression: ++ (… 'counter' is not a local variable)`

**Why:** a mutable global is a hidden input and output. The signature no longer says what the
function reads and changes (STN-22, STN-20).

**Instead:** pass the state as a parameter.

```cpp
// before
int counter = 0;
int next_id() { return ++counter; }

// after
struct Ids { int last = 0; };
int next_id(Ids& ids) { ids.last += 1; return ids.last; }
```

Constants may stay global as `constexpr`, or `const` with a constant initializer.
An object with no state, such as a captureless lambda (`auto show = [](int x) { ... };`) or
`std::placeholders::_1`, may stay global too, const or not.

**Not a fix:** a trust entry for the global or for the functions that use it.

**See also:** STN-22, STN-99, [quick start](../quick_start.md) section 3.
