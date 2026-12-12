#pragma once
#include <memory>
#include <vector>

struct Gauge {
  int level = 0;
  std::vector<int> readings;
};

int peek(const std::shared_ptr<Gauge>& g);
void drop(std::shared_ptr<Gauge>& g);
void remember(std::vector<std::shared_ptr<Gauge>>& store, std::shared_ptr<Gauge> g);
std::shared_ptr<Gauge> fresh_gauge();
void raise(const std::shared_ptr<Gauge>& g);
