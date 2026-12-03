// STN-152: `arguments f` i trust-filen: f är betrodd och skriver bara genom
// sina argument, så ett anrop av f skriver inte genom en dold referens
// (STN-109). En jämförare som std kör är ett anrop av funktionen som kör den.
#include <algorithm>
#include <set>
#include <vector>

namespace lib {
int lookup(const std::vector<int>& v, int k);
void bump(std::vector<int>& v);
bool less(int a, int b);
bool pure_less(int a, int b);
}  // namespace lib

struct Ctx {
  std::vector<int> v;
  int n;
};

// rules: STN-152
// expect: stone: assuming lib::less
struct Hidden { bool operator()(int a, int b) const { return lib::less(a, b); } };

// rules: STN-152
// expect: stone: assuming arguments lib::pure_less
struct Pure { bool operator()(int a, int b) const { return lib::pure_less(a, b); } };

struct M {
  Ctx& c;
  // rules: STN-152
  // expect: stone: assuming arguments lib::lookup
  int via_lookup() const { return lib::lookup(c.v, 1); }
  // rules: STN-152
  // expect: stone: assuming lib::bump
  int via_bump() const {
    lib::bump(c.v);
    return 0;
  }
  // rules: STN-152
  // expect: stone: assuming lib::less
  int sorted_hidden() const {
    std::vector<int> w = c.v;
    std::sort(w.begin(), w.end(), Hidden{});
    return static_cast<int>(w.size());
  }
  // rules: STN-152
  // expect: stone: assuming arguments lib::pure_less
  int sorted_pure() const {
    std::vector<int> w = c.v;
    std::sort(w.begin(), w.end(), Pure{});
    return static_cast<int>(w.size());
  }
  // rules: STN-152
  // expect: stone: assuming lib::less
  int set_hidden() const {
    std::set<int, Hidden> s;
    s.insert(c.n);
    return static_cast<int>(s.size());
  }
  // rules: STN-152
  // expect: stone: assuming arguments lib::pure_less
  int set_pure() const {
    std::set<int, Pure> s;
    s.insert(c.n);
    return static_cast<int>(s.size());
  }
};

// rules: STN-152, STN-109
// expect: stone: assuming arguments lib::lookup
int lookup_plus(const M& m) { return m.via_lookup() + m.c.n; }

// rules: STN-152, STN-109
// expect: not-stone: side effect inside expression: call to 'M::via_bump' may modify through reference field 'M::c' of 'm'
int bump_plus(const M& m) { return m.via_bump() + m.c.n; }

// rules: STN-152, STN-109
// expect: stone: assuming arguments lib::pure_less
int sorted_pure_plus(const M& m) { return m.sorted_pure() + m.c.n; }

// rules: STN-152, STN-109
// expect: not-stone: side effect inside expression: call to 'M::sorted_hidden' may modify through reference field 'M::c' of 'm'
int sorted_hidden_plus(const M& m) { return m.sorted_hidden() + m.c.n; }

// rules: STN-152, STN-109
// expect: stone: assuming arguments lib::pure_less
int set_pure_plus(const M& m) { return m.set_pure() + m.c.n; }

// rules: STN-152, STN-109
// expect: not-stone: side effect inside expression: call to 'M::set_hidden' may modify through reference field 'M::c' of 'm'
int set_hidden_plus(const M& m) { return m.set_hidden() + m.c.n; }
