# What Stone sees

Stone's loan check judges one function at a time. It sees the function and the declarations it
uses. It does not see who calls the function, and it does not see the class behind an
interface. A verdict that looks wrong when you read the whole program is often right for what
Stone sees. This page shows that with one small example,
[examples/what_stone_sees](../examples/what_stone_sees).

## The example

Three functions do the same task: tell a log, and say whether a text starts with "ok".

```cpp
class Log {
public:
    virtual ~Log() = default;
    virtual void write(std::string_view line) = 0;
};

// 1: the view is read after the call
bool after(std::string_view text, Log& log) {
    log.write("checking");
    return text.starts_with("ok");
}

// 2: the view is read before the call
bool before(std::string_view text, Log& log) {
    const bool good = text.starts_with("ok");
    log.write("checked");
    return good;
}

// 3: a copy of one's own is read after the call
bool own_copy(std::string_view text, Log& log) {
    const std::string mine(text);
    log.write("checking");
    return mine.starts_with("ok");
}
```

```
$ pork simple.cpp -- -std=c++23
after: not-stone: loans: calls 'Log::write', which reaches a polymorphic object and may change
  'text[*]' while 'text' borrows it and is used later (changed at line 14, used at line 15)
before: stone
own_copy: stone
```

`after` does not pass `text` to the log. The argument of `write` is the literal `"checking"`.
So how could the call change `text`?

## The program where `after` goes wrong

A `std::string_view` owns nothing. It points into characters that some other object owns. Here
is a log that owns the characters it is given a view into:

```cpp
class Sneaky : public Log {
public:
    std::string buffer = "ok, this message is long enough to live on the heap";
    void write(std::string_view) override { buffer = "the log replaced the message with a longer one of its own"; }
};

int main() {
    Sneaky s;
    std::cout << "after:    " << after(s.buffer, s) << "\n";
    ...
}
```

`after(s.buffer, s)` gets a view into `s.buffer` and the log `s`. The call `log.write(...)`
assigns a longer string to `s.buffer`, which frees the old characters. `text` still points at
them, and `after` reads them on the next line.

```
$ c++ -std=c++23 run.cpp && ./a.out
after:    0
before:   1
own_copy: 1

$ c++ -std=c++23 -fsanitize=address run.cpp && ./a.out
ERROR: AddressSanitizer: heap-use-after-free ...
    ... in after(std::basic_string_view<char>, Log&) simple.cpp:15
```

`after` answers 0 for a text that started with "ok", and the address sanitizer names the read
in `after` as a use of freed memory. `before` and `own_copy` answer 1 with the same log.

With a short text the result is different. When both strings fit in the string's own small
buffer (`"ok"` replaced by `"no"`), nothing is freed. `after` still answers 0, and the address
sanitizer reports nothing. Tests and sanitizers find this error only for some inputs. That is
why Stone decides it from the code.

## What Stone sees, and what it does not

Stone sees `after` and the declaration of `Log`. It does not see `Sneaky`, and it does not see
`main`. The verdict has to hold for every caller and for every class behind `Log`, also the
ones that are written later.

For each call Stone asks two questions:

1. **What does the call reach through its arguments?** Here only a literal. The call cannot
   change `text` this way.
2. **What does the call reach through the object it is called on?** `Log::write` is virtual and
   has no body here. The object behind `log` may hold references to anything outside the
   function, set when it was constructed. It may own the characters behind `text`, as `Sneaky`
   does. Stone cannot rule that out, so it counts the call as a change of everything outside
   the function.

A local variable is not outside the function. The log cannot reach `mine` in `own_copy`, and
in `before` the view is not read after the call. Both are Stone.

A separate class or a narrower interface for the log does not change the answer. An interface
says which functions an object has. It says nothing about which memory the object behind it
reaches.

`--dump-loan-summary=<function>` writes Stone's picture of a function to stderr:

```
$ pork --dump-loan-summary=after simple.cpp -- -std=c++23
loan summary of 'after' at simple.cpp:13
  verdict: rejected: calls 'Log::write', which reaches a polymorphic object and may change ...
  summary: unknown (a call of it changes everything it reaches)
```

## The same with the log as a field

A class that holds the log as a field gets the same verdict. The message also names the field:

```cpp
class Checker {
public:
    explicit Checker(Log& log) : log_(log) {}
    bool as_field(std::string_view text) {
        log_.write("checking");
        return text.starts_with("ok");
    }
private:
    Log& log_;
};
```

```
Checker::as_field: not-stone: loans: calls 'Log::write' on 'log_', which reaches a polymorphic
  object and may change 'text[*]' while 'text' borrows it and is used later
```

## Why the reader of the view is rejected

In the example, `Sneaky` is the class that behaves badly, and `after` is rejected. That can
look like the wrong way round.

The rule is placed where it can be checked one function at a time. Stone could not check a
rule that says "no log may ever change a text that someone holds a view into": it would need
every implementation and every caller in the program, including code that does not exist yet.
The rule "do not read a view after a call that may have changed what it points into" needs
only the function that reads. A function that follows it is safe with every log, also a
`Sneaky` one.

## What to write instead

Each of these is Stone for the function that does the work.

- **Read before the call.** Take what you need from the view first, as `before` does.
- **Take a copy of your own.** `const std::string mine(text);`, as `own_copy` does. A local
  variable is out of the log's reach.
- **Let the parameter own the text.** With `std::string text` as a value parameter the
  function has its own characters from the start:

  ```cpp
  bool owning(std::string text, Log& log) {
      log.write("checking");
      return text.starts_with("ok");
  }
  ```

- **Return a decision and let a shell act on it.** The core function decides and says what
  should be logged. A thin caller, which need not be Stone, does the logging:

  ```cpp
  struct Decision {
      bool good;
      bool log_it;
  };
  Decision decide(std::string_view text) { return Decision{text.starts_with("ok"), true}; }
  ```

  `decide` has no log at all, so there is no call that could change `text`.

The same choices apply to `std::span`, to a reference into a container (`const int& first =
v[0];`), and to an iterator: each borrows storage that another object owns.

## What Stone leaves to Silver

Stone is memory safe except for bounds and empty values. Stone assumes that
an index is in bounds and that a value is there to read. Silver proves
each of these as the precondition of the operation. Each function below
is Stone, and each is not Silver until the caller rules out the case in
the comment:

```cpp
int value(const std::optional<int>& o) { return *o; }              // no value
int first(const std::vector<int>& v) { return v.front(); }          // empty vector
int begin_of(const std::vector<int>& v) { return *v.begin(); }      // begin() == end()
int at(std::span<const int> s, std::size_t i) { return s[i]; }      // i >= size()
```

| Operation | Silver's precondition |
|---|---|
| `*o` on a `std::optional` | `std::optional::operator*`: `has_value()` |
| `v.front()` on a `std::vector` | `std::vector::front`: `!empty()` |
| `*it` on a vector iterator | `std::vector::iterator::operator*`: `it != end()` |
| `s[i]` on a `std::span` | `std::span::operator[]`: `index < size()` |

The same holds for subscripts of `std::vector`, `std::string`, `std::array` and owned C
arrays. A pointer that may be null is different: Stone refuses `*std::get_if<int>(&v)`, and a
dereference of a `T*` parameter becomes `requires non-null 'p'`. [Coverage](coverage.md#memory-and-lifetime)
lists each case with its rules.

## See also

- [HLP-PORT-1](help/HLP-PORT-1.md): the short form of this page, named on the verdict's line.
- [Stone's loan model](stone_model.md): the guarantee and the rules behind it.
- [Quick start for new code](quick_start.md): how to keep ports out of the core.
