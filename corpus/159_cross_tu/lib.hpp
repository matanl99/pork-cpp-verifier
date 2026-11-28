// Funktioner som definieras i defs.cpp och anropas från callers.cpp.
#pragma once
#include <memory>
#include <vector>

struct R {
  int v;
};

int sum(const std::vector<int>& v);
const int& at0(const std::vector<int>& v);
void touch(std::vector<int>& v);
void grow(std::vector<int>& v);

struct Box {
  std::unique_ptr<R> p;
  void drop();
  void fill();
  int get() const;
};
