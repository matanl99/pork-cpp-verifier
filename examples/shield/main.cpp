#include <pork/annotations.hpp>

int answer();

int main() {
  PORK_POST(int result, result == 0);
  return answer();
}
