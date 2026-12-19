// The header of a small library for tests/check_receipt.py (STN-228).
#pragma once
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

}  // namespace tally
