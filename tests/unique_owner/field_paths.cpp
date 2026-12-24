// Each method changes just one field. The first member is not an owner.
struct Item { int value; };

class Fields {
  int tag;
  int* left;
  Item* right;
public:
  Fields() : tag(1), left(new int(2)), right(new Item{3}) {}
  Fields(const Fields&) = delete;
  Fields& operator=(const Fields&) = delete;
  ~Fields() { delete left; delete right; }
  void clearLeft() { delete left; left = nullptr; }
  void clearRight() { delete right; right = nullptr; }
  void replaceRight() {
    Item* next = new Item{4};
    delete right;
    right = next;
  }
  int readLeft() const { return *left; }
  int readRight() const { return right->value; }
};

int stillLeft() { Fields f; f.clearRight(); return f.readLeft(); }
int stillRight() { Fields f; f.clearLeft(); return f.readRight(); }
int lostLeft() { Fields f; f.clearLeft(); return f.readLeft(); }
int lostRight() { Fields f; f.clearRight(); return f.readRight(); }
int restored() { Fields f; f.clearRight(); f.replaceRight(); return f.readRight(); }
int independent() { Fields f; f.clearLeft(); f.replaceRight(); return f.readLeft(); }

class Both {
  int* a;
  int* b;
public:
  Both() : a(new int(1)), b(new int(2)) {}
  Both(const Both&) = delete;
  Both& operator=(const Both&) = delete;
  ~Both() { delete a; delete b; }
  void clear() { delete a; a = nullptr; delete b; b = nullptr; }
  int read() const { return *b; }
};
int bothEmpty() { Both f; f.clear(); return f.read(); }
