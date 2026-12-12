// STN-186: a raw pointer handed to std code that builds the
// std::unique_ptr<T> inside its own templates (emplace_back, optional's
// emplace, a pair constructor, a map's emplace) is an origin outside the owner
// model, as a constructor in the function's own body is. A new-expression of
// T handed over the same way is not.
// std-trust: builtin
#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <variant>
#include <vector>

struct Cell { int mark = 1; };
struct Slot { int mark = 2; };
struct Twin { int mark = 3; };
struct Entry { int mark = 4; };
struct Fresh { int mark = 5; };

// rules: STN-186
// expect: not-stone: which takes ownership of a raw pointer (STN-186)
int count_cells(std::vector<std::unique_ptr<Cell>>& cells) {
  int n = static_cast<int>(cells.size());
  cells.clear();
  return n;
}

// rules: STN-186
// expect: not-stone: which takes ownership of a raw pointer (STN-186)
void clear_slot(std::optional<std::unique_ptr<Slot>>& slot) { slot.reset(); }

// rules: STN-186
// expect: not-stone: which takes ownership of a raw pointer (STN-186)
int twin_mark(std::pair<std::unique_ptr<Twin>, int> t) { return t.first ? t.first->mark : t.second; }

// rules: STN-186
// expect: not-stone: which takes ownership of a raw pointer (STN-186)
void drop_entries(std::map<int, std::unique_ptr<Entry>>& entries) { entries.clear(); }

// rules: STN-186
// expect: stone: assuming
void drop_fresh(std::vector<std::unique_ptr<Fresh>>& all) { all.clear(); }

// The origins: addresses of objects that no owner allocated. In Stone the
// call itself takes ownership of a raw pointer (STN-69).
// rules: STN-186, STN-69
// expect: not-stone: takes ownership of a raw pointer (std code makes an owner of it)
void add_cell(std::vector<std::unique_ptr<Cell>>& cells, Cell& c) { cells.emplace_back(&c); }

// rules: STN-186, STN-69
// expect: not-stone: takes ownership of a raw pointer (std code makes an owner of it)
void put_slot(std::optional<std::unique_ptr<Slot>>& slot, Slot& s) { slot.emplace(&s); }

// rules: STN-186, STN-69
// expect: not-stone: takes ownership of a raw pointer (std code makes an owner of it)
std::pair<std::unique_ptr<Twin>, int> make_twin(Twin& t) { return std::pair<std::unique_ptr<Twin>, int>(&t, 7); }

// rules: STN-186, STN-69
// expect: not-stone: takes ownership of a raw pointer (std code makes an owner of it)
void add_entry(std::map<int, std::unique_ptr<Entry>>& entries, Entry& e) { entries.emplace(1, &e); }

// A new-expression of the element type is inside the owner model.
// rules: STN-186
// expect: not-stone
void add_fresh(std::vector<std::unique_ptr<Fresh>>& all) { all.emplace_back(new Fresh{}); }

// A std algorithm over a std::vector<int> whose lambda captures an owner of
// int: the iterators hold int* and the closure holds the owner, but std code
// makes no owner of the iterators' pointers.
// rules: STN-69
// expect: stone: assuming
int count_above(const std::unique_ptr<int>& limit, const std::vector<int>& v) {
  if (!limit) return 0;
  return static_cast<int>(std::count_if(v.begin(), v.end(), [&limit](int x) { return x > *limit; }));
}

// std::variant's converting constructor copy-initialises an alternative,
// and std::shared_ptr's constructor from a pointer is explicit: the pointer
// goes into the `const Lamp*` alternative and nothing owns it.
struct Lamp {
  int watts = 40;
};
struct LampSlot {
  std::variant<std::shared_ptr<Lamp>, const Lamp*> held;
  // rules: STN-186
  // expect: stone: assuming
  explicit LampSlot(const Lamp* borrowed) : held{borrowed} {}
};

// in_place and emplace direct-initialise: the std::shared_ptr takes the
// pointer.
struct Fuse {
  int amps = 10;
};
// rules: STN-186
// expect: not-stone: may own an object from 'fuse_in_place'
int fuse_amps(std::shared_ptr<Fuse> f) { return f ? f->amps : 0; }
// rules: STN-186
// expect: not-stone: takes ownership of a raw pointer (std code makes an owner of it)
int fuse_in_place() {
  Fuse local;
  std::variant<std::shared_ptr<Fuse>, int> slot(std::in_place_index<0>, &local);
  return fuse_amps(std::get<0>(std::move(slot)));
}

// A container's own member functions with a pointer parameter (a key
// `const Buoy*`) keep the pointer as a pointer: no owner is made of it,
// though the mapped value holds owners of Buoy.
struct Buoy {
  int depth = 4;
};
struct Harbour {
  std::map<const Buoy*, std::set<std::weak_ptr<const Buoy>, std::owner_less<std::weak_ptr<const Buoy>>>> near;
  // rules: STN-186
  // expect: not-stone: loans:
  void forget(const Buoy* b) { near.erase(b); }
};
// rules: STN-186
// expect: stone: assuming
int buoy_depth(std::shared_ptr<const Buoy> b) { return b ? b->depth : 0; }
