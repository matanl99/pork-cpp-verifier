// Flows that are computed where pork knows enough. Each part has a
// counter-case that is still not computed.
#include <optional>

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
