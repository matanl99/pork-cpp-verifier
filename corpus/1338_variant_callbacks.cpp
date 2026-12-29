// std-trust: builtin
// STN-67: library dispatch to an alternative still runs the program's code.
#include <cstddef>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <variant>

unsigned calls = 0;
struct Key {
  unsigned n;
  // rules: STN-67
  // expect: stone
  bool operator==(const Key&) const = default;
};
template <>
struct std::hash<Key> {
  // rules: STN-67
  // expect: not-stone: uses variable 'calls' with static storage
  std::size_t operator()(const Key& k) const {
    ++calls;
    return k.n;
  }
};

using Choice = std::variant<int, Key>;

// rules: STN-67
// expect: not-stone: calls non-stone 'std::hash<Key>::operator()'
bool direct(const std::unordered_set<Key>& keys, const Key& k) { return keys.contains(k); }

// rules: STN-67
// expect: not-stone: calls non-stone 'std::hash<Key>::operator()'
bool wrapped(const std::unordered_set<Choice>& keys, const Choice& k) { return keys.contains(k); }

using Nested = std::optional<Choice>;

// rules: STN-67
// expect: not-stone: calls non-stone 'std::hash<Key>::operator()'
std::size_t nested(const std::unordered_multimap<Nested, int>& keys, const Nested& k) {
  return keys.count(k);
}

struct Id {
  unsigned n;
  // rules: STN-67
  // expect: not-stone: uses variable 'calls' with static storage
  bool operator==(const Id& other) const {
    ++calls;
    return n == other.n;
  }
};
template <>
struct std::hash<Id> {
  // rules: STN-67
  // expect: stone
  std::size_t operator()(const Id& id) const { return id.n; }
};

using Tag = std::variant<Id, long>;

// rules: STN-67
// expect: not-stone: calls non-stone 'Id::operator=='
bool compared(const std::unordered_map<Tag, int>& keys, const Tag& k) { return keys.contains(k); }

using Parts = std::pair<int, std::tuple<Tag, unsigned>>;
struct Constant {
  // rules: STN-67
  // expect: stone: assuming
  std::size_t operator()(const Parts&) const { return 0; }
};

// rules: STN-67
// expect: not-stone: calls non-stone 'Id::operator=='
std::size_t elements(const std::unordered_multiset<Parts, Constant>& keys, const Parts& k) {
  return keys.count(k);
}

struct Clean {
  unsigned n;
  // rules: STN-67
  // expect: stone
  bool operator==(const Clean&) const = default;
};
template <>
struct std::hash<Clean> {
  // rules: STN-67
  // expect: stone
  std::size_t operator()(const Clean& k) const { return k.n; }
};

using Value = std::variant<int, Clean>;

// rules: STN-67
// expect: stone: assuming
bool ordinary(const std::unordered_set<Value>& keys, const Value& k) { return keys.contains(k); }

// A visit can dispatch through a table of function pointers. The last
// alternative still contributes its call.
using Many = std::variant<int, int, int, int, int, int, int, int, int, int, int, int, Key>;

// rules: STN-67
// expect: not-stone: calls non-stone 'std::hash<Key>::operator()'
bool many(const std::unordered_set<Many>& keys, const Many& k) { return keys.contains(k); }

// Scalars include enums, whose hash can be specialized by the program.
enum class Mode { read, write };
template <>
struct std::hash<Mode> {
  // rules: STN-67
  // expect: not-stone: uses variable 'calls' with static storage
  std::size_t operator()(Mode m) const {
    ++calls;
    return static_cast<unsigned>(m);
  }
};

using Selection = std::variant<int, Mode>;

// rules: STN-67, STN-171
// expect: not-stone: calls non-stone 'std::hash<Mode>::operator()'
std::size_t selection(const Selection& key) { return std::hash<Selection>{}(key); }
