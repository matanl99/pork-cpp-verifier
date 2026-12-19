// STN-236 across translation units: the callees (lib.cpp) change the object
// behind a std::shared_ptr<Ledger> through their own owners; the summaries
// carry those writes, so the callers here see them without the bodies.
// std-trust: builtin
#include "records.hpp"

// rules: STN-236, STN-62
// expect: not-stone: loans: operand 'l[*].entries[*]' of the call to 'settle' may be changed by the call through another owner
int settle_own_entry() {
  auto l = std::make_shared<Ledger>();
  l->entries = {4, 5};
  return settle(l, l->entries[0]);
}

// rules: STN-236
// expect: not-stone: loans: changes 'a.held[*].entries' while 'first' borrows 'l[*].entries[*]'
int purge_after_reference() {
  auto l = std::make_shared<Ledger>();
  l->entries = {4, 5};
  const int& first = l->entries[0];
  Archive a;
  file_away(a, l);
  purge(a);
  return first;
}

// rules: STN-236
// expect: stone: assuming
int purge_after_copy() {
  auto l = std::make_shared<Ledger>();
  l->entries = {4, 5};
  int first = l->entries[0];
  Archive a;
  file_away(a, l);
  purge(a);
  return first;
}
