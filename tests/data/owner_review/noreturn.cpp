#ifdef RETURNING
#define NORETURN
#define ATTR
#else
#define NORETURN __attribute__((noreturn))
#define ATTR [[noreturn]]
#endif
class Chain {
  struct Node { Node* next; int value; };
  Node* head = nullptr;
public:
  Chain() {}
  Chain(const Chain&) = delete;
  Chain& operator=(const Chain&) = delete;
  NORETURN void push_front(int x) { head = new Node{head, x}; }
  void pop_front() {
    if (head) {
      Node* old = head;
      head = old->next;
      delete old;
    }
  }
  ~Chain() { while (head) pop_front(); }
};
void empty_chain() { Chain a; }
void one() { Chain a; a.push_front(1); a.pop_front(); }
NORETURN void many() { Chain a; a.push_front(1); a.push_front(2); a.pop_front(); }
#include <cstdlib>
NORETURN void nil(){std::free(nullptr);}
NORETURN void normal(){}
void call_nil() { nil(); }
void call_many() { many(); }
ATTR void attributed() { std::free(nullptr); }
void late_free() { std::free(nullptr); }
NORETURN void late_free();
void call_late() { late_free(); }
