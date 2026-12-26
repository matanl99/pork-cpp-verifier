#include "geo.hpp"

long long trip(int from, int via, int to) {
  return span_between(from, via) + span_between(via, to);
}
