// The ports and services of a hexagonal program, whose constructors are
// defined in services.cpp; roots.cpp only sees their declarations.
#pragma once

struct Source {
  // rules: STN-188
  // expect: stone
  virtual ~Source() = default;
  virtual int take() = 0;
};
struct Job {
  // rules: STN-188
  // expect: stone
  virtual ~Job() = default;
  virtual int run(int x) = 0;
};

struct Counter final : Source {
  int next = 1;
  // rules: STN-188
  // expect: stone
  int take() override {
    next += 1;
    return next;
  }
};

// Only binds its port.
class Plain final : public Job {
 public:
  explicit Plain(Source& in);
  int run(int x) override;

 private:
  Source& in_;
};

// Also reads through the port while it is made.
class Primed final : public Job {
 public:
  explicit Primed(Source& in);
  int run(int x) override;

 private:
  Source& in_;
  int first_;
};

// Declared only: no definition in the analysed sources.
class Hidden final : public Job {
 public:
  explicit Hidden(Source& in);
  int run(int x) override;

 private:
  Source& in_;
};
