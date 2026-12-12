// Flows that are computed where pork knows enough. Each part has a
// counter-case that is still not computed.
#include <optional>
#include <string>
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
  // The oracle runs out of time on the strings' characters at 10 s.
  // flow oracle: untested
  // flow: this.e <- this.e, v (maybe written)
  void add(std::string v) { e.push_back(std::move(v)); }
};

