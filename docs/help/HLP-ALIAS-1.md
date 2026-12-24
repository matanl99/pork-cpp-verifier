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

When the operands are `*this` and `characters viewed by c.text`, the
`std::string_view` in the cursor borrows characters that might belong to the
receiver. A recursive call that grows the receiver's buffer could invalidate
the view even if the cursor itself stays in place. The same check applies
when Pork cannot prove that the two are separate.

Pass the text by value as a separate `std::string_view` and the position
by reference, for example `parse(text, pos, depth + 1)`. Make sure the input
storage stays alive and separate from any buffer that the parser changes.

**Not a fix:** a trust entry for the called function.

**See also:** STN-62, [Stone's loan model](../stone_model.md),
[quick start](../quick_start.md) section 3.
