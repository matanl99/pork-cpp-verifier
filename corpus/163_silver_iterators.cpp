// pork-args: --silver
//
// Iteratorer i std::vector i Silver (SLV-48): ett index i behållaren. find och
// find_if blir en loop till första träffen; *it kontrollerar it != end().

#include <algorithm>
#include <cassert>
#include <vector>

#include <pork/annotations.hpp>

struct P {
  int k;
  int v;
};

// Samma form som en planering: ersätt en post med samma nyckel, annars lägg till.
// rules: SLV-48
// expect: silver: assuming
void upsert(std::vector<P>& ps, int k, int v) {
  PORK_PRE(ps.size() < 16);
  auto same = [&](const P& p) { return p.k == k; };
  if (auto it = std::ranges::find_if(ps, same); it != ps.end()) {
    *it = P{k, v};
  } else {
    ps.push_back(P{k, v});
  }
}

// Utan förvillkor: push_back kan växa förbi gränsen.
// rules: SLV-48
// expect: stone: not silver: std::vector may grow beyond 16 elements
void upsert_unbounded(std::vector<P>& ps, int k, int v) {
  auto same = [&](const P& p) { return p.k == k; };
  if (auto it = std::ranges::find_if(ps, same); it != ps.end()) {
    *it = P{k, v};
  } else {
    ps.push_back(P{k, v});
  }
}

// rules: SLV-48
// expect: silver: assuming
void set_value(std::vector<P>& ps, int k, int v) {
  auto it = std::find_if(ps.begin(), ps.end(), [&](const P& p) { return p.k == k; });
  if (it != ps.end()) it->v = v;
}

// rules: SLV-48
// expect: silver: assuming
bool has(const std::vector<int>& xs, int x) { return std::ranges::find(xs, x) != xs.end(); }

// rules: SLV-48
// expect: silver: assuming
int first_positive_or(const std::vector<int>& xs, int d) {
  auto it = std::ranges::find_if(xs, [](int x) { return x > 0; });
  return it == xs.end() ? d : *it;
}

// Efter upsert finns posten, och längden växte med högst ett.
// rules: SLV-48
// expect: silver: assuming
void upsert_property(std::vector<P> ps, int k, int v) {
  PORK_PRE(ps.size() < 16);
  unsigned long n = ps.size();
  upsert(ps, k, v);
  bool found = false;
  for (unsigned long i = 0; i < ps.size(); ++i) found = found || (ps[i].k == k && ps[i].v == v);
  assert(found);
  assert(ps.size() == n || ps.size() == n + 1);
}

// has är samma sak som en loop.
// rules: SLV-48
// expect: silver: assuming
bool has_property(const std::vector<int>& xs, int x) {
  bool loop = false;
  for (unsigned long i = 0; i < xs.size(); ++i) loop = loop || xs[i] == x;
  assert(has(xs, x) == loop);
  return loop;
}

// rules: SLV-48
// expect: stone: not silver: precondition of 'std::vector::iterator::operator*': it != end()
int deref_end(const std::vector<int>& xs) { return *xs.end(); }

// rules: SLV-48
// expect: stone: not silver: precondition of 'std::vector::iterator::operator*': it != end()
int deref_unchecked(const std::vector<int>& xs) {
  auto it = std::ranges::find(xs, 3);
  return *it;
}

// Fyndet är rätt element: x > 0 betyder inte x > 1.
// rules: SLV-48
// expect: stone: not silver: assertion 'it == xs.end() || *it > 1'
void wrong_property(const std::vector<int>& xs) {
  auto it = std::ranges::find_if(xs, [](int x) { return x > 0; });
  assert(it == xs.end() || *it > 1);
}

// Stone underkänner redan jämförelsen (olika behållare); Silver översätter den inte heller.
// rules: SLV-48
// expect: not-stone: loans: compares 'a[*]' with 'b[*]'
bool mixed(const std::vector<int>& a, const std::vector<int>& b) { return a.begin() == b.end(); }

// rules: SLV-48
// expect: stone: not silver: cannot translate to C: iterator operation
int step(const std::vector<int>& xs) {
  auto it = xs.begin();
  ++it;
  return it == xs.end() ? 0 : *it;
}

// Behållaren är ett element: ett index i `vs[0]` vore ett annat objekt om
// indexet ändrades, så det översätts inte än.
// rules: SLV-48
// expect: stone: not silver: cannot translate to C: iterator into a container that is not a variable or field
int nested(const std::vector<std::vector<int>>& vs) {
  PORK_PRE(vs.size() > 0);
  return *std::ranges::find(vs[0], 1);
}
