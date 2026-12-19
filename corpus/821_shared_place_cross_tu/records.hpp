#pragma once
#include <memory>
#include <vector>

struct Ledger {
  std::vector<int> entries;
  int total = 0;
};

struct Archive {
  std::shared_ptr<Ledger> held;
};

void file_away(Archive& a, std::shared_ptr<Ledger> l);
int settle(std::shared_ptr<Ledger> l, const int& amount);
void purge(Archive& a);
