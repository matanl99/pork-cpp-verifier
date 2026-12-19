// STN-237: a task or thread that gets a shared owner of T reaches the object
// behind every owner of T (STN-236) from another thread. The loan model
// lends it that object until the task is waited for: to write when the
// task's function writes it, to read otherwise.
// std-trust: builtin

#include <future>
#include <memory>
#include <thread>

struct Person {
  int age = 0;
  int height = 0;
};

// rules: STN-237
// expect: stone: assuming
int read_age(std::shared_ptr<Person> p) { return p->age; }

// rules: STN-237
// expect: stone: assuming
int birthday(std::shared_ptr<Person> p) {
  p->age += 1;
  return p->age;
}

// rules: STN-237
// expect: stone: assuming
void set_height(std::shared_ptr<Person> p, int h) { p->height = h; }

// The task reads; the caller reads through another owner meanwhile.
// rules: STN-237
// expect: stone: assuming
int both_read(std::shared_ptr<Person> p, std::shared_ptr<Person> q) {
  auto f = std::async(read_age, p);
  int a = q->age;
  return a + f.get();
}

// rules: STN-237
// expect: stone: assuming
int two_readers(std::shared_ptr<Person> p, std::shared_ptr<Person> q) {
  auto f = std::async(read_age, p);
  auto g = std::async(read_age, q);
  int a = f.get();
  return a + g.get();
}

// The task writes; the caller writes after get().
// rules: STN-237
// expect: stone: assuming
int write_after_get(std::shared_ptr<Person> p, std::shared_ptr<Person> q) {
  auto f = std::async(birthday, p);
  int a = f.get();
  q->age = a;
  return q->age;
}

// rules: STN-237, STN-206
// expect: stone: assuming
void write_after_join(std::shared_ptr<Person> p) {
  std::jthread t(set_height, p, 180);
  t.join();
  p->age = 1;
}

// rules: STN-237
// expect: not-stone: loans: changes 'q[*].age' while the task of 'f' may read '(the object behind a std::shared_ptr<Person>)'
int read_then_write(std::shared_ptr<Person> p, std::shared_ptr<Person> q) {
  auto f = std::async(read_age, p);
  q->age = 3;
  return f.get();
}

// A lambda's task only reads (it does not write a shared object).
// rules: STN-237, STN-236
// expect: not-stone: loans: changes 'p[*].age' while the task of 'f' may read
int lambda_reads(std::shared_ptr<Person> p) {
  auto f = std::async([p] { return p ? p->age : 0; });
  p->age = 2;
  return f.get();
}

// rules: STN-237
// expect: not-stone: loans: uses 'q', which holds a std::shared_ptr to what the task of 'f' may write
int write_then_read(std::shared_ptr<Person> p, std::shared_ptr<Person> q) {
  auto f = std::async(birthday, p);
  int h = q->height;
  return h + f.get();
}

// Handing an owner on is a use too: the callee reads through it.
// rules: STN-237
// expect: not-stone: loans: uses 'q', which holds a std::shared_ptr to what the task of 'f' may write
int pass_owner(std::shared_ptr<Person> p, std::shared_ptr<Person> q) {
  auto f = std::async(birthday, p);
  int a = read_age(q);
  return a + f.get();
}

// rules: STN-237, STN-206
// expect: not-stone: loans: uses 'p', which holds a std::shared_ptr to what the task of 't' may write
void write_before_join(std::shared_ptr<Person> p) {
  std::jthread t(set_height, p, 180);
  p->age = 1;
  t.join();
}

// A reference from before the start, read while the task writes.
// rules: STN-237
// expect: not-stone: loans: uses 'p[*].height' while the task of 'f' may write
int reference_across_start(std::shared_ptr<Person> p) {
  const int& h = p->height;
  auto f = std::async(birthday, p);
  int k = h;
  return k + f.get();
}

// rules: STN-237
// expect: not-stone: loans: 'g' gives its task '(the object behind a std::shared_ptr<Person>)', which it may write, while the task of 'f' may write it
int two_writers(std::shared_ptr<Person> p, std::shared_ptr<Person> q) {
  auto f = std::async(birthday, p);
  auto g = std::async(birthday, q);
  int a = f.get();
  return a + g.get();
}

// A returned future would let the task outlive its loan.
// rules: STN-237, STN-190
// expect: not-stone: calls std::async with the argument p, which holds a std::shared_ptr of Person and lends the task the object behind it
std::future<int> escape(std::shared_ptr<Person> p) { return std::async(birthday, p); }
