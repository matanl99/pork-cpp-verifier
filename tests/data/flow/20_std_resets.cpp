// BRZ-8: ett std-anrop som ger objektet ett värde oberoende av det gamla
// (`resets` i summaries/std.txt: clear, assign) eller en std-kopiering/flytt
// (`out = a`, `out = std::vector<int>{}`) är en hel tilldelning: objektet
// beror bara på argumenten. P-23 (testsamlingen).
#include <string>
#include <utility>
#include <vector>

// flow: out <- a (always written)
void clear_then_fill(const std::vector<int>& a, std::vector<int>& out) {
  out.clear();
  for (int x : a) out.push_back(x);
}

// flow: out <- a (always written)
void assign_empty_then_fill(const std::vector<int>& a, std::vector<int>& out) {
  out = std::vector<int>{};
  for (int x : a) out.push_back(x);
}

// flow: out <- a (always written)
void assign_copy(const std::vector<int>& a, std::vector<int>& out) { out = a; }

// flow: out <- n, x (always written)
void assign_count(unsigned n, int x, std::vector<int>& out) { out.assign(n, x); }

// flow: s <- t (always written)
void string_assign(const std::string& t, std::string& s) { s.assign(t); }

// Den tidiga returen lämnar out orörd: out beror på out.
// flow: out <- a, out (maybe written)
void early_return(const std::vector<int>& a, std::vector<int>& out) {
  if (a.empty()) return;
  out = std::vector<int>{};
  for (int x : a) out.push_back(x);
}

// Flytt ur en lokal variabel: källan är inget känt ställe (en gräns, som förut).
// flow: not computed: call of 'std::vector<int>::operator=' changes an argument that is not a known place
void move_from_local(const std::vector<int>& a, std::vector<int>& out) {
  std::vector<int> tmp = a;
  out = std::move(tmp);
}

// swap: ingen resets-rad, båda beror på båda (som förut).
// flow: out <- out, tmp (maybe written)
// flow: tmp <- out, tmp (maybe written)
void move_from_param(std::vector<int>& tmp, std::vector<int>& out) { out.swap(tmp); }

// push_back lägger till: out beror på sig självt.
// flow: out <- out, x (maybe written)
void append(int x, std::vector<int>& out) { out.push_back(x); }

// Ett element med egen tilldelning som behåller ett fält: vector::operator=
// kan återanvända gamla element, så out beror på out (som förut).
struct Keep {
  int kept;
  int copied;
  // flow: this.copied <- c (always written)
  // flow: this.kept <- k (always written)
  Keep(int k, int c) : kept(k), copied(c) {}
  // flow: this.copied <- o.copied (always written)
  // flow: this.kept <- o.kept (always written)
  Keep(const Keep& o) = default;
  // flow: return <- o.copied, this
  // flow: this.copied <- o.copied (always written)
  Keep& operator=(const Keep& o) {
    copied = o.copied;
    return *this;
  }
};

// flow: out <- a, out (maybe written)
void assign_keep(const std::vector<Keep>& a, std::vector<Keep>& out) { out = a; }

struct Plain {
  int x;
  int y;
};

// flow: out <- a (always written)
void assign_plain(const std::vector<Plain>& a, std::vector<Plain>& out) { out = a; }
