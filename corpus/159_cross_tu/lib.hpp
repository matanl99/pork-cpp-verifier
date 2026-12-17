// Functions defined in defs.cpp and mid.cpp, called from callers.cpp.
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
const int& first_of(const std::vector<int>& a, const std::vector<int>& b);
void add_to(int& x, const int& y);
void touch_unchecked(std::vector<int>& v);
void touch_twice(std::vector<int>& v);

// Defined and explicitly instantiated in defs.cpp only.
template <class T>
void touch_each(std::vector<T>& v);
template <class T>
void grow_each(std::vector<T>& v);
extern template void touch_each<int>(std::vector<int>& v);

struct Box {
  std::unique_ptr<R> p;
  void drop();
  void fill();
  int get() const;
};
