// Förslag till korpus (FORSLAG_K6_TRADAR.md). STN-79 gäller bara std-funktioner
// som summaries/std.txt markerar som "anropar argumentet innan retur, i
// anroparens tråd, ett anrop i taget"; aldrig en överlagring med körpolicy.
// Trust-filen betror std::thread m.fl. för att visa att lambdan underkänns
// ändå. Meddelandena är förslag.
#include <algorithm>
#include <execution>
#include <future>
#include <optional>
#include <thread>
#include <variant>
#include <vector>

// ---- K6c: körpolicyer (falskt Stone i dag med vanlig trust-fil) ----

// rules: STN-79, STN-154
// expect: not-stone: lambda argument of 'std::for_each', which may call it after it returns or in another thread (STN-79)
int par_sum(const std::vector<int>& v) {
    int sum = 0;
    std::for_each(std::execution::par, v.begin(), v.end(), [&sum](int x) { sum += x; });
    return sum;
}

// rules: STN-79, STN-154
// expect: not-stone: lambda argument of 'std::for_each', which may call it after it returns or in another thread (STN-79)
int par_unseq_sum(const std::vector<int>& v) {
    int sum = 0;
    std::for_each(std::execution::par_unseq, v.begin(), v.end(), [&sum](int x) { sum += x; });
    return sum;
}

// rules: STN-79, STN-154
// expect: not-stone: lambda argument of 'std::for_each', which may call it after it returns or in another thread (STN-79)
int unseq_sum(const std::vector<int>& v) {
    int sum = 0;
    std::for_each(std::execution::unseq, v.begin(), v.end(), [&sum](int x) { sum += x; });
    return sum;
}

// rules: STN-79, STN-154
// expect: not-stone: lambda argument of 'std::for_each_n', which may call it after it returns or in another thread (STN-79)
int par_sum_n(const std::vector<int>& v) {
    int sum = 0;
    std::for_each_n(std::execution::par, v.begin(), v.size(), [&sum](int x) { sum += x; });
    return sum;
}

// Bara läsning: säkert, men underkänns (begränsning par-read).
// rules: STN-79
// expect: not-stone: lambda argument of 'std::any_of', which may call it after it returns or in another thread (STN-79)
bool par_read(const std::vector<int>& v, int lim) {
    int l = lim;
    return std::any_of(std::execution::par, v.begin(), v.end(), [&l](int x) { return x > l; });
}

// ---- K6: trådar (falskt Stone i dag med trust för std::thread) ----

// rules: STN-79
// expect: not-stone: lambda argument of 'std::thread::thread', which may call it after it returns or in another thread (STN-79)
int join_ref() {
    int n = 0;
    std::thread t([&n] { ++n; });
    t.join();
    return n;
}

// Bara läsning: underkänns ändå (detach, läsning efter retur).
// rules: STN-79
// expect: not-stone: lambda argument of 'std::thread::thread', which may call it after it returns or in another thread (STN-79)
void detach_read() {
    int n = 5;
    std::thread t([&n] { int s = n; (void)s; });
    t.detach();
}

// Bara kopior, join direkt: säkert, men underkänns (begränsning thread-move).
// rules: STN-79
// expect: not-stone: lambda argument of 'std::thread::thread', which may call it after it returns or in another thread (STN-79)
void copy_capture() {
    int n = 21;
    std::thread t([n] { int s = n * 2; (void)s; });
    t.join();
}

// rules: STN-79
// expect: not-stone: lambda argument of 'std::async', which may call it after it returns or in another thread (STN-79)
int async_ref() {
    int n = 0;
    auto f = std::async(std::launch::async, [&n] { return n; });
    return f.get();
}

// rules: STN-79
// expect: not-stone: calls non-stone 'join_ref'
int caller() { return join_ref() + 1; }

// ---- Kontroll: sort A, ska förbli Stone (alla Stone i dag) ----

// rules: STN-79, STN-154
// expect: stone: assuming std::for_each
int seq_sum(const std::vector<int>& v) {
    int sum = 0;
    std::for_each(v.begin(), v.end(), [&sum](int x) { sum += x; });
    return sum;
}

// rules: STN-79, STN-154
// expect: stone: assuming std::for_each_n
int seq_sum_n(const std::vector<int>& v) {
    int sum = 0;
    std::for_each_n(v.begin(), v.size(), [&sum](int x) { sum += x; });
    return sum;
}

// rules: STN-79
// expect: stone: assuming std::ranges::sort
void r_sort(std::vector<int>& v, int base) {
    int b = base;
    std::ranges::sort(v, [&b](int x, int y) { return x - b < y - b; });
}

// rules: STN-79
// expect: stone: assuming std::find_if
bool find(const std::vector<int>& v, int lim) {
    int l = lim;
    return std::find_if(v.begin(), v.end(), [&l](int x) { return x > l; }) != v.end();
}

// rules: STN-79
// expect: stone: assuming std::optional::transform
int opt_transform(const std::optional<int>& o, int k) {
    int kk = k;
    return o.transform([&kk](int x) { return x + kk; }).value_or(0);
}

// rules: STN-79
// expect: stone: assuming std::visit
int visit(const std::variant<int, long>& v, int k) {
    int kk = k;
    return std::visit([&kk](auto x) { return static_cast<int>(x) + kk; }, v);
}
