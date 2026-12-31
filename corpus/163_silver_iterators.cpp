// pork-args: --silver --vector-growth=0 --silver-timeout=30
// (--vector-growth=0: fallen prövar själva gränsen --vector-bound, SLV-85)
//
// Iteratorer i std::vector i Silver (SLV-48): ett index i behållaren. find och
// find_if blir en loop till första träffen; *it kontrollerar it != end(), och
// steg och aritmetik att resultatet ligger i [begin(), end()].

#include <algorithm>
#include <cassert>
#include <vector>

#include <pork/annotations.hpp>

struct P {
  int k;
  int v;
};

// Samma form som en planering: ersätt en post med samma nyckel, annars lägg till.
// Trust-filen betror std::ranges::find_if med algoritmens namn.
// rules: SLV-48, STN-24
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

// Trust-filen betror std::ranges::find med anropsoperatorns namn.
// rules: SLV-48, STN-24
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

// Behållaren är ett element: ett index i `vs[0]` vore ett annat objekt om
// indexet ändrades, så det översätts inte än.
// rules: SLV-48
// expect: stone: not silver (not supported yet): Silver does not handle std::ranges::find over an unstable range
int nested(const std::vector<std::vector<int>>& vs) {
  PORK_PRE(vs.size() > 0);
  return *std::ranges::find(vs[0], 1);
}

// rules: SLV-48
// expect: silver: assuming
int count_positive(const std::vector<int>& xs) {
  int s = 0;
  for (auto it = xs.begin(); it != xs.end(); ++it) s += *it > 0 ? 1 : 0;
  return s;
}

// rules: SLV-48
// expect: silver: assuming
void clear_values(std::vector<P>& ps) {
  for (auto it = ps.begin(); it != ps.end(); it++) it->v = 0;
}

// rules: SLV-48
// expect: silver: assuming
void clear_values_property(std::vector<P> ps) {
  clear_values(ps);
  for (unsigned long i = 0; i < ps.size(); ++i) assert(ps[i].v == 0);
}

// rules: SLV-48
// expect: silver: assuming
int last_or_zero(const std::vector<int>& xs) {
  auto it = xs.end();
  if (it == xs.begin()) return 0;
  --it;
  assert(*it == xs.back());
  return *it;
}

// rules: SLV-48
// expect: silver: assuming
long position(const std::vector<int>& xs) {
  long d = std::ranges::find(xs, 3) - xs.begin();
  assert(d >= 0 && d <= static_cast<long>(xs.size()));
  assert(d == static_cast<long>(xs.size()) || xs[static_cast<unsigned long>(d)] == 3);
  assert(std::distance(xs.begin(), xs.end()) == static_cast<long>(xs.size()));
  return d;
}

// rules: SLV-48
// expect: silver: assuming
int arithmetic(const std::vector<int>& xs) {
  PORK_PRE(xs.size() > 2);
  auto it = xs.begin() + 2;
  assert(*it == xs[2]);
  assert(*std::next(xs.begin()) == xs[1]);
  assert(*std::prev(xs.end()) == xs.back());
  it -= 1;
  return it[1];
}

// rules: SLV-48
// expect: stone: not silver: precondition of 'std::vector::iterator::operator+': the result is in [begin(), end()]
int plus_unchecked(const std::vector<int>& xs) {
  auto it = xs.begin() + 2;
  return it == xs.end() ? 0 : *it;
}

// rules: SLV-48
// expect: stone: not silver: precondition of 'std::vector::iterator::operator++': it != end()
void step_past_end(const std::vector<int>& xs) {
  auto it = xs.end();
  ++it;
}

// rules: SLV-48
// expect: silver: assuming
bool ordered(const std::vector<int>& xs) {
  auto a = xs.begin();
  auto b = xs.end();
  assert((a < b) == !xs.empty());
  return a <= b;
}

// Algoritmerna mot en loop.
// rules: SLV-48
// expect: silver: assuming
void algorithms(const std::vector<int>& xs) {
  auto pos = [](int x) { return x > 0; };
  long n = 0;
  long twos = 0;
  for (unsigned long i = 0; i < xs.size(); ++i) {
    n += xs[i] > 0 ? 1 : 0;
    twos += xs[i] == 2 ? 1 : 0;
  }
  assert(std::ranges::count_if(xs, pos) == n);
  assert(std::count(xs.begin(), xs.end(), 2) == twos);
  assert(std::ranges::any_of(xs, pos) == (n > 0));
  assert(std::all_of(xs.begin(), xs.end(), pos) == (n == static_cast<long>(xs.size())));
  assert(std::ranges::none_of(xs, pos) == (n == 0));
  assert((std::ranges::find_if_not(xs, pos) == xs.end()) == (n == static_cast<long>(xs.size())));
}

// Ett assert först i funktionen är ett förvillkor; här står det efter en sats.
// rules: SLV-48
// expect: stone: not silver: assertion 'c < static_cast<long>(xs.size())'
long wrong_count(const std::vector<int>& xs) {
  long c = std::ranges::count(xs, 1);
  assert(c < static_cast<long>(xs.size()));
  return c;
}

// rules: SLV-48
// expect: silver: assuming
bool reassign(const std::vector<int>& xs) {
  auto it = xs.begin();
  bool empty = it == xs.end();
  it = xs.end();
  assert(it == xs.end());
  return empty;
}

// rules: SLV-48
// expect: stone: not silver: precondition of 'std::find': [first, last) is a valid range
bool reversed_range(const std::vector<int>& xs) { return std::find(xs.end(), xs.begin(), 1) != xs.end(); }
