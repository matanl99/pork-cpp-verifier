# HLP-CRTP-1: a cast of *this to the derived class

**When you see it:**

- `not-stone: casts *this to its derived class (every Sized<Box> is a Box (CRTP)), but 'Fake'
  derives from it`
- `not-stone: unsupported cast: BaseToDerived of *this (a derived class through its base, as in
  CRTP)`

**Why:** `static_cast<const D&>(*this)` is defined only when the object really is a `D`
([expr.static.cast]/2). In a CRTP base `B = Base<D>` Stone accepts it under a closed world, the
assumption `every B is a D (CRTP)`: no other class derives from `B`, no `B` is made on its own
(a variable, a copy that slices, an element of a container), and `B`'s constructors and
destructor, which run while there is no `D`, use `*this` only for its fields (STN-7). The first
message names what breaks that. The second is a cast to a class that is not a type argument of
the base, which Stone does not follow.

**Instead:** remove what breaks the closed world, or use an explicit object parameter (C++23
deducing this). The call passes the object it is made on, of its own class, so no cast and no
assumption are needed.

```cpp
// before: Odd is a Shape<Square> that is no Square
template <class D> struct Shape {
  int area_plus_one() const { return static_cast<const D&>(*this).area() + 1; }
};
struct Square : Shape<Square> { int side = 2; int area() const { return side * side; } };
struct Odd : Shape<Square> {};

// after
struct Shape {
  int area_plus_one(this const auto& self) { return self.area() + 1; }
};
struct Square : Shape { int side = 2; int area() const { return side * side; } };
```

**Not a fix:** a trust entry for the base class's function.

**See also:** STN-7.
