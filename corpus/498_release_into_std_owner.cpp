// STN-90, STN-69, STN-1: `o.release()` of a std::unique_ptr<T> given
// straight to std code that makes the owner of T (emplace_back, a map's
// emplace, optional's emplace, a pair constructor, make_shared of the owner)
// hands the object over, as `std::unique_ptr<T> t{o.release()}` does. A
// released pointer kept in a variable stays rejected. One of a derived class
// is handed over when the base's destructor is virtual (corpus 532). std::nullptr_t is a value type.
// std-trust: builtin
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

struct Token {
  int code = 0;
};
struct Holder {
  // rules: STN-90
  // expect: stone
  virtual ~Holder() = default;
};
struct Leaf : Holder {};

// rules: STN-90
// expect: stone: assuming
std::size_t queue_token(std::vector<std::unique_ptr<Token>>& out, std::unique_ptr<Token> t) {
  out.emplace_back(t.release());
  return out.size();
}

// rules: STN-90
// expect: stone: assuming
std::size_t file_token(std::map<int, std::unique_ptr<Token>>& out, std::unique_ptr<Token> t) {
  out.emplace(7, t.release());
  return out.size();
}

// rules: STN-90
// expect: stone: assuming
bool hold_token(std::optional<std::unique_ptr<Token>>& slot, std::unique_ptr<Token> t) {
  slot.emplace(t.release());
  return slot.has_value();
}

// rules: STN-90
// expect: stone: assuming
int pair_token(std::unique_ptr<Token> t) {
  std::pair<std::unique_ptr<Token>, int> held(t.release(), 2);
  return held.second;
}

// rules: STN-90
// expect: stone: assuming
bool share_token(std::unique_ptr<Token> t) {
  auto shared = std::make_shared<std::unique_ptr<Token>>(t.release());
  return shared != nullptr;
}

// rules: STN-1
// expect: stone: assuming
std::size_t empty_entry(std::map<int, std::unique_ptr<Token>>& out) {
  out.insert(std::make_pair(3, nullptr));
  return out.size();
}

// rules: STN-1
// expect: stone
bool none_is_none() {
  std::nullptr_t none = nullptr;
  return none == nullptr;
}

// rules: STN-90
// expect: stone: assuming
std::size_t queue_leaf(std::vector<std::unique_ptr<Holder>>& out, std::unique_ptr<Leaf> l) {
  out.emplace_back(l.release());
  return out.size();
}
