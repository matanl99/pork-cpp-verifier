// Utan trust-post ska
// skälet säga att trådar inte stöds, inte föreslå en trust-post. join_ref har
// två skäl efter ändringen: lambdan till std::thread::thread (STN-79) och
// anrop utan trust (STN-169). Skälet från STN-169 kommer först (förslag 3).
// Expect-raden kräver bara STN-169-texten, inte vilket anrop den gäller.
#include <map>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

// rules: STN-169
// expect: not-stone: threads are not supported (STN-169)
int join_ref() {
    int n = 0;
    std::thread t([&n] { ++n; });
    t.join();
    return n;
}

// std::thread is no template and its one field is an id, so inside a std
// container or a field it would look like a value type. Clearing the vector
// destroys a joinable thread that a caller started: std::terminate
// ([thread.thread.destr]).
// rules: STN-169
// expect: not-stone: parameter 'v' has type std::vector<std::thread> & (template argument std::thread of std::vector<std::thread> is not a value type (threads are not supported (STN-169); a local std::jthread, whose destructor joins, is (STN-206)))
void clear_threads(std::vector<std::thread>& v) { v.clear(); }
// rules: STN-169
// expect: not-stone: threads are not supported (STN-169)
long count_threads(const std::vector<std::thread>& v) { return static_cast<long>(v.size()); }
// rules: STN-169
// expect: not-stone: threads are not supported (STN-169)
void reset_thread(std::optional<std::thread>& t) { t.reset(); }
// rules: STN-169
// expect: not-stone: threads are not supported (STN-169)
void erase_thread(std::map<int, std::thread>& m) { m.erase(1); }
// rules: STN-169
// expect: not-stone: threads are not supported (STN-169)
void drop_thread(std::unique_ptr<std::thread>& p) { p.reset(); }
// rules: STN-169
// expect: not-stone: threads are not supported (STN-169)
void clear_jthreads(std::vector<std::jthread>& v) { v.clear(); }
struct Worker {
  std::thread t;
  int id;
};
// rules: STN-169
// expect: not-stone: parameter 'w' has type const Worker & (field 't' of Worker has type std::thread (threads are not supported (STN-169); a local std::jthread, whose destructor joins, is (STN-206)))
int worker_id(const Worker& w) { return w.id; }
// rules: STN-169
// expect: not-stone: parameter 't' has type std::thread & (threads are not supported (STN-169); a local std::jthread, whose destructor joins, is (STN-206))
void replace_thread(std::thread& t) { t = std::thread(); }
