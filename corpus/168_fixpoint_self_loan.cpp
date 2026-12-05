// Lånemodellens fixpunkt ska nås utan att svänga. Ett objekt som lånar ur sig
// självt (value lånar value[*] efter ett varv) gav en kontroll i anropet som
// slog till i fixpunkten och avbröt överföringen: emplace förde då inte över
// några lån, och tillståndet växlade mellan två värden. Debug-bygget avbryter
// om fixpunkten svänger. Mappen med Node räknas som lånebärande oavsett om
// Node eller mappen frågas först (cykeln i typen).

#include <map>
#include <string>
#include <string_view>
#include <utility>

struct Node {
  // rules: STN-62
  // expect: stone: assuming
  Node() = default;
  // rules: STN-62
  // expect: stone: assuming
  explicit Node(std::map<std::string, Node> k) : kids(std::move(k)) {}
  std::map<std::string, Node> kids;
  std::string_view tag;
};

// Sedan STN-168 håller elementet det `value` håller (inget), inte ett lån av
// `value`: tag sätts aldrig, så inget lånar ur sig självt.
// rules: STN-62, STN-168
// expect: stone: assuming
std::size_t make_deep(int depth) {
  Node value{};
  for (int i = depth; i > 0; --i) {
    std::map<std::string, Node> object;
    object.emplace(std::string("k"), std::move(value));
    value = Node(std::move(object));
  }
  return value.kids.size();
}

// Samma loop där tag pekar in i de egna barnen: nu lånar value ur sig självt.
// rules: STN-62, STN-110
// expect: not-stone: loans: passes 'value', which borrows its own 'value.kids[*].first[*]', to 'std::map<std::basic_string<char>, Node>::emplace', which may move it
std::size_t make_deep_tagged(int depth) {
  Node value{};
  for (int i = depth; i > 0; --i) {
    std::map<std::string, Node> object;
    object.emplace(std::string("k"), std::move(value));
    value = Node(std::move(object));
    value.tag = value.kids.begin()->first;
  }
  return value.kids.size();
}

// rules: STN-62
// expect: not-stone: loans:
int node_first() {
  Node n{};
  std::map<std::string, Node> m;
  {
    std::string s = "abc";
    std::string key{};
    n.tag = s;
    m.emplace(key, n);
  }
  const std::map<std::string, Node>& cm = m;
  for (const auto& [k, v] : cm) return v.tag.empty() ? 0 : v.tag[0];
  return 0;
}

// rules: STN-62
// expect: not-stone: loans:
int map_first() {
  std::map<std::string, Node> m;
  Node n{};
  {
    std::string s = "abc";
    std::string key{};
    n.tag = s;
    m.emplace(key, n);
  }
  const std::map<std::string, Node>& cm = m;
  for (const auto& [k, v] : cm) return v.tag.empty() ? 0 : v.tag[0];
  return 0;
}
