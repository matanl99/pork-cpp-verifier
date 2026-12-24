class Chain {
  struct Node { Node* next; int value; };
  Node* head = nullptr;
public:
  Chain() {}
  Chain(const Chain&) = delete;
  Chain& operator=(const Chain&) = delete;
  void push_front(int x) { head = new Node{head, x}; }
  void pop_front() {
    if (head) {
      Node* old = head;
      head = old->next;
      delete old;
    }
  }
  void clear() {
    while (head) {
      Node* old = head;
      head = old->next;
      delete old;
    }
  }
  ~Chain() { clear(); }
};
void repeated_clear() {
  Chain a;
  a.clear();
  a.push_front(1);
  a.push_front(2);
  a.clear();
  a.clear();
}
class Early {
  struct Node { Node* next; int value; };
  Node* head = nullptr;
public:
  Early() {}
  Early(const Early&) = delete;
  Early& operator=(const Early&) = delete;
  void push_front(int x) { head = new Node{head, x}; }
  void pop_front() {
    if (head) {
      Node* old = head;
      head = old->next;
      delete old;
    }
  }
  void clear() {
    while (head) { break;
      Node* old = head;
      head = old->next;
      delete old;
    }
  }
  ~Early() { clear(); }
};
void interrupted() { Early a; }
class Late {
  struct Node { Node* next; int value; };
  Node* head = nullptr;
public:
  Late() {}
  Late(const Late&) = delete;
  Late& operator=(const Late&) = delete;
  void push_front(int x) { head = new Node{head, x}; }
  void pop_front() {
    if (head) {
      Node* old = head;
      head = old->next;
      delete old;
    }
  }
  void clear() {
    while (head) {
      Node* old = head; delete old;
      head = old->next;
      delete old;
    }
  }
  ~Late() { clear(); }
};
void expired_link() { Late a; }
