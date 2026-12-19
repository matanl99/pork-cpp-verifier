// std-trust: builtin
#include "records.hpp"

// rules: STN-236
// expect: stone: assuming
void file_away(Archive& a, std::shared_ptr<Ledger> l) { a.held = l; }

// rules: STN-236, STN-88
// expect: stone: assuming
int settle(std::shared_ptr<Ledger> l, const int& amount) {
  l->entries.clear();
  l->entries.shrink_to_fit();
  return amount;
}

// rules: STN-236, STN-88
// expect: stone: assuming
void purge(Archive& a) {
  if (a.held) {
    a.held->entries.clear();
    a.held->entries.shrink_to_fit();
  }
}
