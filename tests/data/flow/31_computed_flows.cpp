// Flows that are computed where pork knows enough. Each part has a
// counter-case that is still not computed.
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

// `o->f` on a std::optional is like `(*o).f`: a call that reads o.
struct Row {
  int n;
  // flow: return <- this.n
  int get() const { return n; }
};

// flow oracle: ok
// flow: return <- r
int via_arrow(const std::optional<Row>& r) { return r ? r->n : 0; }

// flow: return <- r
int via_star(const std::optional<Row>& r) { return r ? (*r).n : 0; }

// flow: return <- r
int via_arrow_call(const std::optional<Row>& r) { return r ? r->get() : 0; }

// Counter-case: a write through `->` is not a known place.
// flow: not computed: assignment to something that is not a known place
void set_arrow(std::optional<Row>& r, int a) {
  if (r) r->n = a;
}

// `push_back(std::move(v))` with a local or a by-value parameter: the call
// may take v's value and leave v in an unknown state (a write of v). Stone
// rejects a use of v after the move and std::move of anything else.
struct E1 {
  std::vector<std::string> e;
  // cbmc runs out of time on the strings' characters at 10 s; ESBMC, asked
  // without --multi-property first, settles them.
  // flow oracle: untested
  // flow oracle[esbmc]: ok
  // flow: this.e <- this.e, v (maybe written)
  void add(std::string v) { e.push_back(std::move(v)); }
};


// std::getline(in, s) and `in >> x` return their stream: `operator bool` on
// the result reads the local stream.
// flow: return <- t
int lines(const std::string& t) {
  std::istringstream in(t);
  std::string l;
  int n = 0;
  while (std::getline(in, l)) ++n;
  return n;
}

// flow: return <- t
std::string last_line(const std::string& t) {
  std::istringstream in(t);
  std::string l, last;
  while (std::getline(in, l)) {
    if (l.empty()) continue;
    last = l;
  }
  return last;
}

// flow: return <- t
int sum_two(const std::string& t) {
  std::istringstream in(t);
  int a = 0, b = 0;
  if (!(in >> a >> b)) return 0;
  return a + b;
}

// A free function in std::filesystem depends on the file system, which is not
// a place of the function: the flow is not computed. Before, exists gave
// `return <- d`, as if the answer depended only on the name.
// flow: not computed: call of 'std::filesystem::create_directories' depends on the file system, which is not a place of the function
bool make_dirs(const std::string& d) {
  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::path(d), ec);
  return !ec;
}

// flow: not computed: call of 'std::filesystem::exists' depends on the file system, which is not a place of the function
bool exists(const std::string& d) { return std::filesystem::exists(std::filesystem::path(d)); }

// A path alone is a value: no file system.
// flow: return <- d
std::string file_name(const std::string& d) { return std::filesystem::path(d).filename().string(); }


// A defaulted destructor whose bases and fields run no user code changes
// nothing: an empty flow (also tests/data/flow/11_destructors.cpp).
struct Port {
  // flow: (none)
  virtual ~Port() = default;
  virtual int get() = 0;
};
struct Impl final : Port {
  int x;
  // The implicit Port() writes nothing: no flow of its own. (The oracle
  // does not run constructors.)
  // flow oracle: untested
  // flow: this.x <- v (always written)
  explicit Impl(int v) : x(v) {}
  // flow: return <- this.x
  int get() override { return x; }
};

// Counter-cases: a destructor with its own code, and a defaulted one with a
// field whose destructor has user code.
struct Resets {
  int x;
  // flow: not computed: destructor
  ~Resets() { x = 0; }
};
struct HoldsResets {
  Resets r;
  // flow: not computed: destructor
  virtual ~HoldsResets() = default;
  // flow: return <- this.r.x
  virtual int get() { return r.x; }
};
// The defaulted destructor is only defined where it is used (Stone rejects
// the local of a polymorphic type, but the destructor is analysed).
int holds_resets() {
  HoldsResets h;
  return 0;
}

// Counter-cases for the implicit base initializer: a base with a field, a base
// with a constructor of its own, and a base initializer written in the code.
struct Counted {
  int n = 0;
};
struct FromCounted : Counted {
  int x;
  // flow: not computed: base or delegating initializer
  explicit FromCounted(int v) : x(v) {}
};
struct OwnCtor {
  // flow: (none)
  OwnCtor() {}
};
struct FromOwnCtor : OwnCtor {
  int x;
  // flow: not computed: base or delegating initializer
  explicit FromOwnCtor(int v) : x(v) {}
};
struct Written : Port {
  int x;
  // flow: not computed: base or delegating initializer
  explicit Written(int v) : Port(), x(v) {}
  // flow: return <- this.x
  int get() override { return x; }
};

// A std::string_view parameter only reads its characters: input, like a
// const std::string& (and like a std::span<const T>).
// flow oracle: ok
// flow: return <- s
std::size_t view_len(std::string_view s) { return s.size(); }

// flow: return <- s
char first_after(std::string_view s) {
  s.remove_prefix(1);
  return s.empty() ? '\0' : s[0];
}

// Counter-case: a local view keeps the old rule. It can see a later write of
// an element of the string it views (Stone allows `o[0] = 'X'` while it
// lives), which the flow does not follow (corpus/142_silver_string_view.cpp,
// edit_seen).
// flow: not computed: call of 'std::basic_string_view<char>::substr' changes an object that is not a known place
char local_view(std::string_view s) {
  std::string_view v = s;
  v = v.substr(1);
  return v.empty() ? '\0' : v[0];
}

// Counter-case: a writable view keeps the old rule.
// flow: not computed: parameter 's' can write elsewhere (pointer, iterator or view)
void fill(std::span<int> s, int a) {
  for (int& x : s) x = a;
}

// s.begin() or s.end() of a local or a by-value parameter, to a std
// algorithm: it can write s's elements (s[*]) and nothing else.
// flow: return <- s
std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

// The written values come from all arguments, also the lambda's captures.
// flow: return <- k, v
std::vector<int> shifted(std::vector<int> v, int k) {
  std::transform(v.begin(), v.end(), v.begin(), [k](int x) { return x + k; });
  return v;
}

// flow oracle: ok
// flow: return <- a, b
std::vector<int> copied(const std::vector<int>& a, std::vector<int> b) {
  if (b.size() < a.size()) return b;
  std::copy(a.begin(), a.end(), b.begin());
  return b;
}

// Counter-case: an output iterator into a reference parameter keeps the old
// rule.
// flow: not computed: call of 'std::transform' can write through an iterator, pointer or view argument
void lower_in_place(std::string& s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
}

// A call with a std::string_view parameter: the callee only reads the
// characters, so the argument is read and nothing is written.
// flow: return <- t
std::size_t length_of(const std::string& t) { return view_len(t); }
