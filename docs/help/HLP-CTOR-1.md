# HLP-CTOR-1: the object under construction handed to a port

**When you see it:**

- `not-stone: passes the object under construction or destruction to the dispatching call
  'ICtorState::enter'`, at the constructor or destructor

**Why:** while a constructor runs, the object is not finished: fields after the current one are
not set, and a virtual call on it reaches the class being constructed, not a derived one. A
dispatching call (`state.enter(*this)`) goes to an implementation pork does not know here, and
that implementation may call back into the object as if it were finished. The same holds in a
destructor, where parts are already gone (STN-115). The rule is the same whether the object goes
to the call directly or through a function that hands it on.

**Instead:** construct first, then hand the object over in a member function that the owner calls
once construction is done. Do the same before destruction.

```cpp
// before
class Machine : public IMachine {
 public:
  explicit Machine(IState& s) : s_(s) { s_.enter(*this); }
  ...
};

// after
class Machine : public IMachine {
 public:
  explicit Machine(IState& s) : s_(s) {}
  void start() { s_.enter(*this); }
  void finish() { s_.exit(*this); }
  ...
};
// Machine m{idle}; m.start(); ... m.finish();
```

`start()` is an ordinary member function: the call is a dispatch on a finished object
(`assuming dispatch IState::enter`), and the constructor is Stone again.

The caller in the last line is a composition root (STN-188): `idle` is a local declared on its
own before `m`. With the state as a reference parameter of the caller, `Machine m{s};` is
rejected by that rule instead; make the machine where its states are made.

**Not a fix:** a trust entry for the constructor or for the interface.

**See also:** STN-51, STN-115, C++ Core Guidelines C.50 (a factory function when work after
construction must not be forgotten).
