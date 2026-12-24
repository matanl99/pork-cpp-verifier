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
  ~Chain() { while (head) pop_front(); }
};
void empty_chain() { Chain a; }
void one() { Chain a; a.push_front(1); a.pop_front(); }
void many() { Chain a; a.push_front(1); a.push_front(2); a.pop_front(); }
class LostTail {
  struct Node { Node* next; int value; };
  Node* head = nullptr;
public:
  LostTail() {}
  LostTail(const LostTail&) = delete;
  LostTail& operator=(const LostTail&) = delete;
  void push_front(int x) { head = new Node{nullptr, x}; }
  void pop_front() {
    if (head) {
      Node* old = head;
      head = old->next;
      delete old;
    }
  }
  ~LostTail() { while (head) pop_front(); }
};
void lost_tail() { LostTail a; a.push_front(1); a.push_front(2); }
class Alias {
  struct Node { Node* next; int value; };
  Node* head = nullptr;
public:
  Alias() {}
  Alias(const Alias&) = delete;
  Alias& operator=(const Alias&) = delete;
  void push_front(int x) { head = new Node{head, x}; }
  void pop_front() {
    if (head) {
      Node* old = head;
      head = old->next;
      delete old; head = old;
    }
  }
  ~Alias() { while (head) pop_front(); }
};
void alias() { Alias a; }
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
      delete old; int x = old->value;
    }
  }
  ~Late() { while (head) pop_front(); }
};
void late() { Late a; }
class SharedTail {
  struct Node { Node* next; int value; };
  Node* second = nullptr;
  Node* head = nullptr;
public:
  SharedTail() {}
  SharedTail(const SharedTail&) = delete;
  SharedTail& operator=(const SharedTail&) = delete;
  void push_front(int x) { head = new Node{head, x}; second = head; }
  void pop_front() {
    if (head) {
      Node* old = head;
      head = old->next;
      delete old;
    }
  }
  ~SharedTail() { while (head) pop_front(); }
};
void duplicate() { SharedTail a; a.push_front(1); }
void parameter(int) { Chain a; a.push_front(1); }
constexpr int chain_value = 1;
void variable_argument() { Chain a; a.push_front(chain_value); }
void two_roots() { Chain a; Chain b; }
int result() { Chain a; a.push_front(1); return 0; }
