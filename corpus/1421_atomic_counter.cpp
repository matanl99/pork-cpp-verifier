// STN-265: an atomic counter or flag, std::atomic of an integer type or
// bool, used through load, store, fetch_add and fetch_sub with the default
// order. Its operations do not race, so the task of a std::jthread that
// borrows it does not keep the caller from using it.
// std-trust: builtin
#include <atomic>
#include <functional>
#include <memory>
#include <thread>

// rules: STN-265
// expect: stone: assuming std::atomic::fetch_add, type std::atomic
void count_one(std::atomic<int>& hits) { hits.fetch_add(1); }

// rules: STN-265
// expect: stone: assuming std::atomic::load, type std::atomic
int read_hits(const std::atomic<int>& hits) { return hits.load(); }

// Two tasks count into one local; it is read after both joins.
// rules: STN-265, STN-206
// expect: stone: assuming
int two_tasks() {
  std::atomic<int> hits{0};
  {
    std::jthread a(count_one, std::ref(hits));
    std::jthread b(count_one, std::ref(hits));
  }
  return hits.load();
}

// The caller uses the counter while the task does.
// rules: STN-265, STN-206
// expect: stone: assuming
int while_running() {
  std::atomic<int> hits{0};
  std::jthread t([&hits] { hits.fetch_add(2); });
  hits.store(5);
  hits.fetch_sub(1);
  t.join();
  return hits.load();
}

// A flag the caller sets while the task reads it.
// rules: STN-265, STN-206
// expect: stone: assuming
bool stop_flag() {
  std::atomic<bool> stop{false};
  std::jthread t([&stop] {
    while (!stop.load()) {
    }
  });
  stop.store(true);
  t.join();
  return stop.load();
}

// rules: STN-265
// expect: stone: assuming
long wide_counter(std::atomic<long>& total, long step) {
  total.fetch_add(step);
  return total.load();
}

// rules: STN-265, STN-238
// expect: stone: assuming std::__shared_ptr_access::operator->, std::atomic::fetch_add, type std::atomic, type std::shared_ptr; requires non-empty 'hits'
void count_shared(std::shared_ptr<std::atomic<int>> hits) { hits->fetch_add(1); }

// Shared ownership, as for a self-locking class: written from two threads
// and by the caller.
// rules: STN-265, STN-238, STN-236
// expect: stone: assuming
int shared_owners() {
  auto hits = std::make_shared<std::atomic<int>>(0);
  {
    std::jthread a(count_shared, hits);
    std::jthread b(count_shared, hits);
    hits->fetch_sub(1);
  }
  return hits->load();
}
