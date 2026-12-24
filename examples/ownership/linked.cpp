class Linked {
  struct Node { Node* next; Node* prev; int value; };
  Node* head = nullptr;
public:
  Linked() {}
  Linked(const Linked&) = delete;
  Linked& operator=(const Linked&) = delete;
  void push(int x) {
    Node* n = new Node{head, nullptr, x};
    if (head) head->prev = n;
    head = n;
  }
  void first() {
    if (head) {
      Node* old = head;
      head = old->next;
      if (head) head->prev = nullptr;
      delete old;
    }
  }
  void second() {
    if (head && head->next) {
      Node* old = head->next;
      head->next = old->next;
      if (head->next) head->next->prev = head;
      delete old;
    }
  }
  ~Linked() { while (head) first(); }
};
void first_node() { Linked a; a.push(1); a.push(2); a.first(); }
void last_node() { Linked a; a.push(1); a.push(2); a.second(); }
void middle_node() { Linked a; a.push(1); a.push(2); a.push(3); a.second(); }
class Stale {
  struct Node { Node* next; Node* prev; int value; };
  Node* head = nullptr;
public:
  Stale() {}
  Stale(const Stale&) = delete;
  Stale& operator=(const Stale&) = delete;
  void push(int x) {
    Node* n = new Node{head, nullptr, x};
    if (head) head->prev = n;
    head = n;
  }
  void first() {
    if (head) {
      Node* old = head;
      head = old->next;
      if (head) head->prev = nullptr;
      delete old;
    }
  }
  void second() {
    if (head && head->next) {
      Node* old = head->next;
      head->next = old->next;

      delete old;
    }
  }
  ~Stale() { while (head) first(); }
};
void stale_prev() { Stale a; }
class Borrow {
  struct Node { Node* next; Node* prev; int value; };
  Node* head = nullptr;
public:
  Borrow() {}
  Borrow(const Borrow&) = delete;
  Borrow& operator=(const Borrow&) = delete;
  void push(int x) {
    Node* n = new Node{head, nullptr, x};
    if (head) head->prev = n;
    head = n;
  }
  void first() {
    if (head) {
      Node* old = head;
      head = old->next;
      if (head) head->prev = nullptr;
      delete old->prev;
    }
  }
  void second() {
    if (head && head->next) {
      Node* old = head->next;
      head->next = old->next;
      if (head->next) head->next->prev = head;
      delete old;
    }
  }
  ~Borrow() { while (head) first(); }
};
void free_prev() { Borrow a; }
