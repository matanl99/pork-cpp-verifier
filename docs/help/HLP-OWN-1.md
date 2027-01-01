# HLP-OWN-1: new and delete

**When you see it:**

- `not-stone: new-expression outside the initializer of an owning field (STN-106)`
- `not-stone: calls 'operator new' with no definition in the analysed sources, which is not trusted: use
  std::make_unique, std::vector or another owner type, or name 'operator new' and 'operator delete' (or their []
  forms) in a trust file (STN-24)`, also for `operator delete` and the `[]` forms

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

An array from `new int[n]` becomes `std::make_unique<int[]>(n)` in the function that uses it,
or a `std::vector<int>(n)` when the elements go elsewhere, because a vector knows its size
([HLP-UARRAY-1](HLP-UARRAY-1.md)).

**Not a fix:** a trust entry for the function. The built-in trust list leaves `operator new` and
`operator delete` out on purpose: naming them in your own trust file is a choice to own objects by hand,
which the verdict then reports as the assumptions `operator new` and `operator delete`.

**See also:** STN-69, STN-106, [quick start](../quick_start.md) section 3.
