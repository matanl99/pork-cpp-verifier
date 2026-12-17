# HLP-CRTP-1: a cast of *this to the derived class

**When you see it:**

- `not-stone: unsupported cast: BaseToDerived of *this (a derived class through its base, as in
  CRTP)`

**Why:** `static_cast<const D&>(*this)` is defined only when the object really is a `D`
([expr.static.cast]/2). A base class of the curiously recurring template pattern cannot know
that: `Base<D> b; b.run();`, or a class that derives from `Base<Other>`, makes the cast
undefined, and Stone does not follow every class that could do so.

**Instead:** an explicit object parameter (C++23 deducing this). The call passes the object it
is made on, of its own class, so no cast is needed. Stone checks each instance as a function
whose first parameter is the object (STN-7).

```cpp
// before
template <class D> struct Shape {
  int area_plus_one() const { return static_cast<const D&>(*this).area() + 1; }
};
struct Square : Shape<Square> { int side = 2; int area() const { return side * side; } };

// after
struct Shape {
  int area_plus_one(this const auto& self) { return self.area() + 1; }
};
struct Square : Shape { int side = 2; int area() const { return side * side; } };
```

**Not a fix:** a trust entry for the base class's function.

**See also:** STN-7.
