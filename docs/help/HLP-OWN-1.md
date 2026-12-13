# HLP-OWN-1: new and delete

**When you see it:**

- `not-stone: new-expression outside the initializer of an owning field (STN-106)`

**Why:** with `new` and `delete` the program owns the object by hand. A path that misses the
`delete`, or deletes twice, is easy to write and hard to see (STN-106, STN-69).

**Instead:** let an owner do it: `std::make_unique`, or a container.

```cpp
// before
Node* n = new Node{};
int v = n->v;
delete n;

// after
auto n = std::make_unique<Node>();
int v = n->v;
```

Many objects of one kind belong in a `std::vector<Node>`, not in separate allocations.

**Not a fix:** a trust entry for the function.

**See also:** STN-69, STN-106, [quick start](../quick_start.md) section 3.
