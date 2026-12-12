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
#include <utility>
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
