# HLP-RECURSIVE-1: a type that contains itself

**When you see it:**

- `not silver (not supported yet): Silver does not handle recursive type Node yet` on a function
  that uses a type holding a container of itself (`std::vector<Node>` in `Node`, or a
  `std::variant` with a `std::vector` or `std::map` of the type, as in a JSON value)

**Why:** Silver translates each std container to a C struct with room for its largest size
(`--vector-bound`). A type that contains a container of itself has no such size: each level
would need room for the next. Stone accepts the tree; Silver does not translate it yet
(SLV-24).

**Instead:** keep the nodes in one table and link them by index. The tree is a
`std::vector` of nodes; a node holds the index of its parent (or of its first child and next
sibling), never another node. Work on the tree is a loop over the table instead of a
recursive call.

```cpp
// before: not silver, recursive type Node
struct Node {
  int value = 0;
  std::vector<Node> kids;
};
long total(const Node& n) {
  long s = n.value;
  for (const Node& k : n.kids) s += total(k);
  return s;
}

// after: silver
struct Node {
  int value = 0;
  std::size_t parent = 0;  // an earlier index; the root (index 0) is its own parent
};
struct Tree {
  std::vector<Node> nodes;  // nodes[0] is the root
};
long total(const Tree& t) {
  long s = 0;
  for (const Node& n : t.nodes) s += n.value;
  return s;
}
std::size_t add(Tree& t, std::size_t parent, int value) {
  PORK_PRE(parent < t.nodes.size());
  t.nodes.push_back(Node{value, parent});
  return t.nodes.size() - 1;
}
std::size_t depth(const Tree& t, std::size_t i) {
  PORK_PRE(i < t.nodes.size());
  std::size_t d = 0;
  while (i != 0) {
    const std::size_t p = t.nodes[i].parent;
    if (p >= i) break;  // only earlier nodes are parents
    i = p;
    ++d;
  }
  return d;
}
```

A parser builds the table as it reads (a stack of open nodes' indices instead of recursive
calls), and an index that only points backwards keeps every walk short. The table is also
one allocation instead of one per node.

**Not a fix:** a trust entry for the functions over the tree; a fixed depth with one type per
level (the proof covers only the levels written out).

**See also:** SLV-24, SLV-25, [Writing code that Silver can prove](../provable_code.md).
