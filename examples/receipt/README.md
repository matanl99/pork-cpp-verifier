# A library with a receipt

`libgeo` is analysed once, when it is built, and ships a receipt: its
functions' levels and contracts. A program that links the library reads
the receipt instead of trusting the library's functions by name.

Run from this directory with a built Pork:

```sh
mkdir -p build
clang++ -std=c++23 -c -Iinclude -I../../include src/geo.cpp -o build/geo.o
ar rcs build/libgeo.a build/geo.o
../../build/pork --gold --receipt-out=build/libgeo.receipt --receipt-library=build/libgeo.a src/geo.cpp -- -std=c++23 -Iinclude -I../../include
../../build/pork --silver --receipt=build/libgeo.receipt app/main.cpp -- -std=c++23 -Iinclude
```

The library's function is Gold: its postcondition bounds the result to
`0 ... 4294967295`. With the receipt, the program's `trip` adds two such
results without overflow, and Silver proves it:

```
app/main.cpp:3:11: trip: silver: assuming receipt libgeo.a
```

Without the receipt, `trip` calls a function Pork has not seen:

```
app/main.cpp:3:11: trip: not-stone: calls 'span_between' with no definition in the analysed sources (trust it with 'span_between' in a trust file)
```

The receipt names the library file by its SHA-256 and the version of Pork
that wrote it; a changed library or another Pork version is refused. See
[Receipts](../../docs/reference.md#receipts-libraries-analysed-by-pork).
