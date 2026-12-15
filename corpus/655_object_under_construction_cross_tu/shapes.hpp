#pragma once

// STN-115 across translation units: classes whose constructors and
// destructors (ctors.cpp) hand *this to functions defined in lib.cpp and
// chain.cpp. What those functions do with the object comes from their
// summaries in their own units.

struct Port {
  // rules: STN-52
  // expect: stone
  virtual ~Port() = default;
  virtual unsigned get() const = 0;
};

struct Observer {
  virtual ~Observer() = default;
  virtual void notify(const Port& p) = 0;
};

// lib.cpp
unsigned read(const Port& p);
unsigned read_twice(const Port& p);
unsigned size_only(const Port& p);
unsigned tell(const Port& p, Observer& o);
unsigned ping(const Port& p, unsigned n);
unsigned pong(const Port& p, unsigned n);
// chain.cpp
unsigned forward(const Port& p);
unsigned safe_forward(const Port& p);
// defined nowhere
unsigned nowhere(const Port& p);

// A final overrider of get() in the class itself, defined in the header.
struct Fixed final : Port {
  unsigned cached;
  Fixed();
  ~Fixed() override;
  // rules: STN-52
  // expect: stone
  unsigned get() const override { return 7; }
};

// A final overrider defined in another unit (lib.cpp).
struct Counted final : Port {
  unsigned cached;
  Counted();
  unsigned get() const override;
};

// get() is defined, but calls a function that is pure in the class.
struct Layered : Port {
  unsigned cached;
  Layered();
  virtual unsigned base() const = 0;
  unsigned get() const override;  // lib.cpp: return base() + 1;
};

struct Pure : Port {
  unsigned cached;
  Pure();
  ~Pure() override;
};

struct Member : Port {
  unsigned cached;
  Member();
  unsigned helper() const;  // lib.cpp: calls get()
};
