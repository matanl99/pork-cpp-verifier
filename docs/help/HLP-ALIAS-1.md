# HLP-ALIAS-1: the same object twice

**When you see it:**

- `not-stone: loans: operands 's' and 's.items[*]' of the call to 'update' may be the same
  object and one is changed`

**Why:** the called function changes one argument and reads the other. If both reach the same
object, the read may see a half-written value, or a reference into a container may dangle
when the container grows (STN-62).

**Instead:** copy the value that is only read, or pass two separate objects.

```cpp
// before
update(s, s.items[0]);

// after
const Item first = s.items[0];
update(s, first);
```

**Not a fix:** a trust entry for the called function.

**See also:** STN-62, [Stone's loan model](../stone_model.md),
[quick start](../quick_start.md) section 3.
