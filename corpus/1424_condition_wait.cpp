// STN-266: a self-locking class (STN-238) with a std::condition_variable
// field: notify_one and notify_all, and the one form of wait, with a
// predicate that reads fields, on a local std::unique_lock of the mutex.
// A queue of 128 numbers from a producer thread sums to 8128.
// std-trust: builtin
#include <cassert>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

class Queue {
 public:
  // rules: STN-266, STN-238
  // expect: stone: assuming
  void push(int v) {
    {
      std::scoped_lock lock(m_);
      q_.push_back(v);
    }
    ready_.notify_one();
  }
  // rules: STN-266, STN-238
  // expect: stone: assuming
  void push_locked(int v) {
    std::scoped_lock lock(m_);
    q_.push_back(v);
    ready_.notify_all();
  }
  // rules: STN-266, STN-238
  // expect: stone: assuming
  int pop() {
    std::unique_lock lock(m_);
    ready_.wait(lock, [this] { return !q_.empty(); });
    int v = q_.front();
    q_.pop_front();
    return v;
  }
  // A value copied out before the wait is a snapshot that stays usable.
  // rules: STN-266
  // expect: stone: assuming
  int with_snapshot() {
    std::unique_lock lock(m_);
    int before = static_cast<int>(q_.size());
    ready_.wait(lock, [this] { return q_.size() > 1; });
    return before + q_.front();
  }

 private:
  std::mutex m_;
  std::condition_variable ready_;
  std::deque<int> q_;
};

// A one-slot mailbox: the predicate reads a flag.
class Mailbox {
 public:
  // rules: STN-266, STN-238
  // expect: stone: assuming
  void put(int v) {
    {
      std::scoped_lock lock(m_);
      value_ = v;
      full_ = true;
    }
    changed_.notify_one();
  }
  // rules: STN-266, STN-238
  // expect: stone: assuming
  int take() {
    std::unique_lock lock(m_);
    changed_.wait(lock, [this] { return full_; });
    full_ = false;
    return value_;
  }

 private:
  std::mutex m_;
  std::condition_variable changed_;
  int value_ = 0;
  bool full_ = false;
};

// rules: STN-266, STN-238
// expect: stone: assuming
void produce(std::shared_ptr<Queue> q) {
  for (int i = 0; i < 128; ++i) q->push(i);
}

// The producer runs while the caller takes the numbers out.
// rules: STN-266, STN-238, STN-206
// expect: stone: assuming
int sum_of_queue() {
  auto q = std::make_shared<Queue>();
  int sum = 0;
  {
    std::jthread t(produce, q);
    for (int i = 0; i < 128; ++i) sum += q->pop();
  }
  return sum;
}

// rules: STN-266, STN-238
// expect: stone: assuming
void send(std::shared_ptr<Mailbox> box) { box->put(42); }

// rules: STN-266, STN-238, STN-206
// expect: stone: assuming
int one_letter() {
  auto box = std::make_shared<Mailbox>();
  std::jthread t(send, box);
  int v = box->take();
  t.join();
  return v;
}

// rules: STN-266, STN-238
// expect: stone: assuming
int main() {
  assert(sum_of_queue() == 8128);
  assert(one_letter() == 42);
  return 0;
}
