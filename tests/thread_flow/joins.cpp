// Each worker writes its borrowed argument until the join completes.
#include <functional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

void send(int& x) { x = 7; }
void work(bool b) { if (b) throw std::invalid_argument("work"); }
void safe() noexcept {}

int immediate() {
  int x = 0;
  std::thread t(send, std::ref(x));
  t.join();
  return x;
}
int independent(int n) {
  int x = 0;
  std::thread t(send, std::ref(x));
  int y = n + 1;
  ++y;
  t.join();
  return x + y;
}
int guarded() {
  int x = 0;
  std::thread t(send, std::ref(x));
  if (t.joinable()) t.join();
  return x;
}
int split(bool b) {
  int x = 0;
  std::thread t(send, std::ref(x));
  if (b) t.join(); else { safe(); t.join(); }
  return x;
}
int merge(bool b) {
  int x = 0;
  std::thread t(send, std::ref(x));
  if (b) t.join();
  if (t.joinable()) t.join();
  return x;
}
int missing(bool b) {
  int x = 0;
  std::thread t(send, std::ref(x));
  if (b) t.join();
  return 0;
}
int early(bool b) {
  int x = 0;
  std::thread t(send, std::ref(x));
  if (b) return 1;
  t.join();
  return x;
}
int twice(bool b) {
  int x = 0;
  std::thread t(send, std::ref(x));
  if (b) t.join();
  t.join();
  return x;
}
int borrowed() {
  int x = 0;
  std::thread t(send, std::ref(x));
  int y = x;
  t.join();
  return y;
}
int partialLoan(bool b) {
  int x = 0;
  std::thread t(send, std::ref(x));
  if (b) t.join();
  int y = x;
  if (t.joinable()) t.join();
  return y;
}
void detached() {
  int x = 0;
  std::thread t(send, std::ref(x));
  t.detach();
}
void moved() {
  int x = 0;
  std::thread t(send, std::ref(x));
  std::thread u(std::move(t));
  t.join();
  u.join();
}
void escaping(bool b) {
  int x = 0;
  std::thread t(send, std::ref(x));
  work(b);
  t.join();
}
int protectedCall(bool b) {
  int x = 0;
  std::thread t(send, std::ref(x));
  try { work(b); } catch (...) { t.join(); return 0; }
  t.join();
  return x;
}
void secondStart() {
  int x = 0, y = 0;
  std::thread t(send, std::ref(x));
  std::thread u(send, std::ref(y));
  u.join();
  t.join();
}
int protectedStart() {
  int x = 0, y = 0;
  std::thread t(send, std::ref(x));
  try {
    std::thread u(send, std::ref(y));
    u.join();
  } catch (...) { t.join(); return 0; }
  t.join();
  return x + y;
}
void earlyBreak(bool b) {
  int x = 0;
  while (b) {
    std::thread t(send, std::ref(x));
    if (b) break;
    t.join();
  }
}
int sum() {
  int x = 0, n = 0;
  std::vector<std::jthread> v;
  v.emplace_back(send, std::ref(x));
  for (auto& t : v) { t.join(); n += 1; }
  return x + n;
}
int shortLoop() {
  int x = 0;
  std::vector<std::jthread> v;
  v.emplace_back(send, std::ref(x));
  for (auto& t : v) { t.join(); break; }
  return x;
}
int earlySum() {
  int x = 0, n = 0;
  std::vector<std::jthread> v;
  v.emplace_back(send, std::ref(x));
  for (auto& t : v) { t.join(); n += x; }
  return n;
}

int backEdge(int n) {
  int x = 0;
  std::thread t(send, std::ref(x));
  while (n > 0) { --n; if (n == 3) break; }
  t.join();
  return x;
}
void repeatedJoin(int n) {
  int x = 0;
  std::thread t(send, std::ref(x));
  while (n > 0) { --n; t.join(); }
  if (t.joinable()) t.join();
}
int caughtLoan(bool b) {
  int x = 0;
  std::thread t(send, std::ref(x));
  try { work(b); } catch (...) { int y = x; t.join(); return y; }
  t.join();
  return x;
}

