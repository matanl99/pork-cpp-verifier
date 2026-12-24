class Tree {
  Tree* left = nullptr;
  Tree* right = nullptr;
public:
  Tree() {}
  Tree(const Tree&) = delete;
  Tree& operator=(const Tree&) = delete;
  void grow() { if (!left) { left = new Tree(); } }
  void deepen() { if (left) left->grow(); }
  void shift() { if (!right) { right = left; left = nullptr; } }
  ~Tree() { delete left; delete right; }
};
void leaves() { Tree a; }
void transfer_tree() { Tree a; a.grow(); a.deepen(); a.shift(); a.grow(); }
class Shared {
  Shared* left = nullptr;
  Shared* right = nullptr;
public:
  Shared() {}
  Shared(const Shared&) = delete;
  Shared& operator=(const Shared&) = delete;
  void grow() { if (!left) { left = new Shared(); } }
  void deepen() { if (left) left->grow(); }
  void shift() { if (!right) { right = left; } }
  ~Shared() { delete left; delete right; }
};
void shared_child() { Shared a; }
class Cycle {
  Cycle* left = nullptr;
  Cycle* right = nullptr;
public:
  Cycle() {}
  Cycle(const Cycle&) = delete;
  Cycle& operator=(const Cycle&) = delete;
  void grow() { if (!left) { left = new Cycle(); } }
  void deepen() { if (left) left->grow(); }
  void shift() { if (!right) { right = this; left = nullptr; } }
  ~Cycle() { delete left; delete right; }
};
void cycle() { Cycle a; }
class Leak {
  Leak* left = nullptr;
  Leak* right = nullptr;
public:
  Leak() {}
  Leak(const Leak&) = delete;
  Leak& operator=(const Leak&) = delete;
  void grow() { if (!left) { left = new Leak(); } }
  void deepen() { if (left) left->grow(); }
  void shift() { if (!right) { right = left; left = nullptr; } }
  ~Leak() { delete left;  }
};
void lost_child() { Leak a; }
