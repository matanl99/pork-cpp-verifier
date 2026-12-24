#include <pork/annotations.hpp>

int answer() {
  PORK_POST(int result, result == 0);
  return 0;
}
