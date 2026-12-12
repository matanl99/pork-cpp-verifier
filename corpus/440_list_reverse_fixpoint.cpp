// The loan model's fixpoint ends when a loop moves an owner into a field of
// what it then moves (reversing a singly linked list). Every round the place
// "may be empty" grew by one field (prev.next, cur.next.next, prev.next.next,
// ...) and pork never finished. A rebased "may be empty" place longer than
// the widening limit is cut to its prefix, which covers everything under it;
// a "surely full" place that long is dropped.

#include <memory>
#include <utility>

struct Node {
  int value = 0;
  std::unique_ptr<Node> next;
};

// rules: STN-62, STN-89
// expect: stone: assuming
std::unique_ptr<Node> reverse(std::unique_ptr<Node> head) {
  std::unique_ptr<Node> previous;
  std::unique_ptr<Node> current = std::move(head);
  std::unique_ptr<Node> next;
  while (current) {
    next = std::move(current->next);
    current->next = std::move(previous);
    previous = std::move(current);
    current = std::move(next);
  }
  return previous;
}

// The two statements that made the place grow, without the third variable.
// rules: STN-62, STN-89
// expect: stone: assuming
void link_back(std::unique_ptr<Node> cur, std::unique_ptr<Node> prev) {
  while (cur) {
    cur->next = std::move(prev);
    prev = std::move(cur);
  }
}

// The loop may not run: `previous` is still empty.
// rules: STN-89
// expect: not-stone: empty
int first_after_reverse(std::unique_ptr<Node> head) {
  std::unique_ptr<Node> previous;
  while (head) {
    std::unique_ptr<Node> next = std::move(head->next);
    head->next = std::move(previous);
    previous = std::move(head);
    head = std::move(next);
  }
  return previous->value;
}

// The first node moved holds the empty `previous` in its field: after the
// loop, previous->next may be empty even when previous is not.
// rules: STN-89
// expect: not-stone: empty
int second_after_reverse(std::unique_ptr<Node> head) {
  std::unique_ptr<Node> previous;
  while (head) {
    std::unique_ptr<Node> next = std::move(head->next);
    head->next = std::move(previous);
    previous = std::move(head);
    head = std::move(next);
  }
  if (!previous) return 0;
  return previous->next->value;
}

// Checked: the first node is there.
// rules: STN-62, STN-89
// expect: stone: assuming
int first_checked(std::unique_ptr<Node> head) {
  std::unique_ptr<Node> previous;
  while (head) {
    std::unique_ptr<Node> next = std::move(head->next);
    head->next = std::move(previous);
    previous = std::move(head);
    head = std::move(next);
  }
  if (!previous) return 0;
  return previous->value;
}

// Deeper than the widening limit: after the cut, everything under the
// prefix may be empty, also a level that the loop never touched.
// rules: STN-89
// expect: not-stone: empty
int deep_after_link(std::unique_ptr<Node> cur, std::unique_ptr<Node> prev) {
  while (cur) {
    cur->next = std::move(prev);
    prev = std::move(cur);
  }
  if (!prev) return 0;
  return prev->next->next->next->next->next->next->next->next->next->next->next->next->value;
}
