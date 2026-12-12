// STN-69, STN-186: a pointer that std code makes the object of an owner
// is found also after a conversion: a pointer to a class derived from T, an
// array for std::unique_ptr<T[]>, and pointers inside a std::pair or
// std::tuple that the owner is built from.
// std-trust: builtin
#include <map>
#include <memory>
#include <tuple>
#include <utility>
#include <vector>

struct Figure {
  // rules: STN-69
  // expect: stone
  virtual ~Figure() = default;
  int corners = 0;
};
struct Quad : Figure {};
struct Point { int x = 0; };
struct Label { int id = 0; };

// rules: STN-69
// expect: not-stone: takes ownership of a raw pointer (std code makes an owner of it)
std::size_t keep_derived(std::vector<std::unique_ptr<Figure>>& all, Quad& sq) {
  all.emplace_back(&sq);
  return all.size();
}

// rules: STN-69
// expect: not-stone: takes ownership of a raw pointer (std code makes an owner of it)
std::size_t keep_buffer(std::vector<std::unique_ptr<int[]>>& all) {
  int local[2]{4, 5};
  all.emplace_back(local);
  return all.size();
}

// rules: STN-69
// expect: not-stone: takes ownership of a raw pointer (std code makes an owner of it)
std::size_t keep_pair(std::map<int, std::unique_ptr<Point>>& by_id, Point& pt) {
  by_id.insert(std::make_pair(3, &pt));
  return by_id.size();
}

// rules: STN-69
// expect: not-stone: takes ownership of a raw pointer (std code makes an owner of it)
bool keep_tuple(Point& pt) {
  auto loose = std::make_tuple(&pt);
  std::tuple<std::unique_ptr<Point>> held(std::move(loose));
  return std::get<0>(held) != nullptr;
}

// rules: STN-69
// expect: not-stone: takes ownership of a raw pointer (std code makes an owner of it)
std::size_t keep_other(std::vector<std::unique_ptr<Point>>& all, const std::unique_ptr<Point>& one) {
  all.emplace_back(one.get());
  return all.size();
}

// rules: STN-69
// expect: stone: assuming
std::size_t keep_made(std::vector<std::unique_ptr<Label>>& all) {
  all.push_back(std::make_unique<Label>());
  return all.size();
}
