// The header of a small library for tests/check_receipt.py (STN-228).
#pragma once
#include <string>
#include <vector>

namespace tally {

struct Sink {
  virtual void put(int x) = 0;
  virtual ~Sink() = default;
};

int add(int a, int b);
int drain(std::vector<int>& v, const int& keep);
int send_first(Sink& s, const std::vector<int>& v);
int remember(const int& x);
int first_of(int a, int b);
void split(int x, int& hi, int& lo);
int read_at(const int* p);
int sum_to(int n);
int alternating();
// Reads a local std::istringstream (STN-171).
int first_number(const std::string& text);

// STN-234: a function pointer parameter whose targets are not known.
using Op = int (*)(int);
int apply(Op op, int x);
int halve(int x);
int checked(int x);
// Dispatches to a class of the library's own unnamed namespace.
int square_area();

// Keeps a reference to the vector itself, not to its elements.
struct Box {
  const std::vector<int>& v;
  explicit Box(const std::vector<int>& x);
  int first() const;
};

// STN-188: services a program makes as composition roots over a Sink.
// Feeder's constructor only binds the port; Starter's also calls it.
struct Service {
  virtual ~Service() = default;
};
class Feeder final : public Service {
 public:
  explicit Feeder(Sink& s);
  void feed(int x);

 private:
  Sink& sink_;
};
class Starter final : public Service {
 public:
  explicit Starter(Sink& s);
  void feed(int x);

 private:
  Sink& sink_;
};

}  // namespace tally
