// En tredje enhet: funktioner som anropar de i defs.cpp. Två steg bort ger
// den här enhetens egen sammanfattning, där anropet till defs.cpp räknas som
// att det kan tömma (ingen definition här).
#include "lib.hpp"

// rules: STN-89
// expect: stone: assuming
void touch_then_drop(std::unique_ptr<int>& p) {
  touch(p);
  drop(p);
}

// rules: STN-89
// expect: stone: assuming
void touch_twice(std::unique_ptr<int>& p) {
  touch(p);
  touch(p);
}