// An exceptional edge from join must retain the worker's loans.
int afterFailedJoin() {
  int x = 0;
  std::thread t(send, std::ref(x));
  try { t.join(); } catch (...) { int y = x; t.join(); return y; }
  return x;
}
int afterFailedVectorJoin() {
  int x = 0, n = 0;
  std::vector<std::jthread> v;
  v.emplace_back(send, std::ref(x));
  try { for (auto& t : v) { t.join(); ++n; } } catch (...) { return x; }
  return x + n;
}
int beforeJoinThrow(bool b) {
  int x = 0;
  std::thread t(send, std::ref(x));
  if (b) throw std::invalid_argument("x");
  t.join();
  return x;
}
int borrowedLater() {
  std::vector<std::jthread> v;
  int x = 0, n = 0;
  v.emplace_back(send, std::ref(x));
  for (auto& t : v) { t.join(); ++n; }
  return n;
}

int parenthesized() {
  int x = 0;
  std::thread t(send, std::ref(x));
  (t.join());
  return x;
}
int doubleNegative() {
  int x = 0;
  std::thread t(send, std::ref(x));
  if (!!t.joinable()) t.join();
  return x;
}
int guardLoop() {
  int x = 0;
  std::thread t(send, std::ref(x));
  while (t.joinable()) t.join();
  return x;
}
int guardedPeer() {
  int x = 0, y = 0;
  std::thread a(send, std::ref(x));
  try {
    std::thread b(send, std::ref(y));
    if (b.joinable()) b.join();
  } catch (...) { a.join(); return 0; }
  a.join();
  return x + y;
}
void peerDoesNotJoinFirst() {
  int x = 0, y = 0;
  std::thread a(send, std::ref(x));
  try {
    std::thread b(send, std::ref(y));
    if (b.joinable()) b.join();
  } catch (...) { a.join(); return; }
}
void competingPeer() {
  int x = 0;
  std::thread a(send, std::ref(x));
  try {
    std::thread b(send, std::ref(x));
    if (b.joinable()) b.join();
  } catch (...) { a.join(); return; }
  a.join();
}
int counted() {
  int x = 0, n = 0;
  std::thread t(send, std::ref(x));
  for (int i = 0; i < 4; ++i) {
    if (i == 1) continue;
    n += i;
  }
  t.join();
  return x + n;
}
int postTest(int n) {
  int x = 0;
  std::thread t(send, std::ref(x));
  do { if (n <= 0) break; --n; } while (n > 0);
  t.join();
  return x;
}
int joinOnce() {
  int x = 0;
  std::thread t(send, std::ref(x));
  do { t.join(); } while (t.joinable());
  return x;
}
void repeatedDo(bool b) {
  int x = 0;
  std::thread t(send, std::ref(x));
  do { t.join(); } while (b);
}
void missingFor(int n) {
  int x = 0;
  std::thread t(send, std::ref(x));
  for (int i = 0; i < n; ++i) { t.join(); break; }
}
void breakLive(bool b) {
  int x = 0;
  std::thread t(send, std::ref(x));
  while (t.joinable()) { if (b) break; t.join(); }
}
void throwingStep(bool b) {
  int x = 0;
  std::thread t(send, std::ref(x));
  for (int i = 0; i < 2; work(b)) ++i;
  t.join();
}

int unconditionalFor() {
  int x = 0;
  std::thread t(send, std::ref(x));
  for (;;) { t.join(); break; }
  return x;
}
void breakBeforeJoin(bool b) {
  int x = 0;
  std::thread t(send, std::ref(x));
  for (;;) { if (b) break; t.join(); break; }
}
void repeatForever() {
  int x = 0;
  std::thread t(send, std::ref(x));
  for (;;) { t.join(); }
}
int parenthesizedSum() {
  int x = 0, n = 0;
  std::vector<std::jthread> v;
  v.emplace_back(send, std::ref(x));
  for (auto& t : v) { (t.join()); ++n; }
  return x + n;
}
void parenthesizedTwice() {
  int x = 0;
  std::vector<std::jthread> v;
  v.emplace_back(send, std::ref(x));
  for (auto& t : v) { (t.join()); t.join(); }
}
int singleIteration() {
  int x = 0;
  std::thread t(send, std::ref(x));
  do { t.join(); } while (false);
  return x;
}
int literalTrue() {
  int x = 0;
  std::thread t(send, std::ref(x));
  if (true) t.join();
  return x;
}
void literalFalse() {
  int x = 0;
  std::thread t(send, std::ref(x));
  if (false) t.join();
}
void repeatTrue() {
  int x = 0;
  std::thread t(send, std::ref(x));
  do { t.join(); } while (true);
}
