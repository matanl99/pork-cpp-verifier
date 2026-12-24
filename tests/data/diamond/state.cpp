#include <pork/annotations.hpp>
void clear(int& x){ x=0; }
PORK_EQUIVALENT(clear) void reset(int& x){ x=0; }
PORK_EQUIVALENT(clear) void skip(int& x){ (void)x; }
struct Pair {
  int a;
  int b;
  int first() { a=1; return 0; }
  PORK_EQUIVALENT(&Pair::first) int second(){b=1; return 0;}
  PORK_EQUIVALENT(&Pair::first) int third(){a=1; return 0;}
};
void zero(Pair& p){p.a=0;}
PORK_EQUIVALENT(zero) void both(Pair& p){p.a=0;p.b=0;}
void assign(int& a,int& b){a=b;}
PORK_EQUIVALENT(assign) void move_to(int& a,int& b){a=b;}

// A receiver already exists when the method is called. The constructor
// must not restrict the comparison to its initial state.
class Counter {
 public:
  Counter() : value(0), saved(0) {}
  void original(unsigned x) { value = x; }
  PORK_EQUIVALENT(&Counter::original) void replace(unsigned x) { value = x; }
  PORK_EQUIVALENT(&Counter::original) void overwrite(unsigned x) { value = x; saved = 0; }
  unsigned read() const { return value; }
  PORK_EQUIVALENT(&Counter::read) unsigned inspect() const { return value; }

 private:
  unsigned value;
  unsigned saved;
};

// The extension is specific to the receiver.
void keep(Counter& c) { (void)c; }
PORK_EQUIVALENT(keep) void keep_too(Counter& c) { (void)c; }

// Mixed access control makes this a non-standard-layout receiver.
class Mixed {
 public:
  int visible;
  int original() const { return hidden; }
  PORK_EQUIVALENT(&Mixed::original) int read() const { return hidden; }

 private:
  int hidden;
};

struct Box { Pair left, right; };
int original_box(Box b) { return b.left.a; }
PORK_EQUIVALENT(original_box) int same_box(Box b) { return b.left.a; }
PORK_EQUIVALENT(original_box) int other_box(Box b) { return b.right.a; }
PORK_EQUIVALENT(original_box) int narrow_box(Box b) {
  PORK_PRE(b.right.b != 0);
  return b.left.a;
}

int read_box(const Box& b) { return b.left.a; }
PORK_EQUIVALENT(read_box) int copy_box(const Box& b) { return b.left.a; }

struct Group { Box box; };
struct Page { Group group; };
struct Book { Page page; };
int read_page(Page p) { return p.group.box.right.b; }
PORK_EQUIVALENT(read_page) int same_page(Page p) { return p.group.box.right.b; }
PORK_EQUIVALENT(read_page) int other_page(Page p) { return p.group.box.right.a; }
int read_book(Book b) { return b.page.group.box.right.b; }
PORK_EQUIVALENT(read_book) int same_book(Book b) { return b.page.group.box.right.b; }
